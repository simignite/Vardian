#include "RokidFusion.h"

#include <algorithm>
#include <cmath>

namespace
{
using Vec3 = RokidFusion::Vec3;
using Quat = RokidFusion::Quat;

constexpr double kStandardGravity = 9.80665;
// Accelerometer is trusted for tilt correction only while its magnitude is
// close to 1 g, i.e. while the head is not accelerating much.
constexpr double kGravityTolerance = 1.5;
// Mahony proportional and integral gains.
constexpr double kKp = 1.0;
constexpr double kKi = 0.005;
// A sample counts as "still" when every bias-corrected axis is below this.
constexpr double kStillGyroThreshold = 0.03; // rad/s (~1.7 deg/s)
constexpr double kStillWindowSeconds = 1.0;
constexpr double kBiasBlend = 0.25;
// Ignore implausible time steps (reconnects, dropped packets).
constexpr double kMaxStepSeconds = 0.1;
constexpr double kNsPerSecond = 1e9;
// Time constant of the yaw/pitch rate low-pass used for prediction.
constexpr double kRateFilterSeconds = 0.015;

double dot(const Vec3& a, const Vec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3& a, const Vec3& b) noexcept
{
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
Vec3 scale(const Vec3& a, double s) noexcept { return { a.x * s, a.y * s, a.z * s }; }
Vec3 add(const Vec3& a, const Vec3& b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
Vec3 sub(const Vec3& a, const Vec3& b) noexcept { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
double length(const Vec3& a) noexcept { return std::sqrt(dot(a, a)); }

Quat normalize(const Quat& q) noexcept
{
    const double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (n <= 0.0 || !std::isfinite(n)) {
        return {};
    }
    return { q.w / n, q.x / n, q.y / n, q.z / n };
}

Quat multiply(const Quat& a, const Quat& b) noexcept
{
    return {
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
    };
}

// Rotates v by q (sensor -> world).
Vec3 rotate(const Quat& q, const Vec3& v) noexcept
{
    const Vec3 u{ q.x, q.y, q.z };
    const Vec3 t = scale(cross(u, v), 2.0);
    return add(add(v, scale(t, q.w)), cross(u, t));
}

Quat conjugate(const Quat& q) noexcept { return { q.w, -q.x, -q.y, -q.z }; }
}

void RokidFusion::reset() noexcept
{
    initialized_ = false;
    last_timestamp_ = 0;
    q_ = {};
    integral_error_ = {};
    still_gyro_sum_ = {};
    still_samples_ = 0;
    still_seconds_ = 0.0;
    stationary_ = false;
    yaw_reference_ = 0.0;
    pending_ = {};
    have_last_angles_ = false;
    yaw_rate_ = 0.0;
    pitch_rate_ = 0.0;
    last_omega_ = {};
    // The gyro bias is a property of the sensor, so a known estimate is kept
    // across resets (e.g. a display change re-initialising the device).
}

void RokidFusion::initialize_from_accel(const Vec3& accel) noexcept
{
    // Rotation that maps the measured "up" (normalised specific force) onto
    // world +Z. Heading starts at zero.
    const double n = length(accel);
    const Vec3 a = scale(accel, 1.0 / n);
    const Vec3 up{ 0.0, 0.0, 1.0 };
    const double d = dot(a, up);
    if (d < -0.999999) {
        q_ = { 0.0, 1.0, 0.0, 0.0 }; // upside down: 180 deg about X
    }
    else {
        const Vec3 c = cross(a, up);
        q_ = normalize({ 1.0 + d, c.x, c.y, c.z });
    }
    initialized_ = true;
    recenter();
}

RokidFusion::Vec3 RokidFusion::up_in_sensor() const noexcept
{
    return rotate(conjugate(q_), { 0.0, 0.0, 1.0 });
}

bool RokidFusion::update(const Vec3& accel, const Vec3& gyro, uint64_t timestamp_ns) noexcept
{
    if (!std::isfinite(accel.x) || !std::isfinite(accel.y) || !std::isfinite(accel.z) ||
        !std::isfinite(gyro.x) || !std::isfinite(gyro.y) || !std::isfinite(gyro.z)) {
        return false;
    }

    const double accel_norm = length(accel);
    const bool accel_usable = std::abs(accel_norm - kStandardGravity) < kGravityTolerance;

    if (!initialized_) {
        if (!accel_usable) {
            return false;
        }
        initialize_from_accel(accel);
        last_timestamp_ = timestamp_ns;
        return true;
    }

    if (timestamp_ns <= last_timestamp_) {
        // Device clock restarted: resynchronise without integrating.
        last_timestamp_ = timestamp_ns;
        return false;
    }

    const uint64_t dt_ns = timestamp_ns - last_timestamp_;
    last_timestamp_ = timestamp_ns;
    const double dt = static_cast<double>(dt_ns) / kNsPerSecond;
    if (dt > kMaxStepSeconds) {
        return false;
    }

    // --- Gyro bias estimation -------------------------------------------
    const Vec3 corrected = sub(gyro, bias_);
    const bool still_now = accel_usable &&
        std::abs(corrected.x) < kStillGyroThreshold &&
        std::abs(corrected.y) < kStillGyroThreshold &&
        std::abs(corrected.z) < kStillGyroThreshold;

    if (still_now) {
        still_gyro_sum_ = add(still_gyro_sum_, gyro);
        ++still_samples_;
        still_seconds_ += dt;
        stationary_ = still_seconds_ >= kStillWindowSeconds * 0.5;
        if (still_seconds_ >= kStillWindowSeconds && still_samples_ > 0) {
            const Vec3 mean = scale(still_gyro_sum_, 1.0 / static_cast<double>(still_samples_));
            bias_ = bias_valid_ ? add(bias_, scale(sub(mean, bias_), kBiasBlend)) : mean;
            bias_valid_ = true;
            still_gyro_sum_ = {};
            still_samples_ = 0;
            still_seconds_ = 0.0;
        }
    }
    else {
        still_gyro_sum_ = {};
        still_samples_ = 0;
        still_seconds_ = 0.0;
        stationary_ = false;
    }

    // --- Gravity-compensated view deltas ------------------------------------
    // Uses the bias-corrected gyro only (not the Mahony correction term), so
    // tilt corrections never move the viewport.
    const Vec3 up = up_in_sensor();
    // Yaw: rotation about world vertical, sign matching raw gyro Y when level
    // (dot(gyro, up) * sign(up.y) == gyro.y for a level head).
    const double yaw_rate = (up.y < 0.0 ? -1.0 : 1.0) * dot(corrected, up);
    // Pitch: rotation about the head's right axis projected onto the horizon.
    Vec3 right = sub(Vec3{ 1.0, 0.0, 0.0 }, scale(up, up.x));
    const double right_len = length(right);
    double pitch_rate = 0.0;
    double roll_rate = 0.0;
    if (right_len > 0.2) { // not rolled close to 90 degrees
        right = scale(right, 1.0 / right_len);
        pitch_rate = dot(corrected, right);
        roll_rate = dot(corrected, cross(right, up));
    }
    const double dt_ns_d = static_cast<double>(dt_ns);
    pending_.x += pitch_rate * dt_ns_d;
    pending_.y += yaw_rate * dt_ns_d;
    pending_.z += roll_rate * dt_ns_d;

    last_omega_ = corrected;

    // --- Mahony orientation update ------------------------------------------
    Vec3 omega = corrected;
    if (accel_usable) {
        const Vec3 measured_up = scale(accel, 1.0 / accel_norm);
        const Vec3 error = cross(measured_up, up);
        integral_error_ = add(integral_error_, scale(error, dt));
        omega = add(omega, add(scale(error, kKp), scale(integral_error_, kKi)));
    }

    const Quat dq = multiply(q_, Quat{ 0.0, omega.x, omega.y, omega.z });
    q_ = normalize({
        q_.w + 0.5 * dq.w * dt,
        q_.x + 0.5 * dq.x * dt,
        q_.y + 0.5 * dq.y * dt,
        q_.z + 0.5 * dq.z * dt,
    });

    // --- Absolute yaw/pitch rates (for latency prediction) ---------------
    double yaw = 0.0, pitch = 0.0, roll = 0.0;
    yaw_pitch_roll(yaw, pitch, roll);
    if (have_last_angles_) {
        constexpr double kPi = 3.14159265358979323846;
        double dyaw = yaw - last_yaw_;
        if (dyaw > kPi) dyaw -= 2.0 * kPi;
        if (dyaw < -kPi) dyaw += 2.0 * kPi;
        const double alpha = 1.0 - std::exp(-dt / kRateFilterSeconds);
        yaw_rate_ += alpha * (dyaw / dt - yaw_rate_);
        pitch_rate_ += alpha * ((pitch - last_pitch_) / dt - pitch_rate_);
    }
    last_yaw_ = yaw;
    last_pitch_ = pitch;
    have_last_angles_ = true;

    return true;
}

void RokidFusion::yaw_pitch_roll(double& yaw, double& pitch, double& roll) const noexcept
{
    // Head axes: sensor X is "right", the sensor Y direction that pointed up
    // at recenter is "up", forward completes a right-handed frame.
    const Vec3 right = rotate(q_, { 1.0, 0.0, 0.0 });
    const Vec3 head_up = rotate(q_, { 0.0, head_up_sign_, 0.0 });
    const Vec3 forward = cross(head_up, right);

    double y = std::atan2(forward.y, forward.x) - yaw_reference_;
    constexpr double kPi = 3.14159265358979323846;
    while (y > kPi) y -= 2.0 * kPi;
    while (y < -kPi) y += 2.0 * kPi;

    yaw = y;
    pitch = std::asin(std::clamp(forward.z, -1.0, 1.0));
    roll = std::atan2(-right.z, head_up.z);
}

void RokidFusion::recenter() noexcept
{
    head_up_sign_ = up_in_sensor().y < 0.0 ? -1.0 : 1.0;
    const Vec3 right = rotate(q_, { 1.0, 0.0, 0.0 });
    const Vec3 forward = cross(rotate(q_, { 0.0, head_up_sign_, 0.0 }), right);
    yaw_reference_ = std::atan2(forward.y, forward.x);
    pending_ = {};
    have_last_angles_ = false; // yaw jumps with the new reference
}

void RokidFusion::head_basis(double predict_seconds, Vec3& right, Vec3& up, Vec3& forward) const noexcept
{
    // Extrapolate the orientation with the latest angular velocity.
    Quat q = q_;
    const double rate = length(last_omega_);
    const double angle = rate * predict_seconds;
    if (predict_seconds > 0.0 && rate > 1e-9 && std::isfinite(angle)) {
        const double s = std::sin(0.5 * angle) / rate;
        q = normalize(multiply(q_, Quat{ std::cos(0.5 * angle),
            last_omega_.x * s, last_omega_.y * s, last_omega_.z * s }));
    }

    const Vec3 r = rotate(q, { 1.0, 0.0, 0.0 });
    const Vec3 u = rotate(q, { 0.0, head_up_sign_, 0.0 });
    const Vec3 f = cross(u, r);

    // Remove the recentred heading: rotate about Z by -yaw_reference_.
    const double c = std::cos(yaw_reference_);
    const double sn = std::sin(yaw_reference_);
    auto unyaw = [c, sn](const Vec3& v) noexcept {
        return Vec3{ c * v.x + sn * v.y, -sn * v.x + c * v.y, v.z };
    };
    right = unyaw(r);
    up = unyaw(u);
    forward = unyaw(f);
}

RokidFusion::ViewDelta RokidFusion::take_view_delta() noexcept
{
    const ViewDelta result = pending_;
    pending_ = {};
    return result;
}

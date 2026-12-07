#pragma once

#include <cstdint>

// 3DoF orientation fusion for Rokid Max / Max 2 IMU samples.
//
// Inputs are taken straight from the glasses' combined HID packet:
//   * accelerometer in m/s^2 (specific force, points "up" at rest)
//   * gyroscope in rad/s
//   * timestamp in nanoseconds
//
// The filter is a Mahony complementary filter: the gyroscope is integrated
// into an orientation quaternion, and the accelerometer pulls the estimated
// gravity direction back into place, so pitch and roll do not drift. Yaw has
// no absolute reference (the magnetometer is too disturbed by the glasses'
// own electronics to be useful), so its drift is limited by estimating the
// gyroscope bias whenever the head is held still.
//
// World frame: Z points up (opposite to gravity). The sensor frame is the
// raw IMU frame of the glasses: the original driver treats sensor X as the
// pitch axis and sensor Y as the yaw axis when worn level. Whether +Y points
// up or down is taken from gravity, so the yaw sign always matches raw gyro Y.
class RokidFusion
{
public:
    struct Vec3 { double x = 0.0, y = 0.0, z = 0.0; };
    struct Quat { double w = 1.0, x = 0.0, y = 0.0, z = 0.0; };

    // Head-relative angular deltas, in the same axis convention as the raw
    // gyroscope when the head is level: x = pitch (about the head's
    // horizontal right axis), y = yaw (about world vertical, sign matching
    // raw gyro Y), z = roll. Units: rad * ns, like the original driver.
    struct ViewDelta { double x = 0.0, y = 0.0, z = 0.0; };

    void reset() noexcept;

    // Feed one IMU sample. Returns false if the sample was ignored.
    bool update(const Vec3& accel, const Vec3& gyro, uint64_t timestamp_ns) noexcept;

    bool initialized() const noexcept { return initialized_; }

    // Orientation of the sensor in the world frame (sensor -> world).
    Quat orientation() const noexcept { return q_; }

    // Absolute yaw/pitch/roll in radians, relative to the last recenter.
    void yaw_pitch_roll(double& yaw, double& pitch, double& roll) const noexcept;

    // Rate of change of yaw and pitch from yaw_pitch_roll(), rad/s,
    // low-pass filtered (~15 ms). Used for latency prediction.
    void angular_rates(double& yaw_rate, double& pitch_rate) const noexcept
    {
        yaw_rate = yaw_rate_;
        pitch_rate = pitch_rate_;
    }

    // Head axes in a gravity-aligned, recentred world frame (right-handed,
    // Z up, +X = forward at the last recenter, +Y = left), optionally
    // extrapolated ahead with the latest angular velocity. Unlike the raw
    // sensor axes these are physical: right, up and forward of the head.
    void head_basis(double predict_seconds, Vec3& right, Vec3& up, Vec3& forward) const noexcept;

    // Makes the current heading the zero yaw for yaw_pitch_roll().
    void recenter() noexcept;

    // Returns and clears the gravity-compensated angular movement
    // accumulated since the previous call.
    ViewDelta take_view_delta() noexcept;

    Vec3 gyro_bias() const noexcept { return bias_; }
    bool is_stationary() const noexcept { return stationary_; }
    bool gyro_bias_valid() const noexcept { return bias_valid_; }

private:
    void initialize_from_accel(const Vec3& accel) noexcept;
    Vec3 up_in_sensor() const noexcept;

    bool initialized_ = false;
    uint64_t last_timestamp_ = 0;
    Quat q_{};
    Vec3 integral_error_{};

    // Gyro bias estimation while the head is still.
    Vec3 bias_{};
    Vec3 still_gyro_sum_{};
    uint32_t still_samples_ = 0;
    double still_seconds_ = 0.0;
    bool bias_valid_ = false;
    bool stationary_ = false;

    // Sign of sensor Y that points up, captured at recenter (for the
    // absolute yaw/pitch/roll output only).
    double head_up_sign_ = 1.0;

    double yaw_reference_ = 0.0;
    ViewDelta pending_{};

    // Absolute yaw/pitch rate estimation.
    bool have_last_angles_ = false;
    double last_yaw_ = 0.0;
    double last_pitch_ = 0.0;
    double yaw_rate_ = 0.0;
    double pitch_rate_ = 0.0;

    // Latest bias-corrected angular velocity (sensor frame, rad/s).
    Vec3 last_omega_{};
};

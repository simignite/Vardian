#include "SpatialCalibration.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kDegPerRad = 180.0 / kPi;
constexpr wchar_t kSection[] = L"calibration";
// Plausible focal lengths for a 1920 px wide eye: ~95 to ~20 deg FOV.
constexpr double kMinimumFocal = 900.0;
constexpr double kMaximumFocal = 6000.0;

double read_double(const std::wstring& ini_path, const wchar_t* key, double fallback) noexcept
{
    wchar_t text[64]{};
    GetPrivateProfileStringW(kSection, key, L"", text, static_cast<DWORD>(std::size(text)), ini_path.c_str());
    wchar_t* end = nullptr;
    const double value = std::wcstod(text, &end);
    if (end == text || !std::isfinite(value)) {
        return fallback;
    }
    return value;
}

double travel(LONG desktop_size, LONG viewport_size) noexcept
{
    return (std::max)(0.0, static_cast<double>(desktop_size - viewport_size));
}
}

double SpatialCalibration::wrap(double angle) noexcept
{
    while (angle > kPi) angle -= 2.0 * kPi;
    while (angle < -kPi) angle += 2.0 * kPi;
    return angle;
}

bool SpatialCalibration::calibrate(double yaw_left, double pitch_left,
    double yaw_right, double pitch_right) noexcept
{
    const double span = wrap(yaw_right - yaw_left);
    if (!std::isfinite(span) || std::abs(span) < kMinimumSpan) {
        return false;
    }
    span_ = span;
    yaw_left_ = yaw_left;
    pitch_center_ = 0.5 * (pitch_left + pitch_right);
    calibrated_ = true;
    anchored_ = true;
    return true;
}

void SpatialCalibration::clear() noexcept
{
    calibrated_ = false;
    anchored_ = false;
    span_ = 0.0;
    yaw_left_ = 0.0;
    pitch_center_ = 0.0;
    // Mode and optical scale are properties of the user/glasses; keep them.
}

bool SpatialCalibration::measure_scale(double offset_px, double angle) noexcept
{
    angle = std::abs(angle);
    if (!std::isfinite(angle) || angle < 0.02 || angle > 1.2 || offset_px <= 0.0) {
        return false;
    }
    // An object at angle a from the optical axis appears f * tan(a) pixels
    // from the centre.
    const double focal = offset_px / std::tan(angle);
    if (focal < kMinimumFocal || focal > kMaximumFocal) {
        return false;
    }
    focal_pixels_ = focal;
    scale_measured_ = true;
    return true;
}

void SpatialCalibration::recenter(double yaw, double pitch, const RECT& /*viewport*/,
    const RECT& /*desktop*/, bool keep_pitch) noexcept
{
    if (!calibrated_) {
        return;
    }
    // The horizontal centre lies half the span from the left point.
    yaw_left_ = wrap(yaw - 0.5 * span_);
    if (!keep_pitch) {
        pitch_center_ = pitch;
    }
    anchored_ = true;
}

void SpatialCalibration::map(double yaw, double pitch, const RECT& viewport, const RECT& desktop,
    double& x, double& y) const noexcept
{
    const double travel_x = travel(desktop.right - desktop.left, viewport.right - viewport.left);
    const double travel_y = travel(desktop.bottom - desktop.top, viewport.bottom - viewport.top);
    const double center_left = static_cast<double>(desktop.left) + 0.5 * travel_x;
    const double center_top = static_cast<double>(desktop.top) + 0.5 * travel_y;

    // Pixels per radian; its sign (from the span) says which way is right.
    double ppr = 0.0;
    if (mode_ == Mode::World) {
        ppr = span_ < 0.0 ? -focal_pixels_ : focal_pixels_;
    }
    else if (span_ != 0.0) {
        ppr = travel_x / span_;
    }

    const double yaw_center = yaw_left_ + 0.5 * span_;
    x = center_left + wrap(yaw - yaw_center) * ppr;
    // Looking up (pitch increases) moves the viewport up.
    y = center_top - (pitch - pitch_center_) * std::abs(ppr);
}

void SpatialCalibration::world_extent(const RECT& viewport, const RECT& desktop,
    double& desktop_degrees, double& head_range_degrees) const noexcept
{
    const double width = static_cast<double>(desktop.right - desktop.left);
    const double travel_x = travel(desktop.right - desktop.left, viewport.right - viewport.left);
    desktop_degrees = width / focal_pixels_ * kDegPerRad;
    head_range_degrees = 0.5 * travel_x / focal_pixels_ * kDegPerRad;
}

double SpatialCalibration::desktop_width_for_span(const RECT& viewport) const noexcept
{
    return static_cast<double>(viewport.right - viewport.left) + std::abs(span_) * focal_pixels_;
}

void SpatialCalibration::load(const std::wstring& ini_path) noexcept
{
    clear();

    wchar_t mode_text[16]{};
    GetPrivateProfileStringW(kSection, L"mode", L"world", mode_text,
        static_cast<DWORD>(std::size(mode_text)), ini_path.c_str());
    mode_ = std::wstring(mode_text) == L"fit" ? Mode::Fit : Mode::World;

    const double focal = read_double(ini_path, L"focal_px", kDefaultFocalPixels);
    focal_pixels_ = (focal >= kMinimumFocal && focal <= kMaximumFocal) ? focal : kDefaultFocalPixels;
    scale_measured_ = GetPrivateProfileIntW(kSection, L"scale_measured", 0, ini_path.c_str()) != 0 &&
        focal_pixels_ == focal;

    if (GetPrivateProfileIntW(kSection, L"calibrated", 0, ini_path.c_str()) == 0) {
        return;
    }
    const double span = read_double(ini_path, L"span_deg", 0.0) / kDegPerRad;
    if (std::abs(span) < kMinimumSpan || std::abs(span) > 2.0 * kPi) {
        return;
    }
    span_ = span;
    pitch_center_ = read_double(ini_path, L"pitch_center_deg", 0.0) / kDegPerRad;
    calibrated_ = true;
    anchored_ = false; // yaw origin is per session
}

bool SpatialCalibration::save(const std::wstring& ini_path) const noexcept
{
    wchar_t text[64]{};
    bool ok = WritePrivateProfileStringW(kSection, L"calibrated", calibrated_ ? L"1" : L"0", ini_path.c_str()) != FALSE;
    swprintf_s(text, L"%.4f", span_ * kDegPerRad);
    ok = WritePrivateProfileStringW(kSection, L"span_deg", text, ini_path.c_str()) != FALSE && ok;
    swprintf_s(text, L"%.4f", pitch_center_ * kDegPerRad);
    ok = WritePrivateProfileStringW(kSection, L"pitch_center_deg", text, ini_path.c_str()) != FALSE && ok;
    ok = WritePrivateProfileStringW(kSection, L"mode", mode_ == Mode::Fit ? L"fit" : L"world", ini_path.c_str()) != FALSE && ok;
    swprintf_s(text, L"%.1f", focal_pixels_);
    ok = WritePrivateProfileStringW(kSection, L"focal_px", text, ini_path.c_str()) != FALSE && ok;
    ok = WritePrivateProfileStringW(kSection, L"scale_measured", scale_measured_ ? L"1" : L"0", ini_path.c_str()) != FALSE && ok;
    return ok;
}

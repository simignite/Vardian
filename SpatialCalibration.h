#pragma once

#include <Windows.h>

#include <string>

// Room ("world-locked") calibration.
//
// The user looks at a physical point for the LEFT edge of the desktop and a
// point for the RIGHT edge. That gives the direction of the desktop in the
// room (its centre and which way is "right").
//
// Two mappings from head direction to desktop position are offered:
//
//  * World: desktop pixels move at the optical scale of the glasses
//    (pixels per radian of the display), so content stays fixed in the room
//    and does not slip. How far you can turn before reaching the desktop's
//    edges then depends only on the desktop's size in pixels.
//  * Fit: looking at the left point shows the leftmost viewport and looking
//    at the right point shows the rightmost one. Unless the desktop is wide
//    enough for that span, content moves slower than the room (slips).
//
// The optical scale defaults to the Rokid Max / Max 2 specification
// (about 44 degrees across 1920 pixels) and can be measured: the user looks
// at an object through the centre cross, then turns until it appears in a
// marker a known number of pixels to the side.
//
// Yaw has no absolute reference across restarts (no magnetometer), so only
// the angular span is persisted. After a restart the current heading is
// anchored to the desktop centre; Recenter re-anchors at any time. Pitch is
// absolute (gravity) and is persisted as is.
class SpatialCalibration
{
public:
    enum class Mode { World, Fit };

    // Default focal length in viewport pixels: 1920 px across ~44.2 deg
    // horizontally (50 deg diagonal), 960 / tan(22.1 deg).
    static constexpr double kDefaultFocalPixels = 2360.0;
    static constexpr double kMinimumSpan = 0.0873; // 5 degrees

    bool is_calibrated() const noexcept { return calibrated_; }

    // Signed yaw angle (radians) from the left point to the right point.
    double span() const noexcept { return span_; }

    // Records the two calibration directions. Returns false (and leaves
    // the previous calibration untouched) if they are too close together.
    bool calibrate(double yaw_left, double pitch_left,
        double yaw_right, double pitch_right) noexcept;

    void clear() noexcept;

    Mode mode() const noexcept { return mode_; }
    void set_mode(Mode mode) noexcept { mode_ = mode; }

    // Optical scale: viewport pixels per radian near the display centre.
    double focal_pixels() const noexcept { return focal_pixels_; }
    bool scale_measured() const noexcept { return scale_measured_; }
    // offset_px: marker distance from the centre; angle: head turn needed
    // to move an object from the centre to the marker. Returns false if
    // the result is implausible.
    bool measure_scale(double offset_px, double angle) noexcept;

    // True once the yaw anchor is valid for the current device session.
    bool is_anchored() const noexcept { return anchored_; }
    // Forget the yaw anchor (device restarted: yaw origin changed).
    void drop_anchor() noexcept { anchored_ = false; }

    // Makes the given head direction show the centred viewport.
    // With keep_pitch, only the horizontal anchor moves.
    void recenter(double yaw, double pitch, const RECT& viewport,
        const RECT& desktop, bool keep_pitch) noexcept;

    // Desktop position (left/top of the viewport) for a head direction.
    void map(double yaw, double pitch, const RECT& viewport, const RECT& desktop,
        double& x, double& y) const noexcept;

    // World mode: how wide the desktop appears in the room, and how far
    // the head can turn from the centre before reaching its edge (degrees).
    void world_extent(const RECT& viewport, const RECT& desktop,
        double& desktop_degrees, double& head_range_degrees) const noexcept;
    // Desktop width (pixels) that would place the edges at the calibrated
    // spots in world mode.
    double desktop_width_for_span(const RECT& viewport) const noexcept;

    void load(const std::wstring& ini_path) noexcept;
    bool save(const std::wstring& ini_path) const noexcept;

private:
    static double wrap(double angle) noexcept;

    bool calibrated_ = false;
    bool anchored_ = false;
    double span_ = 0.0;         // signed, radians
    double yaw_left_ = 0.0;     // yaw of the left point (fit mode origin)
    double pitch_center_ = 0.0; // pitch that shows the vertically centred viewport
    Mode mode_ = Mode::World;
    double focal_pixels_ = kDefaultFocalPixels;
    bool scale_measured_ = false;
};

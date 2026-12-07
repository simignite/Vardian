<p align="center"><img src="images/DepthTetherLogo.png" alt="DepthTether logo" width="240"></p>

# DepthTether

**DepthTether for Rokid glasses** anchors what you see in Rokid Max and Max 2 glasses to the room
around you, using the glasses' 3DoF motion sensor. It is based on
[Vardian](https://github.com/github-nico-code/Vardian) by github-nico-code (see [Credits](#credits)).

This repository has three parts:

| Part | What it is |
| --- | --- |
| Desktop app (this page) | A Windows tray app that shows a head-tracked window into a larger Windows desktop. |
| [Unity package](RokidUnity/README.md) | `RokidTracking.dll` plus a stereo camera rig, for your own 3D apps. |
| [WebHID sample](RokidWeb/README.md) | A Chrome/Edge page that reads the glasses directly and renders a stereo three.js scene. |

## Desktop app

The desktop app is a Windows desktop viewport for **Rokid Max** and **Rokid Max 2** glasses. It displays a native-resolution
region of a larger Windows virtual desktop and moves that region using the glasses' 3DOF IMU.

> [!IMPORTANT]
> DepthTether is alpha software. Test new builds before relying on them for daily work.

## Highlights

- Detects the Rokid Max (USB PID `162F`) and Rokid Max 2 (USB PID `2002`) displays and USB HID
  IMU interfaces.
- 3DoF sensor fusion (accelerometer + gyroscope, Mahony filter) with automatic gyro bias
  calibration while the head is still, so turning your head stays horizontal even when it is tilted.
- Supports the three modes the glasses request over DisplayPort: 2D (1920×1080), half SBS
  (1920×1080) and full SBS (3840×1080). The same viewport is shown to both eyes.
- Room calibration: look at a spot in the room for the left edge of the desktop and one for the
  right edge, and the desktop stays anchored to your physical space. World-locked mode moves the
  desktop at the glasses' measured optical scale, so it does not slip against the room.
- Preserves text clarity with pixel-to-pixel `BitBlt` capture—no desktop scaling.
- Displays a native 1920×1080 region of a larger desktop, such as 3840×2160.
- Provides smooth, frame-time-aware horizontal and vertical viewport tracking.
- Filters IMU noise with configurable exponential smoothing and a dead zone.
- Supports independent horizontal and vertical sensitivity.
- Can lock vertical movement for stable reading and coding.
- Supports recentering from the tray menu, settings window, or `Ctrl+Alt+R`.
- Clamps the viewport to the Windows virtual desktop, including layouts with negative coordinates.

## How it works

DepthTether places its output window on the Rokid Max display. Every frame, it copies the visible
desktop region into that window using `BitBlt` with `SRCCOPY`. Source and destination pixels are
kept at the same size, so DepthTether does not squeeze an entire 4K desktop into the glasses' display.

The Rokid Max gyroscope controls a floating-point target viewport. A time-aware low-pass filter,
dead zone, and a second target-follow step reduce jitter while retaining responsive head tracking.
Only the final source rectangle is rounded to integer pixels; subpixel movement remains in the
tracking state for later frames.

## Requirements

- Windows 10 or Windows 11, x64.
- Rokid Max connected as an active Windows display and USB HID device.
- An extended virtual desktop larger than the Rokid viewport for panning.
- For building: Visual Studio 2022 with the **Desktop development with C++** workload and a
  Windows 10/11 SDK.

Additional desktop space can come from physical monitors, an HDMI dummy plug, or a virtual display
driver such as [IddSampleDriver](https://github.com/roshkins/IddSampleDriver). Driver installation
requirements depend on the selected solution; DepthTether itself is designed to run as a normal user.

## Build

Open `DepthTether.sln` in Visual Studio, select `Release | x64`, and build the `DepthTether`
project.

From a Visual Studio Developer Command Prompt, the application project can also be built with:

```powershell
msbuild DepthTether.vcxproj /m /p:Configuration=Release /p:Platform=x64
```

The expected output is:

```text
x64\Release\DepthTether.exe
x64\Release\depthtether.ini
```

The separate setup project requires the appropriate Visual Studio Installer Projects extension.

## Run

1. Connect the Rokid Max and configure it as an extended Windows display.
2. Make sure the desktop region excluding the Rokid display is at least as large as the viewport.
3. Start `DepthTether.exe`.
4. Right-click the DepthTether tray icon to open tracking settings or recenter the viewport.
5. Turn your head left or right to navigate the wider desktop.

DepthTether moves the Rokid display to the right side of the Windows virtual desktop during
initialization. Windows display changes cause the application to detect and initialize the device
again.

## Tracking settings

Open **Tracking settings...** from the tray icon. Numeric changes take effect after pressing
**Apply** and are saved to `depthtether.ini` next to the executable. If only a `vardian.ini` is
found there, it is copied to `depthtether.ini` on first start, so existing settings and room
calibration carry over.

| Setting | Default | Valid range | Description |
| --- | ---: | ---: | --- |
| Horizontal sensitivity | `1.0` | `0.0`–`10.0` | Controls yaw-driven left/right movement. |
| Vertical sensitivity | `0.4` | `0.0`–`10.0` | Controls pitch-driven up/down movement. |
| Smoothing | `0.15` | `0.01`–`1.0` | Lower values are smoother; higher values respond faster. |
| Dead zone | `12.0` | `0.0`–`10000.0` | Ignores small mapped movement, in viewport pixels per second. |
| Lock vertical movement | `false` | Boolean | Keeps the viewport's vertical position fixed. |
| Invert left/right | `false` | Boolean | Flips left/right movement in uncalibrated mode, on top of the per-model default. |

The smoothing value describes the nominal response at 60 Hz. DepthTether adjusts the effective filter
coefficient using the measured frame time, so behavior remains similar if the update interval
varies.

## Device settings

The `[device]` section of `depthtether.ini` is edited by hand:

| Setting | Default | Description |
| --- | ---: | --- |
| `fusion` | `true` | `true` uses 3DoF fusion: yaw is measured about the world's vertical axis and pitch about the horizon, with gyro bias removed. `false` restores the original raw gyro integration. |
| `sbs` | `auto` | Output mode: `auto`, `2d`, `half` or `full`. Also selectable from the tray menu under **Display mode**. |
| `source` | `all` | Display the viewport moves over: `all` (every display except the glasses) or one display's device path. Choose it from the tray menu under **Source display**. |
| `prediction_ms` | `30` | Room mode only: how far ahead (0–100 ms) head motion is extrapolated to hide capture and display latency. Raise it if the desktop still trails behind quick head turns; lower it if it overshoots when you stop. |

### Display modes

| Mode | Resolution | What DepthTether draws |
| --- | --- | --- |
| 2D | 1920×1080 | The 1920×1080 viewport, pixel for pixel. |
| Half SBS | 1920×1080 | The viewport squeezed to 960 px wide into each half; the glasses stretch each half back to full width, so text is softer horizontally. |
| Full SBS | 3840×1080 | The 1920×1080 viewport, pixel for pixel, into both halves. |

2D and half SBS have the same resolution, so Windows cannot tell them apart. `auto` picks full SBS
for 3840×1080 and 2D for 1920×1080; choose **Half SBS** in the tray menu if the glasses are in that
mode (each eye then shows a doubled, squeezed image in 2D mode).

The fusion calibrates the gyro bias after the glasses have been still for about a second. Keep
your head still briefly after starting DepthTether for the least drift.

## Configuration file

Default `depthtether.ini`:

```ini
[tracking]
horizontal_sensitivity=1.0
vertical_sensitivity=0.4
smoothing=0.15
dead_zone=12.0
lock_vertical=false
invert_horizontal=false

[device]
fusion=true
sbs=auto
```

After a room calibration, a `[calibration]` section holds `calibrated`, `span_deg`,
`pitch_center_deg`, `mode` (`world` or `fit`), `focal_px` (optical scale in pixels per radian) and
`scale_measured`.

Missing, malformed, non-finite, or out-of-range numeric values are replaced or clamped to safe
values. A damaged configuration file must not prevent the application from starting.

## Room calibration

Room calibration ties the desktop to your physical surroundings, using the see-through view of
the glasses:

1. Choose **Calibrate to room...** from the tray menu, press **Calibrate room** in the tracking
   settings, or press the calibration shortcut (`Ctrl+Alt+C`; if another app owns it, DepthTether
   uses `Ctrl+Alt+K` or `Ctrl+Alt+Shift+C` and shows the one in use in the tray menu).
2. The glasses show a green cross over a see-through background. Turn your head until the cross
   is on the spot that should be the **left** edge of your desktop and press `Space` (or
   `Enter`).
3. Turn to the spot for the **right** edge and press `Space` again. `Esc` cancels.
4. **Scale**: put the cross on a small, distinct object and press `Space`.
5. Keep watching that object, turn your head to the left until it sits in the circle on the right,
   and press `Space`. This measures how many display pixels one degree of head turn is on your
   glasses. `Esc` in steps 4–5 skips the measurement and keeps the previous scale.

The direction comes from the calibration itself, so it is always correct regardless of how the
glasses' sensor is mounted.

### Source display and a larger virtual display

By default the viewport moves over all displays except the glasses. **Source display** in the
tray menu restricts it to one display, for example a virtual display made just for the glasses.

DepthTether cannot create a virtual display itself: that needs a signed Windows display driver
installed with administrator rights. Install an indirect display driver (for example
[IddSampleDriver](https://github.com/roshkins/IddSampleDriver) or a similar virtual display
driver), set its resolution in that driver's configuration and in Windows **Display settings**,
then pick it under **Source display**. DepthTether reads the size from Windows, so no size needs to be
entered in DepthTether.

In room mode, turning past the edge of the source shows black instead of holding the edge in
view, so the desktop stays fixed in the room.

### Room modes

Choose under **Room mode** in the tray menu:

| Mode | Behaviour |
| --- | --- |
| World-locked (default) | The desktop moves at the optical scale of the glasses (about 43 px per degree on the Rokid Max 2), so it stays fixed in the room and does not slip. It is centred between your two spots; how far you can turn before reaching its edges depends on the desktop's size in pixels. |
| Fit desktop between the two spots | Looking at the left spot shows the left edge and the right spot the right edge. Unless the desktop is wide enough, content moves slower than the room and appears dragged along with your head. |

Both cannot be true at once: a desktop only has so many pixels. For example, a 2560 px desktop
viewed through a 1920 px viewport leaves 640 px of travel, which is only about ±7.5° of head turn
when world-locked. To place the edges 49° apart *and* keep the desktop world-locked, the desktop
would need to be about 1920 + 49 × 43 ≈ 4000 px wide (add a monitor, an HDMI dummy plug or a
virtual display). The result screen after calibration shows these numbers for your setup.

Slipping during quick head turns can also come from latency (screen capture plus display). Room
mode extrapolates head motion by `prediction_ms` and only smooths while the head is still, to keep
this small.

The glasses have no compass, so the heading is only known relative to where they started. The
calibrated width and vertical centre are saved in `depthtether.ini`; after a restart DepthTether centres
the desktop on wherever you are looking when tracking starts. While calibrated, **Recenter**
(`Ctrl+Alt+R`) makes the current head direction the centre of the desktop, which also corrects
slow drift. **Clear room calibration** in the tray menu returns to the relative tracking mode.

The horizontal/vertical sensitivity and dead zone apply only to uncalibrated (relative) tracking;
smoothing and **Lock vertical movement** apply to both.

## Recenter

Recenter makes the current head orientation the new tracking center while keeping the visible
viewport in place. It also clears pending filtered movement so the viewport does not jump.

Available controls:

- Press `Ctrl+Alt+R` from any application.
- Choose **Recenter** from the DepthTether tray menu.
- Press **Recenter** in the tracking settings window.

If another application already owns `Ctrl+Alt+R`, DepthTether logs the registration failure and the
tray/settings controls remain available.

## Diagnostics

Runtime errors are written beside the executable to:

```text
DepthTether.exe.err.log
```

Debug builds additionally log the raw and filtered yaw/pitch movement plus target and current
viewport coordinates. Tracking diagnostics are rate-limited and excluded from Release builds.

## Current limitations

- Rokid glasses are identified by their display name (`Rokid Max`, `Rokid Max 2`) and USB VID/PID.
- Yaw has no absolute reference (the magnetometer is not used), so slow yaw drift is still
  possible. Bias calibration and the dead zone limit it, and Recenter corrects it.
- DepthTether only reads from the glasses; it does not send commands such as switching between 2D
  and 3D display modes.
- DepthTether intentionally shows only a native-resolution desktop region; it does not provide a
  scaled overview of the entire virtual desktop.
- This project does not integrate with SteamVR or OpenXR.
- Hardware behavior depends on the Windows display layout, USB connection, and Rokid firmware.

## Credits

DepthTether is a derivative of **[Vardian](https://github.com/github-nico-code/Vardian)**, created by
**github-nico-code**, with viewport smoothing contributed by **Robert Akopyan**. The desktop app's
capture, viewport and tray code, and the Rokid USB support, come from Vardian. The About box links to
the original project.

Vardian in turn incorporates ideas or code derived from:

- [Monado](https://monado.freedesktop.org/)
- Microsoft Windows samples
- [Void Computing's Rokid protocol notes](https://voidcomputing.hu/blog/good-bad-ugly/#the-rokid-air-mcu-protocol)

It also bundles [Easylogging++](https://github.com/abumq/easyloggingpp) (MIT License).

## License

DepthTether uses two licenses; [NOTICE.md](NOTICE.md) lists which files are under which.

- Code derived from Vardian stays under the [Boost Software License 1.0](LICENSE.txt), with its
  original copyright notice.
- New code written for DepthTether (sensor fusion, room calibration, the Unity package and the
  WebHID sample) is under the [MIT License](LICENSE-MIT).

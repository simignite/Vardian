# <img src="../images/DepthTetherIcon64.png" alt="" width="32" height="32"> Rokid head tracking for Unity (Windows)

This folder turns the Rokid Max / Max 2 into a 3DoF head-tracked stereo display for your own Unity app. Your app draws a side-by-side stereo scene whose cameras follow your head. That keeps virtual objects fixed in the room, instead of the DepthTether desktop app scrolling the whole Windows desktop.

```
RokidUnity/
  Native/                         RokidTracking.dll source (Visual Studio project)
  com.depthtether.rokid-tracking/     Unity package (UPM)
    Runtime/                      RokidHeadTracker, RokidStereoRig, RokidDisplayPlacer, native bindings
    Editor/                       GameObject > Rokid > Stereo Rig menu
    Plugins/x86_64/               RokidTracking.dll goes here (built locally, not in git)
```

The DLL uses the same HID reader and Mahony sensor fusion as DepthTether (`Rokid.cpp`, `RokidFusion.cpp` in the repository root). That includes gyro bias calibration while the head is still, gravity-referenced pitch and roll, and the Max 2's flipped yaw axis.

## 1. Build RokidTracking.dll

You need Visual Studio 2022 with the **Desktop development with C++** workload.

```powershell
& "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" "RokidUnity\Native\RokidTracking.vcxproj" /p:Configuration=Release /p:Platform=x64
```

Run it from the repository root. You can also open `RokidUnity\Native\RokidTracking.vcxproj` in Visual Studio and build **Release | x64**.

The build writes `RokidUnity\Native\bin\Release\RokidTracking.dll` and copies it to `RokidUnity\com.depthtether.rokid-tracking\Plugins\x86_64\`. `*.dll` is git-ignored, so rebuild it after a fresh clone.

> If Unity has the package open, Unity locks the DLL and the copy step prints a warning. Close Unity, then build again or copy the file by hand.

## 2. Add the package to your Unity project

The package needs Unity 2021.3 or newer. It was compile-checked against 2022.3 and Unity 6.

1. Open **Window > Package Manager**.
2. Click **+**, choose **Add package from disk…**, and select `RokidUnity/com.depthtether.rokid-tracking/package.json`.
3. Select `Plugins/x86_64/RokidTracking.dll` in the Project window. Check that the inspector shows **Editor** and **Standalone Windows x86_64** enabled with CPU **x86_64**. Unity normally does this automatically for `x86_64` folders.

You can also copy the whole `com.depthtether.rokid-tracking` folder into your project's `Packages/` folder.

## 3. Scene setup

1. Use **GameObject > Rokid > Stereo Rig**. This creates `Rokid Rig` with:
   - **Rokid Head Tracker**, which rotates the rig with your head.
   - **Rokid Stereo Rig**, which adds a `Left Eye` and a `Right Eye` camera 63 mm apart and side by side.
   - **Rokid Display Placer**, which moves the player window onto the glasses when the app is built.
2. Delete or disable the scene's original Main Camera.
3. To give the user a body or position, put the rig under another object and move or turn that parent. The head tracker writes only the rig's local rotation.
4. Black is transparent on the glasses. Leave the background black to see the room, and put content about 1–5 m in front of the rig.

### Component settings

| Component | Setting | Notes |
|---|---|---|
| Head Tracker | Prediction Ms | Default 30. Higher values hide more lag but overshoot on quick stops. DepthTether's `prediction_ms` uses the same idea. |
| Head Tracker | Recenter Key | Default **R**, with the legacy Input Manager. You can call `Recenter()` from your own input code. |
| Head Tracker | Recenter On Start | Sets "straight ahead" to wherever you're looking when tracking starts. |
| Head Tracker | Recenter When Put On | Recenters each time the glasses' proximity sensor sees them go on your face. |
| Head Tracker | Glasses events | **On Put On**, **On Taken Off**, **On Brightness Changed**, **On Volume Changed** and **On Raw Button Event**: hook up your own handlers in the Inspector, e.g. pause the game when the glasses come off. |
| Stereo Rig | Display Mode | **Auto** uses full SBS when the window is at least 3× wider than tall (3840×1080), otherwise mono. Set **Half Side By Side** if the glasses are in half SBS (1920×1080 stereo). It must match the mode set on the glasses. |
| Stereo Rig | Focal Pixels | Sets the field of view. Use `focal_px` from `depthtether.ini` `[calibration]` if you ran DepthTether's scale calibration; the default 2360 is about 44° × 26°. When it's right, a 1 m object at 2 m looks 1 m wide in the room. |
| Stereo Rig | IPD | Your eye spacing in metres. |

The rig runs in the Editor too. Press Play with the glasses plugged in, and the Game view follows your head. Set the Game view to **3840x1080** (add it under the resolution dropdown, **+**) to see the SBS layout. To view it in the glasses during development, drag the Game view onto the glasses' display and maximise it.

## 4. Player settings for a build

**Edit > Project Settings > Player > Resolution and Presentation**:
- **Fullscreen Mode:** Fullscreen Window.
- **Run In Background:** on, so tracking and rendering continue when another window has focus.
- Turn off **Default Is Native Resolution** only if you want to force a size. The Display Placer already switches to the glasses' native size.

**Build Settings:** Windows, **x86_64**.

Switch the glasses to **full SBS (3840×1080)** with their own button or menu before starting the app. On launch, Rokid Display Placer finds the glasses' display, moves the window onto it, and makes it borderless fullscreen there. VSync on the glasses' 60 Hz (or 90 Hz) display keeps frame pacing smooth.

## 5. Using it alongside the DepthTether desktop app

Both programs can read the glasses at the same time, because the HID device is shared. The desktop app, however, scrolls the desktop under your Unity window. Quit it, or pick a source display in it that doesn't include the glasses, while you run your app.

## Scripting API

```csharp
var tracker = GetComponent<DepthTether.Rokid.RokidHeadTracker>();
tracker.Recenter();                 // current heading becomes straight ahead
bool ok = tracker.IsTracking;       // false while unplugged (it retries every 2 s)
Quaternion q = tracker.HeadRotation;
string model = tracker.ModelName;   // "Rokid Max 2"
string serial = tracker.SerialNumber;

// Glasses state, read from the sensor stream (API version 2)
int brightness = tracker.Brightness;  // 0-100, as set with the glasses' buttons (-1 until data arrives)
int volume = tracker.Volume;          // 0-100
bool worn = tracker.IsWorn;           // proximity sensor: glasses on someone's face
var status = tracker.Status;          // also sampleRate, gyroCalibrated, stationary, packets, raw bytes
tracker.onTakenOff.AddListener(() => Time.timeScale = 0f);
tracker.onPutOn.AddListener(() => Time.timeScale = 1f);
tracker.onBrightnessChanged.AddListener(level => Debug.Log($"Brightness {level}%"));

// Raw sensor values in the glasses' own axes (accel m/s^2, gyro rad/s, magnetometer)
if (tracker.TryGetRawImu(out var accel, out var gyro, out var mag)) { /* ... */ }
```

Brightness and volume are **read-only**. The glasses report them in every sensor packet, but
changing them takes Rokid's USB vendor commands. Those go to the glasses' vendor interface (MI_03),
which has no Windows driver by default, and Windows' HID driver cannot send them. Switching 2D/3D
and refresh rate works the same way. Supporting those would mean installing the generic WinUSB
driver on MI_03 (for example with Zadig, as administrator); after that, the DLL and Chrome's
WebUSB could send the commands. The command format is documented only for older Rokid models, so
it would need testing on the Max 2.

On Taken Off / On Put On come from the proximity sensor: byte 46 of the sensor packet is 0 while
the glasses are worn. Some buttons also change byte 58, reported raw as **On Raw Button Event**;
which button sends which value hasn't been mapped yet.

For lower-level access, `RokidTrackingNative` exposes the raw C functions: `GetHeadPose`, `GetYawPitchRoll`, `GetDisplayRect`, `GetStatus`, `GetRawImu`, `GetSerialNumber` and the others. `RokidTrackingApi.h` documents them. The DLL logs to `%TEMP%\RokidTracking.log`.

## Limits

- **3DoF only.** The glasses report rotation, not position. Leaning or walking does not move the view. Keep content at least 1 m away, where the missing head translation is least noticeable.
- **Yaw drifts slowly.** There is no magnetometer correction; the Max 2's magnetometer readings are not used. Press Recenter when "straight ahead" has wandered.
- Windows x64 only.

# <img src="icon-64.png" alt="" width="32" height="32"> Rokid head tracking in Chrome (WebHID + three.js)

This sample webpage reads the Rokid Max / Max 2 motion sensor directly in Chrome or Edge using **WebHID**. It renders a side-by-side stereo scene that stays fixed in the room as you turn your head. Nothing needs to be installed: no desktop app, no DLL and no driver.

| File | What it is |
|---|---|
| `rokid-webhid.js` | Reusable module with no dependencies. It finds and opens the glasses, parses sensor packets, and runs the same sensor fusion as DepthTether: Mahony filter, gyro bias calibration while still, and gravity-referenced pitch and roll. It returns the head orientation in three.js axes. |
| `main.js` | The demo: a three.js stereo rig, display modes, fullscreen on the glasses, and a WebXR fallback. |
| `stereo-gallery.js` | Stereo image viewer: lists a local folder, works out each image's layout from its file name, and shows each eye its own image. |
| `index.html` | Page, settings panel and stereo image panel. |

## Why not plain WebXR?

Chrome's WebXR only works with a real XR runtime (OpenXR, Quest Link, SteamVR, and so on). On Windows the Rokid glasses are just a monitor plus a USB HID sensor, so `navigator.xr` never offers them. This page does what a WebXR runtime would:

1. **Read the sensor with WebHID** (`navigator.hid`) at about 440 samples/s.
2. **Run sensor fusion** in JavaScript to get the head orientation.
3. **Render two eyes side by side** into a fullscreen window on the glasses' display.

If a real WebXR headset is present, an **Enter VR (WebXR)** button appears. The same scene then runs with WebXR controlling the camera instead.

## Run it

WebHID only works on a secure page: `https://` or `http://localhost`. Opening the file directly (`file://`) won't work. From the repository root:

```powershell
py -m http.server 8123 --bind 127.0.0.1 --directory RokidWeb
```

(`py` is the Python launcher. Plain `python` can open the Microsoft Store instead, when Windows' "App execution alias" for Python comes first on PATH.)

Then, in **Chrome or Edge**:

1. Open `http://localhost:8123`.
2. Plug the glasses' USB data cable in, and set the glasses to **full SBS (3840×1080)**.
3. Click **Connect glasses** and choose **Rokid Max 2** in Chrome's device list. Chrome remembers this, so on later visits the page reconnects by itself.
4. Hold your head still for about 1 second while it calibrates the gyro (the status line says so).
5. Click **Fullscreen on glasses**. The first time, Chrome asks for **window management** permission so the page can find the glasses' screen. If the first click is spent on that prompt, click once more.
6. Look straight ahead and press **R** to recenter.

You should see a ring of heading labels (AHEAD, ±15°, ±30°…) at 3 m, an orange knot and a 1 m panel ahead at 2 m, and cubes to the sides. Black is see-through, so everything appears to float in the room.

The page loads three.js from the jsDelivr CDN through the import map in `index.html`. To work offline, download `three.module.js` (v0.170) next to `main.js` and change the import map to `"three": "./three.module.js"`.

### Keys and settings

- **R** recenters; **F** toggles fullscreen; **M** cycles the display mode; **Esc** leaves fullscreen.
- **Display mode:** Auto picks full SBS when the window is at least 3× wider than tall, otherwise 2D. Choose **Half SBS** when the glasses are in half SBS (1920×1080 stereo). Each eye is then rendered squeezed horizontally, and the glasses stretch it back.
- **Prediction:** how far ahead (ms) the head pose is extrapolated to hide display lag. Raise it if objects trail your head; lower it if they overshoot when you stop.
- **Low latency** (on by default): uses a "desynchronized" canvas, so in fullscreen Chrome can show frames without waiting for its compositor. This saves about one frame (~16 ms at 60 Hz). Untick it if you see horizontal tearing. The page reloads when you change it.
- **Focal length (px):** sets the field of view. The default 2360 is about 44° wide per eye. If you ran DepthTether's scale calibration, use `focal_px` from `depthtether.ini`. When it's right, the "1 m wide panel, 2 m away" matches a real 1 m object 2 m away.
- **IPD:** your eye spacing.

Settings are saved in the browser's localStorage.

## Viewing stereo images from a folder

The **Stereo images** panel previews side-by-side and cross-eyed images stored on this PC, with each eye seeing its own half, so the depth shows on the glasses.

1. Click **Add folder…** and choose a folder, for example `C:\Users\<you>\Pictures\stereo_out\disaster_recovery\backgrounds`. Chrome asks once whether the page may view the folder's files.
2. The images in that folder are listed (subfolders such as `depth_export` are not scanned). Click one, or use **←** / **→**, which also work in fullscreen.
3. Add more folders the same way, for example `…\disaster_recovery\sprites`. **←** / **→** step through all open folders.

Chrome remembers the folders. On a later visit, each one shows as an **Open *name*** button: one click grants access again and lists it. **×** forgets a folder. Browsers that lack the folder picker get Chrome's "upload a folder" dialog instead. Nothing is uploaded; the files are only read locally.

The layout comes from the file name:

| File name contains | Shown as |
|---|---|
| `LRF`, `SBS`, `Full_SBS`, `parallel` | Parallel side by side: left half → left eye |
| `RLF`, `cross` | Cross-eyed: left half → **right** eye |
| `Half_SBS`, `HSBS` | Half SBS: each half is stretched back to full width |
| `_left` and `_right` (two files, for example `Dev_left_rgba.png` + `Dev_right_rgba.png`) | One image, one file per eye. Transparent PNGs float in the room. |
| none of these | Mono (same image to both eyes) |

Files named `depth`, `normal` or `mask` are skipped. If a file is named the wrong way, use the **Layout** menu to override it, or **Swap eyes** (**X**) if the depth looks inside out.

- **View**: *Fixed in the room* places the image where you are looking and leaves it there; **Place in front** (**P**) moves it to your current gaze. *Fill my view* keeps it centred in front of you as you turn (**V** switches).
- **Size** and **Distance**: the image is fitted into a 16:9 frame of this width, at this distance. Real-world scale doesn't matter for stereo photos: the depth comes from the image itself. Pick what is comfortable. A typical choice is about 2 m wide at 2.5 m.
- The demo scene is hidden while an image is shown, unless **Demo scene** is ticked. **C** closes the image.
- To check the stereo without the glasses, set **Display mode** to Full SBS. The two halves of the page are then the two eyes.

## Using the module in your own page

```js
import * as THREE from 'three';
import { RokidGlasses } from './rokid-webhid.js';

const m = new THREE.Matrix4();
const v = (a) => new THREE.Vector3().fromArray(a);
const glasses = new RokidGlasses();
connectButton.onclick = () => glasses.connect();   // needs a click: shows Chrome's chooser
glasses.reconnect();                               // silent, for devices allowed before

function frame() {
  const pose = glasses.getPose(0.020);             // 20 ms prediction
  if (pose) {
    // three.js axes: pose.right, pose.up, pose.forward (camera looks along -Z = forward)
    m.makeBasis(v(pose.right), v(pose.up), v(pose.forward).negate());
    head.quaternion.setFromRotationMatrix(m);
  }
  const ypr = glasses.getYawPitchRoll();           // degrees; yaw > 0 = right, pitch > 0 = up
  requestAnimationFrame(frame);
}
```

Also available: `glasses.recenter()`, `glasses.connected`, `glasses.tracking`, `glasses.modelName`, `glasses.packetRate`, and `connect` / `disconnect` events.

The glasses' own state is read from every sensor packet:

```js
glasses.status;   // { brightness: 0-100, volume: 0-100, worn: true/false, proximityRaw, keysRaw, eventRaw }
glasses.accel; glasses.gyro; glasses.mag;   // raw sensor values in the glasses' own axes

glasses.addEventListener('puton', () => glasses.recenter());       // glasses put on
glasses.addEventListener('takeoff', () => pauseMyApp());           // glasses taken off
glasses.addEventListener('brightness', (e) => console.log(e.detail.value));
glasses.addEventListener('volume', (e) => console.log(e.detail.value));
glasses.addEventListener('rawbutton', (e) => console.log(e.detail.value)); // undecoded button byte
```

The demo page shows brightness, volume and worn state in its status panel and, with **Recenter on
put-on** ticked, recenters whenever you put the glasses on.

Brightness and volume are **read-only**. The glasses report them in every sensor packet, but
changing them takes Rokid's USB vendor commands. Those go to the glasses' vendor interface (MI_03),
which has no Windows driver by default, and Windows' HID driver cannot send them. Switching 2D/3D
and refresh rate works the same way. Supporting those would mean installing the generic WinUSB
driver on MI_03 (for example with Zadig, as administrator); after that, the DLL and Chrome's
WebUSB could send the commands. The command format is documented only for older Rokid models, so
it would need testing on the Max 2.

 The module works with any renderer (Babylon.js, A-Frame, raw WebGL): it outputs only vectors.

To supplement an existing WebXR app, keep your XR code for real headsets and, when `navigator.xr` offers nothing, drive your camera's rotation from `getPose()` and render the two eyes yourself, as `main.js` does.

## Notes and limits

- **Chrome or Edge only.** Firefox and Safari have no WebHID.
- **Rotation only (3DoF).** Leaning or walking doesn't move the view. Keep content at least 1 m away.
- **Yaw drifts slowly**, because the magnetometer isn't used. Press R when "ahead" has wandered.
- The DepthTether desktop app and the page can read the glasses at the same time. Quit the app anyway, or set its source display to exclude the glasses, so it isn't scrolling the desktop under the fullscreen page.
- If **Connect glasses** lists nothing, check that the USB data cable is plugged in. Only the sensor interface (vendor usage page 0xFF00) is offered.
- **Reducing delay:**
  1. Keep the page fullscreen on the glasses, with Low latency on.
  2. Raise **Prediction** until objects stop trailing your head, typically 30–45 ms; back it off if they overshoot when you stop.
  3. If the glasses offer 90 Hz, use it: each frame is then 11 ms instead of 16.
  4. Close other GPU-heavy tabs.

  Some delay remains, from the display pipeline: browser, then GPU, then DisplayPort, then the glasses' own processing. Prediction can hide it but can't remove it.
- Rendering runs at the glasses' refresh rate (60 Hz, or 90 Hz if set) through `requestAnimationFrame`, so the page should be fullscreen on the glasses' display, not on your main monitor, to sync with it.

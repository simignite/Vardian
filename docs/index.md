---
layout: default
---

<p align="center"><img src="logo.png" alt="DepthTether logo" width="240"></p>

# DepthTether for Rokid glasses

DepthTether anchors what you see in **Rokid Max** and **Rokid Max 2** glasses to the room
around you, using the glasses' 3DoF motion sensor. It includes:

* A Windows desktop app that shows a head-tracked window into a larger Windows desktop, with
  room calibration and 2D, half SBS and full SBS output. No admin rights are needed.
* A Unity package (`RokidTracking.dll` and a stereo camera rig) for your own 3D apps.
* A Chrome/Edge WebHID sample page that reads the glasses directly and renders a stereo
  three.js scene.

See the repository README for setup and build instructions.

# Add a virtual screen to Windows

The desktop app pans over a Windows desktop larger than the glasses' screen. Extra desktop space
can come from additional monitors, an HDMI dummy plug, or a virtual display driver such as
[IddSampleDriver](https://github.com/roshkins/IddSampleDriver).

# Credits

DepthTether is based on [Vardian](https://github.com/github-nico-code/Vardian) by
github-nico-code, with contributions by Robert Akopyan. Vardian credits
[Monado](https://monado.pages.freedesktop.org/monado/index.html), Microsoft Windows samples and
[Void Computing's Rokid Max information](https://voidcomputing.hu/blog/good-bad-ugly/#the-rokid-air-mcu-protocol).

Code from Vardian is under the Boost Software License 1.0; new DepthTether code is under the
MIT License.

![Glasses in action](ar_glasses.jpeg)
Picture: generated with DALL·E (from the original Vardian page).

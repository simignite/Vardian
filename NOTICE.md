# Notices and licenses

**DepthTether for Rokid glasses** is a derivative of **Vardian**:

- Vardian: https://github.com/github-nico-code/Vardian
- Copyright (c) 2023 github-nico-code, with contributions by Robert Akopyan.
- Licensed under the Boost Software License 1.0 ([LICENSE.txt](LICENSE.txt)).

DepthTether adds new code, copyright (c) 2026 Darius Clarke, under the MIT License
([LICENSE-MIT](LICENSE-MIT)).

## Which license covers which files

### Boost Software License 1.0: Vardian and files derived from it

These files come from Vardian. DepthTether's changes to them are released under the same license.

- `DepthTether.cpp`, `DepthTether.h`, `DepthTether.rc`, `Resource.h` (formerly `Vardian.*`)
- `Rokid.cpp`, `Rokid.h`
- `ViewportTracking.cpp`, `ViewportTracking.h`
- `helpers.cpp`, `helpers.h`, `framework.h`, `targetver.h`
- Icons (`*.ico`), `depthtether.ini` (formerly `vardian.ini`)
- Project, solution and installer files (`DepthTether.vcxproj*`, `DepthTether.sln`, `DepthTether_Setup/`)
- `.github/workflows/`, `docs/`, `ClassDiagram.cd`

Vardian itself credits [Monado](https://monado.freedesktop.org/) (Boost Software License 1.0),
Microsoft Windows samples, and
[Void Computing's Rokid protocol notes](https://voidcomputing.hu/blog/good-bad-ugly/#the-rokid-air-mcu-protocol).

### MIT License: new in DepthTether

- `RokidFusion.cpp`, `RokidFusion.h`: 3DoF sensor fusion
- `SpatialCalibration.cpp`, `SpatialCalibration.h`: room calibration
- `RokidUnity/`: RokidTracking.dll and the Unity package
- `RokidWeb/`: the WebHID sample

### Third-party

- `easylogging++.cc`, `easylogging++.h`: [Easylogging++](https://github.com/abumq/easyloggingpp)
  v9.97.1, copyright (c) 2012-present @abumq (Majid Q.), MIT License.
- The WebHID sample loads [three.js](https://threejs.org/) from a CDN at runtime; three.js is
  MIT licensed and is not included in this repository.

## Binaries

`RokidTracking.dll` and `DepthTether.exe` contain code under both licenses. Distributing them
needs no notice under the Boost license, which exempts machine-executable object code. The MIT
License asks that its copyright notice and license text go with "all copies or substantial
portions", so ship `LICENSE-MIT` (and, simply, this file) alongside them.

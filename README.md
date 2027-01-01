# Happysticks for PS Vita

Happysticks calibrates both PS Vita analog sticks system-wide. The app shows live before-and-after plots, guides you through calibration, and installs the bundled taiHEN kernel plugin.

## Install

Download [Happysticks.vpk from the latest release](https://github.com/n-kremeris/happysticks/releases/latest/download/Happysticks.vpk). On a Vita running taiHEN with unsafe homebrew enabled:

1. Install `Happysticks.vpk` with VitaShell and open the Happysticks bubble.
2. Press **Square** for **Install + Reboot**, then press **X** to confirm.
3. Open Happysticks after the Vita restarts.

The installer registers `ur0:tai/Happysticks/Happysticks.skprx` under `*KERNEL` and backs up any changed taiHEN config beside the original as `config.txt.happysticks.bak`. It keeps the calibration already on `ur0:` or copies a saved calibration from the old install.

To update, install the newer VPK over the existing app and run **Install + Reboot** again.

### Plugin-only installation

| Plugin path | Saved calibration |
| --- | --- |
| `ur0:tai/Happysticks/Happysticks.skprx` | `ur0:tai/Happysticks/Happysticks.cfg` |
| `ux0:Happysticks/Happysticks.skprx` | `ux0:Happysticks/Happysticks.cfg` |

To install the standalone `.skprx`, copy it to one of the paths above, add that path under `*KERNEL` in the active taiHEN config, and reboot. Prefer `ur0:` on a Vita that uses YAMT or another storage plugin. An older saved calibration named `calibration.cfg` can be renamed to `Happysticks.cfg`.

## Calibrate

The app's two columns show raw and adjusted readings from the same controller sample. With no saved calibration, the plugin passes input through.

1. Press **X** to start. The app prompts you to move both sticks in four directions.
2. After each prompt, move the sticks in that direction, release them, and press **X**. Keep both sticks released until that capture finishes.
3. After the fourth capture, move the sticks to check the live preview. Press **X** to save and apply it immediately, or **Circle** to keep your previous calibration.

The plugin learns a centre and dead zone for each axis and preserves the 0–255 output range. It reuses the saved mapping on the next boot. If a save fails, the app keeps the preview available for a retry. **Start** exits the app.

For plugin-only use, the original **Start + Select** captures remain available when there is no valid saved calibration. Open a controller tester, move and release both sticks, then press the chord and leave the sticks released for at least half a second. Repeat for four directions, releasing both buttons between captures. The last capture applies the mapping and attempts to save it.

`boot.log` beside the plugin records startup, hook setup, and saves. If boot hangs, hold **L** while powering on to skip taiHEN plugins, then remove the Happysticks entry or restore the backed-up config.

## Build

Install VitaSDK packages `taihen`, `libk`, and `libvita2d`. Set `VITASDK` and add its `bin` to `PATH`, then run from this checkout:

```sh
cmake -S . -B build
cmake --build build
```

The outputs are `build/kernel/Happysticks.skprx` and `build/frontend/Happysticks.vpk`.

Run the calibration and installer config tests on a host:

```sh
cc -std=c99 -Wall -Wextra -Werror test_calibration.c -o /tmp/happysticks-test
/tmp/happysticks-test
cc -std=c99 -Wall -Wextra -Werror test_tai_config.c frontend/tai_config.c -o /tmp/happysticks-config-test
/tmp/happysticks-config-test
```

## Credits and license

Happysticks is based on [AnalogsEnhancerKai](https://github.com/t0mizwf26/AnalogsEnhancerKai), a fork of [AnalogsEnhancer](https://github.com/Rinnegatamante/AnalogsEnhancer), and is distributed under [GPLv3](LICENSE.txt). The frontend's [stick plot](frontend/stick_plot.c) is adapted from VitaDoctor by theheroGAC and is covered by the [Mozilla Public License 2.0](frontend/LICENSE-MPL-2.0.txt).

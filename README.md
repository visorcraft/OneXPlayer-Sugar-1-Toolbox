<p align="center">
  <img src="assets/toolbox_banner.png" alt="OneXPlayer Sugar 1 Toolbox" width="760">
</p>

<p align="center">
  <b>Native hardware control suite for the OneXPlayer Sugar 1 on LineageOS 24 (Android 17).</b>
  <br />
  Zero-RPM cooling · calibrated Quiet/Balanced/Performance profiles · 20 RGB firmware effects · virtual gamepad &amp; key mapping · Dual-Display Fusion.
  <br />
  Clean-room Kotlin + Jetpack Compose UI backed by a native C11 Magisk root daemon - zero stock Sugar Console code.
</p>

<p align="center">
  <img src="https://img.shields.io/badge/platform-Android%2017%20(API%2037)-3DDC84?logo=android&logoColor=white" alt="Android 17 (API 37)" />
  <img src="https://img.shields.io/badge/app-Kotlin%20%2B%20Compose-7F52FF?logo=kotlin&logoColor=white" alt="Kotlin + Jetpack Compose" />
  <img src="https://img.shields.io/badge/helper-C11%20Magisk%20Daemon-0EA5E9" alt="C11 Magisk Daemon" />
  <img src="https://img.shields.io/badge/release-v26.12.9-F97316" alt="Release v26.12.9" />
  <img src="https://img.shields.io/badge/license-GPL--3.0--only-blue" alt="License: GPL-3.0-only" />
</p>

---

## Screenshots

| 8-Tile Dashboard | Fan &amp; Zero-RPM Cooling | Performance Profiles |
|:---:|:---:|:---:|
| ![Dashboard](assets/screenshots/dashboard.jpg) | ![Fan and Thermals](assets/screenshots/fan_thermals.jpg) | ![Performance Profiles](assets/screenshots/performance_profiles.jpg) |

| 20 RGB Firmware Effects | Dual-Display &amp; Fusion | Gamepad &amp; Mouse Mode |
|:---:|:---:|:---:|
| ![RGB Lighting](assets/screenshots/rgb_lighting.jpg) | ![Display and Fusion](assets/screenshots/display_fusion.jpg) | ![Gamepad Controls](assets/screenshots/gamepad_controls.jpg) |

| Power &amp; Bypass Charging | Global Key Mapping | Floating Overlay &amp; Recording |
|:---:|:---:|:---:|
| ![Power and Bypass](assets/screenshots/power_bypass.jpg) | ![Key Mapping](assets/screenshots/key_mapping.jpg) | ![Overlay and Recording](assets/screenshots/overlay_recording.jpg) |

---

## Why Sugar 1 Toolbox?

Stock Sugar Console (`com.oxp.onexconsole`, V1068) is an Android 14 privileged system app. On Android 17 / LineageOS 24 it installs only as an ordinary user app, and its key mapping (`InputManagerGlobal.monitorInput()`) and display switching (proprietary stock SystemUI service) no longer exist. **Sugar 1 Toolbox** is a clean-room replacement written from scratch using mechanisms that work reliably on Android 17 - nothing from the stock app or stock system image is included here.

---

## Features

### Cooling, power &amp; performance

- **🌀 Fan &amp; Temperatures** - Live multi-zone thermal readout, Zero-RPM **Auto** (`0%` below `50 °C`), Zero-RPM **Quiet** (`0%` below `58 °C`, engaged automatically when Auto fan is paired with Quiet performance mode), **Quick** (`99%`) curves with `4 °C` step-down hysteresis, plus a manual duty slider. A hard temperature floor overrides any manual setting that is too low (`99%` at `80 °C`).
- **⚡ Calibrated Performance Modes** - **Quiet**, **Balanced**, and **Performance**, calibrated per `SG8350P` CPU cluster and Adreno 750 GPU OPP corner (`v26.12.7+`), persisted and re-applied at boot. Each mode tunes 25 Qualcomm `pineapple` WALT, `input_boost`, `cpuctl` (`uclamp`), `cpu5`/`cpu7` `core_ctl`, DDR/LLCC `bwmon`, and Adreno `idle_timer` nodes with a 5-second drift guard across all three modes (never lifting a cap above Thermal Guard's `103 °C` emergency clamp) and full default restoration in `uninstall.sh`:
  - **Quiet** - Enables Android Power Save, pauses Cortex-X4 (`cpu7/core_ctl/max_cpus=0`), disables `input_boost`, and caps below the DVFS voltage knee (`1.34 / 1.61 / 1.50 / 1.59 GHz`, `366 MHz` GPU) for silent Zero-RPM operation (`4.39 W` under load).
  - **Balanced** - Targets the ~85% efficiency sweet spot (`1.80 / 2.44 / 2.25 / 2.63 GHz`, `680 MHz` GPU, `8.78 W`).
  - **Performance** - Full unlocked clocks (`3.30 GHz` X4, `1050 MHz` GPU) with peak WALT/bwmon tuning.
- **🔋 Power &amp; Battery** - Supervised bypass charging (automatically cleared if the charger is disconnected so the device is never stranded in bypass) and validated custom charge limits (`1–100%`).

### Lighting, controls &amp; dual-screen

- **🌈 RGB Lighting (20 Hardware Effects)** - On/off toggle, 4 brightness steps, custom solid RGB color, all 20 hardware-verified HID firmware effects (`0x01`–`0x14`: 12 animated modes including 6 previously hidden animations, 7 blink modes, and Solid Pink), plus a raw effect-ID probe field.
- **🎮 Gamepad &amp; Mouse Mode** - Grabs the built-in controller and re-emits through a clean virtual gamepad with ABXY swap, L1/L2 shoulder swap, symmetric stick deadzone, rapid fire, and stick-driven mouse mode (the module cleanly disables the dormant hardware mouse HID interface so a pointer appears only while mouse mode is enabled).
- **⌨️ Key Mapping** - Remap any controller button to another gamepad button, a keyboard key, or a touch point on either internal display.
- **🖥️ Display &amp; Dual-Display Fusion (`v26.12.9+`)** - Switch both panels, main only, or lower only; route apps per panel; and launch **Dual-Display Fusion** - a seamless `3400×1080` picture spanning both landscape panels (`2160×1080` top + `1240×1080` lower), rendered directly by the root helper's `FusionHost` (`SurfaceControl` layers, zero SystemUI replacement, zero app SELinux rules) with full touch forwarding, hide-picture stop confirmation via the top-left corner, and automatic teardown if the app exits.
- **🎥 Floating Overlay &amp; Recording** - Always-available floating control console over games (top or lower panel) and top-panel screen recording.

---

## Quick start

### Option A: Install prebuilt release (recommended)

Prebuilt release artifacts (`sugar-toolbox-helper-v26.12.9.zip` and release-signed `sugar1-toolbox-v26.12.9.apk`) are published on **[GitHub Releases](https://github.com/visorcraft/OneXPlayer-Sugar-1-Toolbox/releases/tag/v26.12.9)** and bundled automatically by [`scripts/sugar1-install.sh --tweaks`](https://github.com/visorcraft/OneXPlayer-Sugar-1/blob/master/INSTALL.md) in the sibling [`OneXPlayer-Sugar-1`](https://github.com/visorcraft/OneXPlayer-Sugar-1) repository (verified by SHA-256 and signing certificate `2952e9a33020ff2bfbe34e61322552879b16de1f0a10ba35e4875e6b9f208fac`).

### Option B: Build &amp; install from source

**Requirements**
- OneXPlayer Sugar 1 running LineageOS 24.0 (Android 17) with Magisk root (`adb shell su -c id` prints `uid=0(root)`).
- Thermal Guard `v1.4` installed from [`OneXPlayer-Sugar-1`](https://github.com/visorcraft/OneXPlayer-Sugar-1) (`scripts/install-thermal-guard.sh`).
- Host tools: `adb`, Android NDK at `~/Android/Sdk/ndk/29.0.14206865` (or set `NDK=`), `cmake`, a host C compiler, and JDK 17+ for Gradle.

```sh
# Builds and runs the full host helper C test suite before installing the Magisk helper module
scripts/install-toolbox-helper.sh

# Build and install the Kotlin/Compose app
./gradlew assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

Check helper status (read-only) or uninstall cleanly at any time:

```sh
scripts/install-toolbox-helper.sh --check
scripts/install-toolbox-helper.sh --remove
```

---

## Architecture &amp; safety

| Layer | Path | Responsibilities |
|---|---|---|
| **Android App** | `app/` | Kotlin + Jetpack Compose (`com.visorcraft.sugar1toolbox`, `minSdk`/`targetSdk` 37). Carries zero SELinux rules and never touches sysfs or device nodes directly. |
| **Root Helper** | `helper/`, `module/` | Native C11 daemon (`sugartoolboxd`) packaged as a Magisk module alongside `mouse-interface.jar` and `fusion-host.jar`. Owns all privileged sysfs/HID/uinput/SurfaceControl operations behind a loopback token (`ERR bad token` without it). |
| **Thermal Guard** | [`OneXPlayer-Sugar-1`](https://github.com/visorcraft/OneXPlayer-Sugar-1) | Independent overtemperature safety daemon (`v1.4`): `80 °C` forces `99%` fan, `103 °C` pins CPU clocks, `110 °C` powers off. Both guard and helper resolve `pwmfan` dynamically by `name`. The helper owns the fan only while its heartbeat advances; if it stalls, the guard reclaims fan control within ~5 seconds (or immediately if no heartbeat exists). |

---

## Testing &amp; release packaging

Run all three host test suites (28 helper C test suites, 148 Gradle unit tests, and the uninstall teardown suite as of `v26.12.9`):

```sh
# 1. Native C11 helper host tests (including daemon harness)
(cd helper && cmake -S . -B /tmp/stb-host && cmake --build /tmp/stb-host -j8 && ctest --test-dir /tmp/stb-host --output-on-failure)

# 2. Android/Kotlin unit tests
./gradlew testDebugUnitTest --rerun-tasks --console=plain

# 3. Uninstall restoration suite
bash scripts/test-uninstall.sh
```

Cut a signed release (`sugar-toolbox-helper-v<ver>.zip` + `sugar1-toolbox-v<ver>.apk`):

```sh
scripts/package-release.sh
```

`package-release.sh` runs every test suite first, refuses to package if any check fails, and signs the APK using an external release keystore outside the repository (default `~/.local/share/onexplayer-sugar-1-toolbox/release.keystore` and `.pass`).

---

## Documentation

| Document | Contents |
|---|---|
| **[`SPECIFICATIONS.md`](SPECIFICATIONS.md)** | Full architectural and hardware-control specification |
| **[`HARDWARE.md`](https://github.com/visorcraft/OneXPlayer-Sugar-1/blob/master/HARDWARE.md)** | Measured Sugar 1 hardware, benchmarks, and power curves (in sibling repo) |
| **[`INSTALL.md`](https://github.com/visorcraft/OneXPlayer-Sugar-1/blob/master/INSTALL.md)** | Guided LineageOS 24 + Toolbox installation walkthrough (in sibling repo) |

---

## License

Licensed under the **GNU General Public License v3.0** ([`GPL-3.0-only`](https://spdx.org/licenses/GPL-3.0-only.html)) - see [`LICENSE`](LICENSE) for the full text.

This is an independent clean-room utility and is not affiliated with or endorsed by OneXPlayer or One-Netbook.

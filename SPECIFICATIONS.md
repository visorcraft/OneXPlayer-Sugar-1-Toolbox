# OneXPlayer Sugar 1 Toolbox — Specifications

Date: 2026-12-09
Status: approved, built, and released (`v26.12.9`). All subsystems — including host-rendered dual-display **Fusion** (`v26.12.9`, replacing the signing-blocked SystemUI port) — are merged, packaged as prebuilt release artifacts (`sugar-toolbox-helper-v26.12.9.zip` and release-signed `sugar1-toolbox-v26.12.9.apk`), pinned in `onexplayer-sugar-1` (`lineage24-20261211-r8`), and verified on the device. Section 3 carries the current status. Last updated 2026-12-11.

## 1. Purpose

The OneXPlayer Sugar 1 ships with **Sugar Console** (`com.oxp.onexconsole`, V1068), an Android 14 system app. On the Lineage 24.0 GSI this device runs (Android 17, API 37), that app is an ordinary user install and most of it is dead: it crashes on open, SELinux denies every vendor node it needs, and two of its core features depend on APIs Android 17 removed or never exposed to user apps.

This project replaces it with a new Android 17 application, **OneXPlayer Sugar 1 Toolbox**, providing the same functionality through mechanisms that work on this image.

The reference implementation is the stock APK and the stock SystemUI, both decompiled. Every protocol here was verified against the device or read out of those decompilations; anything unverified is marked.

## 2. Goals and non-goals

**Goals**

- Full fan control with a thermal safety net.
- Battery bypass, charge limit, and thermal monitoring.
- RGB lighting with the full effect set and deep customisation.
- Gamepad configuration, key remapping, and touch-point mapping.
- Performance modes rebuilt and extended to CPU and GPU frequency caps.
- Screen recording and an in-game overlay.
- Choosing which display an app launches on, plus as much of the stock display switching and fusion as can be ported.
- A UI that does not imitate the stock app.

**Non-goals**

- Reproducing the stock app's visual design.
- Working without root. Root is assumed.
- Supporting devices other than the Sugar 1.
- Controller firmware upgrade, at least in the first release (§5.5).

## 3. Current state

| Piece | State on 2026-12-11 |
|---|---|
| Helper, fan, power, performance modes, lighting | **Built, released (`v26.12.9`), installed on the device and used there.** Plans 1 to 4. Lighting was exercised on the physical LEDs (two hardware-only defects fixed, review findings closed, and on 2026-12-11 all 20 firmware effects `0x01`–`0x14` were mapped on hardware and added as named buttons in `v26.12.8`). `v26.12.5` added dynamic `pwmfan` discovery and `module/customize.sh`; `v26.12.6` added Qualcomm `pineapple` Performance Mode kernel tuning; `v26.12.7` eliminated the `perf2-hal` touch-boost cpufreq settle race, expanded per-cluster OPP + 25-node tuning and the 5-second drift guard across all 3 modes, and added Zero-RPM Auto (`< 50 °C`) and Quiet (`< 58 °C`) fan curves with `4 °C` hysteresis |
| Gamepad, key mapping, display launch targeting, overlay and recording | **Built, merged, and shipped in `v26.12.9`.** Plans 5, 6, 7 and 9. Gamepad was exercised on the hardware setting by setting. Key mapping passed its on-device event-injection pass on 2026-12-10 and 2026-12-11 (four defects fixed in `26.12.4`). Floating overlay and screen recording over a game were confirmed working on the device on 2026-12-11; physical held-button rapid-fire checks remain manual |
| Display switching and fusion | **Both switching and Fusion are built, merged, and shipped in `v26.12.9`.** Plan 8. Panel switching uses `cmd device_state`. Dual-display **Fusion** (`b897410`, `v26.12.9`) bypasses the signing-key-blocked SystemUI port entirely: the root helper spawns `FusionHost` (`module/fusion-host.jar`), which creates a single `3400×1080` virtual display, launches the chosen app onto it, draws the left `2160×1080` and right `1240×1080` crops directly onto the two physical panels via `SurfaceControl` layers (zero app SELinux rules), accepts forwarded touch from transparent `FusionPresenterActivity` windows, hides the picture while the top-left Stop confirmation dialog is open, and tears down automatically if the app connection closes |
| Thermal guard (`onexplayer-sugar-1`) | **Version 1.4**, installed and verified on the device (calibrated `80 / 103 / 110 °C` bands for SG8350P so full-speed loads do not false-clamp at 95 °C, boot-boost-safe `cpufreq.baseline` refresh, dynamic `pwmfan` discovery). Remains the device's only overtemperature protection |
| Stock app (`com.oxp.onexconsole`) & SELinux module | **Superseded.** On 2026-12-11 `sugar-console-selinux` was removed on the device and verified gone after reboot, with Toolbox `v26.12.9` driving fan, performance tuning, lighting, and Fusion cleanly over its authenticated loopback socket. Stock Sugar Console is not installed in the shipped state |
| Key mapping and display switching, in the stock app | Dead. `InputManagerGlobal.monitorInput()` was removed from AOSP, and `com.seevision.wm.shell.DualDisplayService` was never ported |

The Toolbox replaces the patched stock app. The `v26.12.5` prebuilt helper zip and release-signed APK were rehearsed end-to-end through `onexplayer-sugar-1`'s `scripts/install-tweaks.sh` and verified across a reboot on 2026-12-11.

## 4. Architecture

Three components:

1. **The app** — a normal user-space APK. UI and state.
2. **A root helper** — a native binary in a Magisk module. Owns every privileged operation: sysfs, `/dev/input`, `uinput`, and the fan control loop.
3. **A SystemUI component** — for display switching and fusion only (§5.7).

The app talks to the helper over a local socket. The helper starts at boot and is supervised, so the fan loop survives the app being swiped away.

### 4.1 Approaches considered

| Approach | Trade-off | Verdict |
|---|---|---|
| Pure user app, no root | Cleanest to distribute. Cannot do key mapping, frequency caps, or anything display-related | Rejected |
| App + root helper | Needs Magisk, which this device already requires | **Chosen** |
| App + root helper + SystemUI component | Adds display switching. Costs a patched SystemUI and its own rollback story | **Chosen** |

### 4.2 No SELinux module

**Verified:** a root process wrote `fan1_state` and `max_capacity` under enforcing SELinux with zero `avc` denials. The current module exists only because the stock app does its own file I/O as `untrusted_app_34`, which needs a dedicated type and the app's own MLS categories.

With the helper owning all sysfs I/O, the app needs no SELinux rules, no uid-derived policy, and no re-run-after-reinstall ritual. The module reduces to whatever the helper's own domain needs.

## 5. Feature specifications

### 5.1 Fan and thermal safety

**Hardware.** `pwm_fan` and `max31760_fan`. The helper finds the hwmon whose `name` is `pwmfan` under `/sys/class/hwmon/hwmon*/` and uses these nodes:

| Node | Mode | Meaning |
|---|---|---|
| `fan1_state` | `rw-rw-rw-` | Duty cycle, 0–100. Authoritative: writing 20 sets `pwm1` to 51, writing 99 sets it to 255 |
| `fan1_input` | `r--r--r--` | Speed in RPM |
| `pwm1` | `rw-rw-rw-` | Raw PWM, 0–255 |
| `pwm1_enable` | `rw-rw-rw-` | PWM enable |

**Modes to reproduce.** The stock app runs a 1 Hz loop: read CPU temperature, read fan speed, write duty.

| Mode | Behaviour | Verified |
|---|---|---|
| Auto | Temperature → duty curve | Writes 20% at 32 °C |
| Quiet | Fixed 20% | Yes |
| Quick | Fixed 99% | Yes |
| Manual | User slider, 0–100 | Yes |

**There is no vendor fan control, but there is vendor shutdown machinery.** Verified on this device:

- `/vendor/etc/thermal-engine.conf` shipped as two comment lines — "File empty by default." The engine's own log confirms it falls back to that path.
- `thermal-engine-v2` runs, and the device tree feeds it `VIRTUAL-*-SHUTDOWN` sections at 115 °C. It has no fan rules, so it does nothing for cooling.
- `fan_service` is not running at all.
- With the stock app force-stopped, the last duty persisted for 20 seconds. Nothing took over.
- After a reboot, `fan1_state` comes up at **0** and stays there until an app writes it.

So the fan is entirely ours. The shutdown is ours too, and it is already running — see §5.1.1.

**Thermal limits, from the kernel's own trip points.** All CPU, GPU, cluster (`cpuss-*`) and DDR trips are `passive`, meaning the kernel throttles frequency rather than shutting down. The only `critical` trips are eight at 145 °C, all on PMIC zones and far past the SoC's own range (measured 2026-12-10; the table is in `HARDWARE.md` in the `onexplayer-sugar-1` repository). **Nothing halts the device for the SoC** — it will throttle, not stop.

| Zone | Lowest trip | Other trips |
|---|---|---|
| `cpu-*-*` (per core) | **95 °C** (one zone 90 °C, one 100 °C) | 108, 110, 112, 115 °C |
| `cpuss-*` (CPU subsystem) | 115 °C | — |
| `gpuss-*` (GPU) | 95 °C | 115 °C |
| `ddr` | 90 °C | 115 °C |

Observed at idle: CPU cores 38–56 °C, GPU about 37 °C, battery 26 °C.

**CPU, from `HARDWARE.md`.** Eight cores, governor `walt`, SoC `SG_PINEAPPLE` (`soc_id` 682): cpu0–1 Cortex-A520 max 2.27 GHz, cpu2–4 Cortex-A720 max 3.15 GHz, cpu5–6 Cortex-A720 max 2.96 GHz, cpu7 Cortex-X4 max 3.30 GHz.

**Required safety behaviour.**

- **A temperature floor overrides any low manual setting.** A user-set duty that is below what the temperature needs must not win.
- **Ramp to 100% well before 95 °C**, the kernel's first throttle point. A target around 80 °C leaves headroom.
- **Re-apply the last mode at boot**, before the app is ever opened, because the fan otherwise sits at 0.
- **The loop lives in the helper, not the app**, so swiping the app away does not stop it.
- Show the duty being written and the temperature being read, so a user can see when they disagree.

The guard in §5.1.1 already covers the middle two with a fixed default curve. What it cannot do is re-apply the *user's* saved mode, because it does not read the app's settings. That gap closes when the helper takes over.

### 5.1.1 Thermal emergency and shutdown

**Shipped as a standalone guard, not as a `thermal-engine.conf`.** This section originally put the shutdown in the vendor thermal engine. That mechanism works — it is proven below — but it is the wrong thing to make load-bearing, for one reason: **a sensor name the engine cannot parse can stop the engine from starting at boot.** The failure is a device that boots with no thermal management, or does not boot. A shell daemon reading sysfs directly has no parse step and no way to fail that way.

The guard is `scripts/install-thermal-guard.sh` in the `onexplayer-sugar-1` repo. It is installed and verified on this device now, as a Magisk module running a shell loop. The Toolbox helper is expected to grow out of it rather than replace it, because the guard has to keep working when the app is not running.

**Bands**, on the hottest of the 27 zones:

| Temperature | Action |
|---|---|
| Curve | Fan follows a curve, when nothing else owns the fan |
| 80 °C | Fan to 99%, overriding any controller |
| 103 °C | Pin every cpufreq policy to its hardware floor, fan to 99% |
| 110 °C | `reboot -p` |

`fan1_state` clamps to **0–99**: writing 100 reads back 99, and `pwm1` saturates at 255. There is no 100.

**Every rule that keeps it from bricking the device:**

- **The upper two bands need three consecutive samples.** Sensors report garbage while the kernel brings them up. Observed on this unit: a single ≥95 °C sample 19 seconds into a boot, which pinned the CPU for one second under the first version of the guard. One bad read must never be able to power the device off.
- **Neither upper band acts during the first 30 seconds after start.** Same reason, wider window.
- **Readings outside 1–150 °C are dropped.** An absent sensor reports 0 or a large negative.
- **Zones are matched by `type`, never by number.** The numbering shifts between kernels; the names do not.
- **Nothing under `/vendor` is written.** Removing the module is a complete undo, and a bad install cannot stop the device from booting.
- **The thresholds are self-tested at install time.** The installer refuses to install unless 77 assertions over the bands, debounce, baseline refresh, heartbeat, dynamic `pwmfan` discovery, and single-instance check pass. They run against synthetic temperatures and write nothing, so they are safe on a hot device.

**Fan ownership.** The guard drives the fan itself when no fan controller app is running and gets out of the way when one is, rechecking every ten seconds. Both directions are verified on the device: launching Sugar Console logs `fan controller took over`, force-stopping it logs `no fan controller, taking the fan`. **The Toolbox has to be added to that controller list when it ships**, or the two will fight over `fan1_state`.

**Verified on this device:**

| Check | Result |
|---|---|
| Threshold and debounce self-test | 22/22 |
| Fan tracks the curve | exact, 6/6 samples |
| Ownership handoff | both directions |
| Survives reboot | `service.sh` start at boot, no `disable` markers |
| Boot-time sensor glitch | one-sample spike no longer pins the CPU |

**The thermal-engine route still works, as an optional extra layer.** A `thermal-engine.conf` overlaid by a Magisk module at `system/vendor/etc/thermal-engine.conf` parses cleanly and the rule loads. Confirmed in the engine's own log: `Created section`, `Algo Type 'monitor'`, and `Found field` for `sampling`, `sensor`, `thresholds`, `thresholds_clr`, `actions`, `action_info`. The engine restarts on `sys.boot_completed=1`, so it reads the file on every boot.

```
[TOOLBOX-CPU-EMERGENCY]
algo_type monitor
sampling 1000
sensor cpuss-0
thresholds 105000
thresholds_clr 104000
actions shutdown
action_info 1
```

Temperatures are millidegrees. One section per sensor, so any single zone crossing the threshold trips the action.

**Use a curated sensor list, not every zone.** `cam-flash-therm` reads **107 °C** on this unit, which has no camera at all (0 camera devices). A rule over every thermal zone would shut the device down immediately and permanently. The list is the 27 CPU and GPU zones:

- `cpuss-0` … `cpuss-3`
- `cpu-0-0-0`, `cpu-0-1-0`
- `cpu-1-0-0` … `cpu-1-2-2`
- `cpu-2-0-0` … `cpu-2-2-1`
- `gpuss-0` … `gpuss-7`

**Still required of the helper:**

- **A fan that will not spin.** Read back `fan1_input` after writing duty. If speed does not rise, treat the fan as failed and escalate rather than waiting for temperature.
- **A stuck sensor.** Exclude a zone that reads implausibly against its neighbours, and log the exclusion.

**The thermal-engine mechanism is proven.** With the threshold dropped to 30 °C against a CPU at 40 °C, the engine fired and the device powered off cleanly.

**What that test cost, and the rules it produces.** The device was left in a boot loop, because a 30 °C rule fires on every boot. The guard meant to prevent it wrote to `/vendor/etc/thermal-engine.conf`, which is read-only at `post-fs-data` time, so it silently did nothing. Three rules follow, and none of them is optional:

- **A config that can affect boot is never tested without a rollback that does not depend on the module itself.** The module cannot be trusted to undo itself, because the thing being tested is whether the module works at all.
- **Any self-reset has to write to the module's own file, not the mounted path**, and that has to be verified rather than assumed.
- **Recovery is Magisk safe mode, and it works on this device.** See §6.1.

The shipped guard satisfies all three by construction: it writes only sysfs, so there is no mounted path to get wrong and nothing to undo from inside Android.

**Guard version 1.2, 2026-12-10.** The guard changed after this section was written, in its own repository. It now starts after every reboot, where before it did not on some. It re-asserts its 95 °C clamp every second while the clamp is wanted, resumes a clamp left behind by a stopped copy, and releases each policy only to a validated value: the published mode, else its baseline, else the hardware maximum. The helper can therefore rely on `cpufreq.restore` being honoured when it is well formed, and must expect a mode's caps to be overridden for as long as a clamp lasts. Version 1.2 pins the clamp to each policy's hardware floor rather than to its minimum as it stands, so Android's frequency boosts can no longer lift it, and hands the fan back on the same poll when there is no helper heartbeat to read rather than after five seconds.

**Guard version 1.3, 2026-12-11.** Resolves `/sys/class/hwmon/hwmon*` dynamically by `name=pwmfan` (matching the helper in `v26.12.5`), updates its module files in place so `guard.log` and `cpufreq.baseline` survive reinstalls, and passes 54/54 self-test assertions before installing.

**Guard version 1.4, 2026-12-11.** Raises the emergency CPU clamp from `95 °C` to `103 °C` and power-off from `105 °C` to `110 °C` (measured on SG8350P: per-core hotspots naturally reach 94–97 °C under full-speed benchmarks even with 99% fans while Qualcomm's own thermal-pause is 108 °C and `VIRTUAL-*-SHUTDOWN` is 115 °C), and refreshes `cpufreq.baseline` once early boot boost ends so clamp release always restores resting minimums.

### 5.2 Power and battery

| Node | Mode | Meaning |
|---|---|---|
| `/sys/class/onexsugar/bypass/bypass_mode` | `rw-rw-rw-` | 0 = normal, 1 = bypass |
| `/sys/class/onexsugar/bypass/max_capacity` | `rw-rw-rw-` | Charge limit, percent |

Both verified writable. **The driver clamps, and the ranges are now known:**

| Node | Accepted | Behaviour outside it |
|---|---|---|
| `max_capacity` | 1–100 | 101, 120 and 255 all clamp to 100. Writing 0 is rejected and the previous value stands |
| `bypass_mode` | 0–1 | 2 clamps to 1 |

**Guard layer required.** The helper must validate before writing, clamp rather than pass through, and read the value back to confirm it took. This is the one feature where a bad assumption can damage a battery or leave the device unpowered, so bypass and charge limit are never written from a raw user value.

**Still to establish:** whether bypass requires a particular `max_capacity`, and what should happen if the charger is unplugged while bypass is on.

### 5.3 Performance modes

The stock app's only privileged call here is `PowerManager.setPowerSaveModeEnabled()`, which needs `DEVICE_POWER` (`signature|role|module`) and cannot be granted. It also reads `/data/misc/profiles/ref/<pkg>/primary.prof` and `/data/misc/profiles/cur/0/<pkg>/primary.prof`; no write to those paths was found.

**Scope: rebuild and extend.** The helper can set power save mode directly and can cap CPU and GPU frequency. The CPU bins are known (§5.1); the GPU is an Adreno 750 with a 231–1050 MHz table. A mode that actually does something is a set of frequency caps, which interacts with the fan curve — a performance mode must not be allowed to raise clocks while the fan floor says otherwise.

**Three-profile efficiency & performance calibration (`v26.12.7`).** Stock `SG8350P` manages rail voltages in RPMh/CPR3 firmware with no writable undervolt sysfs, so true voltage reduction comes from capping each cluster at an OPP corner below its DVFS voltage knee (`P ∝ C·V²·f`). `sugartoolboxd` replaces naive uniform percentage scaling with per-cluster OPP-exact ceilings and 25 live-verified Qualcomm `pineapple` kernel tunables across WALT (`sched_fmax_cap`, `sched_max_freq_partial_halt`, `ravg_window_nr_ticks`, `min_task_util_for_uclamp`, `busy_hysteresis_enable_cpus`, `upmigrate`/`downmigrate`, `group_upmigrate`/`group_downmigrate`), `input_boost` (`input_boost_freq`, `input_boost_ms`), `/dev/cpuctl` (`top-app` `uclamp.min` & `latency_sensitive`; `background` & `system-background` `uclamp.max`), `cpu5`/`cpu7` `core_ctl` (`min_cpus`, `max_cpus`, `not_preferred`, `busy_up_thres`, `busy_down_thres`), DDR/LLCC `bwmon`, and `kgsl-3d0/idle_timer`:

- **Quiet (`power_save=1`, Zero-RPM fan `< 58 °C`):** `policy0=1344000`, `policy2=1612800`, `policy5=1497600`, `policy7=1593600`, GPU `366 MHz`, `cpu7/core_ctl/max_cpus=0` (WALT core pause — `cpu7/online` stays `1`), `input_boost_ms=0`, `ravg=5`, `upmigrate=98 / downmigrate=90`, background `uclamp.max=40`, DDR `1708 MHz`, LLCC `600 MHz`, `idle_timer=50 ms`. Cuts sustained CPU delta power by ~81% (`4.39 W` total vs `10.74 W`, peak core `49.0 °C`), keeping the dual fans completely off (`0% / 0 RPM`) during light/retro workloads.
- **Balanced (`power_save=0`, Zero-RPM fan `< 50 °C`):** `policy0=1804800`, `policy2=2438400`, `policy5=2246400`, `policy7=2630400`, GPU `680 MHz`, `cpu7/core_ctl/max_cpus=1 / min_cpus=0 / busy_up=70`, `input_boost_ms=100`, `ravg=4`, `upmigrate=95 / downmigrate=85`, background `uclamp.max=60`, DDR `2736 MHz`, LLCC `806 MHz`, `idle_timer=64 ms`. Delivers ~85% of peak throughput with ~25% lower CPU power and `-27.4 °C` lower core temps (`67.2 °C`), improving work per Joule.
- **Performance (`power_save=0`, Zero-RPM fan `< 50 °C`):** Unchanged `v26.12.6` peak configuration — 100% uncapped CPU (`2.27 / 3.15 / 2.96 / 3.30 GHz`) and GPU (`1050 MHz`), `ravg=2`, `busy_hyst=255`, `upmigrate=85 / downmigrate=75`, `top-app uclamp.min=10 / latency_sensitive=1`, `cpu7/core_ctl/min_cpus=1 / not_preferred=0`, DDR `4224 MHz`, LLCC `1066 MHz`, `idle_timer=80 ms` (leaving `kgsl-3d0/bus_split=1` and `cpu5–6` Single Boost Thread untouched).

**Touch-boost settle fix and 3-mode drift guard (`v26.12.7`).** Previously, `perf_calculate_caps()` read transient boosted `scaling_min_freq` instead of `cpuinfo_min_freq` and `settle_policy_max()` wrote `scaling_max_freq` only once without re-writing, so Qualcomm `vendor.qti.hardware.perf2-hal-service`'s 100–200 ms screen-tap boost could fail mode transitions with `"policy0/scaling_max_freq did not settle at or below ..."`. `v26.12.7` calculates caps from `cpuinfo_min_freq`, applies mode kernel tuning before writing cpufreq ceilings, re-writes unsettled policies across a bounded 900 ms settle window, and runs a 5-second drift guard across all three modes (re-clamping `scaling_max_freq` / GPU `max_freq` only when `actual > target` so Thermal Guard `v1.4`'s `103 °C` hardware-floor clamp is never raised). Uninstalling the module restores all 25 Qualcomm boot defaults in WALT- and `core_ctl`-safe order.

**Zero-RPM fan curves (`v26.12.7`).** Auto fan uses `{0°C: 0%, 50°C: 20%, 58°C: 35%, 65°C: 50%, 72°C: 70%, 80°C: 99%}` and Quiet fan (also active whenever Auto fan is paired with Quiet performance mode) uses `{0°C: 0%, 58°C: 20%, 66°C: 35%, 73°C: 60%, 80°C: 99%}`, with `4 °C` step-down hysteresis (immediately reset on curve/mode switch so dropping into Quiet below `58 °C` turns the fans off on the next tick). Every curve still commands `99%` immediately at `80 °C`.

### 5.4 Lighting

**Hardware.** USB `1a86:fe00`, product string `Gamepad?`, on `usb-0001:01:00.0-2`. Four HID interfaces; the app uses **interface 2** (class 3, subclass 0, protocol 0):

- `0x03` — interrupt OUT, 64-byte packets, 1 ms
- `0x83` — interrupt IN, 64-byte packets, 1 ms

The report descriptor is vendor-defined: 64-byte in and out reports, **no report ID**.

**Transport.** Measured on this unit on 2026-12-09: a plain 64-byte `write()` to the controller's hidraw node. Android binds all four interfaces to `hidraw0` to `hidraw3`, and interface 2 is `hidraw2` only while the USB topology stays as it is, so the helper finds it by `HID_ID` (`0003:00001A86:0000FE00`) plus the `HID_PHYS` suffix `input2`, never by number. There is no report ID, so a frame is exactly 64 raw bytes with nothing in front of it.

**Sending a state.** `on` and `brightness` exist only in the `0xFD` frame, and the colour or the effect only in a mode frame. A state is therefore one or two frames: the `0xFD` frame first, then the mode frame, and only while the lights are on and a colour or an effect is selected. With the lights off nothing but the switch frame is sent.

**Two rules the controller imposes on how a frame is written.** Both measured on this unit on 2026-12-10, with frames byte-identical to ones that work:

- **Nothing may be held open between sends.** A descriptor the daemon held for half an hour stopped reaching the LEDs while the node never changed, the node still matched by device and inode, and every write still returned success — so the app showed the lights as on while they were dark. A fresh open reached the controller again at once. USB autosuspend is not the cause: `power/control` reads `on` and the interface's `runtime_status` reads `active`.
- **Each frame needs its own open.** Two frames written through one descriptor back to back leave the controller dark; the same two frames written through an open each light it. This is why a colour set from the app could leave the LEDs off while the switch read as on.

The helper therefore opens the node, writes one frame and closes it, for every frame. What a fresh open does that a held one does not was not determined; the rule is recorded as measured, not explained.

**Frame format.** 64 bytes:

```
offset  0  1  2  3   4  5  6  7   8  9  10 11  12 13 14  15..61  62 63
        B8 3F 01 M   P0 P1 P2 P3  M  M  00 00  R  G  B   00      3F B8
```

`B8 3F` header, `3F B8` trailer. `M` at offset 3 is the model or command byte, mirrored at 8 and 9. `R G B` at 12–14, solid colour only.

| Byte 3 | Toolbox Name | Observed Hardware Behavior | Parameters |
|---|---|---|---|
| `0xFD` | `switch` | Switch and luminance | offset 4 = on/off, offset 5 = `0x05`, offset 6 = brightness 1–4 |
| `0xFE` | `solid` | Custom RGB solid colour | offsets 12–14 = R, G, B |
| `0x01` (1) | Lollipop | Stock Sugar 1 animation | none |
| `0x02` (2) | Juice | Stock Sugar 1 animation | none |
| `0x03` (3) | Fast Cycle | Rapid nonstop smooth RGB cycle (`blue → purple → red → yellow → green → blue`) | none |
| `0x04` (4) | Color Step | Slow ~7–8 s hold per color across spectrum | none |
| `0x05` (5) | Spectrum | Full warm-to-cool rainbow sweep (`red → orange → yellow → greens → blues → purples`) | none |
| `0x06` (6) | Breathe | Slow single-color fade-in/out with ~1–2 s dark pause between colors | none |
| `0x07` (7) | Ring Pulse | Fast circular ring fill/wipe repeating ~5× per color across spectrum | none |
| `0x08` (8) | Orange | Stock Sugar 1 animation | none |
| `0x09` (9) | Devil | Stock Sugar 1 animation | none |
| `0x0A` (10) | Mint | Stock Sugar 1 animation | none |
| `0x0B` (11) | Berry Spin | Rapid pink, red, and purple ring spin | none |
| `0x0C` (12) | Rainbow | Stock Sugar 1 animation | none |
| `0x0D`–`0x13` (13–19) | Red/Green/Blue/Yellow/Cyan/Purple/White Blink | 7 RGB single-color blink modes | none |
| `0x14` (20) | Solid Pink | Static pink preset (end of firmware table; `0x15`+ produce no effect) | none |

**Scope: full control and deep customisation (complete as of `v26.12.8`).** Swept on the physical Sugar 1 LEDs on 2026-12-11: the Sugar 1 controller firmware uses its own effect table (`0x01`–`0x14`, 20 total effects; nothing responds past `0x14`) rather than the older OneXConsole `LightControlActivity` string table. All 20 effects are exposed as named buttons in `LightScreen.kt` and named identically in `light_policy.c` and `LightStatus.kt`, while the raw `Effect by id` field (`1`–`255`) remains available for future probing.

**Permission.** Settled: the helper owns the controller and the app never opens it. There is no USB grant and no per-boot prompt. The app sends lighting commands over the socket and the helper writes the frames.

**Capture method.** `setprop log.tag.LightController VERBOSE` makes the stock app log every frame as `sendByteData (Hex): ...`. That is how the table above was produced.

### 5.5 Gamepad

**Hardware.**

| Device | Node | Identity |
|---|---|---|
| USB controller | discovered by name | `045e:028e`, "Microsoft X-Box 360 pad", manufacturer `oxp.cn` |
| Second USB device | discovered by name | `1a86:fe00`, "Gamepad", four HID interfaces |
| Internal | `/dev/input/event0` | "Gamepad", two buttons only |

**Neither node number is stable.** The controller has been `event7` and `event8` on successive boots of the same unit. The helper finds it by its device name and never by a node number.

The USB controller's interface 0 is vendor-specific (class 255, subclass 93, protocol 1) with endpoints `0x81` IN and `0x02` OUT, 32-byte packets. Its input device reports 11 buttons (`BTN_A/B/X/Y/TL/TR/SELECT/START/MODE/THUMBL/THUMBR`), four axes (`ABS_X/Y/RX/RY`, ±32768), two triggers (`ABS_Z/RZ`, 0–255), and a hat (`ABS_HAT0X/Y`, −1..1).

**The second USB device is a composite.** `1a86:fe00` is one device with four HID interfaces, and the lighting controller the helper already drives is one of them. Measured on 2026-12-10:

| Interface | What Android registers |
|---|---|
| 0 | a keyboard |
| 1 | a mouse, media keys and system-control keys |
| 2 | the lighting controller (`hidraw2`) |
| 3 | a multi-touch digitizer |

Nothing was seen driving the keyboard, the mouse or the digitizer while the controller is in gamepad mode. The stock app's own Mouse toggle sets a flag in a key table it pushes to this device and leaves the behaviour to its firmware; the Toolbox does not speak that protocol and emulates mouse mode on the host instead.

**Firmware status.** `/sys/devices/platform/soc/soc:gamepad_upgrade/gamepad_status` (read) and `mcu_power_on` (write). Reported firmware `V0.2.3.7`.

**Scope: every setting except firmware upgrade and XInput/DInput.** ABXY style, L1/L2 swap, lock, mouse mode, deadzone, calibration and rapid fire are emulated host-side by the helper. XInput/DInput switching changes the controller's own USB descriptor, which the helper cannot emulate from the host side; it is out of scope, and the app says so rather than offering a control that does nothing. That the toggle is a descriptor change is the reading of the stock app's behaviour, not a measurement taken on this unit. Settings that live in the controller's firmware are a second protocol with brick risk; the rest can be emulated host-side by the helper.

**A setting change must not strand a held input.** The helper maps each physical event with the settings current at that moment and forwards it, so a change made while a button or stick is held can leave the virtual pad holding something the user has released: a locked button's release is dropped, a remap sends the release to the new code, pointer mode leaves the last stick value. Every accepted setting change therefore drives the virtual pad to neutral first — every button it can emit at 0, every axis at rest, one `SYN_REPORT` — and stops any rapid fire in flight. The same rule covers virtual touch points once key mapping exists: a mapping change releases every held `ABS_MT` slot.

**What each setting does.** All measured on the device on 2026-12-10 by injecting events into the grabbed controller and reading the helper's virtual devices.

- **Swap ABXY** exchanges A with B and X with Y and touches nothing else. Locks and rapid fire are indexed by the physical button, so they mean the same thing under either layout.
- **Swap L1/L2** trades each bumper with the trigger on its own side: a bumper press is written as its trigger fully pulled, and a trigger counts as its bumper once it passes half travel. The stock app calls this `manualChangeL1L2R1R2Location`; it is not a left-for-right swap. A locked bumper is silent from the bumper and from the trigger that stands in for it.
- **Locked buttons** silence the named buttons and nothing else.
- **Deadzone** makes the four stick axes read as rest inside the zone. The rest must be forwarded: dropping those events instead holds the virtual stick at the last value outside the zone for as long as the thumb takes to cross it. Triggers are never deadzoned.
- **Calibration** is per axis: scale first, then offset, clamped to the axis range.
- **Mouse mode** makes the left stick a speed control on the pointer, between 150 and 1440 pixels a second by how far it is pushed, on the main panel. A is a left click, B a right click, the D-pad scrolls one notch per direction, and the right stick stays a stick. The clicks follow the swapped layout, honour lock, and rapid-fire like any other button.
- **Rapid fire** taps a held button at the chosen rate for the buttons chosen. A tap is two frames: the button is lifted in one and pressed again in the next, one event per frame. A release and a press in one report is delivered as both events, but a reader that looks at the button once per frame, as an emulator does, never finds it up. The press goes out the moment the button goes down, and the release the moment it comes up.

**Three facts mouse mode depends on, each measured on this device.**

- Android never registers a virtual device that has relative axes and no button. It is created by the kernel and then ignored, so no pointer can exist. The helper's virtual mouse declares two buttons, four relative axes and the pointer property, and Android adopts it as a mouse with scroll.
- Android draws a mouse cursor exactly while some mouse input device is enabled, and nothing else hides it. Removing the virtual mouse did not remove the cursor, because the controller's own dormant mouse interface (the second USB device above) is registered as a mouse all the time.
- So the module disables that one interface in Android at start and gives it back on removal. With that done the cursor exists exactly while mouse mode is on: it appears at the centre of the main panel the moment the mode is switched on, and it is gone the moment the mode is switched off. The disabled state lasts only as long as Android's input service, so it is neither written to disk nor remembered across a reboot. **The cost:** if the controller were ever switched into its own firmware's keyboard-and-mouse mode, that mouse would not work until the helper is removed. The other three interfaces of that device are not touched.

**Firmware upgrade stays out of scope.** The stock flow downloads `.bin` files from `https://app.onexconsole.com`, uses two USB permission actions (`action_upgrade_usb_permission_app_zone`, `action_upgrade_usb_permission_boot_zone`), and performs a handshake before writing. The handshake has not been reverse-engineered, and flashing an unknown image to a controller is a good way to brick it.

**Known hazard.** The controllers dropped off the USB bus during testing of the stock app's gamepad controls, and the Light tab and key-mapping controls greyed out with them. Power-cycling the MCU restored them:

```sh
adb shell su -c 'echo 0 > /sys/devices/platform/soc/soc:gamepad_upgrade/mcu_power_on; sleep 3; echo 1 > /sys/devices/platform/soc/soc:gamepad_upgrade/mcu_power_on'
```

The Toolbox should handle this itself rather than requiring a shell.

### 5.6 Key mapping

The stock mechanism: `keymapping.main.MonitorService` calls `InputManagerGlobal.getInstance()` and `monitorInput(String, int)`, then wraps the returned `InputChannel` in an `InputEventReceiver` subclass that reads controller events. Both methods are hidden and `monitorInput()` does not exist on Android 17.

**How the stock app injected remapped input is unresolved.** No `injectInputEvent`, no `dispatchGesture`, and no native injection library appears anywhere in the APK, yet the app requests `INJECT_EVENTS` and its strings describe touch-point mapping — virtual joystick, touch tap, skill radius, zeroing radius, clicks per second, continuous click — with per-game templates for a hardcoded list of emulators.

**Replacement, verified.** A root helper reads the physical controller at `/dev/input/event7` and re-emits events through `uinput`:

- `/dev/uinput` exists, `CONFIG_INPUT_UINPUT=y`
- A virtual pad created by root was registered by Android's InputReader at `/dev/input/event14` with classes `KEYBOARD | GAMEPAD | JOYSTICK | EXTERNAL`
- Injected events were accepted, and the device was destroyed cleanly
- No SELinux denials

**Scope: both kinds of mapping.**

- **Button → button.** The virtual gamepad, with the physical device's capabilities, so games see an ordinary Xbox pad.
- **Button → key.** A **third** virtual device, a keyboard. It exists from the moment a mapping that needs it is accepted, and from start when one is saved, and it is destroyed when no mapping needs it and with the pad. It is not created on the first mapped key: measured on this device, a press spent creating its own device is not delivered, and neither is the first press after a gamepad setting change. It is rebuilt only when the set of keys changes, because a keyboard declares its keys when it is created, so a gamepad setting change leaves it alone. The implementation does not emit keys on the virtual pad, though the pad's classes do include `KEYBOARD`: a key emitted on a gamepad-class device is reported with the gamepad source, so a game that checks for a keyboard source would not see a mapped key. A separate keyboard device is unambiguous. The pointer already works the same way.
- **Button → touch point.** A second kind of virtual device, an `ABS_MT` touchscreen for each panel, driven by the same helper and kept for exactly as long as some button is mapped to a point on it, so a reset removes them. This is the stock app's headline feature and the larger piece of work.

A button with no mapping stays itself, whatever other buttons are mapped to.

The helper must grab or otherwise exclude the physical device so input is not doubled.

**A mapping change must not strand a held input.** The same rule as §5.5, extended to touch: a change made while a touch point or a mapped key is down releases it, and does so promptly rather than waiting for the next physical controller event — while a virtual pointer is held on a panel, the user's own taps there arrive as a second pointer, so waiting is not merely late. Keys are reference-counted per code, so two buttons mapped to one key hold it until the last is released.

### 5.7 Display

**Scope: choose where apps launch, plus as much of the stock display behaviour as can be ported.**

**What the app can do alone.** Launch an activity onto display 1 with `ActivityOptions.setLaunchDisplayId(1)`. That covers choosing which panel an app opens on.

**What the helper can do, with no SystemUI change.** Measured on this unit on 2026-12-10: the platform already maps device state to a display layout, so switching panels needs no port. `dumpsys display` carries a `DeviceStateToLayoutMap` — state −1 is the default with display 0 alone; state 0 `PRIMARY_MODE` and state 1 `SECONDARY_MODE` have both on; state 2 `PRIMARY_ONLY` has display 0 on and display 1 off; state 3 `SECONDARY_ONLY` has display 0 off and display 1 on. `cmd device_state state 2` turned the lower panel off and `cmd device_state state reset` brought both back, with `Override Request active` going true and then false. The helper daemon runs in `u:r:magisk:s0`, the same domain `su` uses, and `/system/bin/cmd` is an ELF binary that runs from that domain.

So switching is a helper command, and it is deliberately **not persisted**: the override is runtime state and a reboot restores the base state, which is both panels. That is also the way out of the feature's one trap — turning the main panel off would take the Toolbox dark with it, so the app moves itself to a panel that is on, and a reboot always restores both.

**Built.** The helper runs the command through `fork`/`exec` with no shell and a bounded wait, so a hung command is an error reply rather than a stuck daemon, and the argument is accepted only as exactly `0`–`3` or `reset` — never parsed loosely, because a truncation into state 0 would switch both panels on. The app moves itself to a panel that stays on when a change would turn the one it is on off, and **if that move fails the change is rolled back before the failure is reported**: the panel is already off at that point, so an error drawn there would be invisible. The rollback goes to the last known state, or to the device's own state when that is unknown, which always leaves both panels on. Removing the module resets the override too, rather than leaving a panel off until the next reboot.

**What needs a SystemUI component.** Fusion — one picture across both panels — and task placement. The stock implementation is `com.seevision.wm.shell.*` in stock SystemUI — 49 classes with **no vendor dependencies**: no sysfs, no native library, no vendor HAL. It uses:

- `SurfaceControl.mirrorSurface` for fusion
- `ShellTaskOrganizer`, `RootTaskDisplayAreaOrganizer` for task placement
- `DisplayManager`, `DeviceStateManager.registerCallback` / `requestState`
- `ShellInit`, `ShellCommandHandler`, `Transitions`

The infrastructure it drives survived. `/vendor/etc/devicestate/device_state_configuration.xml` still defines all four states — `PRIMARY_MODE` (0), `SECONDARY_MODE` (1), `PRIMARY_ONLY` (2), `SECONDARY_ONLY` (3) — and `dumpsys device_state` reports `PRIMARY_MODE` committed.

`ShellTaskOrganizer` and `RootTaskDisplayAreaOrganizer` are SystemUI-internal, so replacing SystemUI remains blocked by `CN=Odd Solutions`'s platform signing key (`4c1e8b67b45dba64933c08fd74d45e5263fbf52e332d1391012699d5514f2e64`).

**Built without a SystemUI replacement (`v26.12.9`, `b897410`).** Instead of patching SystemUI, dual-display Fusion is implemented cleanly inside the root helper (`helper/src/fusion.c`, `helper/src/fusion_policy.c`, `module/fusion-host.jar` / `module/tools/FusionHost.java`) and Toolbox (`FusionController.kt`, `FusionScreen.kt`, `FusionPresenterActivity.kt`, `FusionGeometry.kt`, `FusionTouch.kt`):

- **Host-rendered virtual canvas:** `FusionHost` (`app_process` spawned by `sugartoolboxd`) creates a single `3400×1080` @ 320 dpi virtual display, launches the chosen app onto it, and draws the left `2160×1080` crop onto the top panel and the right `1240×1080` crop onto the lower panel via root `SurfaceControl` layers — requiring zero SystemUI edits, zero Binder handoff, and zero app SELinux rules.
- **Touch & safe exit:** Transparent `FusionPresenterActivity` windows on both physical panels capture touches and forward them in `3400×1080` canvas coordinates (`fusion-touch`) to `FusionHost` (`InputManager.injectInputEvent` targeting the virtual display). Tapping the top-left `220×220` hotspot of the top panel hides the host picture (`visible 0`) while showing a native Stop confirmation dialog, restoring visibility (`visible 1`) if dismissed.
- **Process-tied teardown:** A session lives for the lifetime of the loopback TCP `HelperConnection` that opened it (`fusion-start`); if the app process dies or is force-stopped, `sugartoolboxd` detects socket EOF and terminates `FusionHost`, tearing down the virtual display and both `SurfaceControl` layers immediately so neither panel can be stranded.

**Source.** Stock Android 14 `SystemUI.apk` (34.5 MB, from build `V1.0.10.8.CN.G`).

**Target.** Lineage 24.0 on this device, Android 17. The stock classes are Android 14, so API drift has to be assessed before the port is sized.

### 5.8 Overlay and recording

The stock app draws its console as a floating window and offers screen recording, both through ordinary APIs: `SYSTEM_ALERT_WINDOW` (app-op, grantable with `appops set`) and `MediaProjection`. No privileged work.

Settled by plan 9 and shipped: the console is a floating bubble that expands into a panel of four actions and stays available over a game, and recording covers the top panel only — the consent request uses the default display's config and the recording service refuses any other display before the dialog, so a lower-panel option would never have recorded. The helper grants `SYSTEM_ALERT_WINDOW` as root for the app's own package only, and reads the mode back rather than trusting the exit code.

## 6. Platform requirements and rollback

| Requirement | Detail |
|---|---|
| Android | 17 (API 37), Lineage 24.0 GSI arm64 |
| Root | Magisk 31.1 on `init_boot_b` |
| SELinux | Enforcing. The helper's domain needs access to the six sysfs nodes; the app needs nothing |
| USB | Device grant for `1a86:fe00`, or the helper owns it |
| App-ops | `SYSTEM_ALERT_WINDOW`, `GET_USAGE_STATS` |

**Debug logging.** This device sets `log.tag=I`, which suppresses every `Log.d` and `Log.v` system-wide. Set `log.tag.<TAG> VERBOSE` before capturing anything.

### 6.1 Rollback

This is the only unit, and the constraint is that it must always be able to boot Android, even freshly. Both recovery routes are now **verified on this device**, one of them the hard way.

**Route 1 — Magisk safe mode.** Hold volume down while powering on. This disables every module, so a module that breaks boot stops being loaded. It was used to recover from a real boot loop caused by a thermal config (§5.1.1) and it works. Two things to know:

- In safe mode `su` is not on PATH. Root is still reachable at `/debug_ramdisk/su`.
- Safe mode leaves a `disable` marker in every module directory, and Magisk does **not** clear it on the next normal boot. Remove them by hand or the modules stay off:

  ```sh
  adb shell su -c 'rm -f /data/adb/modules/*/disable'
  ```

**Route 2 — fastboot.** `adb reboot bootloader` puts the device in fastboot, enumerating as `18d1:d00d`. `fastboot reboot` returns it to a booting Android in about 20 seconds. `SETUP.md` records that the hardware menu is reachable and that `fastboot -w` works, which wipes `/data/adb/modules` along with everything else.

**The SystemUI overlay's first gate passed on 2026-12-10.** An empty module was installed, the device was rebooted, the module was removed, and the device was rebooted again. Both boots were clean and every other module came back enabled. The results, and the defect the first reboot uncovered in the thermal guard, are appended to the assessment report.

**Design rules that follow:**

- Every change is systemless and lives in a Magisk module. Nothing is flashed to a partition.
- Every module must be removable, and removing it must leave a bootable system.
- Any change that can affect boot must have a rollback that does not depend on the change itself. A module cannot be trusted to undo itself.
- The SystemUI overlay is the change most likely to break boot. Its self-disable path must be tested before it ships, and safe mode must be treated as the backstop rather than the plan.

## 7. Data model

The stock app keeps state in MMKV under `/data/user/0/com.oxp.onexconsole/files/mmkv/default`. Twenty-one keys were observed, covering fan mode and switches, bypass, charge limit, lighting colour and brightness, ABXY style, rapid fire, mapping template, and display status. That is a record of what the stock app persists, not a requirement on the Toolbox.

## 8. Distribution

- **Release-signed APK** (`sugar1-toolbox-v<ver>.apk`), built and signed by `scripts/package-release.sh` with an external PKCS12 RSA-4096 keystore outside the repository (signing certificate SHA-256 `2952e9a33020ff2bfbe34e61322552879b16de1f0a10ba35e4875e6b9f208fac`).
- **Prebuilt Magisk helper module zip** (`sugar-toolbox-helper-v<ver>.zip`), containing `sugartoolboxd`, `module.prop`, `customize.sh` (`0755` permissions for `magisk --install-module`), `service.sh`, `uninstall.sh`, `sepolicy.rule`, `mouse-interface.jar`, and `fusion-host.jar`.
- Both artifacts are gated on every test suite (28 helper suites including `fusion_policy` and `daemon_harness`, 148 Gradle unit tests, and `scripts/test-uninstall.sh`), published on GitHub Releases, and pinned by SHA-256 and certificate hash in `OneXPlayer-Sugar-1/release/release.lock`.
- The stock Sugar Console and its temporary SELinux module are not installed in the shipped state. Dual-display Fusion ships directly inside the Toolbox helper (`fusion-host.jar`) without requiring a SystemUI replacement.

## 9. Decisions taken

| # | Decision |
|---|---|
| 1 | Display: choose where apps launch, and port as much stock display behaviour as possible |
| 2 | Key mapping: both remapping and touch-point mapping |
| 3 | Only unit. Anything is permitted except a permanent brick. Data loss is acceptable; the device must always boot Android |
| 4 | Fan: a temperature floor overrides low manual settings, and the last mode is re-applied at boot. CPU thermal limits investigated — see §5.1 |
| 5 | Performance modes: rebuild, and extend to CPU and GPU frequency caps |
| 6 | Gamepad: every setting except firmware upgrade |
| 7 | Lighting: full control with deep customisation, including sweeping for the unknown effect IDs |
| 8 | The stock app is uninstalled once the captures are done |

## 10. Resolved and outstanding

The six open items, resolved with a call rather than left hanging.

| Item | Call |
|---|---|
| Default fan curve thresholds | **Not chased.** The stock thresholds are compiled in and unknown. The Toolbox defines its own curve from the verified trip points in §5.1, which is better grounded than a recovered guess |
| Lighting model IDs `0x03`–`0x07`, `0x0B`, `0x0D`–`0x14` | **Resolved on hardware (2026-12-11) and shipped in `v26.12.8`.** Every active firmware ID (`0x01`–`0x14`, 20 effects total; nothing past `0x14`) was watched on the physical LEDs, tabulated in §5.4, and exposed as named buttons in Toolbox |
| `max_capacity` range and bypass preconditions | **Resolved by probing the driver.** 1–100 clamped, bypass 0–1. The bypass/`max_capacity` relationship is still unknown and stays a guard-layer question |
| The stock app's input injection path | **Not pursued.** `uinput` covers both remapping and touch-point mapping, so how the stock app did it does not change the design |
| Whether gamepad settings take effect | **All implemented host-side except XInput/DInput.** ABXY swap, L1/L2 swap, lock, mouse mode, deadzone and calibration are emulated by the helper's virtual device. XInput/DInput changes the controller's own USB descriptor and is not emulated; the app shows it as unavailable with the reason. No firmware protocol is needed for what is built, so nothing here carries brick risk |
| Lineage 24.0 SystemUI API drift | **Superseded by host-rendered Dual-Display Fusion (`v26.12.9`).** Porting stock SystemUI was blocked by platform-certificate signing on `release-keys`; instead, the root helper's `FusionHost` (`fusion-host.jar`) renders a `3400×1080` dual-panel picture directly via `SurfaceControl` layers with full touch forwarding, requiring zero SystemUI replacement and zero app SELinux rules |

**Overlay and recording**, also undecided: the overlay carries the Toolbox control panel and the mapping editor's buttons, stays interactive while a game holds focus, and renders on display 0 by default with an option for the lower panel. Recording uses the standard MediaProjection consent flow and covers the top panel only in the first release; capturing both panels is a separate piece of work.

## 11. Calls made in this draft

These were not put to you; say if any should change.

- Kotlin and Jetpack Compose for the app.
- The root helper is a native binary in a Magisk module, not a Java process.
- All sysfs access goes through the helper, so the app carries no SELinux rules and no uid-derived policy.
- **The fan control loop lives in the helper; the thermal ladder and the shutdown live in the shipped guard.** This reverses an earlier call in this draft, which put the whole ladder in the helper. The guard is proven on this device and the helper is new code, so the ladder sits where it is already verified, and the helper yields the fan to the guard the moment its heartbeat stops advancing. See §5.1.1.
- Thermal decisions read the 27 curated CPU and GPU zones, never the full zone list, because `cam-flash-therm` reports 107 °C on a device with no camera.
- Every gamepad setting is emulated host-side by the helper's virtual device; none of them writes to controller firmware.
- The Toolbox does not try to look like the stock app.
- Firmware upgrade is out of scope for the first release.

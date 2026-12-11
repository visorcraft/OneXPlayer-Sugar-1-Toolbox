#!/system/bin/sh
# Magisk removes a module by deleting its directory. It does not stop the
# processes the module started, so without this the daemon keeps running,
# keeps writing the fan, and keeps its heartbeat advancing — which means the
# thermal guard keeps yielding to a module the user believes is gone.
#
# Removing a module has to be a complete undo, so stop the respawn loop
# first: killing only the daemon would have the loop start it again.
# Overridable so the teardown can be exercised against a fake module directory.
MOD=${MOD:-/data/adb/modules/sugar-toolbox-helper}

# Overridable so the teardown can be exercised against a fake sysfs root.
BYPASS_ROOT=${BYPASS_ROOT:-/sys/class/onexsugar/bypass}
STATE_DIR=${STATE_DIR:-/data/adb/sugar-toolbox}
if [ -z "${FAN_STATE:-}" ]; then
  FAN_STATE=/sys/class/hwmon/hwmon0/fan1_state
  for state in "${HWMON_ROOT:-/sys/class/hwmon}"/hwmon*/fan1_state; do
    [ -f "$state" ] || continue
    fan_dir=${state%/fan1_state}
    if [ "$(cat "$fan_dir/name" 2>/dev/null)" = pwmfan ]; then
      FAN_STATE=$state
      break
    fi
  done
fi
CPUFREQ_ROOT=${CPUFREQ_ROOT:-/sys/devices/system/cpu/cpufreq}
GPU_ROOT=${GPU_ROOT:-/sys/class/kgsl/kgsl-3d0}
WALT_ROOT=${WALT_ROOT:-/proc/sys/walt}
CPUCTL_ROOT=${CPUCTL_ROOT:-/dev/cpuctl}
CPU_ROOT=${CPU_ROOT:-/sys/devices/system/cpu}
BUS_DCVS_ROOT=${BUS_DCVS_ROOT:-/sys/devices/system/cpu/bus_dcvs}
# Overridable so the test can prove the system-state resets are actually issued.
POWER_SAVE_CMD=${POWER_SAVE_CMD:-cmd}
DISPLAY_STATE_CMD=${DISPLAY_STATE_CMD:-cmd}
APPOPS_CMD=${APPOPS_CMD:-cmd}

# Every install starts a new respawn loop and overwrites respawn.pid, so that
# file names only the newest one, and it survives reboots — by the time a
# removal runs the number in it can belong to something else entirely. So the
# loop is matched by its command line instead, which names it exactly: the
# loop runs as `sh -c` with the whole script as its argument, and that script
# contains this path. An older loop would otherwise start the daemon again
# after the module directory is gone, and the user would be left with a
# running helper they believe they removed.
pkill -f "$MOD/[r]espawn.pid" 2>/dev/null

p=$(pidof sugartoolboxd 2>/dev/null)
if [ -n "$p" ]; then
  kill $p 2>/dev/null
fi

# Hand the fan back rather than leaving it wherever the daemon last wrote it.
# The guard takes it on its next poll either way.
echo 0 >"$FAN_STATE" 2>/dev/null

# Bypass has no backstop. The fan has the thermal guard to take it over; once
# this module is gone nothing turns bypass off when the charger goes away, and
# the driver keeps the value across the removal. Leaving it on would strand
# the device with no power path until the next reboot.
echo 0 >"$BYPASS_ROOT/bypass_mode" 2>/dev/null
echo 100 >"$BYPASS_ROOT/max_capacity" 2>/dev/null

# Remove the guard's mode restore target before lifting the caps. Its own boot
# baseline remains untouched and becomes the fallback again.
rm -f "$STATE_DIR/cpufreq.restore"

for p in "$CPUFREQ_ROOT"/policy*; do
  [ -f "$p/cpuinfo_max_freq" ] || continue
  read -r hi <"$p/cpuinfo_max_freq" 2>/dev/null || continue
  echo "$hi" >"$p/scaling_max_freq" 2>/dev/null
done
echo 1050000000 >"$GPU_ROOT/devfreq/max_freq" 2>/dev/null

restore_kernel_default() {
  [ -f "$1" ] || return 0
  printf '%s\n' "$2" >"$1" 2>/dev/null
}

restore_kernel_default "$WALT_ROOT/sched_fmax_cap" "1804800 2707200 2707200 2147483647"
restore_kernel_default "$WALT_ROOT/sched_max_freq_partial_halt" "1190400"
restore_kernel_default "$WALT_ROOT/sched_ravg_window_nr_ticks" "4"
restore_kernel_default "$WALT_ROOT/sched_min_task_util_for_uclamp" "51"
restore_kernel_default "$WALT_ROOT/sched_busy_hysteresis_enable_cpus" "0"
# Raise upmigrate before downmigrate so WALT never sees upmigrate below downmigrate.
restore_kernel_default "$WALT_ROOT/sched_upmigrate" "95 95 95"
restore_kernel_default "$WALT_ROOT/sched_downmigrate" "85 85 85"
restore_kernel_default "$WALT_ROOT/sched_group_upmigrate" "90"
restore_kernel_default "$WALT_ROOT/sched_group_downmigrate" "80"
restore_kernel_default "$WALT_ROOT/input_boost/input_boost_freq" "1248000 0 0 0 0 0 0 0"
restore_kernel_default "$WALT_ROOT/input_boost/input_boost_ms" "100"
restore_kernel_default "$CPUCTL_ROOT/top-app/cpu.uclamp.min" "0"
restore_kernel_default "$CPUCTL_ROOT/top-app/cpu.uclamp.latency_sensitive" "0"
restore_kernel_default "$CPUCTL_ROOT/background/cpu.uclamp.max" "max"
restore_kernel_default "$CPUCTL_ROOT/system-background/cpu.uclamp.max" "max"
# Raise max_cpus before setting min_cpus so min_cpus never exceeds max_cpus.
restore_kernel_default "$CPU_ROOT/cpu7/core_ctl/max_cpus" "1"
restore_kernel_default "$CPU_ROOT/cpu7/core_ctl/min_cpus" "0"
restore_kernel_default "$CPU_ROOT/cpu7/core_ctl/not_preferred" "1"
restore_kernel_default "$CPU_ROOT/cpu7/core_ctl/busy_up_thres" "60"
restore_kernel_default "$CPU_ROOT/cpu7/core_ctl/busy_down_thres" "30"
restore_kernel_default "$CPU_ROOT/cpu5/core_ctl/busy_up_thres" "60 60"
restore_kernel_default "$CPU_ROOT/cpu5/core_ctl/busy_down_thres" "30 30"
restore_kernel_default "$BUS_DCVS_ROOT/DDR/24091000.qcom,bwmon-ddr/max_freq" "2736000"
restore_kernel_default "$BUS_DCVS_ROOT/LLCC/240b7400.qcom,bwmon-llcc/max_freq" "806000"
restore_kernel_default "$GPU_ROOT/idle_timer" "80"

# Quiet mode turns Android power save on, and that is a system setting rather
# than a node we own. Leaving it on would mean removal is not a complete undo:
# the device would stay in power save until a reboot or another privileged
# change, with nothing left to turn it off.
timeout 5 "$POWER_SAVE_CMD" power set-mode 0 >/dev/null 2>&1

# The display override is runtime state, but it otherwise survives removal
# until reboot. Reset it so removing the module restores both panels now.
timeout 5 "$DISPLAY_STATE_CMD" device_state state reset >/dev/null 2>&1

# Give the controller's own mouse interface back to the system. service.sh
# says why this module disables it. Magisk also runs this script early in the
# next boot for a removed module, before the input service exists: then this
# fails at once and does nothing, and the interface is enabled regardless,
# because its disabled state lasts only as long as that service does.
MOUSE_INTERFACE_JAR=${MOUSE_INTERFACE_JAR:-$MOD/mouse-interface.jar}
if [ -f "$MOUSE_INTERFACE_JAR" ]; then
  timeout 10 env CLASSPATH="$MOUSE_INTERFACE_JAR" app_process /system/bin MouseInterface enable >/dev/null 2>&1
fi

# Return the app's overlay operation to Android's default so removal also
# undoes the permission grant made through the helper.
timeout 5 "$APPOPS_CMD" appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW default >/dev/null 2>&1

# Saved settings live outside the module directory, so they survive the
# removal and would resurrect the old state on a reinstall.
rm -f "$STATE_DIR/power.conf" "$STATE_DIR/perf.conf" "$STATE_DIR/light.conf" "$STATE_DIR/pad.conf" \
    "$STATE_DIR/keymap.conf"

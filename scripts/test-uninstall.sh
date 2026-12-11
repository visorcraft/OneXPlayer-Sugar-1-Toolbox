#!/usr/bin/env bash
# Removing the module has to undo the power, display and overlay state, not just the fan.
#
# Bypass has no backstop: once the helper is gone nothing turns it off when
# the charger goes away, and the driver keeps the value across the module
# being removed. Leaving it on strands the device with no power path. The
# saved power.conf lives outside the module directory, so it survives too and
# would resurrect bypass on a reinstall.
#
# Runs the real uninstall.sh against a fake sysfs root and state directory.
set -u

here=$(cd "$(dirname "$0")" && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT

mkdir -p "$root/bypass" "$root/state" "$root/hwmon" \
    "$root/cpufreq/policy0" "$root/cpufreq/policy7" "$root/gpu/devfreq" \
    "$root/walt/input_boost" \
    "$root/cpuctl/top-app" "$root/cpuctl/background" "$root/cpuctl/system-background" \
    "$root/cpu/cpu5/core_ctl" "$root/cpu/cpu7/core_ctl" \
    "$root/bus_dcvs/DDR/24091000.qcom,bwmon-ddr" \
    "$root/bus_dcvs/LLCC/240b7400.qcom,bwmon-llcc"
echo 1 >"$root/bypass/bypass_mode"
echo 80 >"$root/bypass/max_capacity"
echo 55 >"$root/hwmon/fan1_state"
printf 'bypass=1\nmax_capacity=80\n' >"$root/state/power.conf"
printf 'mode=quiet\n' >"$root/state/perf.conf"
printf 'on=1\nbrightness=3\nmodel=254\nr=64\ng=128\nb=255\n' >"$root/state/light.conf"
printf 'abxy_style=1\nl1l2_swap=1\nlocked_mask=17\ndeadzone=5000\ncal_scale=1,1,1,1\ncal_offset=0,0,0,0\nrapid_fire_mask=6\nrapid_fire_hz=10\nmouse_mode=1\n' >"$root/state/pad.conf"
printf 'btn_a=touch:1:540:620\nbtn_b=key:28\n' >"$root/state/keymap.conf"
printf 'policy0=1246080\npolicy7=1816320\ngpu=422000000\n' >"$root/state/cpufreq.restore"
printf '556800\n' >"$root/cpufreq/policy0/scaling_min_freq"
printf '1246080\n' >"$root/cpufreq/policy0/scaling_max_freq"
printf '2265600\n' >"$root/cpufreq/policy0/cpuinfo_max_freq"
printf '672000\n' >"$root/cpufreq/policy7/scaling_min_freq"
printf '1816320\n' >"$root/cpufreq/policy7/scaling_max_freq"
printf '3302400\n' >"$root/cpufreq/policy7/cpuinfo_max_freq"
printf '422000000\n' >"$root/gpu/devfreq/max_freq"
printf '2147483647 2147483647 2147483647 2147483647\n' >"$root/walt/sched_fmax_cap"
printf '2147483647\n' >"$root/walt/sched_max_freq_partial_halt"
printf '2\n' >"$root/walt/sched_ravg_window_nr_ticks"
printf '0\n' >"$root/walt/sched_min_task_util_for_uclamp"
printf '255\n' >"$root/walt/sched_busy_hysteresis_enable_cpus"
printf '75 75 75\n' >"$root/walt/sched_downmigrate"
printf '85 85 85\n' >"$root/walt/sched_upmigrate"
printf '75\n' >"$root/walt/sched_group_downmigrate"
printf '85\n' >"$root/walt/sched_group_upmigrate"
printf '0 0 0 0 0 0 0 0\n' >"$root/walt/input_boost/input_boost_freq"
printf '0\n' >"$root/walt/input_boost/input_boost_ms"
printf '10\n' >"$root/cpuctl/top-app/cpu.uclamp.min"
printf '1\n' >"$root/cpuctl/top-app/cpu.uclamp.latency_sensitive"
printf '40\n' >"$root/cpuctl/background/cpu.uclamp.max"
printf '40\n' >"$root/cpuctl/system-background/cpu.uclamp.max"
printf '0\n' >"$root/cpu/cpu7/core_ctl/max_cpus"
printf '1\n' >"$root/cpu/cpu7/core_ctl/min_cpus"
printf '0\n' >"$root/cpu/cpu7/core_ctl/not_preferred"
printf '85\n' >"$root/cpu/cpu7/core_ctl/busy_up_thres"
printf '50\n' >"$root/cpu/cpu7/core_ctl/busy_down_thres"
printf '80 80\n' >"$root/cpu/cpu5/core_ctl/busy_up_thres"
printf '45 45\n' >"$root/cpu/cpu5/core_ctl/busy_down_thres"
printf '4224000\n' >"$root/bus_dcvs/DDR/24091000.qcom,bwmon-ddr/max_freq"
printf '1066000\n' >"$root/bus_dcvs/LLCC/240b7400.qcom,bwmon-llcc/max_freq"
printf '50\n' >"$root/gpu/idle_timer"

# A stub standing in for the system commands, so the power-save, display-state
# and overlay resets can be checked rather than assumed. It records its
# arguments and exits 0.
cat >"$root/fake-cmd" <<'STUB'
#!/bin/sh
printf '%s\n' "$*" >>"$RECORD"
exit 0
STUB
chmod +x "$root/fake-cmd"

mkdir -p "$root/bin"
cat >"$root/bin/timeout" <<'STUB'
#!/bin/sh
printf '%s\n' "$*" >>"$TIMEOUT_RECORD"
shift
"$@"
STUB
chmod +x "$root/bin/timeout"

# A stub standing in for app_process, so giving the controller's own mouse
# interface back to the system can be checked rather than assumed.
mkdir -p "$root/mod"
: >"$root/mod/mouse-interface.jar"
cat >"$root/bin/app_process" <<'STUB'
#!/bin/sh
printf '%s\n' "$*" >>"$RECORD"
exit 0
STUB
chmod +x "$root/bin/app_process"

PATH="$root/bin:$PATH" TIMEOUT_RECORD="$root/timeout-calls" \
    RECORD="$root/power-save-calls" POWER_SAVE_CMD="$root/fake-cmd" DISPLAY_STATE_CMD="$root/fake-cmd" \
    APPOPS_CMD="$root/fake-cmd" \
    MOD="$root/mod" \
    BYPASS_ROOT="$root/bypass" STATE_DIR="$root/state" FAN_STATE="$root/hwmon/fan1_state" \
    CPUFREQ_ROOT="$root/cpufreq" GPU_ROOT="$root/gpu" \
    WALT_ROOT="$root/walt" CPUCTL_ROOT="$root/cpuctl" \
    CPU_ROOT="$root/cpu" BUS_DCVS_ROOT="$root/bus_dcvs" \
    sh "$here/../module/uninstall.sh"

fails=0
check() {
    local label=$1 got=$2 want=$3
    if [ "$got" != "$want" ]; then
        printf 'FAIL %s: got %s, wanted %s\n' "$label" "$got" "$want"
        fails=$((fails + 1))
    fi
}

check "bypass_mode" "$(cat "$root/bypass/bypass_mode")" "0"
check "max_capacity" "$(cat "$root/bypass/max_capacity")" "100"
check "fan1_state" "$(cat "$root/hwmon/fan1_state")" "0"
check "policy0 cap lifted" "$(cat "$root/cpufreq/policy0/scaling_max_freq")" "2265600"
check "policy7 cap lifted" "$(cat "$root/cpufreq/policy7/scaling_max_freq")" "3302400"
check "GPU cap lifted" "$(cat "$root/gpu/devfreq/max_freq")" "1050000000"
check "WALT sched_fmax_cap restored" "$(cat "$root/walt/sched_fmax_cap")" \
    "1804800 2707200 2707200 2147483647"
check "WALT partial halt restored" "$(cat "$root/walt/sched_max_freq_partial_halt")" "1190400"
check "WALT ravg window restored" "$(cat "$root/walt/sched_ravg_window_nr_ticks")" "4"
check "WALT uclamp task utilization restored" "$(cat "$root/walt/sched_min_task_util_for_uclamp")" "51"
check "WALT busy hysteresis restored" "$(cat "$root/walt/sched_busy_hysteresis_enable_cpus")" "0"
check "WALT downmigrate restored" "$(cat "$root/walt/sched_downmigrate")" "85 85 85"
check "WALT upmigrate restored" "$(cat "$root/walt/sched_upmigrate")" "95 95 95"
check "WALT group downmigrate restored" "$(cat "$root/walt/sched_group_downmigrate")" "80"
check "WALT group upmigrate restored" "$(cat "$root/walt/sched_group_upmigrate")" "90"
check "WALT input boost freq restored" "$(cat "$root/walt/input_boost/input_boost_freq")" "1248000 0 0 0 0 0 0 0"
check "WALT input boost ms restored" "$(cat "$root/walt/input_boost/input_boost_ms")" "100"
check "top-app uclamp minimum restored" "$(cat "$root/cpuctl/top-app/cpu.uclamp.min")" "0"
check "top-app latency sensitivity restored" "$(cat "$root/cpuctl/top-app/cpu.uclamp.latency_sensitive")" "0"
check "background uclamp max restored" "$(cat "$root/cpuctl/background/cpu.uclamp.max")" "max"
check "system-background uclamp max restored" "$(cat "$root/cpuctl/system-background/cpu.uclamp.max")" "max"
check "cpu7 core_ctl max_cpus restored" "$(cat "$root/cpu/cpu7/core_ctl/max_cpus")" "1"
check "cpu7 core_ctl min_cpus restored" "$(cat "$root/cpu/cpu7/core_ctl/min_cpus")" "0"
check "cpu7 core_ctl preference restored" "$(cat "$root/cpu/cpu7/core_ctl/not_preferred")" "1"
check "cpu7 core_ctl busy_up restored" "$(cat "$root/cpu/cpu7/core_ctl/busy_up_thres")" "60"
check "cpu7 core_ctl busy_down restored" "$(cat "$root/cpu/cpu7/core_ctl/busy_down_thres")" "30"
check "cpu5 core_ctl busy_up restored" "$(cat "$root/cpu/cpu5/core_ctl/busy_up_thres")" "60 60"
check "cpu5 core_ctl busy_down restored" "$(cat "$root/cpu/cpu5/core_ctl/busy_down_thres")" "30 30"
check "DDR bwmon maximum restored" "$(cat "$root/bus_dcvs/DDR/24091000.qcom,bwmon-ddr/max_freq")" "2736000"
check "LLCC bwmon maximum restored" "$(cat "$root/bus_dcvs/LLCC/240b7400.qcom,bwmon-llcc/max_freq")" "806000"
check "GPU idle_timer restored" "$(cat "$root/gpu/idle_timer")" "80"
# The order is the teardown's: power save, the display state, the controller's
# mouse interface, then the overlay permission.
check "power save, display state, the mouse interface and the overlay permission are all reset" \
    "$(cat "$root/power-save-calls" 2>/dev/null)" "power set-mode 0
device_state state reset
/system/bin MouseInterface enable
appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW default"
check "all Android service waits are bounded" "$(cat "$root/timeout-calls" 2>/dev/null)" \
    "5 $root/fake-cmd power set-mode 0
5 $root/fake-cmd device_state state reset
10 env CLASSPATH=$root/mod/mouse-interface.jar app_process /system/bin MouseInterface enable
5 $root/fake-cmd appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW default"
check "overlay reset is bounded with timeout 5" \
    "$(grep 'SYSTEM_ALERT_WINDOW' "$root/timeout-calls" 2>/dev/null)" \
    "5 $root/fake-cmd appops set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW default"

mkdir -p "$root/hwmon class/hwmon0" "$root/hwmon class/hwmon3"
printf 'AC0\n' >"$root/hwmon class/hwmon0/name"
printf 'pwmfan\n' >"$root/hwmon class/hwmon3/name"
printf '55\n' >"$root/hwmon class/hwmon0/fan1_state"
printf '55\n' >"$root/hwmon class/hwmon3/fan1_state"
printf '2000\n' >"$root/hwmon class/hwmon3/fan1_input"
(
    unset FAN_STATE
    PATH="$root/bin:$PATH" TIMEOUT_RECORD="$root/timeout-calls-dynamic" \
        RECORD="$root/power-save-calls-dynamic" POWER_SAVE_CMD="$root/fake-cmd" \
        DISPLAY_STATE_CMD="$root/fake-cmd" APPOPS_CMD="$root/fake-cmd" \
        MOD="$root/mod" BYPASS_ROOT="$root/bypass" STATE_DIR="$root/state" \
        HWMON_ROOT="$root/hwmon class" CPUFREQ_ROOT="$root/cpufreq" GPU_ROOT="$root/gpu" \
        WALT_ROOT="$root/walt" CPUCTL_ROOT="$root/cpuctl" \
        CPU_ROOT="$root/cpu" BUS_DCVS_ROOT="$root/bus_dcvs" \
        sh "$here/../module/uninstall.sh"
)
check "dynamic hwmon resolution resets pwmfan at hwmon3" \
    "$(cat "$root/hwmon class/hwmon3/fan1_state")" "0"
check "dynamic hwmon resolution leaves AC0 alone" \
    "$(cat "$root/hwmon class/hwmon0/fan1_state")" "55"

# uninstall.sh receives no guard-directory path and never opens the guard's
# baseline. It removes only the restore target under STATE_DIR, so comparing a
# separate guard file here would not exercise teardown.

for survived in power.conf perf.conf light.conf pad.conf keymap.conf cpufreq.restore; do
    if [ -e "$root/state/$survived" ]; then
        printf 'FAIL %s survived the removal\n' "$survived"
        fails=$((fails + 1))
    fi
done

# respawn.pid survives reboots, so the number in it can name an unrelated
# process by the time a removal runs. Signalling it is not a way to stop the
# respawn loop: pkill matches the loop by its command line, which is what the
# teardown below relies on. This process stands in for the unrelated one.
sleep 300 &
victim=$!
mkdir -p "$root/mod"
echo "$victim" >"$root/mod/respawn.pid"

MOD="$root/mod" PATH="$root/bin:$PATH" TIMEOUT_RECORD="$root/timeout-calls-2" \
    RECORD="$root/power-save-calls-2" POWER_SAVE_CMD="$root/fake-cmd" \
    DISPLAY_STATE_CMD="$root/fake-cmd" APPOPS_CMD="$root/fake-cmd" \
    BYPASS_ROOT="$root/bypass" STATE_DIR="$root/state" FAN_STATE="$root/hwmon/fan1_state" \
    CPUFREQ_ROOT="$root/cpufreq" GPU_ROOT="$root/gpu" \
    WALT_ROOT="$root/walt" CPUCTL_ROOT="$root/cpuctl" \
    CPU_ROOT="$root/cpu" BUS_DCVS_ROOT="$root/bus_dcvs" \
    sh "$here/../module/uninstall.sh"

if ! kill -0 "$victim" 2>/dev/null; then
    printf 'FAIL uninstall signalled a pid read from respawn.pid\n'
    fails=$((fails + 1))
fi
kill "$victim" 2>/dev/null
wait "$victim" 2>/dev/null

# --help is the only documentation a person gets at the terminal, and it is
# built from a line range in the script's own header.
if ! sh "$here/install-toolbox-helper.sh" --help 2>/dev/null | grep -q -- '--remove'; then
    printf 'FAIL installer --help does not list --remove\n'
    fails=$((fails + 1))
fi

if [ "$fails" -eq 0 ]; then
    printf 'uninstall teardown: all checks passed\n'
else
    printf 'uninstall teardown: %d failure(s)\n' "$fails"
fi
exit "$fails"

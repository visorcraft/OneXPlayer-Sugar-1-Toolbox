#!/usr/bin/env bash
# Build and install the OneXPlayer Sugar 1 Toolbox root helper.
#
# The helper owns every privileged operation: it reads the curated thermal
# zones, writes the fan, drives the RGB lighting controller, and serves the
# app over a loopback socket. The app carries no SELinux rules and never
# touches sysfs.
#
# Removal runs module/uninstall.sh: it undoes the system state the helper
# changed and deletes the saved settings, but leaves /data/adb/sugar-toolbox and
# the app's helper.conf. Nothing is flashed or written under /vendor, so a bad
# install cannot stop the device booting. It never powers the device off; the
# thermal guard in onexplayer-sugar-1 keeps the 80 / 95 / 105 C ladder.
#
# Usage:
#   scripts/install-toolbox-helper.sh            build, install, start now
#   scripts/install-toolbox-helper.sh --check    report state, change nothing
#   scripts/install-toolbox-helper.sh --remove   stop it and uninstall

set -euo pipefail

mode=install
case "${1:-}" in
  --check) mode=check ;;
  --remove) mode=remove ;;
  -h|--help) sed -n '2,18p' "$0"; exit 0 ;;
  "") ;;
  *) echo "Unknown option: $1" >&2; exit 2 ;;
esac

ADB="${ADB:-$(command -v adb || true)}"
if [[ -z "${ADB}" && -x /usr/bin/adb ]]; then
  ADB=/usr/bin/adb
fi
if [[ -z "${ADB}" ]]; then
  echo "adb not found. Set ADB= or install platform-tools." >&2
  exit 1
fi

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mod=sugar-toolbox-helper
moddir=/data/adb/modules/${mod}
statedir=/data/adb/sugar-toolbox
NDK="${NDK:-${HOME}/Android/Sdk/ndk/29.0.14206865}"
builddir="${root}/build-android"

root_id="$("${ADB}" shell su -c id 2>/dev/null | tr -d '\r' || true)"
if [[ "${root_id}" != *"uid=0(root)"* ]]; then
  echo "Shell is not root. Grant com.android.shell in Magisk Superuser, then run this again." >&2
  exit 1
fi

report() {
  echo "--- ${mod} ---"
  "${ADB}" shell "su -c '
    if [ -d ${moddir} ]; then
      pid=\$(pidof sugartoolboxd 2>/dev/null)
      if [ -n \"\$pid\" ]; then echo \"daemon   running (pid \$pid)\"; else echo \"daemon   NOT running\"; fi
      if [ -f ${statedir}/helper.conf ]; then
        echo \"conf     port=\$(sed -n s/^port=//p ${statedir}/helper.conf) token=<hidden>\"
      else
        echo \"conf     not written yet\"
      fi
      fan_state=
      fan_input=
      for state in /sys/class/hwmon/hwmon*/fan1_state; do
        [ -f \"\$state\" ] || continue
        fan_dir=\${state%/fan1_state}
        [ \"\$(cat \"\$fan_dir/name\" 2>/dev/null)\" = pwmfan ] || continue
        fan_state=\$state
        fan_input=\$fan_dir/fan1_input
        break
      done
      echo \"fan      \$(cat \"\$fan_state\" 2>/dev/null)\"
      echo \"rpm      \$(cat \"\$fan_input\" 2>/dev/null)\"
      echo \"beat     \$(cat ${statedir}/heartbeat 2>/dev/null)\"
      echo \"log      \$(tail -n 1 ${statedir}/helper.log 2>/dev/null)\"
    else
      echo \"module   not installed\"
    fi
  '" 2>&1 | tr -d '\r'
}

case "${mode}" in
  check)
    report
    exit 0
    ;;
  remove)
    # The teardown lives in module/uninstall.sh so both removal paths undo the
    # same things. Deleting the directory without running it left bypass on
    # with nothing left to turn it off when the charger went away.
    "${ADB}" shell "su -c 'sh ${moddir}/uninstall.sh; rm -rf ${moddir}'" >/dev/null 2>&1 || true
    echo "Removed ${moddir}. The thermal guard takes the fan back on its next poll."
    # Say what the driver holds now rather than assume the teardown worked:
    # bypass with no watcher is the one state that can strand the device.
    echo -n "bypass   "
    "${ADB}" shell "su -c 'cat /sys/class/onexsugar/bypass/bypass_mode 2>/dev/null || echo unknown'" \
      2>/dev/null | tr -d '\r'
    exit 0
    ;;
esac

if [[ ! -f "${NDK}/build/cmake/android.toolchain.cmake" ]]; then
  echo "NDK toolchain not found at ${NDK}. Set NDK= to your NDK directory." >&2
  exit 1
fi

# The host suite is the only gate this install has: a build that compiles and
# is wrong would otherwise be pushed to the only unit there is. It needs a
# host compiler and cmake, which the NDK path does not, so a machine without
# them is told plainly that nothing was checked rather than being refused an
# install that has always worked there.
host_build="${root}/build/host-tests"
if command -v cmake >/dev/null 2>&1 && { command -v cc >/dev/null 2>&1 || command -v gcc >/dev/null 2>&1; }; then
  echo "Running the helper's host test suite..."
  if ! cmake -S "${root}/helper" -B "${host_build}" -DCMAKE_BUILD_TYPE=Debug >/dev/null; then
    echo "Host configure failed. Nothing was installed." >&2
    exit 1
  fi
  if ! cmake --build "${host_build}" -j4 >/dev/null; then
    echo "Host build failed. Nothing was installed." >&2
    exit 1
  fi
  if ! ctest --test-dir "${host_build}" --output-on-failure; then
    echo "Host test suite failed. Nothing was installed." >&2
    exit 1
  fi
else
  echo "WARNING: no host C compiler or cmake found." >&2
  echo "         The helper's test suite was NOT run, so this install is not" >&2
  echo "         gated on anything. Install a compiler and cmake to gate it." >&2
fi

echo "Building for arm64 with ${NDK}..."
cmake -S "${root}/helper" -B "${builddir}" \
  -DCMAKE_TOOLCHAIN_FILE="${NDK}/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-26 \
  -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "${builddir}" --target sugartoolboxd >/dev/null

bin="${builddir}/sugartoolboxd"
[[ -f "${bin}" ]] || { echo "Build produced no binary at ${bin}" >&2; exit 1; }

stage=/data/adb/sugar-toolbox-helper-stage

# Root creates the staging directory and every file in it. /data/local/tmp is
# writable by the shell user, so a binary pushed there could be swapped between
# the push and the copy root makes of it, and this module runs that binary as
# root on every boot.
"${ADB}" shell "su -c 'rm -rf ${stage} && mkdir -p ${stage} && chmod 700 ${stage}'"
"${ADB}" shell "su -c 'cat > ${stage}/sugartoolboxd'" < "${bin}"
for f in module.prop service.sh uninstall.sh sepolicy.rule mouse-interface.jar fusion-host.jar display-focus.jar; do
  "${ADB}" shell "su -c 'cat > ${stage}/${f}'" < "${root}/module/${f}"
done

# Prove the staged daemon is the binary that was built before root installs it.
want_bin="$(sha256sum "${bin}" | cut -d' ' -f1)"
got_bin="$("${ADB}" shell "su -c 'sha256sum ${stage}/sugartoolboxd'" | cut -d' ' -f1 | tr -d '\r')"
if [[ "${got_bin}" != "${want_bin}" ]]; then
  echo "The staged daemon does not match the binary that was built; not installing." >&2
  "${ADB}" shell "su -c 'rm -rf ${stage}'" >/dev/null 2>&1 || true
  exit 1
fi

"${ADB}" shell "su -c '
  # Stop the respawn loops as well as the daemon. Killing only the daemon
  # leaves every earlier loop alive to start it again, and each install adds
  # another one — they pile up and spam the log.
  # The bracket stops the pattern matching this very command line, which
  # contains the path: without it pkill kills the shell running it.
  pkill -f \"${moddir}/[r]espawn.pid\" 2>/dev/null
  p=\$(pidof sugartoolboxd 2>/dev/null)
  [ -n \"\$p\" ] && kill \$p 2>/dev/null
  rm -rf ${moddir} && mkdir -p ${moddir}
  cp ${stage}/sugartoolboxd ${moddir}/sugartoolboxd
  cp ${stage}/module.prop ${stage}/service.sh ${stage}/uninstall.sh ${stage}/sepolicy.rule ${stage}/mouse-interface.jar ${stage}/fusion-host.jar ${stage}/display-focus.jar ${moddir}/
  chmod 644 ${moddir}/module.prop ${moddir}/sepolicy.rule ${moddir}/fusion-host.jar ${moddir}/display-focus.jar
  chmod 755 ${moddir}/sugartoolboxd ${moddir}/service.sh ${moddir}/uninstall.sh
  rm -rf ${stage}
'" >/dev/null

# Start it now rather than waiting for a reboot, so the fan is under helper
# control the moment this returns. service.sh rather than the bare binary, so
# the respawn loop and the magiskpolicy fallback are live immediately too.
"${ADB}" shell "su -c 'setsid ${moddir}/service.sh </dev/null >/dev/null 2>&1 &'" >/dev/null 2>&1 || true
sleep 3

report
cat <<EOF

Installed ${moddir} and started it.

It survives reboot on its own. The thermal guard yields the fan to it while
its heartbeat advances, and takes the fan back within about five seconds if it
ever stops.

Check on it any time with:
  scripts/install-toolbox-helper.sh --check
EOF

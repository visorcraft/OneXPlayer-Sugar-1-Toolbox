#!/system/bin/sh
# Magisk late_start: every sysfs node exists by now, and a reboot is a long
# way behind us.
MOD=/data/adb/modules/sugar-toolbox-helper
DAEMON=$MOD/sugartoolboxd

# Magisk did not pick up sepolicy.rule on this device when the Sugar Console
# SELinux module was installed, so apply the same statements live. Without
# them the helper cannot hand its port and token to the app, and the failure
# is silent: the app just reports the helper unreachable.
magiskpolicy --live \
  'allow magisk app_data_file dir { search write add_name }' \
  'allow magisk app_data_file file { create write open getattr setattr }' \
  2>/dev/null

# Supervised. The spec requires the fan loop to survive the app being swiped
# away, and a daemon that dies must not leave the fan with no owner until the
# next reboot. The daemon takes its own flock and exits 0 if another instance
# already holds it, so respawning cannot produce two daemons on the fan node.
#
# The loop records its pid so uninstall.sh can stop it; killing only the daemon
# would just have the loop start it again.
setsid /system/bin/sh -c "
  echo \$\$ > $MOD/respawn.pid
  while :; do
    $DAEMON </dev/null >/dev/null 2>&1
    sleep 5
  done
" </dev/null >/dev/null 2>&1 &

# Android draws a mouse cursor exactly while some mouse input device is
# enabled, and it keeps the cursor on screen after a mouse is removed as long
# as another is still there. The gamepad hardware presents its own mouse
# interface; nothing drives it while the controller is in gamepad mode, but
# Android registers it as a mouse all the same. Left enabled it holds the
# cursor on screen after mouse mode is switched off. Disabling it leaves the
# helper's virtual mouse as the only mouse, so the cursor exists exactly while
# mouse mode is on. Nothing here persists it: the interface is enabled again
# by the next boot, by a removal, or if the input service restarts.
#
# The input service is not up this early in boot, so this waits for it. Each
# attempt is bounded, and so is the wait.
(
  tries=0
  while [ "$tries" -lt 60 ]; do
    if CLASSPATH=$MOD/mouse-interface.jar app_process /system/bin MouseInterface disable >/dev/null 2>&1; then
      break
    fi
    tries=$((tries + 1))
    sleep 2
  done
) </dev/null >/dev/null 2>&1 &

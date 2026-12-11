cmake_minimum_required(VERSION 3.16)
project(sugartoolbox C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra)

# Host tests. These cover the pure decision logic and the sysfs-shaped I/O
# against temporary directories, so they run without a device. The Android
# binary target is added to this file when cross-compiling with the NDK.
enable_testing()

# Several test binaries and the daemon link pthreads, so the target has to
# exist before the first of them is declared.
find_package(Threads REQUIRED)

add_executable(fan_policy_test test/test_fan_policy.c src/fan_policy.c)
add_test(NAME fan_policy COMMAND fan_policy_test)

add_executable(thermal_test test/test_thermal.c test/test_util.c src/thermal.c)
add_test(NAME thermal COMMAND thermal_test)

add_executable(fan_test test/test_fan.c test/test_util.c src/fan.c)
add_test(NAME fan COMMAND fan_test)

add_executable(protocol_test test/test_protocol.c src/protocol.c src/fan_policy.c src/perf_policy.c src/display_policy.c src/pad_policy.c src/keymap_policy.c)
add_test(NAME protocol COMMAND protocol_test)

add_executable(config_test test/test_config.c src/config.c src/fan_policy.c)
target_link_libraries(config_test PRIVATE Threads::Threads)
add_test(NAME config COMMAND config_test)

add_executable(logfile_test test/test_logfile.c src/logfile.c)
add_test(NAME logfile COMMAND logfile_test)

# The daemon. Built for the host by default so a plain gcc build still proves
# it compiles; the installer points CMake at the NDK toolchain file to produce
# the aarch64 binary that ships in the Magisk module.
add_executable(sugartoolboxd
    src/main.c
    src/config.c
    src/command.c
    src/display.c
    src/display_policy.c
    src/fan.c
    src/fan_policy.c
    src/fusion.c
    src/fusion_policy.c
    src/light.c
    src/light_config.c
    src/light_policy.c
    src/logfile.c
    src/overlay.c
    src/overlay_policy.c
    src/keymap_config.c
    src/keymap_policy.c
    src/pad.c
    src/pad_config.c
    src/pad_policy.c
    src/perf.c
    src/perf_config.c
    src/perf_policy.c
    src/power.c
    src/power_config.c
    src/power_policy.c
    src/protocol.c
    src/thermal.c
    src/touch.c)
target_link_libraries(sugartoolboxd PRIVATE Threads::Threads)

add_executable(perf_policy_test test/test_perf_policy.c src/perf_policy.c)
add_test(NAME perf_policy COMMAND perf_policy_test)

add_executable(power_policy_test test/test_power_policy.c src/power_policy.c)
add_test(NAME power_policy COMMAND power_policy_test)

add_executable(pad_policy_test test/test_pad_policy.c src/pad_policy.c)
add_test(NAME pad_policy COMMAND pad_policy_test)

add_executable(keymap_policy_test test/test_keymap_policy.c src/keymap_policy.c src/pad_policy.c)
add_test(NAME keymap_policy COMMAND keymap_policy_test)

add_executable(display_policy_test test/test_display_policy.c src/display_policy.c)
add_test(NAME display_policy COMMAND display_policy_test)

add_executable(fusion_policy_test test/test_fusion_policy.c src/fusion_policy.c)
add_test(NAME fusion_policy COMMAND fusion_policy_test)

add_executable(command_test test/test_command.c src/command.c)
add_test(NAME command COMMAND command_test)

add_executable(overlay_policy_test test/test_overlay_policy.c src/overlay_policy.c)
add_test(NAME overlay_policy COMMAND overlay_policy_test)

add_executable(display_test test/test_display.c src/display.c src/command.c)
add_test(NAME display COMMAND display_test)

add_executable(overlay_test test/test_overlay.c src/overlay.c src/overlay_policy.c)
add_test(NAME overlay COMMAND overlay_test)

add_executable(perf_test test/test_perf.c test/test_util.c src/perf.c)
add_test(NAME perf COMMAND perf_test)

add_executable(power_test test/test_power.c test/test_util.c src/power.c)
add_test(NAME power COMMAND power_test)

add_executable(pad_test test/test_pad.c test/test_util.c src/pad.c)
target_link_options(pad_test PRIVATE -Wl,--wrap=open -Wl,--wrap=ioctl -Wl,--wrap=nanosleep)
add_test(NAME pad COMMAND pad_test)

add_executable(touch_test test/test_touch.c src/touch.c)
target_link_options(touch_test PRIVATE -Wl,--wrap=ioctl)
add_test(NAME touch COMMAND touch_test)

add_executable(perf_config_test test/test_perf_config.c src/perf_config.c src/perf_policy.c)
target_link_libraries(perf_config_test PRIVATE Threads::Threads)
add_test(NAME perf_config COMMAND perf_config_test)

add_executable(power_config_test test/test_power_config.c src/power_config.c src/power_policy.c)
target_link_libraries(power_config_test PRIVATE Threads::Threads)
add_test(NAME power_config COMMAND power_config_test)

add_executable(pad_config_test test/test_pad_config.c src/pad_config.c src/pad_policy.c)
target_link_libraries(pad_config_test PRIVATE Threads::Threads)
add_test(NAME pad_config COMMAND pad_config_test)

add_executable(keymap_config_test test/test_keymap_config.c src/keymap_config.c src/keymap_policy.c src/pad_policy.c)
target_link_libraries(keymap_config_test PRIVATE Threads::Threads)
add_test(NAME keymap_config COMMAND keymap_config_test)

add_executable(light_policy_test test/test_light_policy.c src/light_policy.c)
add_test(NAME light_policy COMMAND light_policy_test)

add_executable(light_test test/test_light.c test/test_util.c src/light.c)
add_test(NAME light COMMAND light_test)

add_executable(light_config_test test/test_light_config.c src/light_config.c src/light_policy.c)
target_link_libraries(light_config_test PRIVATE Threads::Threads)
add_test(NAME light_config COMMAND light_config_test)

# The daemon end to end: the real sources, with their path constants pointed
# at a fake tree, driven over the socket, through fake gamepad, display and
# appops commands. This is the only check that reaches main.c's static
# lighting and gamepad loops and its display and overlay command handlers.
# It needs a host C compiler and Python 3, and builds its own scratch daemon
# and write-delay shim beside itself; the artefacts are gitignored.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME daemon_harness
             COMMAND ${Python3_EXECUTABLE}
                     ${CMAKE_CURRENT_SOURCE_DIR}/test/daemon-harness/run.py)
endif()

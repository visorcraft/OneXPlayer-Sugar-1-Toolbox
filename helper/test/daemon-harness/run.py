#!/usr/bin/env python3
"""Runs the real daemon on this host against fake device trees and checks the
lighting, display, overlay and gamepad paths end to end: what they write or execute,
controller I/O, what they persist, what they reply, exclusive grabs, and
recovery after controller loss. The gamepad scenarios also follow key mapping,
frame by frame: the virtual devices a mapping needs and when they exist, and
what rapid fire sends.

The daemon binary is built by build.py from the repo's sources with its path
constants pointed at a fresh directory per scenario. A shim loaded into it
provides device ioctls, rewrites /dev/input opens, shortens gamepad recovery
sleeps, and makes each 64-byte lighting frame cost FRAME_MS milliseconds so
connection threads really overlap. No real /sys or /data path is reachable.
"""
import os
import pathlib
import socket
import struct
import subprocess
import sys
import threading
import time

HERE = pathlib.Path(__file__).resolve().parent
RUNS = HERE / "runs"
FRAME_MS = 2  # what one frame costs to write, as on the device

checks = 0
failures = 0
FRAME_MS_RUN = FRAME_MS


def check(label, cond, detail=""):
    global checks, failures
    checks += 1
    if cond:
        print(f"  PASS  {label}")
    else:
        failures += 1
        print(f"  FAIL  {label}" + (f"   [got: {detail}]" if detail != "" else ""))


# --- what the frames must look like, written out by hand from the spec ---

def switch_frame(on, brightness):
    f = bytearray(64)
    f[0:4] = b"\xb8\x3f\x01\xfd"
    f[4], f[5], f[6] = on, 0x05, brightness
    f[8] = f[9] = 0xFD
    f[62:64] = b"\x3f\xb8"
    return bytes(f)


def mode_frame(model, rgb=(0, 0, 0)):
    f = bytearray(64)
    f[0:4] = b"\xb8\x3f\x01" + bytes([model])
    f[8] = f[9] = model
    if model == 0xFE:
        f[12:15] = bytes(rgb)
    f[62:64] = b"\x3f\xb8"
    return bytes(f)


def well_formed(f):
    return (len(f) == 64 and f[0] == 0xB8 and f[1] == 0x3F and f[2] == 0x01
            and f[8] == f[3] and f[9] == f[3] and f[62] == 0x3F and f[63] == 0xB8)


def kind(f):
    return "S" if f[3] == 0xFD else "M"


# --- fake tree ---

def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def base_tree(root):
    s = root / "sys"
    write(s / "class/thermal/thermal_zone0/type", "cpuss-0\n")
    write(s / "class/thermal/thermal_zone0/temp", "45000\n")
    write(s / "class/hwmon/hwmon0/name", "pwmfan\n")
    write(s / "class/hwmon/hwmon0/fan1_state", "0\n")
    write(s / "class/hwmon/hwmon0/fan1_input", "2000\n")
    write(s / "class/onexsugar/bypass/bypass_mode", "0\n")
    write(s / "class/onexsugar/bypass/max_capacity", "100\n")
    (s / "class/power_supply").mkdir(parents=True)
    for p, hi in ((0, 2265600), (7, 3302400)):
        d = s / f"devices/system/cpu/cpufreq/policy{p}"
        write(d / "scaling_max_freq", f"{hi}\n")
        write(d / "scaling_min_freq", "556800\n")
        write(d / "cpuinfo_min_freq", "364800\n")
        write(d / "cpuinfo_max_freq", f"{hi}\n")
    write(s / "class/kgsl/kgsl-3d0/devfreq/max_freq", "1050000000\n")
    write(s / "class/kgsl/kgsl-3d0/devfreq/available_frequencies",
          "231000000 366000000 422000000 680000000 1050000000\n")
    # No lighting controller yet: an empty hidraw class.
    (s / "class/hidraw").mkdir(parents=True)
    (root / "dev").mkdir(parents=True)
    # /data/adb exists before the daemon starts on the device; the daemon
    # itself creates only the last directory.
    (root / "data").mkdir(parents=True)
    b = root / "bin"
    b.mkdir(parents=True)
    cmd = b / "cmd"
    cmd.write_text(f"""#!/bin/sh
if [ "$1" = appops ]; then
  shift
  printf '%s\\n' "$*" >>'{root / "appops-calls"}'
  [ ! -e '{root / "appops-fails"}' ] || exit 1
  if [ "$1" = set ] && [ "$2" = com.visorcraft.sugar1toolbox ] && \\
     [ "$3" = SYSTEM_ALERT_WINDOW ] && [ "$4" = allow ]; then
    count=0
    [ ! -e '{root / "appops-set-count"}' ] || count=$(cat '{root / "appops-set-count"}')
    count=$((count + 1))
    printf '%s\\n' "$count" >'{root / "appops-set-count"}'
    if [ ! -e '{root / "appops-inert"}' ]; then
      if [ "$count" -gt 1 ]; then
        printf 'allow; time=1s ago\\n' >'{root / "overlay-mode"}'
      else
        printf 'allow\\n' >'{root / "overlay-mode"}'
      fi
    fi
    exit 0
  fi
  if [ "$1" = get ] && [ "$2" = com.visorcraft.sugar1toolbox ] && \\
     [ "$3" = SYSTEM_ALERT_WINDOW ]; then
    printf 'SYSTEM_ALERT_WINDOW: '
    cat '{root / "overlay-mode"}'
    exit $?
  fi
  exit 2
fi
if [ "$1" = device_state ] && [ "$2" = print-state ]; then
  [ ! -e '{root / "cmd-fails"}' ] || exit 1
  cat '{root / "display-state"}'
  exit $?
fi
printf '%s\\n' "$*" >>'{root / "cmd-calls"}'
[ ! -e '{root / "cmd-fails"}' ] || exit 1
if [ "$1" = power ] && [ "$2" = set-mode ] && [ -e '{root / "cmd-slow"}' ]; then
  sleep 0.9
fi
if [ "$1" = device_state ] && [ "$2" = state ]; then
  if [ "$3" = reset ]; then
    printf '0\\n' >'{root / "display-state"}'
  else
    printf '%s\\n' "$3" >'{root / "display-state"}'
  fi
fi
exit 0
""")
    cmd.chmod(0o755)
    write(root / "display-state", "0\n")

    write(root / "overlay-mode", "default\n")


def make_controller(root):
    """Four interfaces, as on the device: /input2 is hidraw2."""
    for i in range(4):
        d = root / f"sys/class/hidraw/hidraw{i}/device"
        write(d / "uevent",
              "DRIVER=hid-generic\nHID_ID=0003:00001A86:0000FE00\n"
              f"HID_PHYS=usb-0001:01:00.0-2/input{i}\n")
    for i in range(4):
        (root / f"dev/hidraw{i}").write_bytes(b"")


EVENT_FORMAT = "@qqHHi"
EVENT_SIZE = struct.calcsize(EVENT_FORMAT)
EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
SYN_REPORT = 0
BTN_A, BTN_B, BTN_X, BTN_Y = 0x130, 0x131, 0x133, 0x134
BTN_TL, BTN_TR = 0x136, 0x137
BTN_SELECT, BTN_START, BTN_MODE = 0x13A, 0x13B, 0x13C
BTN_THUMBL, BTN_THUMBR = 0x13D, 0x13E
BTN_TOUCH = 0x14A
KEY_ENTER = 28
KEY_A = 30
ABS_MT_SLOT = 47
ABS_MT_POSITION_X = 53
ABS_MT_POSITION_Y = 54
ABS_MT_TRACKING_ID = 57
ABS_MT_PRESSURE = 58
PAD_BUTTONS = [BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR,
               BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR]
EV_REL = 2
ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ = 0, 1, 2, 3, 4, 5
ABS_HAT0X, ABS_HAT0Y = 0x10, 0x11
REL_X, REL_Y, REL_HWHEEL, REL_WHEEL = 0, 1, 6, 8
BTN_LEFT, BTN_RIGHT = 0x110, 0x111
PAD_NAME = "Sugar Toolbox Gamepad"
MOUSE_NAME = "Sugar Toolbox Mouse"
KEYBOARD_NAME = "Sugar Toolbox Keyboard"
TOUCH1_NAME = "hyn_ts"
TOUCH2_NAME = "hyn_ts2"


def make_pad(root):
    write(root / "sys/class/input/event7/device/name", "Microsoft X-Box 360 pad")
    (root / "dev/input").mkdir(parents=True)
    fifo = root / "dev/input/event7"
    os.mkfifo(fifo)
    (root / "dev/uinput").write_bytes(b"")
    write(root / "sys/devices/platform/soc/soc:gamepad_upgrade/mcu_power_on", "")
    return fifo


def input_event(event_type, code, value):
    return struct.pack(EVENT_FORMAT, 0, 0, event_type, code, value)


def send_input(fd, events):
    os.write(fd, b"".join(input_event(*event) for event in events))


def device_file(root, name):
    """Where the shim files the events of one named virtual device."""
    slug = "".join(c if c.isalnum() else "_" for c in name)
    return root / f"dev/uinput-{slug}"


def device_events(root, name):
    """Every event one named virtual device has been sent, as (type, code, value)."""
    try:
        data = device_file(root, name).read_bytes()
    except FileNotFoundError:
        return []
    whole = len(data) - len(data) % EVENT_SIZE
    return [struct.unpack(EVENT_FORMAT, data[i:i + EVENT_SIZE])[2:]
            for i in range(0, whole, EVENT_SIZE)]


def pad_events(root):
    return device_events(root, PAD_NAME)


def mouse_events(root):
    return device_events(root, MOUSE_NAME)


def new_events(root, name, before):
    return device_events(root, name)[before:]


def device_life(root, name):
    """create and destroy, in order, for one named virtual device."""
    try:
        return (root / (str(device_file(root, name).relative_to(root)) + ".life")).read_text().split()
    except FileNotFoundError:
        return []


def framed_events(root, name, before=0):
    """Events from a mark on, split into frames at SYN_REPORT. The SYN is not
    part of its frame, so one frame shows exactly what one report carried."""
    frames, current = [], []
    for event in device_events(root, name)[before:]:
        if event[0] == EV_SYN:
            frames.append(current)
            current = []
        else:
            current.append(event)
    return frames


def button_frames(frames, code):
    """One button through a list of frames: for each frame that mentions it,
    how many events it carried for that button and the value it left it at."""
    out = []
    for frame in frames:
        values = [value for _, c, value in frame if c == code]
        if values:
            out.append((len(values), values[-1]))
    return out


def pad_audit(root):
    try:
        return (root / "pad-audit").read_text().splitlines()
    except FileNotFoundError:
        return []


def wait_until(predicate, timeout=5):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            if predicate():
                return True
        except (FileNotFoundError, OSError):
            pass
        time.sleep(0.02)
    return False


def seed(root, on, brightness, model, r, g, b):
    write(state(root) / "light.conf",
          f"on={on}\nbrightness={brightness}\nmodel={model}\nr={r}\ng={g}\nb={b}\n")


def state(root):
    return root / "data/sugar-toolbox"


def frames(root, name="hidraw2"):
    data = (root / "dev" / name).read_bytes()
    return [data[i:i + 64] for i in range(0, len(data) - 63, 64)], len(data) % 64


def saved(root):
    try:
        text = (state(root) / "light.conf").read_text()
    except FileNotFoundError:
        return None
    out = {}
    for line in text.splitlines():
        k, _, v = line.partition("=")
        out[k] = int(v)
    return out


def log(root):
    try:
        return (state(root) / "helper.log").read_text()
    except FileNotFoundError:
        return ""


def cmd_calls(root):
    try:
        return (root / "cmd-calls").read_text().splitlines()
    except FileNotFoundError:
        return []


def perf_power_save(root):
    try:
        text = (state(root) / "cpufreq.restore").read_text()
    except FileNotFoundError:
        return None
    return dict(line.split("=", 1) for line in text.splitlines())


def saved_perf(root):
    try:
        return (state(root) / "perf.conf").read_text()
    except FileNotFoundError:
        return None


def start(root, binary):
    out = open(root / "daemon.out", "w")
    env = dict(os.environ, PATH=f"{root / 'bin'}:{os.environ['PATH']}",
               LD_PRELOAD=str(HERE / "shim.so"), FRAME_MS=str(FRAME_MS_RUN),
               SUGAR_PAD_FAKE_DEV_ROOT=str(root / "dev/input"),
               SUGAR_PAD_AUDIT=str(root / "pad-audit"),
               SUGAR_PAD_FAIL_TOUCH=str(root / "fail-touch"),
               SUGAR_PAD_FAIL_UINPUT=str(root / "fail-uinput"),
               SUGAR_PAD_FAIL_KEY_WRITE=str(root / "fail-key-write"),
               SUGAR_PAD_FAIL_TOUCH_WRITE=str(root / "fail-touch-write"),
               SUGAR_PAD_FAST_RECOVERY="1",
               SUGAR_LIGHT_BLOCK_WRITE=str(root / "block-write"),
               SUGAR_LIGHT_AUDIT=str(root / "light-audit"))
    # The daemon hands its conf over with fchown to root, so it has to run as
    # root. A user namespace gives it that without touching the host: uid 0 in
    # the namespace is this user outside it, and the daemon's files are its own.
    proc = subprocess.Popen(["unshare", "-Ur", str(binary)], cwd=root,
                            stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                            env=env)
    conf = state(root) / "helper.conf"
    deadline = time.time() + 15
    while time.time() < deadline:
        if proc.poll() is not None:
            return proc, None
        if conf.exists():
            try:
                fields = dict(line.split("=", 1) for line in conf.read_text().split())
            except ValueError:
                fields = {}
            if "port" in fields and "token" in fields:
                return proc, fields
        time.sleep(0.05)
    return proc, None


def ask(conf, command):
    s = socket.create_connection(("127.0.0.1", int(conf["port"])), timeout=30)
    try:
        s.sendall(f"{conf['token']} {command}\n".encode())
        buf = b""
        while b"\n" not in buf:
            chunk = s.recv(4096)
            if not chunk:
                break
            buf += chunk
        return buf.split(b"\n")[0].decode()
    finally:
        s.close()


def ask_pair(conf, commands):
    barrier = threading.Barrier(3)
    replies = [None, None]

    def worker(index):
        barrier.wait()
        replies[index] = ask(conf, commands[index])

    threads = [threading.Thread(target=worker, args=(i,)) for i in range(2)]
    for thread in threads:
        thread.start()
    barrier.wait()
    for thread in threads:
        thread.join()
    return replies


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def up_and_alive(root, proc, conf, label):
    check(label, conf is not None and proc.poll() is None)
    if conf is None:
        print("  --- daemon.out ---\n" + (root / "daemon.out").read_text())
        print("  --- helper.log ---\n" + log(root))
        stop(proc)
        return False
    return True


def light_audit(root):
    try:
        return (root / "light-audit").read_text().splitlines()
    except FileNotFoundError:
        return []


def daemon_threads(proc):
    """How many threads the daemon has, so a connection thread that never
    comes back shows up as one more than there was."""
    try:
        return len(os.listdir(f"/proc/{proc.pid}/task"))
    except OSError:
        return -1


def node_fds(proc):
    """Every descriptor the daemon holds on a controller node, or None when
    /proc cannot be read: an unreadable answer must not read as "none held"."""
    try:
        names = os.listdir(f"/proc/{proc.pid}/fd")
    except OSError:
        return None
    held = []
    for name in names:
        try:
            target = os.readlink(f"/proc/{proc.pid}/fd/{name}")
        except OSError:
            continue
        if "hidraw" in target:
            held.append(target)
    return held


# --- scenarios ---

def s_absent(root, binary):
    base_tree(root)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon stays up without a lighting controller"):
        return
    check("fan status is still served", ask(conf, "status").startswith("OK status"),
          ask(conf, "status"))

    default_pad = ("OK gamepad present=0 abxy_style=0 l1l2_swap=0 locked=0 deadzone=0 "
                   "cal_scale=1,1,1,1 cal_offset=0,0,0,0 "
                   "rapid_fire_hz=0 rapid_fire_mask=0 mouse_mode=0")
    r = ask(conf, "gamepad")
    check("gamepad reports defaults and an absent controller", r == default_pad, r)
    r = ask(conf, "set-gamepad deadzone 5000")
    check("gamepad setter works without a controller", r == "OK", r)
    r = ask(conf, "set-gamepad cal_scale 1.1,1.0,1.0,1.0")
    check("calibration setter works", r == "OK", r)
    r = ask(conf, "set-gamepad cal_offset 100.5,-200.25,0,1000")
    check("offset setter works", r == "OK", r)
    pad_conf = state(root) / "pad.conf"
    check("accepted gamepad settings persist", pad_conf.exists()
          and "deadzone=5000\n" in pad_conf.read_text()
          and "cal_scale=1.1000000000000001,1,1,1\n" in pad_conf.read_text(),
          pad_conf.read_text() if pad_conf.exists() else "missing")
    r = ask(conf, "gamepad")
    fields = dict(field.split("=", 1) for field in r.split()[2:] if "=" in field)
    scale = fields.get("cal_scale", "")
    offset = fields.get("cal_offset", "")
    before_roundtrip = pad_conf.read_text()
    scale_reply = ask(conf, f"set-gamepad cal_scale {scale}")
    offset_reply = ask(conf, f"set-gamepad cal_offset {offset}")
    roundtripped = ask(conf, "gamepad")
    check("status calibration round-trips exactly through both setters",
          scale == "1.1000000000000001,1,1,1"
          and offset == "100.5,-200.25,0,1000"
          and scale_reply == "OK" and offset_reply == "OK"
          and f"cal_scale={scale}" in roundtripped
          and f"cal_offset={offset}" in roundtripped
          and pad_conf.read_text() == before_roundtrip,
          f"status={r!r}, replies={scale_reply!r}/{offset_reply!r}, after={roundtripped!r}")
    check("gamepad status follows accepted settings", "deadzone=5000" in r
          and "present=0" in r, r)
    before = pad_conf.read_text() if pad_conf.exists() else ""
    r = ask(conf, "set-gamepad deadzone 40000")
    check("invalid gamepad setting is refused", r == "ERR invalid gamepad setting", r)
    check("invalid gamepad setting is not persisted",
          pad_conf.exists() and pad_conf.read_text() == before)
    r = ask(conf, "set-gamepad no_such_setting 1")
    check("unknown gamepad setting is refused", r == "ERR unknown gamepad setting", r)
    r = ask(conf, "gamepad-reset")
    check("gamepad reset succeeds while absent", r == "OK", r)
    r = ask(conf, "gamepad")
    check("gamepad reset restores defaults", r == default_pad, r)
    check("daemon still up after gamepad commands", proc.poll() is None)

    r = ask(conf, "light")
    check("light refuses rather than reporting an unapplied state",
          r == "ERR lighting controller not found", r)
    for c in ("set-light-power 1", "set-light-brightness 3", "set-light-color 1,2,3",
              "set-light-effect 9"):
        r = ask(conf, c)
        check(f"{c!r} refuses", r == "ERR lighting controller not found", r)
    check("nothing persisted", saved(root) is None)
    check("absence logged exactly once", log(root).count("no lighting controller") == 1,
          log(root).count("no lighting controller"))
    check("daemon still up after six lighting commands", proc.poll() is None)
    stop(proc)


def s_late(root, binary):
    base_tree(root)
    seed(root, 1, 2, 254, 1, 2, 3)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon stays up while the controller is absent"):
        return

    make_controller(root)  # the node appears after the daemon has started

    r = ask(conf, "light")
    check("found again on the next command, and the saved state reported",
          r == "OK light on=1 brightness=2 model=254 r=1 g=2 b=3", r)
    fr, rem = frames(root)
    check("saved state applied the moment it is seen: switch then colour",
          rem == 0 and fr == [switch_frame(1, 2), mode_frame(0xFE, (1, 2, 3))],
          f"{len(fr)} frames, remainder {rem}")

    r = ask(conf, "set-light-effect 9")
    check("setter works from then on", r == "OK", r)
    fr, _ = frames(root)
    check("effect after the switch frame",
          fr == [switch_frame(1, 2), mode_frame(0xFE, (1, 2, 3)), switch_frame(1, 2), mode_frame(9)],
          f"{len(fr)} frames")
    check("late arrival logged once", log(root).count("found after start") == 1,
          log(root).count("found after start"))
    stop(proc)


def s_present(root, binary):
    base_tree(root)
    make_controller(root)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts"):
        return

    fr, rem = frames(root)
    check("boot with nothing saved writes the switch frame with the lights off",
          rem == 0 and fr == [switch_frame(0, 1)], f"{len(fr)} frames, remainder {rem}")
    check("boot logged as a boot, not as a late arrival",
          "applied lighting state on=0 brightness=1 model=253" in log(root)
          and "found after start" not in log(root), log(root))
    check("nothing persisted at boot", saved(root) is None)

    r = ask(conf, "light")
    check("light reports the default", r == "OK light on=0 brightness=1 model=253 r=0 g=0 b=0", r)

    mark = 1

    def step(command, reply, expected, saved_state=None):
        nonlocal mark
        r = ask(conf, command)
        check(f"{command!r} -> {reply!r}", r == reply, r)
        fr, rem = frames(root)
        got = fr[mark:]
        n = "no frames" if not expected else " + ".join(
            ("switch" if f[3] == 0xFD else f"mode {f[3]}") for f in expected)
        check(f"   writes {n}",
              rem == 0 and got == expected,
              f"{len(got)} frames: " + " + ".join(f"{f[0]:02x}..{f[3]:02x}" for f in got))
        mark += len(expected)
        if saved_state is not None:
            check("   persisted as asked", saved(root) == saved_state, saved(root))

    step("set-light-power 1", "OK", [switch_frame(1, 1)],
         {"on": 1, "brightness": 1, "model": 253, "r": 0, "g": 0, "b": 0})
    step("set-light-color 64,128,255", "OK",
         [switch_frame(1, 1), mode_frame(0xFE, (64, 128, 255))],
         {"on": 1, "brightness": 1, "model": 254, "r": 64, "g": 128, "b": 255})
    # The one a single-frame reading gets wrong: off while a colour is selected.
    step("set-light-power 0", "OK", [switch_frame(0, 1)],
         {"on": 0, "brightness": 1, "model": 254, "r": 64, "g": 128, "b": 255})
    step("set-light-power 1", "OK",
         [switch_frame(1, 1), mode_frame(0xFE, (64, 128, 255))],
         {"on": 1, "brightness": 1, "model": 254, "r": 64, "g": 128, "b": 255})
    # Brightness while a colour is selected: it has to reach the device.
    step("set-light-brightness 3", "OK",
         [switch_frame(1, 3), mode_frame(0xFE, (64, 128, 255))],
         {"on": 1, "brightness": 3, "model": 254, "r": 64, "g": 128, "b": 255})
    step("set-light-effect 9", "OK", [switch_frame(1, 3), mode_frame(9)],
         {"on": 1, "brightness": 3, "model": 9, "r": 64, "g": 128, "b": 255})
    # An id nothing names is sent as given: that is how the user sweeps.
    step("set-light-effect 123", "OK", [switch_frame(1, 3), mode_frame(123)],
         {"on": 1, "brightness": 3, "model": 123, "r": 64, "g": 128, "b": 255})
    step("set-light-brightness 2", "OK", [switch_frame(1, 2), mode_frame(123)],
         {"on": 1, "brightness": 2, "model": 123, "r": 64, "g": 128, "b": 255})
    step("set-light-power 0", "OK", [switch_frame(0, 2)],
         {"on": 0, "brightness": 2, "model": 123, "r": 64, "g": 128, "b": 255})
    # Brightness while off is stored, and nothing lights up.
    step("set-light-brightness 4", "OK", [switch_frame(0, 4)],
         {"on": 0, "brightness": 4, "model": 123, "r": 64, "g": 128, "b": 255})
    step("set-light-power 1", "OK", [switch_frame(1, 4), mode_frame(123)],
         {"on": 1, "brightness": 4, "model": 123, "r": 64, "g": 128, "b": 255})

    # Everything the device would not take. None may write a frame or move the file.
    before = saved(root)
    bad = [
        "set-light-power 2", "set-light-power -1", "set-light-power abc",
        "set-light-power 4294967297",  # truncates to 1 in an int
        "set-light-brightness 0", "set-light-brightness 5",
        "set-light-brightness 4294967298",  # truncates to 2 in an int
        "set-light-effect 0", "set-light-effect 256", "set-light-effect -1",
        "set-light-effect 4294967298",  # truncates to 2 in an int
        "set-light-color 256,0,0", "set-light-color 0,0,-1",
        "set-light-color 1,2", "set-light-color 1,2,3,4", "set-light-color 1,,2",
        "set-light-color abc,1,2", "set-light-color 4294967298,0,0",
    ]
    wrong_reply = []
    for c in bad:
        r = ask(conf, c)
        if r != "ERR invalid light state":
            wrong_reply.append(f"{c!r} -> {r!r}")
    check(f"all {len(bad)} out-of-range values answer 'ERR invalid light state'",
          not wrong_reply, "; ".join(wrong_reply))
    fr, _ = frames(root)
    check("no frame written for any of them", len(fr) == mark, f"{len(fr) - mark} frames")
    check("the saved state did not move", saved(root) == before, saved(root))

    for c in ("set-light-power", "set-light-brightness", "set-light-color", "set-light-effect",
              "set-light-power ", "set-light-color "):
        r = ask(conf, c)
        check(f"bare {c!r} -> 'ERR malformed request'", r == "ERR malformed request", r)
    r = ask(conf, "set-light-foo 1")
    check("unknown command refused", r == "ERR unknown command", r)
    fr, _ = frames(root)
    check("still no frame written", len(fr) == mark, f"{len(fr) - mark} frames")

    r = ask(conf, "light")
    check("light reports the last accepted state",
          r == "OK light on=1 brightness=4 model=123 r=64 g=128 b=255", r)
    stop(proc)


def s_boot_off_colour(root, binary):
    base_tree(root)
    make_controller(root)
    seed(root, 0, 3, 254, 5, 6, 7)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts"):
        return
    fr, rem = frames(root)
    check("boot with the lights off and a colour selected writes the switch frame only",
          rem == 0 and fr == [switch_frame(0, 3)], f"{len(fr)} frames")
    r = ask(conf, "light")
    check("colour and brightness still remembered",
          r == "OK light on=0 brightness=3 model=254 r=5 g=6 b=7", r)
    stop(proc)


def s_boot_on_effect(root, binary):
    base_tree(root)
    make_controller(root)
    seed(root, 1, 4, 9, 0, 0, 0)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts"):
        return
    fr, rem = frames(root)
    check("boot with an effect on writes the switch frame, then the effect",
          rem == 0 and fr == [switch_frame(1, 4), mode_frame(9)], f"{len(fr)} frames")
    r = ask(conf, "light")
    check("state survives the restart", r == "OK light on=1 brightness=4 model=9 r=0 g=0 b=0", r)
    stop(proc)


def s_write_fails(root, binary):
    if not os.path.exists("/dev/full"):
        print("  SKIPPED: /dev/full is not available on this host")
        return
    base_tree(root)
    for i in range(4):
        d = root / f"sys/class/hidraw/hidraw{i}/device"
        write(d / "uevent",
              "DRIVER=hid-generic\nHID_ID=0003:00001A86:0000FE00\n"
              f"HID_PHYS=usb-0001:01:00.0-2/input{i}\n")
    # /dev/full takes an open and refuses every write.
    for i in range(4):
        os.symlink("/dev/full", root / f"dev/hidraw{i}")
    seed(root, 0, 1, 253, 0, 0, 0)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf,
                        "daemon stays up when the controller refuses the boot frame"):
        return
    check("failed boot frame logged", "could not apply the saved lighting state" in log(root),
          log(root))
    r = ask(conf, "light")
    check("light does not report a state the device never accepted",
          r == "ERR could not write the light frame", r)
    r = ask(conf, "set-light-power 1")
    check("setter reports the failed write", r == "ERR could not write the light frame", r)
    r = ask(conf, "set-light-color 64,128,255")
    check("colour setter reports the failed write", r == "ERR could not write the light frame", r)
    check("nothing persisted that the device did not accept",
          saved(root) == {"on": 0, "brightness": 1, "model": 253, "r": 0, "g": 0, "b": 0},
          saved(root))
    check("daemon still up", proc.poll() is None)
    check("fan status is still served", ask(conf, "status").startswith("OK status"))
    stop(proc)


def s_reapply_after_failed_write(root, binary):
    """A write can fail and the controller can still come back as itself.

    The helper re-applies when the node changes identity. Here the node is
    swapped for something that refuses every write, the helper tries to
    re-apply and cannot, and then the original node comes back with the same
    name, device and inode it had. Nothing the identity check looks at has
    changed since the last state that reached the device, so it must not go
    on reporting that state as applied: the device never received it.
    """
    if not os.path.exists("/dev/full"):
        print("  SKIPPED: /dev/full is not available on this host")
        return

    base_tree(root)
    make_controller(root)
    seed(root, 1, 3, 0xFE, 64, 128, 255)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts"):
        return

    node = root / "dev/hidraw2"
    parked = root / "dev/hidraw2.parked"
    before, _ = frames(root)

    # Something that takes an open and refuses every write takes the node's
    # place, so the identity check notices and the re-apply fails.
    node.rename(parked)
    os.symlink("/dev/full", node)

    r = ask(conf, "light")
    check("the helper does not claim a state the device refused",
          r == "ERR could not write the light frame", r)

    # The original node comes back, the same file it was: rename keeps the
    # inode, so this is the node the helper last wrote to successfully.
    node.unlink()
    parked.rename(node)

    r = ask(conf, "light")
    check("light answers again", r.startswith("OK light"), r)

    after, rem = frames(root)
    check("the saved state is re-applied after a failed write",
          rem == 0 and len(after) == len(before) + 2,
          f"{len(before)} frames before the failure, {len(after)} after")

    stop(proc)


def s_blocking_write(root, binary):
    """A write to the controller can block, and must not take the daemon with it.

    The lighting mutex is held for the whole of a send. If that send never
    finishes, every later lighting command and every one of the app's
    once-a-second polls queues behind it; once MAX_CONNECTIONS of them are
    waiting, the daemon stops answering the app's other tabs as well.
    """
    base_tree(root)
    make_controller(root)
    seed(root, 1, 3, 0xFE, 64, 128, 255)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts"):
        return

    node = root / "dev/hidraw2"
    parked = root / "dev/hidraw2.parked"

    # A FIFO with no reader takes an open and never returns, which is the
    # shape of a controller that has stopped answering.
    node.rename(parked)
    os.mkfifo(node)

    def walk_into_the_block():
        try:
            ask(conf, "set-light-power 0")
        except Exception:
            pass  # it never answers; that is the point

    blocked = threading.Thread(target=walk_into_the_block, daemon=True)
    blocked.start()
    time.sleep(1.0)

    began = time.time()
    try:
        r = ask(conf, "light")
    except (socket.timeout, TimeoutError, OSError) as e:
        r = f"<no reply: {type(e).__name__}>"
    waited = time.time() - began
    check("a second lighting command is answered rather than queued behind the first",
          r.startswith("ERR") and waited < 15,
          f"{r!r} after {waited:.1f}s")

    r = ask(conf, "status")
    check("the fan status is still served", r.startswith("OK status"), r)

    node.unlink()
    parked.rename(node)
    stop(proc)


def s_frame_opens(root, binary):
    """One open per frame, and nothing held open between sends.

    A dedicated worker owns the controller now, so both measured rules are
    checked on what the daemon actually does rather than on the transport in
    isolation: every frame in the node went through an open of its own, each
    of those opens was closed before the next one, and the daemon holds no
    descriptor on the node between commands.
    """
    base_tree(root)
    make_controller(root)
    seed(root, 1, 3, 0xFE, 64, 128, 255)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts"):
            return

        fr, rem = frames(root)
        check("boot wrote the two frames the saved state needs",
              rem == 0 and len(fr) == 2, f"{len(fr)} frames, remainder {rem}")

        r = ask(conf, "set-light-effect 9")
        check("a command is answered", r == "OK", r)
        fr, rem = frames(root)
        check("and wrote its own two frames", rem == 0 and len(fr) == 4, f"{len(fr)} frames")
        check("every frame is well formed", all(well_formed(f) for f in fr))

        kinds = [line.split()[0] for line in light_audit(root)]
        opens, closes = kinds.count("node_open"), kinds.count("node_close")
        check("one open per frame written", opens == len(fr), f"{opens} opens for {len(fr)} frames")
        check("every open was closed again", closes == opens, f"{opens} opens, {closes} closes")
        check("no descriptor is held across two frames: opens and closes alternate",
              kinds == ["node_open", "node_close"] * opens, " ".join(kinds))
        held = node_fds(proc)
        check("nothing is held open between sends", held == [], held)

        # A later command has to reach the node again, which a descriptor
        # kept from the send before it would not.
        r = ask(conf, "set-light-brightness 2")
        check("a later command is answered", r == "OK", r)
        fr, rem = frames(root)
        check("and reaches the node", rem == 0 and len(fr) == 6, f"{len(fr)} frames")
        kinds = [line.split()[0] for line in light_audit(root)]
        check("still one open per frame",
              kinds.count("node_open") == len(fr),
              f"{kinds.count('node_open')} opens for {len(fr)} frames")
        held = node_fds(proc)
        check("and still nothing held open", held == [], held)
    finally:
        stop(proc)


def s_stuck_write(root, binary):
    """A write to the controller that never returns must cost nothing but the
    lighting worker.

    The flag file makes every frame write block for ever. Only the worker may
    be inside that write: a connection thread hands its request over and waits
    with a bound, so a stuck write costs no connection thread, no mutex and no
    queue, and the rest of the daemon keeps answering.
    """
    base_tree(root)
    make_controller(root)
    seed(root, 1, 3, 0xFE, 64, 128, 255)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts"):
            return

        r = ask(conf, "set-light-brightness 2")
        check("a command works before the controller jams", r == "OK", r)
        before, _ = frames(root)
        time.sleep(0.3)
        baseline = daemon_threads(proc)

        # From here every frame write blocks for ever.
        (root / "block-write").write_text("")

        stuck = {}

        def walk_into_the_block():
            try:
                stuck["reply"] = ask(conf, "set-light-power 0")
            except Exception as e:
                stuck["reply"] = f"<no reply: {type(e).__name__}>"

        blocked = threading.Thread(target=walk_into_the_block, daemon=True)
        blocked.start()

        # Long enough for the reply bound to run out on the stuck request.
        time.sleep(2.5)

        began = time.time()
        second = ask(conf, "set-light-brightness 3")
        waited = time.time() - began
        check("a second connection is answered while the write is stuck",
              second.startswith("ERR") and waited < 1.0,
              f"{second!r} after {waited:.2f}s")

        began = time.time()
        live = ask(conf, "light")
        waited = time.time() - began
        check("the lighting status is answered from the device while a write is stuck",
              live == "OK light on=1 brightness=2 model=254 r=64 g=128 b=255" and waited < 1.0,
              f"{live!r} after {waited:.2f}s")

        r = ask(conf, "status")
        check("the fan status is still served", r.startswith("OK status"), r)

        blocked.join(timeout=15)
        check("the connection thread that waited on the stuck write answers with an error",
              str(stuck.get("reply", "<no reply>")).startswith("ERR"), stuck.get("reply"))
        check("and no connection thread is left behind",
              wait_until(lambda: daemon_threads(proc) == baseline, 5),
              f"{daemon_threads(proc)} threads against a baseline of {baseline}")

        replies = [None] * 40

        def hammer(i):
            try:
                replies[i] = ask(conf, f"set-light-effect {1 + i}")
            except Exception as e:
                replies[i] = f"<no reply: {type(e).__name__}>"

        hs = [threading.Thread(target=hammer, args=(i,)) for i in range(40)]
        began = time.time()
        for h in hs:
            h.start()
        for h in hs:
            h.join(timeout=20)
        took = time.time() - began

        print(f"  (40 lighting commands while the worker was stuck: {took:.2f}s)")
        unanswered = [x for x in replies if not (isinstance(x, str) and x.startswith("ERR"))]
        check("all 40 lighting commands are answered while the worker is stuck",
              not unanswered, "; ".join(map(str, unanswered[:5])))
        # Well inside the reply bound: queued behind the stuck write they would
        # each have waited all of it, so this is what shows they were refused
        # rather than accumulated.
        check("and refused at once, not queued behind the stuck write",
              took < 1.0, f"{took:.2f}s for 40 commands")
        after, rem = frames(root)
        check("nothing reached the controller while it was stuck",
              rem == 0 and len(after) == len(before),
              f"{len(before)} frames before, {len(after)} after")
        check("the burst leaves no connection thread behind",
              wait_until(lambda: daemon_threads(proc) == baseline, 5),
              f"{daemon_threads(proc)} threads against a baseline of {baseline}")
        r = ask(conf, "status")
        check("the fan status is still served after the burst", r.startswith("OK status"), r)

        # The worker is still inside the write. Exiting must not wait for it.
        began = time.time()
        proc.terminate()
        try:
            code = proc.wait(timeout=5)
            clean = True
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            code, clean = None, False
        check("the daemon exits with a write still in flight", clean,
              f"exit {code} after {time.time() - began:.2f}s" if clean else "no exit within 5s")
    finally:
        stop(proc)


def s_queue_order(root, binary):
    """Two requests queued behind a running one are applied in the order they
    were submitted.

    A slot is freed when its request completes, so a request submitted later
    can land in a lower slot than one submitted earlier that is still queued.
    Picking the lowest slot rather than the oldest request then applies them
    backwards, and the device is left holding the older command while both
    callers were told their command was taken.
    """
    global FRAME_MS_RUN
    base_tree(root)
    make_controller(root)
    seed(root, 1, 3, 0xFE, 64, 128, 255)
    # A two-frame command now takes about 0.3 s, long enough to queue two more
    # behind it and to submit a fourth while the second one is running, and
    # short enough that all four are served inside the reply bound.
    FRAME_MS_RUN = 150
    proc, conf = start(root, binary)
    replies = {}

    def submit(name, command):
        try:
            replies[name] = ask(conf, command)
        except Exception as e:
            replies[name] = f"<no reply: {type(e).__name__}>"

    def launch(name, command):
        thread = threading.Thread(target=submit, args=(name, command), daemon=True)
        thread.start()
        return thread

    try:
        if not up_and_alive(root, proc, conf, "daemon starts"):
            return

        threads = [launch("first", "set-light-brightness 1")]
        time.sleep(0.1)
        threads.append(launch("second", "set-light-brightness 2"))
        time.sleep(0.1)
        threads.append(launch("third", "set-light-brightness 3"))

        # Wait for the first to finish. That frees the slot it held, which is
        # lower than the two still queued, so the fourth request lands below
        # them while the second one is running.
        deadline = time.time() + 10
        while time.time() < deadline and "first" not in replies:
            time.sleep(0.02)
        time.sleep(0.05)
        threads.append(launch("fourth", "set-light-brightness 4"))

        for thread in threads:
            thread.join(timeout=20)

        for name in ("first", "second", "third", "fourth"):
            check(f"the {name} command is answered", replies.get(name) == "OK",
                  replies.get(name))

        final = ask(conf, "light")
        check("the device holds the last command submitted, not the one in the lowest slot",
              "brightness=4" in final, final)
    finally:
        FRAME_MS_RUN = FRAME_MS
        stop(proc)


def s_concurrent(root, binary):
    global FRAME_MS_RUN
    FRAME_MS_RUN = 5
    base_tree(root)
    make_controller(root)
    seed(root, 1, 2, 253, 0, 0, 0)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts"):
        FRAME_MS_RUN = FRAME_MS
        return

    n_threads, per_thread = 16, 6
    total = n_threads * per_thread

    stop_reader = False
    stats = {"loads": 0, "torn": 0}

    def reader():
        while not stop_reader:
            try:
                s = saved(root)
            except ValueError:
                stats["torn"] += 1
                continue
            if s is None:
                stats["torn"] += 1
                continue
            ok = (set(s) == {"on", "brightness", "model", "r", "g", "b"} and s["on"] in (0, 1)
                  and 1 <= s["brightness"] <= 4 and 1 <= s["model"] <= 255
                  and all(0 <= s[k] <= 255 for k in "rgb"))
            if ok:
                stats["loads"] += 1
            else:
                stats["torn"] += 1

    replies = [None] * total
    stamps = [(None, None)] * total
    rd = threading.Thread(target=reader)
    rd.start()

    def worker(i):
        for j in range(per_thread):
            k = i * per_thread + j
            if k % 2 == 0:
                # 1..200: stays clear of 253 and 254, which are the switch
                # and solid-colour bytes rather than effects, and would write
                # a different number of frames.
                cmd = f"set-light-effect {1 + (k * 37) % 200}"
            else:
                cmd = f"set-light-color {k % 256},{(k * 3) % 256},{(k * 7) % 256}"
            t0 = time.time()
            replies[k] = ask(conf, cmd)
            stamps[k] = (t0, time.time())

    ws = [threading.Thread(target=worker, args=(i,)) for i in range(n_threads)]
    t0 = time.time()
    for w in ws:
        w.start()
    for w in ws:
        w.join()
    stop_reader = True
    rd.join()

    # How many commands were actually inside the daemon at the same time.
    events = sorted([(s, 1) for s, _ in stamps] + [(e, -1) for _, e in stamps])
    live = peak = 0
    for _, d in events:
        live += d
        peak = max(peak, live)
    print(f"  (commands in the daemon at once: peak {peak}; "
          f"{time.time() - t0:.2f}s for {total} commands)")

    bad = [r for r in replies if r != "OK"]
    check(f"all {total} concurrent commands answered OK", not bad, "; ".join(map(str, bad[:5])))
    fr, rem = frames(root)
    check("node holds whole 64-byte frames", rem == 0, f"remainder {rem}")
    check(f"exactly one boot frame plus two per command ({1 + 2 * total})",
          len(fr) == 1 + 2 * total, f"{len(fr)} frames")
    check("every frame well formed", all(well_formed(f) for f in fr))
    mixed = sum(1 for a, b in zip(fr[1:], fr[2:]) if kind(a) == "S" and kind(b) == "S")
    check("no command's frames interleave with another's "
          "(a switch frame never follows a switch frame)", mixed == 0,
          f"{mixed} places: " + "".join(kind(f) for f in fr[1:49]))
    live = ask(conf, "light")
    r_ = live.split()
    live_state = {kv.split("=")[0]: int(kv.split("=")[1]) for kv in r_[2:]}
    check("what light reports is what was persisted", live_state == saved(root),
          f"{live_state} vs {saved(root)}")
    # What the device was last told has to be what the helper says it is.
    last_switch, last_mode = fr[-2], fr[-1]
    check("the last frame the device took carries the reported model",
          last_mode[3] == live_state["model"], f"model byte {last_mode[3]}")
    check("and the last switch frame carries the reported on bit and brightness",
          last_switch[4] == live_state["on"] and last_switch[6] == live_state["brightness"],
          f"on {last_switch[4]} brightness {last_switch[6]}")
    check(f"light.conf never torn across {stats['loads']} concurrent loads",
          stats["loads"] > 0 and stats["torn"] == 0, f"{stats['torn']} torn")
    FRAME_MS_RUN = FRAME_MS
    stop(proc)


def s_overlay(root, binary):
    base_tree(root)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts with the appops command stub"):
        return

    calls_path = root / "appops-calls"

    def calls():
        try:
            return calls_path.read_text().splitlines()
        except FileNotFoundError:
            return []

    r = ask(conf, "grant-overlay com.visorcraft.sugar1toolbox")
    check("own package overlay grant succeeds", r == "OK overlay granted", r)
    check("grant sets allow and reads the mode back",
          calls() == ["set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow",
                      "get com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW"], calls())

    r = ask(conf, "grant-overlay com.visorcraft.sugar1toolbox")
    check("second enable accepts an appops access-time suffix", r == "OK overlay granted", r)
    check("second enable also sets and reads the mode back",
          calls()[-2:] == ["set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow",
                           "get com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW"], calls())

    successful_calls = calls()
    refused = [
        ("grant-overlay com.example.other", "ERR could not grant overlay"),
        ("grant-overlay bad-package", "ERR could not grant overlay"),
        ("grant-overlay", "ERR malformed request"),
        ("grant-overlay com.visorcraft.sugar1toolbox extra", "ERR malformed request"),
    ]
    for command, reply in refused:
        r = ask(conf, command)
        check(f"{command!r} refused", r == reply, r)
    check("refused packages and malformed requests never execute appops",
          calls() == successful_calls, calls())

    write(root / "overlay-mode", "default\n")
    (root / "appops-inert").write_text("")
    r = ask(conf, "grant-overlay com.visorcraft.sugar1toolbox")
    check("an inert grant is not reported as success", r == "ERR could not grant overlay", r)
    check("inert grant is still checked by reading the mode back",
          calls()[-2:] == ["set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow",
                           "get com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW"], calls())
    (root / "appops-inert").unlink()

    before_failure = len(calls())
    (root / "appops-fails").write_text("")
    r = ask(conf, "grant-overlay com.visorcraft.sugar1toolbox")
    check("appops command failure is reported", r == "ERR could not grant overlay", r)
    check("a failed set does not attempt readback",
          len(calls()) == before_failure + 1
          and calls()[-1] == "set com.visorcraft.sugar1toolbox SYSTEM_ALERT_WINDOW allow", calls())
    (root / "appops-fails").unlink()
    check("daemon still up", proc.poll() is None)
    stop(proc)

def heartbeat(root):
    try:
        return int((state(root) / "heartbeat").read_text())
    except (FileNotFoundError, ValueError):
        return None


def s_dynamic_hwmon(root, binary):
    base_tree(root)
    fan = root / "sys/class/hwmon/hwmon0"
    fan.rename(fan.with_name("hwmon2"))
    write(fan / "name", "AC0\n")
    write(fan / "fan1_state", "55\n")
    write(fan / "fan1_input", "0\n")

    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon finds pwmfan away from hwmon0"):
            return
        check("manual fan control uses the discovered pwmfan", ask(conf, "set-manual 35") == "OK")
        check("the fan write reaches hwmon2",
              wait_until(lambda: (root / "sys/class/hwmon/hwmon2/fan1_state").read_text() == "35\n"))
        check("the AC0 directory is untouched", (fan / "fan1_state").read_text() == "55\n")
    finally:
        stop(proc)


def s_power_save_fan_loop(root, binary):
    base_tree(root)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts for the fan-loop locking check"):
            return

        check("the fan loop publishes a heartbeat",
              wait_until(lambda: heartbeat(root) is not None), heartbeat(root))
        last_beat = heartbeat(root)
        last_change = time.monotonic()
        time.sleep(0.75)
        (root / "cmd-slow").write_text("")
        replies = []

        def change_mode():
            replies.append(ask(conf, "set-perf-mode quiet"))

        request = threading.Thread(target=change_mode)
        request.start()
        intervals = []
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            current = heartbeat(root)
            if current is not None and current != last_beat:
                now = time.monotonic()
                intervals.append(now - last_change)
                last_change = now
                last_beat = current
            time.sleep(0.02)
        request.join()
        check("the delayed mode change completes", replies == ["OK"], replies)
        check("a mode change does not stall the fan heartbeat",
              len(intervals) >= 2 and max(intervals) < 1.5,
              f"intervals={[round(interval, 3) for interval in intervals]}")
    finally:
        stop(proc)


def s_power_save_retry(root, binary):
    base_tree(root)
    write(state(root) / "perf.conf", "mode=quiet\n")
    (root / "cmd-fails").write_text("")
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf,
                            "daemon starts while the power service refuses power save"):
            return

        policy0 = root / "sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq"
        policy7 = root / "sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq"
        gpu = root / "sys/class/kgsl/kgsl-3d0/devfreq/max_freq"
        check("power-save failure leaves the CPU caps in force",
              policy0.read_text() == "1344000\n" and policy7.read_text() == "1593600\n",
              f"policy0={policy0.read_text()!r}, policy7={policy7.read_text()!r}")
        check("power-save failure leaves the GPU cap in force", gpu.read_text() == "366000000\n",
              gpu.read_text())
        check("power-save failure still publishes the restore target",
              perf_power_save(root) == {"policy0": "1344000", "policy7": "1593600",
                                        "gpu": "366000000"},
              perf_power_save(root))
        check("first power-save failure logs its status and the retry",
              "could not set power save mode" in log(root)
              and "status 1" in log(root) and "retry" in log(root), log(root))
        r = ask(conf, "status")
        check("daemon still answers while power save is pending", r.startswith("OK status"), r)
        r = ask(conf, "perf")
        check("unconfirmed power save is reported off",
              "mode=quiet" in r and "power_save=0" in r, r)

        check("failed power save is retried after five seconds",
              wait_until(lambda: cmd_calls(root).count("power set-mode 1") >= 2, timeout=8),
              cmd_calls(root))

        (root / "cmd-fails").unlink()
        check("retry succeeds once the power service accepts the command",
              wait_until(lambda: "applied power save mode 1 after retry" in log(root), timeout=8),
              log(root))
        after_success = len(cmd_calls(root))
        r = ask(conf, "perf")
        check("confirmed power save is reported on", "power_save=1" in r, r)

        time.sleep(6)
        check("repeated failures do not repeat the warning after the daemon has settled",
              log(root).count("could not set power save mode") == 1, log(root))
        check("successful retry remains logged once after another retry interval",
              log(root).count("applied power save mode 1 after retry") == 1, log(root))
        check("a successful retry clears the pending state",
              len(cmd_calls(root)) == after_success,
              f"before={after_success}, after={cmd_calls(root)}")
    finally:
        stop(proc)


def s_power_save_mode_change(root, binary):
    base_tree(root)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts for power-save mode changes"):
            return

        (root / "cmd-fails").write_text("")
        r = ask(conf, "set-perf-mode quiet")
        check("set-perf-mode replies OK when only power save fails", r == "OK", r)
        check("the mode is saved despite the power-save failure",
              saved_perf(root) == "mode=quiet\n", saved_perf(root))
        r = ask(conf, "perf")
        check("failed quiet-mode power save remains unconfirmed",
              "mode=quiet" in r and "power_save=0" in r, r)

        r = ask(conf, "set-perf-mode balanced")
        check("a second mode change also succeeds while power save fails", r == "OK", r)
        after_second = len(cmd_calls(root))
        check("the second mode replaces the saved selection",
              saved_perf(root) == "mode=balanced\n", saved_perf(root))

        (root / "cmd-fails").unlink()
        check("the pending retry runs the second mode's power-save value",
              wait_until(lambda: len(cmd_calls(root)) > after_second, timeout=8), cmd_calls(root))
        later = cmd_calls(root)[after_second:]
        check("no stale retry applies the first mode's flag",
              later and all(call == "power set-mode 0" for call in later), later)
        check("the second mode's retry is confirmed",
              wait_until(lambda: "applied power save mode 0 after retry" in log(root), timeout=2),
              log(root))
        r = ask(conf, "perf")
        check("status remains on the second mode",
              "mode=balanced" in r and "power_save=0" in r, r)

        r = ask(conf, "set-perf-mode quiet")
        check("quiet mode confirms power save", r == "OK", r)
        r = ask(conf, "perf")
        check("confirmed quiet mode reports power save on", "power_save=1" in r, r)

        (root / "cmd-fails").write_text("")
        r = ask(conf, "set-perf-mode balanced")
        check("a later power-save failure still replies OK", r == "OK", r)
        r = ask(conf, "perf")
        check("a failed transition keeps the last confirmed power-save value",
              "mode=balanced" in r and "power_save=1" in r, r)
    finally:
        stop(proc)


def s_power_save_publish_failure(root, binary):
    base_tree(root)
    write(state(root) / "perf.conf", "mode=quiet\n")
    (root / "cmd-fails").write_text("")
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts with a power-save retry pending"):
            return

        restore = state(root) / "cpufreq.restore"
        restore.unlink()
        restore.mkdir()
        (root / "cmd-fails").unlink()
        r = ask(conf, "set-perf-mode performance")
        check("a publish failure is reported after the mode is applied",
              r == "ERR performance mode applied but could not save restore target", r)
        after_change = cmd_calls(root)
        check("the applied mode accepted power save off",
              after_change and after_change[-1] == "power set-mode 0", after_change)

        time.sleep(6)
        later = cmd_calls(root)[len(after_change):]
        check("a publish failure does not leave the previous power-save retry pending",
              all(call != "power set-mode 1" for call in later), later)
        r = ask(conf, "perf")
        check("the applied mode and confirmed power-save value are reported",
              "mode=performance" in r and "power_save=0" in r, r)
    finally:
        stop(proc)

def s_display(root, binary):
    base_tree(root)
    power_before = "bypass=0\nmax_capacity=80\n"
    perf_before = "mode=quiet\n"
    write(state(root) / "power.conf", power_before)
    write(state(root) / "perf.conf", perf_before)
    proc, conf = start(root, binary)
    if not up_and_alive(root, proc, conf, "daemon starts with the display command stub"):
        return

    names_before = {p.name for p in state(root).iterdir()}
    r = ask(conf, "set-display-state 2")
    check("set display state 2", r == "OK", r)
    r = ask(conf, "display-state")
    check("read display state 2", r == "OK display-state 2 PRIMARY_ONLY", r)

    r = ask(conf, "set-display-state reset")
    check("reset the display override", r == "OK", r)
    r = ask(conf, "display-state")
    check("read the device's own state after reset",
          r == "OK display-state 0 PRIMARY_MODE", r)

    for arg in ("4", "-1", "01", "1.0", "RESET"):
        r = ask(conf, f"set-display-state {arg}")
        check(f"invalid display state {arg!r} refused",
              r == "ERR invalid display state", r)

    (root / "cmd-fails").write_text("")
    r = ask(conf, "set-display-state 2")
    check("failed set is reported", r == "ERR could not set the display state", r)
    r = ask(conf, "display-state")
    check("failed read is reported", r == "ERR could not read the display state", r)
    (root / "cmd-fails").unlink()
    write(root / "display-state", "not-a-state\n")
    r = ask(conf, "display-state")
    check("malformed command output is reported",
          r == "ERR could not read the display state", r)

    names_after = {p.name for p in state(root).iterdir()}
    check("display commands create no state files", names_after == names_before,
          f"before {sorted(names_before)}, after {sorted(names_after)}")
    check("power.conf is unchanged", (state(root) / "power.conf").read_text() == power_before)
    check("perf.conf is unchanged", (state(root) / "perf.conf").read_text() == perf_before)
    check("daemon still up", proc.poll() is None)
    stop(proc)

def s_config_concurrency(root, binary):
    base_tree(root)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts for concurrent config updates"):
            return

        keymap_losses = []
        keymap_replies = []
        for _ in range(12):
            ask(conf, "keymap-reset")
            replies = ask_pair(conf, ("set-keymap btn_a key:30", "set-keymap btn_b key:31"))
            keymap_replies.extend(replies)
            live = ask(conf, "keymap")
            persisted = (state(root) / "keymap.conf").read_text()
            if ("btn_a=key:30" not in live or "btn_b=key:31" not in live
                    or "btn_a=key:30\n" not in persisted or "btn_b=key:31\n" not in persisted):
                keymap_losses.append((live, persisted))
        check("concurrent keymap edits are both retained live and on disk",
              not keymap_losses, keymap_losses[:1])
        check("all concurrent keymap edits answered OK", all(r == "OK" for r in keymap_replies),
              keymap_replies)

        pad_losses = []
        pad_replies = []
        for _ in range(12):
            ask(conf, "gamepad-reset")
            replies = ask_pair(conf, ("set-gamepad deadzone 1000", "set-gamepad rapid_fire_hz 20"))
            pad_replies.extend(replies)
            live = ask(conf, "gamepad")
            persisted = (state(root) / "pad.conf").read_text()
            if ("deadzone=1000" not in live or "rapid_fire_hz=20" not in live
                    or "deadzone=1000\n" not in persisted or "rapid_fire_hz=20\n" not in persisted):
                pad_losses.append((live, persisted))
        check("concurrent gamepad edits are both retained live and on disk",
              not pad_losses, pad_losses[:1])
        check("all concurrent gamepad edits answered OK", all(r == "OK" for r in pad_replies),
              pad_replies)
    finally:
        stop(proc)


def s_pad(root, binary):
    base_tree(root)
    fifo = make_pad(root)
    writer = os.open(fifo, os.O_RDWR)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts with a fake gamepad"):
            return
        ready = wait_until(lambda: "present=1" in ask(conf, "gamepad"))
        check("controller is discovered by its exact name",
              ready and "gamepad controller ready at /dev/input/event7" in log(root), log(root))
        check("the exclusive grab is taken exactly once",
              [line for line in pad_audit(root) if line.startswith("grab ")] == ["grab 1"],
              pad_audit(root))

        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0),
                            (EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        check("plain button batch reaches the virtual pad",
              wait_until(lambda: len(pad_events(root)) >= 3), pad_events(root))
        plain = pad_events(root)
        check("press and release are unchanged with one SYN_REPORT",
              plain == [(EV_KEY, BTN_A, 1), (EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)],
              plain)

        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0)])
        wait_until(lambda: len(pad_events(root)) >= 5)
        r = ask(conf, "set-gamepad locked 1")
        check("locking the held button is accepted", r == "OK", r)
        before_release = len(pad_events(root))
        send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        wait_until(lambda: len(pad_events(root)) > before_release)
        time.sleep(0.05)
        states = {code: 0 for code in PAD_BUTTONS}
        for event_type, code, value in pad_events(root):
            if event_type == EV_KEY and code in states:
                states[code] = value
        check("a setting change cannot strand a physically held button",
              all(value == 0 for value in states.values()), states)
        r = ask(conf, "gamepad-reset")
        check("gamepad lock is cleared before key mapping", r == "OK", r)

        check("no keyboard exists before a key mapping is used",
              not any(line == "setup Sugar Toolbox Keyboard" for line in pad_audit(root)),
              pad_audit(root))
        r = ask(conf, "set-keymap btn_b key:28")
        check("a keyboard mapping is accepted", r == "OK", r)
        mark = len(device_events(root, KEYBOARD_NAME))
        send_input(writer, [(EV_KEY, BTN_B, 1), (EV_SYN, SYN_REPORT, 0),
                            (EV_KEY, BTN_B, 0), (EV_SYN, SYN_REPORT, 0)])
        check("a mapped button emits a key on a separate keyboard",
              wait_until(lambda: [e for e in device_events(root, KEYBOARD_NAME)[mark:]
                                  if e[0] == EV_KEY and e[1] == KEY_ENTER] ==
                         [(EV_KEY, KEY_ENTER, 1), (EV_KEY, KEY_ENTER, 0)]),
              device_events(root, KEYBOARD_NAME)[mark:])
        check("the keyboard is its own device, not the virtual pad",
              any(line == "setup Sugar Toolbox Keyboard" for line in pad_audit(root))
              and all(line != "setup Sugar Toolbox Gamepad KEY_ENTER" for line in pad_audit(root)),
              pad_audit(root))

        r = ask(conf, "set-keymap btn_a key:28")
        check("a second button can share the mapped key", r == "OK", r)
        mark = len(device_events(root, KEYBOARD_NAME))
        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_KEY, BTN_B, 1),
                            (EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        check("a shared key stays down until its last button is released",
              wait_until(lambda: len([e for e in device_events(root, KEYBOARD_NAME)[mark:]
                                      if e[0] == EV_KEY and e[1] == KEY_ENTER]) >= 1)
              and [e for e in device_events(root, KEYBOARD_NAME)[mark:]
                   if e[0] == EV_KEY and e[1] == KEY_ENTER] == [(EV_KEY, KEY_ENTER, 1)],
              device_events(root, KEYBOARD_NAME)[mark:])
        send_input(writer, [(EV_KEY, BTN_B, 0), (EV_SYN, SYN_REPORT, 0)])
        check("releasing the last button lifts the shared key",
              wait_until(lambda: [e for e in device_events(root, KEYBOARD_NAME)[mark:]
                                  if e[0] == EV_KEY and e[1] == KEY_ENTER] ==
                         [(EV_KEY, KEY_ENTER, 1), (EV_KEY, KEY_ENTER, 0)]),
              device_events(root, KEYBOARD_NAME)[mark:])

        r = ask(conf, "set-keymap no_such_button key:28")
        check("an unknown mapping button is refused", r == "ERR unknown button", r)
        (root / "fail-uinput").write_text("")
        r = ask(conf, "set-keymap btn_a touch:0:100:200")
        check("a touch mapping reports an unwritable uinput node",
              r == "ERR could not create the touch device for panel 0", r)
        (root / "fail-uinput").unlink()

        r = ask(conf, "set-keymap btn_a touch:0:100:200")
        check("a touch mapping is accepted", r == "OK", r)
        check("accepting a touch mapping creates its panel once, and no other",
              wait_until(lambda: device_life(root, TOUCH1_NAME) == ["create"])
              and [line for line in pad_audit(root) if line.startswith("setup hyn_ts")] == ["setup hyn_ts"],
              (device_life(root, TOUCH1_NAME), pad_audit(root)))

        (root / "fail-touch").write_text("")
        r = ask(conf, "set-keymap btn_a touch:1:540:620")
        check("moving a touch mapping to the other panel is accepted", r == "OK", r)
        check("the panel nothing maps to any more is removed",
              wait_until(lambda: device_life(root, TOUCH1_NAME) == ["create", "destroy"]),
              device_life(root, TOUCH1_NAME))
        check("a creation failure in the pad thread leaves the controller grabbed",
              wait_until(lambda: "setup hyn_ts2" in pad_audit(root))
              and "present=1" in ask(conf, "gamepad")
              and [line for line in pad_audit(root) if line.startswith("grab ")] == ["grab 1"]
              and device_life(root, TOUCH2_NAME) == [],
              pad_audit(root))
        (root / "fail-touch").unlink()
        mark = len(device_events(root, TOUCH2_NAME))
        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0)])
        expected_down = [(EV_ABS, ABS_MT_SLOT, 0),
                         (EV_ABS, ABS_MT_POSITION_X, 540),
                         (EV_ABS, ABS_MT_POSITION_Y, 620),
                         (EV_KEY, BTN_TOUCH, 1)]
        check("a mapped button touches the named second panel",
              wait_until(lambda: all(event in device_events(root, TOUCH2_NAME)[mark:]
                                     for event in expected_down))
              and "setup hyn_ts2" in pad_audit(root)
              and f"abs {ABS_MT_POSITION_Y} 1240" in pad_audit(root),
              device_events(root, TOUCH2_NAME)[mark:])
        down_ids = [value for event_type, code, value in device_events(root, TOUCH2_NAME)[mark:]
                    if event_type == EV_ABS and code == ABS_MT_TRACKING_ID and value > 0]
        check("touch down uses a nonzero tracking ID", len(down_ids) == 1, down_ids)

        mark = len(device_events(root, TOUCH2_NAME))
        r = ask(conf, "set-keymap btn_x none")
        check("changing an unrelated mapping is accepted", r == "OK", r)
        check("a mapping change releases a held touch through neutralisation",
              wait_until(lambda: (EV_ABS, ABS_MT_TRACKING_ID, -1) in
                         device_events(root, TOUCH2_NAME)[mark:])
              and (EV_ABS, ABS_MT_SLOT, 0) in device_events(root, TOUCH2_NAME)[mark:]
              and (EV_KEY, BTN_TOUCH, 0) in device_events(root, TOUCH2_NAME)[mark:],
              device_events(root, TOUCH2_NAME)[mark:])
        send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])

        r = ask(conf, "set-keymap btn_a touch:1:100:200")
        check("first simultaneous touch mapping is accepted", r == "OK", r)
        r = ask(conf, "set-keymap btn_b touch:1:300:400")
        check("second simultaneous touch mapping is accepted", r == "OK", r)
        mark = len(device_events(root, TOUCH2_NAME))
        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_KEY, BTN_B, 1),
                            (EV_SYN, SYN_REPORT, 0)])

        def two_slots_down():
            events = device_events(root, TOUCH2_NAME)[mark:]
            slots = [value for event_type, code, value in events
                     if event_type == EV_ABS and code == ABS_MT_SLOT]
            ids = [value for event_type, code, value in events
                   if event_type == EV_ABS and code == ABS_MT_TRACKING_ID and value > 0]
            return slots == [0, 1] and len(ids) == 2 and ids[0] != ids[1]

        check("two held touch mappings occupy different slots and tracking IDs",
              wait_until(two_slots_down), device_events(root, TOUCH2_NAME)[mark:])
        release_mark = len(device_events(root, TOUCH2_NAME))
        send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        wait_until(lambda: (EV_ABS, ABS_MT_TRACKING_ID, -1) in
                   device_events(root, TOUCH2_NAME)[release_mark:])
        release_events = [(code, value)
                          for event_type, code, value in device_events(root, TOUCH2_NAME)[release_mark:]
                          if event_type == EV_ABS and code in (ABS_MT_SLOT, ABS_MT_TRACKING_ID)]
        check("releasing one touch does not lift the other slot",
              release_events == [(ABS_MT_SLOT, 0), (ABS_MT_TRACKING_ID, -1)], release_events)
        release_touch = [value for event_type, code, value in
                         device_events(root, TOUCH2_NAME)[release_mark:]
                         if event_type == EV_KEY and code == BTN_TOUCH]
        check("releasing one of two touches leaves BTN_TOUCH set", release_touch == [], release_touch)

        old_writer = writer
        fifo.unlink()
        os.mkfifo(fifo)
        writer = os.open(fifo, os.O_RDWR)
        os.close(old_writer)
        recovered = wait_until(lambda: len(
            [line for line in pad_audit(root) if line.startswith("grab ")]) >= 3)
        grabs = [line for line in pad_audit(root) if line.startswith("grab ")]
        check("controller loss releases the grab before reopening it",
              recovered and grabs == ["grab 1", "grab 0", "grab 1"], pad_audit(root))
        drop_events = [(code, value)
                       for event_type, code, value in device_events(root, TOUCH2_NAME)[release_mark:]
                       if event_type == EV_ABS and code in (ABS_MT_SLOT, ABS_MT_TRACKING_ID)]
        check("controller loss releases every still-held touch slot before closing",
              drop_events[-2:] == [(ABS_MT_SLOT, 1), (ABS_MT_TRACKING_ID, -1)], drop_events)
        check("the last touch lift clears BTN_TOUCH",
              (EV_KEY, BTN_TOUCH, 0) in device_events(root, TOUCH2_NAME)[release_mark:],
              device_events(root, TOUCH2_NAME)[release_mark:])
        r = ask(conf, "keymap")
        check("keymap reports the persisted table",
              "btn_a=touch:1:100:200" in r and "btn_b=touch:1:300:400" in r, r)
        r = ask(conf, "keymap-reset")
        check("keymap reset succeeds", r == "OK", r)
        r = ask(conf, "keymap")
        check("keymap reset restores every default",
              r == "OK keymap btn_a=none btn_b=none btn_x=none btn_y=none btn_tl=none "
                 "btn_tr=none btn_select=none btn_start=none btn_mode=none "
                 "btn_thumbl=none btn_thumbr=none", r)
        power_path = root / "sys/devices/platform/soc/soc:gamepad_upgrade/mcu_power_on"
        check("controller loss power-cycles the MCU with 0 then 1",
              power_path.read_text() == "0\n1\n", power_path.read_text())
        check("recovery never opens or writes upgrade_mode",
              not any(line.startswith("upgrade_open") for line in pad_audit(root))
              and not (root / "sys/devices/platform/soc/soc:gamepad_upgrade/upgrade_mode").exists(),
              pad_audit(root))
        check("daemon stays up through controller recovery", proc.poll() is None)
    finally:
        stop(proc)
        os.close(writer)

def s_pad_write_recovery(root, binary):
    base_tree(root)
    fifo = make_pad(root)
    writer = os.open(fifo, os.O_RDWR)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts for virtual-device write failures"):
            return
        wait_until(lambda: "present=1" in ask(conf, "gamepad"))

        check("keyboard mapping accepted for write recovery", ask(conf, "set-keymap btn_a key:28") == "OK")
        tap(writer, BTN_A)
        check("keyboard created before its write failure",
              wait_until(lambda: device_life(root, KEYBOARD_NAME) == ["create"]),
              device_life(root, KEYBOARD_NAME))
        (root / "fail-key-write").write_text("")
        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0)])
        check("a failed keyboard write closes only the keyboard",
              wait_until(lambda: device_life(root, KEYBOARD_NAME)[-1:] == ["destroy"])
              and [line for line in pad_audit(root) if line.startswith("grab ")] == ["grab 1"],
              pad_audit(root))
        (root / "fail-key-write").unlink()
        send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        tap(writer, BTN_A)
        check("a later mapped key recreates the keyboard",
              wait_until(lambda: device_life(root, KEYBOARD_NAME)[-1:] == ["create"]),
              device_life(root, KEYBOARD_NAME))

        check("touch mapping accepted for write recovery",
              ask(conf, "set-keymap btn_b touch:0:100:200") == "OK")
        tap(writer, BTN_B)
        check("touchscreen created before its write failure",
              wait_until(lambda: device_life(root, TOUCH1_NAME) == ["create"]),
              device_life(root, TOUCH1_NAME))
        touch_mark = len(device_events(root, TOUCH1_NAME))
        send_input(writer, [(EV_KEY, BTN_B, 1), (EV_SYN, SYN_REPORT, 0)])
        wait_until(lambda: any(event_type == EV_KEY and code == BTN_TOUCH and value == 1
                               for event_type, code, value in
                               device_events(root, TOUCH1_NAME)[touch_mark:]))
        (root / "fail-touch-write").write_text("")
        send_input(writer, [(EV_KEY, BTN_B, 0), (EV_SYN, SYN_REPORT, 0)])
        check("a failed touch write closes only the touchscreen",
              wait_until(lambda: device_life(root, TOUCH1_NAME)[-1:] == ["destroy"])
              and [line for line in pad_audit(root) if line.startswith("grab ")] == ["grab 1"],
              pad_audit(root))
        (root / "fail-touch-write").unlink()
        tap(writer, BTN_B)
        check("a later mapped touch recreates the touchscreen",
              wait_until(lambda: device_life(root, TOUCH1_NAME)[-1:] == ["create"]),
              device_life(root, TOUCH1_NAME))
        check("virtual-device write failures never release the controller grab",
              [line for line in pad_audit(root) if line.startswith("grab ")] == ["grab 1"]
              and proc.poll() is None, pad_audit(root))
    finally:
        stop(proc)
        os.close(writer)


def tap(writer, button):
    send_input(writer, [(EV_KEY, button, 1), (EV_SYN, SYN_REPORT, 0),
                        (EV_KEY, button, 0), (EV_SYN, SYN_REPORT, 0)])


def move(writer, axis, value):
    send_input(writer, [(EV_ABS, axis, value), (EV_SYN, SYN_REPORT, 0)])


def hold_stick(writer, axis, value, seconds):
    move(writer, axis, value)
    time.sleep(seconds)
    move(writer, axis, 0)
    time.sleep(0.1)


def settle(writer):
    """Lets the frame that releases everything, which every setting change
    queues, land before a baseline is taken."""
    tap(writer, BTN_THUMBR)
    time.sleep(0.05)


def settled(writer, root):
    """Taps an unmapped button and waits until it has been through the pad
    thread. Every setting change queues a frame that releases everything, and
    the pad thread writes that frame before it forwards anything later, so once
    the tap is through, so is the change."""
    mark = len(pad_events(root))
    tap(writer, BTN_THUMBR)
    return wait_until(lambda: (EV_KEY, BTN_THUMBR, 0) in new_events(root, PAD_NAME, mark))


def real(events):
    """Events without their SYN_REPORTs."""
    return [e for e in events if e[0] != EV_SYN]


def s_pad_mouse(root, binary):
    """Mouse mode end to end: a pointer Android will adopt, a speed rather than
    a position, clicks, scroll, and a clean way back out."""
    base_tree(root)
    fifo = make_pad(root)
    writer = os.open(fifo, os.O_RDWR)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts with a fake gamepad"):
            return
        wait_until(lambda: "present=1" in ask(conf, "gamepad"))
        settle(writer)

        n = len(pad_events(root))
        move(writer, ABS_X, 20000)
        check("with mouse mode off the left stick reaches the pad",
              wait_until(lambda: (EV_ABS, ABS_X, 20000) in new_events(root, PAD_NAME, n)),
              real(new_events(root, PAD_NAME, n)))
        move(writer, ABS_X, 0)
        wait_until(lambda: (EV_ABS, ABS_X, 0) in new_events(root, PAD_NAME, n))

        r = ask(conf, "set-gamepad mouse_mode 1")
        settle(writer)
        check("switching mouse mode on creates the pointer before anything moves",
              r == "OK" and device_life(root, MOUSE_NAME)[-1:] == ["create"],
              (r, device_life(root, MOUSE_NAME)))

        # A held deflection is a speed: many small steps, not one huge jump.
        before = len(mouse_events(root))
        pad_before = len(pad_events(root))
        hold_stick(writer, ABS_X, 32767, 0.5)
        steps = [v for kind, code, v in real(new_events(root, MOUSE_NAME, before))
                 if kind == EV_REL and code == REL_X]
        check("a held stick moves the pointer in small steps",
              15 <= len(steps) <= 35 and all(0 < v <= 29 for v in steps), steps[:12])
        check("about 1440 pixels a second at full deflection",
              620 <= sum(steps) <= 820, sum(steps))
        check("the left stick is no longer forwarded to the pad",
              not any(kind == EV_ABS and code in (ABS_X, ABS_Y)
                      for kind, code, _ in new_events(root, PAD_NAME, pad_before)),
              real(new_events(root, PAD_NAME, pad_before)))

        before = len(mouse_events(root))
        hold_stick(writer, ABS_Y, -32767, 0.25)
        upward = [v for kind, code, v in real(new_events(root, MOUSE_NAME, before))
                  if kind == EV_REL and code == REL_Y]
        check("pushing the stick up moves the pointer up",
              upward and all(v < 0 for v in upward), upward[:8])

        settled = len(mouse_events(root))
        time.sleep(0.25)
        check("the pointer stops when the stick is released",
              len(mouse_events(root)) == settled, len(mouse_events(root)) - settled)

        # Clicks.
        m0, p0 = len(mouse_events(root)), len(pad_events(root))
        tap(writer, BTN_A)
        time.sleep(0.05)
        left = [v for _, c, v in new_events(root, MOUSE_NAME, m0) if c == BTN_LEFT]
        check("A is a left click on the pointer, not a pad button",
              left == [1, 0] and not any(c == BTN_A for _, c, _ in new_events(root, PAD_NAME, p0)),
              (left, real(new_events(root, PAD_NAME, p0))))

        m0 = len(mouse_events(root))
        tap(writer, BTN_B)
        time.sleep(0.05)
        right = [v for _, c, v in new_events(root, MOUSE_NAME, m0) if c == BTN_RIGHT]
        check("B is a right click", right == [1, 0], right)

        m0, p0 = len(mouse_events(root)), len(pad_events(root))
        tap(writer, BTN_X)
        time.sleep(0.05)
        check("the other face buttons stay on the pad",
              real(new_events(root, PAD_NAME, p0)) == [(EV_KEY, BTN_X, 1), (EV_KEY, BTN_X, 0)]
              and new_events(root, MOUSE_NAME, m0) == [],
              (real(new_events(root, PAD_NAME, p0)), new_events(root, MOUSE_NAME, m0)))

        # The D-pad scrolls one notch per direction.
        m0, p0 = len(mouse_events(root)), len(pad_events(root))
        for value in (-1, 0, 1, 0):
            move(writer, ABS_HAT0Y, value)
        for value in (1, 0, -1, 0):
            move(writer, ABS_HAT0X, value)
        time.sleep(0.05)
        wheels = [(c, v) for k, c, v in real(new_events(root, MOUSE_NAME, m0)) if k == EV_REL]
        check("the D-pad scrolls one notch per direction and nothing on release",
              wheels == [(REL_WHEEL, 1), (REL_WHEEL, -1), (REL_HWHEEL, 1), (REL_HWHEEL, -1)], wheels)
        check("the D-pad is no longer a D-pad",
              not any(c in (ABS_HAT0X, ABS_HAT0Y) for _, c, _ in new_events(root, PAD_NAME, p0)),
              real(new_events(root, PAD_NAME, p0)))

        p0 = len(pad_events(root))
        move(writer, ABS_RX, 5000)
        check("the right stick still reaches the pad",
              wait_until(lambda: (EV_ABS, ABS_RX, 5000) in new_events(root, PAD_NAME, p0)))
        move(writer, ABS_RX, 0)
        wait_until(lambda: (EV_ABS, ABS_RX, 0) in new_events(root, PAD_NAME, p0))

        ask(conf, "set-gamepad locked 2")
        settle(writer)
        m0, p0 = len(mouse_events(root)), len(pad_events(root))
        tap(writer, BTN_B)
        time.sleep(0.05)
        check("a locked button does not click",
              new_events(root, MOUSE_NAME, m0) == [] and new_events(root, PAD_NAME, p0) == [],
              (new_events(root, MOUSE_NAME, m0), real(new_events(root, PAD_NAME, p0))))
        ask(conf, "set-gamepad locked 0")
        settle(writer)

        # Rapid fire on a click button is an auto-clicker: one event a frame,
        # lifting on one tick and clicking on the next.
        ask(conf, "set-gamepad rapid_fire_hz 20")
        ask(conf, "set-gamepad rapid_fire_mask 1")
        settle(writer)
        m0 = len(mouse_events(root))
        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.5)
        send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.05)
        clicks = button_frames(framed_events(root, MOUSE_NAME, m0), BTN_LEFT)
        left = [value for _, value in clicks]
        # The last frame is the physical release, which may repeat the lift of
        # the tick before it. Everything up to there alternates.
        check("rapid fire keeps clicking and ends released",
              7 <= left.count(1) <= 11 and left[0] == 1 and left[-1] == 0 and
              all(a != b for a, b in zip(left[:-2], left[1:-1])), clicks)
        check("each click frame carries one event, not a release and a press",
              all(count == 1 for count, _ in clicks), clicks)
        ask(conf, "set-gamepad rapid_fire_hz 0")
        ask(conf, "set-gamepad rapid_fire_mask 0")
        settle(writer)

        # A setting changed while the click is held.
        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.05)
        m0 = len(mouse_events(root))
        ask(conf, "set-gamepad deadzone 1000")
        settle(writer)
        send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.05)
        left = [v for _, c, v in new_events(root, MOUSE_NAME, m0) if c == BTN_LEFT]
        check("a setting change cannot leave a click held",
              left and left.count(1) == 0 and left[-1] == 0, left)
        ask(conf, "set-gamepad deadzone 0")
        settle(writer)

        r = ask(conf, "set-gamepad mouse_mode 0")
        settle(writer)
        p0 = len(pad_events(root))
        move(writer, ABS_X, 20000)
        check("switching it off gives the stick back to the pad",
              r == "OK" and wait_until(lambda: (EV_ABS, ABS_X, 20000) in new_events(root, PAD_NAME, p0)))
        check("and the pointer is removed", device_life(root, MOUSE_NAME)[-1:] == ["destroy"],
              device_life(root, MOUSE_NAME))
        move(writer, ABS_X, 0)
        wait_until(lambda: (EV_ABS, ABS_X, 0) in new_events(root, PAD_NAME, p0))
        m0 = len(mouse_events(root))
        tap(writer, BTN_A)
        time.sleep(0.1)
        check("and nothing more reaches the pointer", len(mouse_events(root)) == m0)

        # Saved as on: the pointer is there at the next start, before any motion.
        ask(conf, "set-gamepad mouse_mode 1")
        stop(proc)
        proc, conf = start(root, binary)
        check("a saved mouse mode creates the pointer at the next start",
              conf is not None and wait_until(lambda: device_life(root, MOUSE_NAME)[-1:] == ["create"]),
              device_life(root, MOUSE_NAME))
        check("daemon still up", proc.poll() is None)
    finally:
        stop(proc)
        os.close(writer)


def s_pad_shoulder_and_deadzone(root, binary):
    """The shoulder trade, bumper for trigger on each side, and a deadzone
    that lets the stick come back to rest."""
    base_tree(root)
    fifo = make_pad(root)
    writer = os.open(fifo, os.O_RDWR)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts with a fake gamepad"):
            return
        wait_until(lambda: "present=1" in ask(conf, "gamepad"))
        settle(writer)

        ask(conf, "set-gamepad deadzone 5000")
        settle(writer)
        n = len(pad_events(root))
        move(writer, ABS_X, 9000)
        wait_until(lambda: (EV_ABS, ABS_X, 9000) in new_events(root, PAD_NAME, n))
        n = len(pad_events(root))
        move(writer, ABS_X, 4000)
        check("a stick drifting back into the deadzone is shown at rest",
              wait_until(lambda: (EV_ABS, ABS_X, 0) in new_events(root, PAD_NAME, n)),
              real(new_events(root, PAD_NAME, n)))

        move(writer, ABS_X, 20000)
        wait_until(lambda: (EV_ABS, ABS_X, 20000) in new_events(root, PAD_NAME, n))
        n = len(pad_events(root))
        move(writer, ABS_X, 3000)
        check("every return into the zone comes back to rest",
              wait_until(lambda: (EV_ABS, ABS_X, 0) in new_events(root, PAD_NAME, n)),
              real(new_events(root, PAD_NAME, n)))

        ask(conf, "set-gamepad deadzone 0")
        settle(writer)
        n = len(pad_events(root))
        move(writer, ABS_X, 4000)
        check("without a deadzone the same value passes unchanged",
              wait_until(lambda: (EV_ABS, ABS_X, 4000) in new_events(root, PAD_NAME, n)))
        move(writer, ABS_X, 0)
        wait_until(lambda: (EV_ABS, ABS_X, 0) in new_events(root, PAD_NAME, n))

        ask(conf, "set-gamepad l1l2_swap 1")
        settle(writer)
        n = len(pad_events(root))
        tap(writer, BTN_TL)
        time.sleep(0.05)
        seen = [e for e in real(new_events(root, PAD_NAME, n)) if e[1] in (BTN_TL, ABS_Z)]
        check("a bumper is pressed as its trigger",
              seen == [(EV_ABS, ABS_Z, 255), (EV_ABS, ABS_Z, 0)], seen)

        n = len(pad_events(root))
        move(writer, ABS_Z, 255)
        time.sleep(0.02)
        move(writer, ABS_Z, 0)
        time.sleep(0.05)
        seen = [e for e in real(new_events(root, PAD_NAME, n)) if e[1] in (BTN_TL, ABS_Z)]
        check("a trigger is pulled as its bumper",
              seen == [(EV_KEY, BTN_TL, 1), (EV_KEY, BTN_TL, 0)], seen)

        n = len(pad_events(root))
        move(writer, ABS_Z, 100)
        move(writer, ABS_Z, 0)
        time.sleep(0.05)
        seen = [e for e in real(new_events(root, PAD_NAME, n)) if e[1] in (BTN_TL, ABS_Z)]
        check("a trigger counts as pressed only past half travel", seen == [], seen)

        n = len(pad_events(root))
        tap(writer, BTN_TR)
        time.sleep(0.02)
        move(writer, ABS_RZ, 255)
        time.sleep(0.02)
        move(writer, ABS_RZ, 0)
        time.sleep(0.05)
        seen = [e for e in real(new_events(root, PAD_NAME, n)) if e[1] in (BTN_TR, ABS_RZ)]
        check("the right side trades the same way",
              seen == [(EV_ABS, ABS_RZ, 255), (EV_ABS, ABS_RZ, 0),
                       (EV_KEY, BTN_TR, 1), (EV_KEY, BTN_TR, 0)], seen)

        n = len(pad_events(root))
        tap(writer, BTN_A)
        time.sleep(0.05)
        check("the face buttons are not part of the trade",
              real(new_events(root, PAD_NAME, n)) == [(EV_KEY, BTN_A, 1), (EV_KEY, BTN_A, 0)],
              real(new_events(root, PAD_NAME, n)))

        ask(conf, "set-gamepad locked 16")
        settle(writer)
        n = len(pad_events(root))
        tap(writer, BTN_TL)
        move(writer, ABS_Z, 255)
        move(writer, ABS_Z, 0)
        time.sleep(0.05)
        seen = [e for e in real(new_events(root, PAD_NAME, n)) if e[1] in (BTN_TL, ABS_Z)]
        check("a locked bumper is silent from the bumper and from the trigger", seen == [], seen)
        ask(conf, "set-gamepad locked 0")
        settle(writer)

        send_input(writer, [(EV_KEY, BTN_TL, 1), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.05)
        ask(conf, "set-gamepad l1l2_swap 0")
        settle(writer)
        send_input(writer, [(EV_KEY, BTN_TL, 0), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.05)
        states = {}
        for _, code, value in pad_events(root):
            if code in (BTN_TL, ABS_Z):
                states[code] = value
        check("changing the trade while a bumper is held leaves nothing stuck",
              states.get(BTN_TL) == 0 and states.get(ABS_Z) == 0, states)

        n = len(pad_events(root))
        tap(writer, BTN_TL)
        time.sleep(0.02)
        move(writer, ABS_Z, 200)
        time.sleep(0.02)
        move(writer, ABS_Z, 0)
        time.sleep(0.05)
        check("with the trade off both are themselves again",
              real(new_events(root, PAD_NAME, n)) == [(EV_KEY, BTN_TL, 1), (EV_KEY, BTN_TL, 0),
                                                     (EV_ABS, ABS_Z, 200), (EV_ABS, ABS_Z, 0)],
              real(new_events(root, PAD_NAME, n)))
        check("daemon still up", proc.poll() is None)
    finally:
        stop(proc)
        os.close(writer)


def s_pad_keymap(root, binary):
    """Key mapping against the running daemon: a button with no mapping stays
    itself, and the virtual devices a mapping needs exist before the first
    press and for exactly as long as something maps to them."""
    base_tree(root)
    fifo = make_pad(root)
    writer = os.open(fifo, os.O_RDWR)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts for key mapping"):
            return
        wait_until(lambda: "present=1" in ask(conf, "gamepad"))
        settle(writer)

        def keys():
            return [e for e in device_events(root, KEYBOARD_NAME) if e[0] == EV_KEY]

        def touches():
            return [value for _, code, value in device_events(root, TOUCH2_NAME) if code == BTN_TOUCH]

        def lives():
            return {name: device_life(root, name)
                    for name in (KEYBOARD_NAME, TOUCH1_NAME, TOUCH2_NAME)}

        def grabs_so_far():
            return [line for line in pad_audit(root) if line.startswith("grab ")]

        check("with nothing mapped there is no keyboard and no virtual panel",
              lives() == {KEYBOARD_NAME: [], TOUCH1_NAME: [], TOUCH2_NAME: []}, lives())

        r = ask(conf, "set-keymap btn_a key:28")
        check("a key mapping is accepted", r == "OK", r)
        check("its keyboard exists before any press, and has been sent nothing",
              wait_until(lambda: device_life(root, KEYBOARD_NAME) == ["create"])
              and device_events(root, KEYBOARD_NAME) == [],
              (device_life(root, KEYBOARD_NAME), device_events(root, KEYBOARD_NAME)))
        tap(writer, BTN_A)
        check("the first press arrives on the keyboard that was already there",
              wait_until(lambda: keys() == [(EV_KEY, KEY_ENTER, 1), (EV_KEY, KEY_ENTER, 0)])
              and device_life(root, KEYBOARD_NAME) == ["create"],
              (device_life(root, KEYBOARD_NAME), device_events(root, KEYBOARD_NAME)))

        r = ask(conf, "set-gamepad deadzone 1000")
        check("an unrelated gamepad setting leaves the keyboard open",
              r == "OK" and settled(writer, root)
              and device_life(root, KEYBOARD_NAME) == ["create"],
              device_life(root, KEYBOARD_NAME))
        tap(writer, BTN_A)
        check("and the next press is not spent recreating it",
              wait_until(lambda: keys() == [(EV_KEY, KEY_ENTER, 1), (EV_KEY, KEY_ENTER, 0)] * 2)
              and device_life(root, KEYBOARD_NAME) == ["create"],
              (device_life(root, KEYBOARD_NAME), keys()))

        r = ask(conf, "set-keymap btn_b key:28")
        check("a second button on the same key keeps the keyboard",
              r == "OK" and settled(writer, root)
              and device_life(root, KEYBOARD_NAME) == ["create"],
              device_life(root, KEYBOARD_NAME))
        r = ask(conf, "set-keymap btn_b none")
        check("and so does taking that button off again",
              r == "OK" and settled(writer, root)
              and device_life(root, KEYBOARD_NAME) == ["create"],
              device_life(root, KEYBOARD_NAME))

        r = ask(conf, "set-keymap btn_a key:30")
        through = settled(writer, root)
        audit = pad_audit(root)
        check("the keyboard is rebuilt for the new key set, and only for that",
              r == "OK" and through
              and device_life(root, KEYBOARD_NAME) == ["create", "destroy", "create"]
              and audit.count("keybit 28") == 1 and audit.count("keybit 30") == 1,
              (device_life(root, KEYBOARD_NAME),
               [line for line in audit if line.startswith("keybit ")]))
        mark = len(device_events(root, KEYBOARD_NAME))
        tap(writer, BTN_A)
        check("the rebuilt keyboard sends the new key",
              wait_until(lambda: [e for e in device_events(root, KEYBOARD_NAME)[mark:] if e[0] == EV_KEY]
                         == [(EV_KEY, KEY_A, 1), (EV_KEY, KEY_A, 0)]),
              device_events(root, KEYBOARD_NAME)[mark:])

        r = ask(conf, "set-keymap btn_x touch:1:540:620")
        check("a touch mapping is accepted", r == "OK", r)
        check("its panel exists before any press, and has been sent nothing",
              wait_until(lambda: device_life(root, TOUCH2_NAME) == ["create"])
              and device_events(root, TOUCH2_NAME) == [],
              (device_life(root, TOUCH2_NAME), device_events(root, TOUCH2_NAME)))
        tap(writer, BTN_X)
        check("the first touch arrives on the panel that was already there",
              wait_until(lambda: touches() == [1, 0])
              and device_life(root, TOUCH2_NAME) == ["create"],
              (device_life(root, TOUCH2_NAME), device_events(root, TOUCH2_NAME)))

        r = ask(conf, "set-keymap btn_a key:28")
        check("a key mapping beside the touch mapping keeps the panel and brings the keyboard back",
              r == "OK" and settled(writer, root)
              and device_life(root, TOUCH2_NAME) == ["create"]
              and device_life(root, KEYBOARD_NAME)[-1:] == ["create"],
              (device_life(root, KEYBOARD_NAME), device_life(root, TOUCH2_NAME)))
        r = ask(conf, "set-keymap btn_y touch:0:100:200")
        check("a touch mapping on the other panel is accepted", r == "OK", r)
        check("and that panel exists before any press too",
              wait_until(lambda: device_life(root, TOUCH1_NAME) == ["create"])
              and device_events(root, TOUCH1_NAME) == [],
              (device_life(root, TOUCH1_NAME), device_events(root, TOUCH1_NAME)))

        for button, name in ((BTN_MODE, "Mode"), (BTN_THUMBL, "the left stick click")):
            pad_mark, key_mark = len(pad_events(root)), len(device_events(root, KEYBOARD_NAME))
            tap(writer, button)
            check(f"{name} has no mapping and is itself while four buttons are mapped",
                  wait_until(lambda: real(new_events(root, PAD_NAME, pad_mark))
                             == [(EV_KEY, button, 1), (EV_KEY, button, 0)])
                  and device_events(root, KEYBOARD_NAME)[key_mark:] == [],
                  (real(new_events(root, PAD_NAME, pad_mark)),
                   device_events(root, KEYBOARD_NAME)[key_mark:]))

        r = ask(conf, "keymap-reset")
        through = settled(writer, root)
        after = lives()
        check("a reset removes the keyboard and both virtual panels",
              r == "OK" and through
              and all(events[-1:] == ["destroy"] for events in after.values()), after)
        check("the pad itself is untouched by all of this",
              grabs_so_far() == ["grab 1"] and "present=1" in ask(conf, "gamepad")
              and proc.poll() is None,
              (grabs_so_far(), ask(conf, "gamepad")))

        # A mapping saved before a restart: its devices are there at the next
        # start, before anything is pressed.
        ask(conf, "set-keymap btn_a key:28")
        ask(conf, "set-keymap btn_x touch:1:540:620")
        stop(proc)
        keyboard_mark = len(device_events(root, KEYBOARD_NAME))
        touch_mark = len(device_events(root, TOUCH2_NAME))
        creates_before = {name: device_life(root, name).count("create")
                          for name in (KEYBOARD_NAME, TOUCH2_NAME)}
        # The stopped daemon's conf still names its port and token, and
        # start() takes the first conf it finds.
        (state(root) / "helper.conf").unlink()
        proc, conf = start(root, binary)

        def recreated():
            return all(device_life(root, name).count("create") == creates_before[name] + 1
                       for name in creates_before)

        check("a saved mapping has its keyboard and its panel at the next start, before any press",
              conf is not None and wait_until(
                  lambda: "present=1" in ask(conf, "gamepad") and recreated())
              and device_events(root, KEYBOARD_NAME)[keyboard_mark:] == []
              and device_events(root, TOUCH2_NAME)[touch_mark:] == [],
              (lives(), device_events(root, KEYBOARD_NAME)[keyboard_mark:],
               device_events(root, TOUCH2_NAME)[touch_mark:]))
        tap(writer, BTN_A)
        tap(writer, BTN_X)
        check("and the first press of each arrives",
              wait_until(lambda: [e for e in device_events(root, KEYBOARD_NAME)[keyboard_mark:] if e[0] == EV_KEY]
                         == [(EV_KEY, KEY_ENTER, 1), (EV_KEY, KEY_ENTER, 0)]
                         and [value for _, code, value in device_events(root, TOUCH2_NAME)[touch_mark:]
                              if code == BTN_TOUCH] == [1, 0]),
              (device_events(root, KEYBOARD_NAME)[keyboard_mark:],
               device_events(root, TOUCH2_NAME)[touch_mark:]))
        check("daemon still up", proc.poll() is None)
    finally:
        stop(proc)
        os.close(writer)


def s_pad_rapid_fire(root, binary):
    """Rapid fire frame by frame: a held button is lifted on one tick and
    pressed on the next, one event per frame, as many times a second as the
    setting says, and the physical release always ends it released."""
    base_tree(root)
    fifo = make_pad(root)
    writer = os.open(fifo, os.O_RDWR)
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts for rapid fire"):
            return
        wait_until(lambda: "present=1" in ask(conf, "gamepad"))
        settle(writer)

        def burst(hz, seconds):
            """Holds A with rapid fire at hz for a while, and returns the
            pad's frames from the press on, the physical release included."""
            ask(conf, f"set-gamepad rapid_fire_hz {hz}")
            settle(writer)
            mark = len(pad_events(root))
            send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0)])
            time.sleep(seconds)
            send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
            time.sleep(0.05)
            return framed_events(root, PAD_NAME, mark)

        def button_states():
            states = {code: 0 for code in PAD_BUTTONS}
            for kind, code, value in pad_events(root):
                if kind == EV_KEY and code in states:
                    states[code] = value
            return states

        ask(conf, "set-gamepad rapid_fire_mask 1")
        frames = burst(0, 0.3)
        check("a chosen button without a rate is an ordinary press",
              frames == [[(EV_KEY, BTN_A, 1)], [(EV_KEY, BTN_A, 0)]], frames)

        frames = burst(10, 1.0)
        values = [value for _, value in button_frames(frames, BTN_A)]
        check("the press goes out at once, alone in its frame",
              frames[:1] == [[(EV_KEY, BTN_A, 1)]], frames[:1])
        check("every frame of the burst carries one event",
              all(len(frame) == 1 for frame in frames), frames[:6])
        check("the burst lifts first, then alternates, one frame each",
              values[1:3] == [0, 1] and all(a != b for a, b in zip(values[:-2], values[1:-1])), values)
        check("about ten taps a second at 10 Hz", 7 <= values[1:].count(1) <= 11, values[1:].count(1))
        check("the physical release ends the burst released, in its own frame",
              values[-1] == 0 and frames[-1:] == [[(EV_KEY, BTN_A, 0)]], frames[-1:])
        n = len(pad_events(root))
        time.sleep(0.15)
        check("and nothing follows it", len(pad_events(root)) == n, len(pad_events(root)) - n)

        presses = [value for _, value in button_frames(burst(20, 0.5), BTN_A)].count(1)
        check("about ten taps in half a second at 20 Hz", 7 <= presses <= 11, presses)
        presses = [value for _, value in button_frames(burst(30, 0.4), BTN_A)].count(1)
        check("about twelve taps in 0.4 s at 30 Hz, where half a tap is not a whole millisecond",
              9 <= presses <= 13, presses)

        ask(conf, "set-gamepad rapid_fire_hz 10")
        settle(writer)
        send_input(writer, [(EV_KEY, BTN_A, 1), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.12)
        ask(conf, "set-gamepad rapid_fire_hz 0")
        time.sleep(0.05)
        n = len(pad_events(root))
        time.sleep(0.2)
        check("switching the rate off stops a burst in flight and leaves the button up",
              len(pad_events(root)) == n and button_states()[BTN_A] == 0,
              (len(pad_events(root)) - n, button_states()[BTN_A]))
        send_input(writer, [(EV_KEY, BTN_A, 0), (EV_SYN, SYN_REPORT, 0)])
        time.sleep(0.05)
        check("and letting the button go afterwards leaves it up",
              button_states()[BTN_A] == 0, button_states()[BTN_A])
        check("daemon still up", proc.poll() is None)
    finally:
        stop(proc)
        os.close(writer)


def s_perf_boost_and_zero_rpm(root, binary):
    base_tree(root)
    # Simulate an active touch boost holding scaling_min_freq at full clock
    # right as the user taps Quiet or Balanced in the UI.
    write(root / "sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq", "2265600\n")
    write(root / "sys/devices/system/cpu/cpufreq/policy7/scaling_min_freq", "3302400\n")
    write(root / "sys/class/thermal/thermal_zone0/temp", "55000\n")
    proc, conf = start(root, binary)
    try:
        if not up_and_alive(root, proc, conf, "daemon starts for boost-resistance and zero-RPM check"):
            return

        r = ask(conf, "set-perf-mode quiet")
        check("quiet mode succeeds despite boosted scaling_min_freq", r == "OK", r)
        p0 = (root / "sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq").read_text()
        p7 = (root / "sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq").read_text()
        gpu = (root / "sys/class/kgsl/kgsl-3d0/devfreq/max_freq").read_text()
        check("quiet caps are not polluted by boosted scaling_min_freq",
              p0 == "1344000\n" and p7 == "1593600\n" and gpu == "366000000\n",
              f"p0={p0!r} p7={p7!r} gpu={gpu!r}")

        # Auto fan paired with Quiet performance mode stays zero-RPM at 55 C.
        check("auto fan in quiet mode stays 0% at 55 C",
              wait_until(lambda: (root / "sys/class/hwmon/hwmon0/fan1_state").read_text() == "0\n"))

        # Switching to Balanced while scaling_min_freq is boosted lands cleanly
        # and auto fan ramps up to 20% at 55 C.
        r = ask(conf, "set-perf-mode balanced")
        check("balanced mode succeeds despite boosted scaling_min_freq", r == "OK", r)
        p0 = (root / "sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq").read_text()
        p7 = (root / "sys/devices/system/cpu/cpufreq/policy7/scaling_max_freq").read_text()
        gpu = (root / "sys/class/kgsl/kgsl-3d0/devfreq/max_freq").read_text()
        check("balanced caps land at exact efficiency-knee OPPs",
              p0 == "1804800\n" and p7 == "2630400\n" and gpu == "680000000\n",
              f"p0={p0!r} p7={p7!r} gpu={gpu!r}")
        check("auto fan in balanced mode spins up to 20% at 55 C",
              wait_until(lambda: (root / "sys/class/hwmon/hwmon0/fan1_state").read_text() == "20\n"))
    finally:
        stop(proc)


SCENARIOS = [
    ("dynamic-hwmon", s_dynamic_hwmon),
    ("perf-boost-zero-rpm", s_perf_boost_and_zero_rpm),
    ("overlay", s_overlay),
    ("power-retry", s_power_save_retry),
    ("power-mode-change", s_power_save_mode_change),
    ("power-publish-failure", s_power_save_publish_failure),
    ("power-fan-loop", s_power_save_fan_loop),
    ("display", s_display),
    ("absent", s_absent),
    ("late", s_late),
    ("present", s_present),
    ("boot-off-colour", s_boot_off_colour),
    ("boot-on-effect", s_boot_on_effect),
    ("write-fails", s_write_fails),
    ("reapply-after-failed-write", s_reapply_after_failed_write),
    ("blocking-write", s_blocking_write),
    ("frame-opens", s_frame_opens),
    ("stuck-write", s_stuck_write),
    ("queue-order", s_queue_order),
    ("concurrent", s_concurrent),
    ("config-concurrency", s_config_concurrency),
    ("pad", s_pad),
    ("pad-write-recovery", s_pad_write_recovery),
    ("pad-mouse", s_pad_mouse),
    ("pad-shoulder", s_pad_shoulder_and_deadzone),
    ("pad-keymap", s_pad_keymap),
    ("pad-rapid-fire", s_pad_rapid_fire),
]


def main():
    only = sys.argv[1:]
    run_dir = RUNS / f"{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}"
    for name, fn in SCENARIOS:
        if only and name not in only:
            continue
        root = run_dir / name
        root.mkdir(parents=True)
        binary = run_dir / f"scratchd-{name}"
        b = subprocess.run([sys.executable, str(HERE / "build.py"), str(root), str(binary)],
                           capture_output=True, text=True)
        if b.returncode != 0:
            print(f"[{name}] BUILD FAILED\n{b.stdout}{b.stderr}")
            global failures
            failures += 1
            continue
        print(f"[{name}]")
        fn(root, binary)
    print(f"\n{checks} checks, {failures} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

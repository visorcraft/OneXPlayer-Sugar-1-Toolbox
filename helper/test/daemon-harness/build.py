#!/usr/bin/env python3
"""Build a scratch copy of the daemon whose path constants point at a fake
tree, linked against the real, unmodified sources in the repo, plus the
device and timing shim. Nothing is written inside the repo.

Every path constant is replaced and the script refuses to build if any of
them was not found, so the scratch daemon cannot reach a real /sys or /data
path.
"""
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
# helper/test/daemon-harness -> helper
REPO = HERE.parent.parent
ROOT = None  # set from argv[1]

# macro -> path under the fake tree
PATHS = {
    "STATE_DIR": "data/sugar-toolbox",
    "APP_DIR": "data/app",
    "BYPASS_ROOT": "sys/class/onexsugar/bypass",
    "SUPPLY_ROOT": "sys/class/power_supply",
    "CPUFREQ_ROOT": "sys/devices/system/cpu/cpufreq",
    "GPU_ROOT": "sys/class/kgsl/kgsl-3d0",
    "WALT_ROOT": "proc/sys/walt",
    "CPUCTL_ROOT": "dev/cpuctl",
    "CPU_ROOT": "sys/devices/system/cpu",
    "BUS_DCVS_ROOT": "sys/devices/system/cpu/bus_dcvs",
    "THERMAL_ROOT": "sys/class/thermal",
    "HWMON_ROOT": "sys/class/hwmon",
    "HIDRAW_ROOT": "sys/class/hidraw",
    "DEV_ROOT": "dev",
    "CMD_PATH": "bin/cmd",
    "PAD_INPUT_ROOT": "sys/class/input",
    "PAD_UINPUT_PATH": "dev/uinput",
    "PAD_MCU_ROOT": "sys/devices/platform/soc/soc:gamepad_upgrade",
}


def rewrite(text: str) -> str:
    # MUTATE=no-lock drops the lighting mutex, to show the harness notices.
    if os.environ.get("MUTATE") == "no-lock":
        lines = text.splitlines(keepends=True)
        kept = [l for l in lines
                if l.strip() not in ("pthread_mutex_lock(&g_light_mu);",
                                     "pthread_mutex_unlock(&g_light_mu);")]
        if len(kept) == len(lines):
            sys.exit("MUTATE=no-lock matched nothing")
        text = "".join(kept)

    out = []
    seen = set()
    for line in text.splitlines(keepends=True):
        replaced = False
        for name, rel in PATHS.items():
            prefix = f'#define {name} "'
            if line.startswith(prefix):
                out.append(f'#define {name} "{ROOT / rel}"\n')
                seen.add(name)
                replaced = True
                break
        if not replaced:
            out.append(line)
    missing = set(PATHS) - seen
    if missing:
        sys.exit(f"refusing to build: path constants not found in main.c: {sorted(missing)}")
    return "".join(out)


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0 or r.stderr.strip():
        print(r.stderr)
    return r.returncode == 0


def main() -> int:
    global ROOT
    if len(sys.argv) != 3:
        sys.exit(f"usage: {sys.argv[0]} <fake tree root> <output binary>")
    ROOT = pathlib.Path(sys.argv[1]).resolve()
    binary = pathlib.Path(sys.argv[2]).resolve()

    # Rebuilt every time, not only when missing: a stale shim.so left in the
    # tree is preloaded into the daemon and silently interposes the wrong
    # calls, which shows up as a scenario failing for a reason that has nothing
    # to do with the code under test. The compile costs a fraction of a second.
    shim = HERE / "shim.so"
    if not run(["gcc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror",
                str(HERE / "shim.c"), "-o", str(shim), "-ldl"]):
        return 1

    src = (REPO / "src" / "main.c").read_text()
    scratch = HERE / "scratch_main.c"
    scratch.write_text(rewrite(src))

    sources = sorted(str(p) for p in (REPO / "src").glob("*.c") if p.name != "main.c")
    flags = ["gcc", "-std=c11", "-Wall", "-Wextra"]
    if not os.environ.get("MUTATE"):
        flags.append("-Werror")
    ok = run([
        *flags,
        f"-I{REPO / 'src'}",
        str(scratch), *sources,
        "-lpthread", "-o", str(binary),
    ])
    if ok:
        print(f"built {binary} from the repo's sources")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

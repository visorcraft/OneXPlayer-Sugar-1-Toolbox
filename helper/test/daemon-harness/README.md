# Daemon harness

The unit tests in `helper/test/` cover the pure decision logic and the
sysfs-shaped I/O. They do not reach `main.c`, whose lighting state machine —
`light_edit`, `handle_light_set`, `light_attach`, `light_send` — is static and
has no unit tests. This harness does reach it.

`build.py` writes a scratch copy of `main.c` with every path constant pointed
at a fresh directory under `runs/`, compiles it against the real, unmodified
sources in `helper/src/`, and links it with `shim.c`. The shim makes every
64-byte frame write cost a couple of milliseconds, as a USB transfer to the
real controller does, so the connection threads really overlap — a regular
file takes a write in microseconds, which hides the races. It also makes the
fake controller node append, because a character device has no file offset and
a regular file would otherwise overwrite the frame before it.

`run.py` then starts that daemon and drives it over the socket: what it writes
to the controller node and in which order, what it persists, and what it
replies. The gamepad scenario also supplies a named fake controller on a FIFO
and a regular-file uinput. The shim answers the setup and exclusive-grab
ioctls, records grab direction, rewrites `/dev/input/` opens into the fake
tree, and shortens recovery sleeps. The scenario checks unchanged events,
neutralization after a setting change, MCU power-cycling, and reconnection.
The other gamepad scenarios follow each virtual device on its own: mouse mode,
the shoulder trade and the deadzone, recovery from a failed write to a virtual
device, the keyboard and the touch panels a mapping needs and when they exist,
and rapid fire frame by frame.

Nothing in the repository is touched and no real `/sys` or `/data` path is
reachable — `build.py` refuses to build if any path constant was not found and
rewritten.

It runs as part of `ctest` (test `daemon_harness`) and needs a host C compiler
and Python 3. The artefacts it leaves beside itself — `runs/`, `shim.so`,
`scratch_main.c` — are gitignored.

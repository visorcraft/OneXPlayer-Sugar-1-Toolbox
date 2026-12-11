/* Scratch shim for the daemon harness: makes every 64-byte frame write cost
 * FRAME_MS milliseconds before it reaches the file, which is what a USB
 * transfer to the real controller costs. A regular file takes a write in
 * microseconds, which hides every race between the connection threads.
 *
 * It also makes the fake controller node behave like the character device it
 * stands in for. The daemon opens that node afresh for every send, and a
 * regular file would start each of those opens at offset 0 and overwrite the
 * frames before it, where a character device has no offset and every frame is
 * a whole transfer. Appending is what the device does. */
#define _GNU_SOURCE

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static ssize_t (*real_write)(int, const void *, size_t);
static int (*real_open)(const char *, int, ...);
static int (*real_open64)(const char *, int, ...);
static int (*real_ioctl)(int, unsigned long, ...);
static unsigned int (*real_sleep)(unsigned int);
static int (*real_nanosleep)(const struct timespec *, struct timespec *);
/* Every virtual device the daemon creates gets its own file, named after the
 * device. Without this the virtual pad, the pointer and any other uinput
 * device all land in the one file the daemon opened, and a check that an
 * event went to one device and not another cannot fail. */
#define MAX_DEVICES 8

struct device_slot {
    int fd;
    int named;
    char path[640];
};

static struct device_slot slots[MAX_DEVICES];
static int (*real_close)(int);
static int (*real_unlink)(const char *);
static long frame_ms = 2;
static const char *fake_dev_root;
static const char *audit_path;
static const char *fail_touch_path;
static const char *fail_uinput_path;
static const char *fail_key_write_path;
static const char *fail_touch_write_path;
static int fast_recovery;

/* The lighting controller node, tracked on its own so a check can see every
 * open and close of it, and so a write to it can be made to block for ever
 * while a flag file exists. Nothing else in the daemon writes 64 bytes to
 * that node, so the two never confuse each other. */
#define MAX_NODES 16

static struct {
    int fd;
    char path[256];
} nodes[MAX_NODES];

static const char *block_write_flag;
static const char *light_audit_path;

__attribute__((constructor)) static void init(void) {
    real_write = (ssize_t (*)(int, const void *, size_t))dlsym(RTLD_NEXT, "write");
    real_close = (int (*)(int))dlsym(RTLD_NEXT, "close");
    real_unlink = (int (*)(const char *))dlsym(RTLD_NEXT, "unlink");
    real_open = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open");
    real_open64 = (int (*)(const char *, int, ...))dlsym(RTLD_NEXT, "open64");
    real_ioctl = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
    real_sleep = (unsigned int (*)(unsigned int))dlsym(RTLD_NEXT, "sleep");
    real_nanosleep = (int (*)(const struct timespec *, struct timespec *))
        dlsym(RTLD_NEXT, "nanosleep");
    const char *ms = getenv("FRAME_MS");
    if (ms) frame_ms = atol(ms);
    fake_dev_root = getenv("SUGAR_PAD_FAKE_DEV_ROOT");
    audit_path = getenv("SUGAR_PAD_AUDIT");
    fail_touch_path = getenv("SUGAR_PAD_FAIL_TOUCH");
    fail_uinput_path = getenv("SUGAR_PAD_FAIL_UINPUT");
    fail_key_write_path = getenv("SUGAR_PAD_FAIL_KEY_WRITE");
    fail_touch_write_path = getenv("SUGAR_PAD_FAIL_TOUCH_WRITE");
    fast_recovery = getenv("SUGAR_PAD_FAST_RECOVERY") != NULL;
    block_write_flag = getenv("SUGAR_LIGHT_BLOCK_WRITE");
    light_audit_path = getenv("SUGAR_LIGHT_AUDIT");
    for (int i = 0; i < MAX_NODES; i++) nodes[i].fd = -1;
    /* No slot holds a descriptor until one is recorded in it. */
    for (int i = 0; i < MAX_DEVICES; i++) slots[i].fd = -1;
}

static void audit(const char *operation, int value) {
    if (!audit_path || !real_open || !real_write) return;
    int fd = real_open(audit_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) return;
    char line[64];
    int n = snprintf(line, sizeof line, "%s %d\n", operation, value);
    if (n > 0 && (size_t)n < sizeof line) real_write(fd, line, (size_t)n);
    close(fd);
}

static void audit_text(const char *operation, const char *value) {
    if (!audit_path || !real_open || !real_write) return;
    int fd = real_open(audit_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) return;
    char line[160];
    int n = snprintf(line, sizeof line, "%s %s\n", operation, value);
    if (n > 0 && (size_t)n < sizeof line) real_write(fd, line, (size_t)n);
    close(fd);
}

static void audit_abs(int code, int maximum) {
    if (!audit_path || !real_open || !real_write) return;
    int fd = real_open(audit_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) return;
    char line[64];
    int n = snprintf(line, sizeof line, "abs %d %d\n", code, maximum);
    if (n > 0 && (size_t)n < sizeof line) real_write(fd, line, (size_t)n);
    close(fd);
}

static const char *device_path(const char *path, char *rewritten, size_t n) {
    static const char prefix[] = "/dev/input/";
    if (path && fake_dev_root && strncmp(path, prefix, sizeof prefix - 1) == 0) {
        if (snprintf(rewritten, n, "%s/%s", fake_dev_root, path + sizeof prefix - 1) < (int)n) {
            return rewritten;
        }
    }
    return path;
}

static int ends_with(const char *path, const char *suffix) {
    size_t path_len = strlen(path);
    size_t suffix_len = strlen(suffix);
    return path_len >= suffix_len && strcmp(path + path_len - suffix_len, suffix) == 0;
}

static struct device_slot *slot_for(int fd) {
    for (int i = 0; i < MAX_DEVICES; i++) {
        if (slots[i].fd == fd) return &slots[i];
    }
    return NULL;
}

static void remember_device(int fd, const char *path) {
    if (fd < 0 || !ends_with(path, "uinput")) return;
    struct device_slot *slot = slot_for(fd);
    if (!slot) {
        for (int i = 0; i < MAX_DEVICES; i++) {
            if (slots[i].fd < 0) {
                slot = &slots[i];
                break;
            }
        }
    }
    if (!slot) return;
    slot->fd = fd;
    slot->named = 0;
    snprintf(slot->path, sizeof slot->path, "%s", path);
}

/* The device's name arrives with UI_DEV_SETUP; from then on its events go to
 * a file of that name beside the node it was opened from. */
static void name_device(int fd, const char *name) {
    struct device_slot *slot = slot_for(fd);
    if (!slot || slot->named) return;

    char slug[128];
    size_t used = 0;
    for (const char *p = name; *p && used + 1 < sizeof slug; p++) {
        slug[used++] = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                               (*p >= '0' && *p <= '9') ? *p : '_';
    }
    slug[used] = '\0';

    size_t base_len = strlen(slot->path);
    if (base_len + 1 + used + 1 > sizeof slot->path) return;

    memmove(slot->path + base_len + 1, slug, used + 1);
    slot->path[base_len] = '-';
    slot->named = 1;
}

/* Records when a named device is created and destroyed, so a check can tell
 * a device that exists apart from one that has been written to. */
static void life_event(int fd, const char *what) {
    struct device_slot *slot = slot_for(fd);
    if (!slot || !slot->named || !real_open || !real_write) return;

    char path[sizeof slot->path + 6];
    if (snprintf(path, sizeof path, "%s.life", slot->path) >= (int)sizeof path) return;
    int out = real_open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (out < 0) return;
    real_write(out, what, strlen(what));
    close(out);
}

static int node_flags(const char *path, int flags) {
    if (path && (strstr(path, "hidraw") != NULL || ends_with(path, "mcu_power_on") ||
                 ends_with(path, "dev/uinput"))) {
        return flags | O_APPEND;
    }
    return flags;
}

static int uinput_open_fails(const char *path) {
    return path && fail_uinput_path && ends_with(path, "dev/uinput") &&
           access(fail_uinput_path, F_OK) == 0;
}

/* The controller node itself, not the sysfs entry that names it: light_find
 * reads .../sys/class/hidraw/hidraw2/device/uevent through fopen, and those
 * reads must not be counted as opens of the node. */
static int is_node_path(const char *path) {
    return path && strstr(path, "/dev/") != NULL && strstr(path, "hidraw") != NULL;
}

static void node_audit(const char *what, const char *path) {
    if (!light_audit_path || !real_open || !real_write || !real_close) return;
    int fd = real_open(light_audit_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) return;
    char line[320];
    int n = snprintf(line, sizeof line, "%s %s\n", what, path ? path : "?");
    if (n > 0 && (size_t)n < sizeof line) real_write(fd, line, (size_t)n);
    real_close(fd);
}

static void remember_node(int fd, const char *path) {
    if (fd < 0) return;
    for (int i = 0; i < MAX_NODES; i++) {
        if (nodes[i].fd == fd) return;
    }
    for (int i = 0; i < MAX_NODES; i++) {
        if (nodes[i].fd < 0) {
            nodes[i].fd = fd;
            snprintf(nodes[i].path, sizeof nodes[i].path, "%s", path ? path : "?");
            return;
        }
    }
}

static const char *forget_node(int fd) {
    for (int i = 0; i < MAX_NODES; i++) {
        if (nodes[i].fd == fd) {
            nodes[i].fd = -1;
            return nodes[i].path;
        }
    }
    return NULL;
}

static int is_node_fd(int fd) {
    for (int i = 0; i < MAX_NODES; i++) {
        if (nodes[i].fd == fd) return 1;
    }
    return 0;
}

int open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    if (!real_open) return -1;
    if (uinput_open_fails(path)) {
        errno = EACCES;
        return -1;
    }
    if (ends_with(path, "upgrade_mode")) audit("upgrade_open", 0);
    char rewritten[640];
    const char *actual = device_path(path, rewritten, sizeof rewritten);
    int fd = real_open(actual, node_flags(actual, flags), mode);
    remember_device(fd, path);
    if (fd >= 0 && is_node_path(path)) {
        remember_node(fd, path);
        node_audit("node_open", path);
    }
    return fd;
}

int open64(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    if (!real_open64) return -1;
    if (uinput_open_fails(path)) {
        errno = EACCES;
        return -1;
    }
    if (ends_with(path, "upgrade_mode")) audit("upgrade_open", 0);
    char rewritten[640];
    const char *actual = device_path(path, rewritten, sizeof rewritten);
    int fd = real_open64(actual, node_flags(actual, flags), mode);
    remember_device(fd, path);
    if (fd >= 0 && is_node_path(path)) {
        remember_node(fd, path);
        node_audit("node_open", path);
    }
    return fd;
}

int ioctl(int fd, unsigned long request, ...) {
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);

    if (request == EVIOCGRAB) {
        int grabbed = (int)(intptr_t)arg;
        audit("grab", grabbed);
        return 0;
    }
    if (request == EVIOCGABS(ABS_X) || request == EVIOCGABS(ABS_Y) ||
        request == EVIOCGABS(ABS_RX) || request == EVIOCGABS(ABS_RY) ||
        request == EVIOCGABS(ABS_Z) || request == EVIOCGABS(ABS_RZ) ||
        request == EVIOCGABS(ABS_HAT0X) || request == EVIOCGABS(ABS_HAT0Y)) {
        struct input_absinfo *info = arg;
        memset(info, 0, sizeof *info);
        if (request == EVIOCGABS(ABS_Z) || request == EVIOCGABS(ABS_RZ)) {
            info->maximum = 255;
        } else if (request == EVIOCGABS(ABS_HAT0X) || request == EVIOCGABS(ABS_HAT0Y)) {
            info->minimum = -1;
            info->maximum = 1;
        } else {
            info->minimum = -32768;
            info->maximum = 32768;
        }
        return 0;
    }
    if (request == UI_ABS_SETUP) {
        const struct uinput_abs_setup *setup = arg;
        audit_abs(setup->code, setup->absinfo.maximum);
        return 0;
    }
    if (request == UI_DEV_SETUP) {
        const struct uinput_setup *setup = arg;
        audit_text("setup", setup->name);
        if (fail_touch_path && strncmp(setup->name, "hyn_ts", 6) == 0 &&
            access(fail_touch_path, F_OK) == 0) {
            return -1;
        }
        name_device(fd, setup->name);
        return 0;
    }
    if (request == UI_DEV_CREATE) {
        life_event(fd, "create\n");
        return 0;
    }
    if (request == UI_DEV_DESTROY) {
        audit("destroy", 0);
        life_event(fd, "destroy\n");
        return 0;
    }
    /* The keys a device declares. The kernel drops a key that a virtual
     * keyboard never declared, but this shim takes any write, so this is the
     * only way to tell a keyboard rebuilt for a new mapping from one kept as
     * it was. */
    if (request == UI_SET_KEYBIT) {
        audit("keybit", (int)(intptr_t)arg);
        return 0;
    }
    /* Every capability a virtual device can declare. A missing one here is
     * not harmless: it reaches the real file and fails, so the device under
     * test can never be created. */
    if (request == UI_SET_EVBIT || request == UI_SET_ABSBIT ||
        request == UI_SET_RELBIT || request == UI_SET_PROPBIT || request == UI_SET_FFBIT ||
        request == UI_SET_SWBIT || request == UI_SET_PHYS || request == UI_SET_SNDBIT) {
        return 0;
    }
    return real_ioctl(fd, request, arg);
}

unsigned int sleep(unsigned int seconds) {
    if (fast_recovery && seconds == 5) {
        struct timespec delay = {0, 20000000L};
        real_nanosleep(&delay, NULL);
        return 0;
    }
    return real_sleep(seconds);
}

int nanosleep(const struct timespec *req, struct timespec *rem) {
    if (fast_recovery && req->tv_sec == 3 && req->tv_nsec == 0) {
        struct timespec delay = {0, 20000000L};
        return real_nanosleep(&delay, rem);
    }
    return real_nanosleep(req, rem);
}

static int device_write_fails(const struct device_slot *slot) {
    if (!slot || !slot->named) return 0;
    if (fail_key_write_path && strstr(slot->path, "Sugar_Toolbox_Keyboard") &&
        access(fail_key_write_path, F_OK) == 0) {
        return 1;
    }
    return fail_touch_write_path &&
           (strstr(slot->path, "hyn_ts") || strstr(slot->path, "hyn_ts2")) &&
           access(fail_touch_write_path, F_OK) == 0;
}

ssize_t write(int fd, const void *buf, size_t count) {
    if (count == 64 && is_node_fd(fd) && block_write_flag &&
        access(block_write_flag, F_OK) == 0) {
        /* A controller that has stopped answering. This write never comes
         * back, which is the whole hazard the lighting worker exists for:
         * the thread inside it must not be a connection thread. */
        for (;;) {
            if (!real_nanosleep) pause();
            struct timespec ts = {0, 50L * 1000L * 1000L};
            real_nanosleep(&ts, NULL);
        }
    }

    if (count == 64 && frame_ms > 0) {
        struct timespec ts = {frame_ms / 1000, (frame_ms % 1000) * 1000000L};
        nanosleep(&ts, NULL);
    }

    struct device_slot *slot = slot_for(fd);
    if (device_write_fails(slot)) {
        errno = EIO;
        return -1;
    }
    if (slot && slot->named) {
        int out = real_open(slot->path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (out < 0) return -1;
        ssize_t done = real_write(out, buf, count);
        close(out);
        return done;
    }
    return real_write(fd, buf, count);
}

int close(int fd) {
    const char *node = forget_node(fd);
    if (node) node_audit("node_close", node);
    struct device_slot *slot = slot_for(fd);
    if (slot) slot->fd = -1;
    return real_close(fd);
}

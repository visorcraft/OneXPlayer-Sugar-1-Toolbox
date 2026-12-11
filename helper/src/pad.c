#define _POSIX_C_SOURCE 200809L

#include "pad.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static int read_name(const char *path, char *out, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(out, (int)n, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);

    size_t len = strlen(out);
    while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r')) out[--len] = '\0';
    return 0;
}

static int write_all(int fd, const void *data, size_t n) {
    const unsigned char *p = data;
    size_t done = 0;
    while (done < n) {
        ssize_t written = write(fd, p + done, n - done);
        if (written < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (written == 0) return -1;
        done += (size_t)written;
    }
    return 0;
}

static int write_value(const char *path, const char *value) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int ok = write_all(fd, value, strlen(value)) == 0;
    if (close(fd) != 0) ok = 0;
    return ok ? 0 : -1;
}

static int find_controller(const char *root, char *out, size_t n) {
    DIR *dir = opendir(root);
    if (!dir) return -1;

    int found = -1;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strncmp(entry->d_name, "event", 5) != 0) continue;

        char path[640];
        if (snprintf(path, sizeof path, "%s/%s/device/name", root, entry->d_name) >=
            (int)sizeof path) {
            continue;
        }

        char name[128];
        if (read_name(path, name, sizeof name) != 0) continue;
        if (strcmp(name, "Microsoft X-Box 360 pad") != 0) continue;

        if (snprintf(out, n, "/dev/input/%s", entry->d_name) < (int)n) found = 0;
        break;
    }

    closedir(dir);
    return found;
}

static int setup_virtual_pad(int physical_fd, int virtual_fd) {
    static const unsigned short buttons[] = {
        BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR,
        BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR,
    };
    static const unsigned short axes[] = {
        ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y,
    };

    if (ioctl(virtual_fd, UI_SET_EVBIT, EV_KEY) != 0 ||
        ioctl(virtual_fd, UI_SET_EVBIT, EV_ABS) != 0 ||
        ioctl(virtual_fd, UI_SET_EVBIT, EV_SYN) != 0) {
        return -1;
    }

    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        if (ioctl(virtual_fd, UI_SET_KEYBIT, buttons[i]) != 0) return -1;
    }
    for (size_t i = 0; i < sizeof axes / sizeof axes[0]; i++) {
        struct input_absinfo info;
        if (ioctl(physical_fd, EVIOCGABS(axes[i]), &info) != 0) return -1;
        if (ioctl(virtual_fd, UI_SET_ABSBIT, axes[i]) != 0) return -1;
        struct uinput_abs_setup abs_setup;
        memset(&abs_setup, 0, sizeof abs_setup);
        abs_setup.code = axes[i];
        abs_setup.absinfo = info;
        if (ioctl(virtual_fd, UI_ABS_SETUP, &abs_setup) != 0) return -1;
    }

    struct uinput_setup setup;
    memset(&setup, 0, sizeof setup);
    snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "%s", "Sugar Toolbox Gamepad");
    setup.id.bustype = BUS_USB;
    setup.id.vendor = 0x045e;
    setup.id.product = 0x028e;

    if (ioctl(virtual_fd, UI_DEV_SETUP, &setup) != 0) return -1;
    if (ioctl(virtual_fd, UI_DEV_CREATE) != 0) return -1;
    return 0;
}

int pad_open(pad_dev_t *out, const char *input_class_root, const char *uinput_path) {
    if (!out || !input_class_root || !uinput_path) return -1;

    memset(out, 0, sizeof *out);
    out->physical_fd = -1;
    out->virtual_fd = -1;

    if (find_controller(input_class_root, out->physical_path, sizeof out->physical_path) != 0) {
        return -1;
    }

    out->physical_fd = open(out->physical_path, O_RDONLY | O_CLOEXEC);
    if (out->physical_fd < 0) return -1;

    if (ioctl(out->physical_fd, EVIOCGRAB, 1) != 0) {
        pad_close(out);
        return -1;
    }
    out->grabbed = 1;

    out->virtual_fd = open(uinput_path, O_WRONLY | O_CLOEXEC);
    if (out->virtual_fd < 0) {
        pad_close(out);
        return -1;
    }

    if (setup_virtual_pad(out->physical_fd, out->virtual_fd) != 0) {
        pad_close(out);
        return -1;
    }
    out->created = 1;
    return 0;
}

int pad_read(pad_dev_t *dev, struct input_event *ev, int max) {
    if (!dev || !ev || dev->physical_fd < 0 || max <= 0) return -1;

    ssize_t got;
    do {
        got = read(dev->physical_fd, ev, (size_t)max * sizeof *ev);
    } while (got < 0 && errno == EINTR);

    if (got < 0) return -1;
    if (got == 0) return 0;
    if (got % (ssize_t)sizeof *ev != 0) return -1;
    return (int)(got / (ssize_t)sizeof *ev);
}

int pad_emit(pad_dev_t *dev, const struct input_event *ev, int n) {
    if (!dev || dev->virtual_fd < 0 || n < 0 || (n > 0 && !ev)) return -1;
    return write_all(dev->virtual_fd, ev, (size_t)n * sizeof *ev);
}

void pad_close(pad_dev_t *dev) {
    if (!dev) return;

    if (dev->physical_fd >= 0 && dev->grabbed) ioctl(dev->physical_fd, EVIOCGRAB, 0);
    if (dev->virtual_fd >= 0 && dev->created) ioctl(dev->virtual_fd, UI_DEV_DESTROY);
    if (dev->physical_fd >= 0) close(dev->physical_fd);
    if (dev->virtual_fd >= 0) close(dev->virtual_fd);

    dev->physical_fd = -1;
    dev->virtual_fd = -1;
    dev->grabbed = 0;
    dev->created = 0;
}

/* A complete mouse, not a bare pair of axes. Android's input system never
 * registers a device that has relative axes and no button: on the device such
 * a device is created by the kernel and then ignored, so no pointer ever
 * appears. With a button declared it is adopted, and this shape is adopted as
 * a mouse source on the main panel with both scroll axes. */
int pad_mouse_open(const char *uinput_path) {
    if (!uinput_path) return -1;

    int fd = open(uinput_path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;

    int ok = ioctl(fd, UI_SET_EVBIT, EV_SYN) == 0 &&
             ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0 &&
             ioctl(fd, UI_SET_EVBIT, EV_REL) == 0 &&
             ioctl(fd, UI_SET_KEYBIT, BTN_LEFT) == 0 &&
             ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT) == 0 &&
             ioctl(fd, UI_SET_RELBIT, REL_X) == 0 &&
             ioctl(fd, UI_SET_RELBIT, REL_Y) == 0 &&
             ioctl(fd, UI_SET_RELBIT, REL_WHEEL) == 0 &&
             ioctl(fd, UI_SET_RELBIT, REL_HWHEEL) == 0 &&
             ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_POINTER) == 0;

    struct uinput_setup setup;
    memset(&setup, 0, sizeof setup);
    snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "%s", "Sugar Toolbox Mouse");
    setup.id.bustype = BUS_USB;
    setup.id.vendor = 0x045e;
    setup.id.product = 0x07da;
    if (ok && ioctl(fd, UI_DEV_SETUP, &setup) == 0 && ioctl(fd, UI_DEV_CREATE) == 0) return fd;

    close(fd);
    return -1;
}

static int emit_frame(int fd, struct input_event *events, int count) {
    memset(&events[count], 0, sizeof events[count]);
    events[count].type = EV_SYN;
    events[count].code = SYN_REPORT;
    return write_all(fd, events, (size_t)(count + 1) * sizeof events[0]);
}

int pad_mouse_emit(int fd, int x, int y) {
    if (fd < 0) return -1;

    struct input_event events[3];
    memset(events, 0, sizeof events);
    events[0].type = EV_REL;
    events[0].code = REL_X;
    events[0].value = x;
    events[1].type = EV_REL;
    events[1].code = REL_Y;
    events[1].value = y;
    return emit_frame(fd, events, 2);
}

int pad_mouse_emit_key(int fd, unsigned short code, int value) {
    if (fd < 0) return -1;

    struct input_event events[2];
    memset(events, 0, sizeof events);
    events[0].type = EV_KEY;
    events[0].code = code;
    events[0].value = value;
    return emit_frame(fd, events, 1);
}

int pad_mouse_emit_rel(int fd, unsigned short code, int value) {
    if (fd < 0) return -1;

    struct input_event events[2];
    memset(events, 0, sizeof events);
    events[0].type = EV_REL;
    events[0].code = code;
    events[0].value = value;
    return emit_frame(fd, events, 1);
}

int pad_mouse_emit_events(int fd, const struct input_event *events, int count) {
    if (fd < 0 || count < 0 || (count > 0 && !events)) return -1;
    if (count == 0) return 0;
    return write_all(fd, events, (size_t)count * sizeof *events);
}

void pad_mouse_close(int fd) {
    if (fd < 0) return;
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
}

int pad_keyboard_open(const char *uinput_path, const unsigned short *codes, int count) {
    if (!uinput_path || !codes || count <= 0) return -1;

    int fd = open(uinput_path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;

    int ok = ioctl(fd, UI_SET_EVBIT, EV_KEY) == 0 && ioctl(fd, UI_SET_EVBIT, EV_SYN) == 0;
    for (int i = 0; ok && i < count; i++) {
        if (codes[i] == 0 || codes[i] > KEY_MAX || ioctl(fd, UI_SET_KEYBIT, codes[i]) != 0) ok = 0;
    }

    struct uinput_setup setup;
    memset(&setup, 0, sizeof setup);
    snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "%s", "Sugar Toolbox Keyboard");
    setup.id.bustype = BUS_VIRTUAL;
    if (ok && ioctl(fd, UI_DEV_SETUP, &setup) == 0 && ioctl(fd, UI_DEV_CREATE) == 0) return fd;

    close(fd);
    return -1;
}

int pad_keyboard_emit(int fd, unsigned short code, int value) {
    if (fd < 0) return -1;

    struct input_event events[2];
    memset(events, 0, sizeof events);
    events[0].type = EV_KEY;
    events[0].code = code;
    events[0].value = value;
    events[1].type = EV_SYN;
    events[1].code = SYN_REPORT;
    return write_all(fd, events, sizeof events);
}

void pad_keyboard_close(int fd) {
    if (fd < 0) return;
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
}

int pad_mcu_power_cycle(const char *mcu_root) {
    if (!mcu_root) return -1;

    char path[640];
    if (snprintf(path, sizeof path, "%s/mcu_power_on", mcu_root) >= (int)sizeof path) return -1;
    if (write_value(path, "0\n") != 0) return -1;

    struct timespec delay = {3, 0};
    while (nanosleep(&delay, &delay) != 0 && errno == EINTR) {}

    return write_value(path, "1\n");
}

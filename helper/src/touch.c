#define _POSIX_C_SOURCE 200809L

#include "touch.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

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

static int setup_abs(int fd, int code, int maximum) {
    if (ioctl(fd, UI_SET_ABSBIT, code) != 0) return -1;
    struct uinput_abs_setup setup;
    memset(&setup, 0, sizeof setup);
    setup.code = (unsigned short)code;
    setup.absinfo.maximum = maximum;
    return ioctl(fd, UI_ABS_SETUP, &setup);
}

int touch_probe(const char *uinput_path) {
    if (!uinput_path) return -1;
    int fd = open(uinput_path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    return close(fd) == 0 ? 0 : -1;
}

int touch_open(touch_dev_t *out, int panel, const char *uinput_path) {
    if (!out || !uinput_path || panel < 0 || panel > 1) return -1;

    /* Android resolves /vendor/usr/idc/<name>.idc by this exact device name.
     * Renaming these devices breaks the panel binding without an error. */
    static const char *const names[] = {"hyn_ts", "hyn_ts2"};
    static const int max_y[] = {2160, 1240};

    memset(out, 0, sizeof *out);
    out->fd = open(uinput_path, O_WRONLY | O_CLOEXEC);
    if (out->fd < 0) return -1;

    int ok = ioctl(out->fd, UI_SET_EVBIT, EV_KEY) == 0 &&
             ioctl(out->fd, UI_SET_EVBIT, EV_ABS) == 0 &&
             ioctl(out->fd, UI_SET_EVBIT, EV_SYN) == 0 &&
             ioctl(out->fd, UI_SET_KEYBIT, BTN_TOUCH) == 0 &&
             ioctl(out->fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT) == 0 &&
             setup_abs(out->fd, ABS_MT_SLOT, 9) == 0 &&
             setup_abs(out->fd, ABS_MT_TRACKING_ID, 10) == 0 &&
             setup_abs(out->fd, ABS_MT_POSITION_X, 1080) == 0 &&
             setup_abs(out->fd, ABS_MT_POSITION_Y, max_y[panel]) == 0 &&
             setup_abs(out->fd, ABS_MT_TOUCH_MAJOR, 255) == 0 &&
             setup_abs(out->fd, ABS_MT_PRESSURE, 255) == 0;

    struct uinput_setup setup;
    memset(&setup, 0, sizeof setup);
    snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "%s", names[panel]);
    setup.id.bustype = BUS_VIRTUAL;
    if (ok && ioctl(out->fd, UI_DEV_SETUP, &setup) == 0 &&
        ioctl(out->fd, UI_DEV_CREATE) == 0) {
        out->created = 1;
        return 0;
    }

    close(out->fd);
    out->fd = -1;
    return -1;
}

int touch_emit(touch_dev_t *dev, const struct input_event *ev, int n) {
    if (!dev || dev->fd < 0 || !ev || n < 0) return -1;
    return write_all(dev->fd, ev, (size_t)n * sizeof *ev);
}

void touch_close(touch_dev_t *dev) {
    if (!dev) return;
    if (dev->fd >= 0 && dev->created) ioctl(dev->fd, UI_DEV_DESTROY);
    if (dev->fd >= 0) close(dev->fd);
    dev->fd = -1;
    dev->created = 0;
}

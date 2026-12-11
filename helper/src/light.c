#define _POSIX_C_SOURCE 200809L

#include "light.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int read_small(const char *path, char *buf, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    size_t got = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[got] = '\0';

    while (got > 0 && (buf[got - 1] == '\n' || buf[got - 1] == '\r' || buf[got - 1] == ' ')) {
        buf[--got] = '\0';
    }
    return 0;
}

static int is_lighting_interface(char *uevent) {
    const char *want_id = "HID_ID=0003:00001A86:0000FE00";
    const char *suffix = "/input2";
    const size_t suffix_len = strlen(suffix);
    int id_ok = 0;
    int phys_ok = 0;

    char *save = NULL;
    for (char *line = strtok_r(uevent, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        if (strcmp(line, want_id) == 0) id_ok = 1;
        if (strncmp(line, "HID_PHYS=", 9) == 0) {
            size_t n = strlen(line);
            if (n >= suffix_len && strcmp(line + n - suffix_len, suffix) == 0) phys_ok = 1;
        }
    }
    return id_ok && phys_ok;
}

/* Finds the node the lighting interface currently lives on, without opening
 * it. Returns 0 and fills out_path, or -1 when there is no such interface. */
int light_find(const char *hidraw_root, const char *dev_root, char *out_path,
               size_t out_size) {
    if (!hidraw_root || !dev_root || !out_path) return -1;
    out_path[0] = '\0';

    DIR *d = opendir(hidraw_root);
    if (!d) return -1;

    struct dirent *e;
    int found = -1;

    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "hidraw", 6) != 0) continue;

        char path[640];
        int n = snprintf(path, sizeof path, "%s/%s/device/uevent", hidraw_root, e->d_name);
        if (n < 0 || (size_t)n >= sizeof path) continue;

        char uevent[2048];
        if (read_small(path, uevent, sizeof uevent) != 0 || !is_lighting_interface(uevent)) {
            continue;
        }

        n = snprintf(out_path, out_size, "%s/%s", dev_root, e->d_name);
        if (n < 0 || (size_t)n >= out_size) {
            out_path[0] = '\0';
            break;
        }
        found = 0;
        break;
    }

    closedir(d);
    if (found != 0) out_path[0] = '\0';
    return found;
}

int light_open(light_dev_t *out, const char *hidraw_root, const char *dev_root) {
    if (!out || !hidraw_root || !dev_root) return -1;
    out->fd = -1;
    out->path[0] = '\0';

    char path[sizeof out->path];
    if (light_find(hidraw_root, dev_root, path, sizeof path) != 0) return -1;

    /* Found, but out of reach: a permission or a driver problem, which is a
     * different thing to report from a controller that is not there. */
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -2;

    out->fd = fd;
    snprintf(out->path, sizeof out->path, "%s", path);
    return 0;
}

int light_send_frames(const char *hidraw_root, const char *dev_root,
                      const unsigned char (*frames)[64], int count) {
    if (!hidraw_root || !dev_root || !frames || count < 1) return -1;

    /* One open per frame, not one for the send. Two frames written through a
     * single descriptor back to back leave the controller dark, and the same
     * two frames written through an open each light it. */
    for (int i = 0; i < count; i++) {
        light_dev_t dev;
        int opened = light_open(&dev, hidraw_root, dev_root);
        if (opened != 0) return opened; /* -1 no controller, -2 cannot open it */

        int rc = light_write(&dev, frames[i]);
        light_close(&dev);
        if (rc != 0) return -3;
    }
    return 0;
}

int light_write(light_dev_t *dev, const unsigned char frame[64]) {
    if (!dev || !frame || dev->fd < 0) return -1;

    ssize_t written;
    do {
        written = write(dev->fd, frame, 64);
    } while (written < 0 && errno == EINTR);
    return written == 64 ? 0 : -1;
}

void light_close(light_dev_t *dev) {
    if (!dev) return;
    if (dev->fd >= 0) close(dev->fd);
    dev->fd = -1;
}

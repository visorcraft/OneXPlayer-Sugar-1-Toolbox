#define _POSIX_C_SOURCE 200809L

#include "power.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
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

static int read_int(const char *path, int *out) {
    char buf[64];
    if (read_small(path, buf, sizeof buf) != 0) return -1;
    if (buf[0] == '\0') return -1;

    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf) return -1;

    *out = (int)v;
    return 0;
}

static int write_int(const char *path, int value) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;

    int ok = fprintf(f, "%d\n", value) > 0;
    if (fclose(f) != 0) ok = 0;
    return ok ? 0 : -1;
}

int power_open(power_dev_t *out, const char *bypass_root) {
    if (!out || !bypass_root) return -1;

    snprintf(out->bypass_path, sizeof out->bypass_path, "%s/bypass_mode", bypass_root);
    snprintf(out->capacity_path, sizeof out->capacity_path, "%s/max_capacity", bypass_root);

    if (access(out->bypass_path, F_OK) != 0) return -1;
    if (access(out->capacity_path, F_OK) != 0) return -1;
    return 0;
}

int power_read_bypass(const power_dev_t *dev, int *out) {
    if (!dev || !out) return -1;
    return read_int(dev->bypass_path, out);
}

int power_read_capacity(const power_dev_t *dev, int *out) {
    if (!dev || !out) return -1;
    return read_int(dev->capacity_path, out);
}

int power_write_bypass(const power_dev_t *dev, int value) {
    if (!dev) return -1;
    return write_int(dev->bypass_path, value);
}

int power_write_capacity(const power_dev_t *dev, int value) {
    if (!dev) return -1;
    return write_int(dev->capacity_path, value);
}

int power_charger_online(const char *supply_root, int *out) {
    if (!supply_root || !out) return -1;
    *out = 0;

    DIR *d = opendir(supply_root);
    if (!d) return -1;

    int online = 0;
    struct dirent *e;

    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;

        char type_path[640];
        snprintf(type_path, sizeof type_path, "%s/%s/type", supply_root, e->d_name);

        char type[64];
        if (read_small(type_path, type, sizeof type) != 0) continue;

        /* A battery is not a charger, whatever its online value says. */
        if (strcmp(type, "USB") != 0 && strcmp(type, "USB_PD") != 0 &&
            strcmp(type, "Wireless") != 0) {
            continue;
        }

        char online_path[640];
        snprintf(online_path, sizeof online_path, "%s/%s/online", supply_root, e->d_name);

        int v = 0;
        if (read_int(online_path, &v) != 0) continue;
        if (v == 1) {
            online = 1;
            break;
        }
    }

    closedir(d);
    *out = online;
    return 0;
}

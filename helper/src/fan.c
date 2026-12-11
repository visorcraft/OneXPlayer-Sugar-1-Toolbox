#include "fan.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Reads a small sysfs file, stripping trailing whitespace.
 * Returns 0 on success, -1 when it cannot be opened. */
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

static int node_exists(const char *path) {
    return access(path, F_OK) == 0;
}

static int open_direct(fan_dev_t *out, const char *dir) {
    char name_path[640];
    if (snprintf(name_path, sizeof name_path, "%s/name", dir) >= (int)sizeof name_path) return -1;

    char name[64];
    if (read_small(name_path, name, sizeof name) != 0) return -1;
    if (strcmp(name, "pwmfan") != 0) return -1;

    fan_dev_t candidate;
    if (snprintf(candidate.state_path, sizeof candidate.state_path, "%s/fan1_state", dir) >=
            (int)sizeof candidate.state_path ||
        snprintf(candidate.input_path, sizeof candidate.input_path, "%s/fan1_input", dir) >=
            (int)sizeof candidate.input_path) {
        return -1;
    }

    if (!node_exists(candidate.state_path)) return -1;
    if (!node_exists(candidate.input_path)) return -1;
    *out = candidate;
    return 0;
}

static int hwmon_index(const char *entry, unsigned long *out) {
    if (strncmp(entry, "hwmon", 5) != 0 || entry[5] == '\0') return -1;
    if (entry[5] == '0' && entry[6] != '\0') return -1;

    unsigned long index = 0;
    for (const char *p = entry + 5; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') return -1;
        unsigned int digit = (unsigned int)(*p - '0');
        if (index > (ULONG_MAX - digit) / 10) return -1;
        index = index * 10 + digit;
    }
    *out = index;
    return 0;
}

int fan_open(fan_dev_t *out, const char *hwmon_root) {
    if (!out || !hwmon_root) return -1;
    if (open_direct(out, hwmon_root) == 0) return 0;

    DIR *dir = opendir(hwmon_root);
    if (!dir) return -1;

    int found = 0;
    unsigned long best_index = 0;
    fan_dev_t best;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        unsigned long index;
        if (hwmon_index(entry->d_name, &index) != 0 || (found && index >= best_index)) continue;

        char path[512];
        if (snprintf(path, sizeof path, "%s/%s", hwmon_root, entry->d_name) >= (int)sizeof path) {
            continue;
        }

        fan_dev_t candidate;
        if (open_direct(&candidate, path) != 0) continue;
        best = candidate;
        best_index = index;
        found = 1;
    }
    closedir(dir);

    if (!found) return -1;
    *out = best;
    return 0;
}

int fan_write_duty(const fan_dev_t *dev, int duty) {
    if (!dev) return -1;

    /* Clamp here rather than relying on the driver: the caller asked for a
     * duty, and what lands in the node should be what we meant. */
    if (duty < 0) duty = 0;
    if (duty > FAN_DUTY_MAX) duty = FAN_DUTY_MAX;

    FILE *f = fopen(dev->state_path, "w");
    if (!f) return -1;

    int ok = fprintf(f, "%d\n", duty) > 0;
    if (fclose(f) != 0) ok = 0;
    return ok ? 0 : -1;
}

int fan_read_rpm(const fan_dev_t *dev, int *out_rpm) {
    if (!dev || !out_rpm) return -1;

    char buf[64];
    if (read_small(dev->input_path, buf, sizeof buf) != 0) return -1;
    if (buf[0] == '\0') return -1;

    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf) return -1;

    /* A reading that does not fit in an int, or is negative, is a faulted
     * sensor rather than a fan speed: the caller reports -1 for a reading it
     * does not have, and a wrapped value would be reported as a real one. */
    if (v < 0 || v > INT_MAX) return -1;

    *out_rpm = (int)v;
    return 0;
}

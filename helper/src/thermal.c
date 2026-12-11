#define _POSIX_C_SOURCE 200809L

#include "thermal.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Reads a small sysfs-style file into buf, stripping trailing whitespace.
 * Returns 0 on success, -1 when the file cannot be opened. An empty file
 * yields an empty string, which callers treat as "no value". */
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

/* cpuss-*, gpuss-*, and cpu-<digit>*. The digit check keeps a bare "cpu-"
 * or any future "cpufoo" out. */
static int type_is_curated(const char *type) {
    if (strncmp(type, "cpuss-", 6) == 0) return 1;
    if (strncmp(type, "gpuss-", 6) == 0) return 1;
    if (strncmp(type, "cpu-", 4) == 0 && type[4] >= '0' && type[4] <= '9') return 1;
    return 0;
}

int thermal_discover(thermal_set_t *out, const char *root) {
    if (!out || !root) return -1;
    out->count = 0;
    out->truncated = 0;

    DIR *d = opendir(root);
    if (!d) return -1;

    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "thermal_zone", 12) != 0) continue;
        if (out->count >= THERMAL_MAX_ZONES) { out->truncated = 1; break; }

        char type_path[640];
        snprintf(type_path, sizeof type_path, "%s/%s/type", root, e->d_name);

        char type[64];
        if (read_small(type_path, type, sizeof type) != 0) continue;
        if (!type_is_curated(type)) continue;

        thermal_zone_t *z = &out->zones[out->count];
        snprintf(z->path, sizeof z->path, "%s/%s", root, e->d_name);
        snprintf(z->type, sizeof z->type, "%s", type);
        out->count++;
    }

    closedir(d);
    return 0;
}

int thermal_read_hottest(const thermal_set_t *set, int *out_mc) {
    if (!set || !out_mc) return -1;
    *out_mc = 0;

    long hottest = 0;
    int found = 0;

    for (int i = 0; i < set->count; i++) {
        char temp_path[640];
        snprintf(temp_path, sizeof temp_path, "%s/temp", set->zones[i].path);

        char buf[64];
        if (read_small(temp_path, buf, sizeof buf) != 0) continue;
        if (buf[0] == '\0') continue;

        char *end = NULL;
        long v = strtol(buf, &end, 10);
        if (end == buf) continue;

        /* At or below 1 C means the sensor is absent or faulted; at or above
         * 150 C no real die is reading. */
        if (v <= 1000 || v >= 150000) continue;

        if (!found || v > hottest) hottest = v;
        found = 1;
    }

    if (!found) return -1;
    *out_mc = (int)hottest;
    return 0;
}

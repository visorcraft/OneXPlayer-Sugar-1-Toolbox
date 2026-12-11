#define _POSIX_C_SOURCE 200809L

#include "power_config.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int power_config_load(const char *path, power_want_t *out) {
    if (!path || !out) return -1;

    /* Start from the safe default. Every failure below leaves this
     * untouched, so nothing on disk can enable bypass by accident. */
    power_want_t want;
    want.bypass = 0;
    want.max_capacity = POWER_CAPACITY_MAX;

    FILE *f = fopen(path, "r");
    if (!f) {
        *out = want;
        return 0;
    }

    int bad = 0;
    int saw_bypass = 0;
    int saw_capacity = 0;
    char line[256];

    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (n == 0) continue;

        char *eq = strchr(line, '=');
        if (!eq) { bad = 1; break; }

        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;

        if (strcmp(key, "bypass") == 0) {
            if (*val == '\0') { bad = 1; break; }
            char *end = NULL;
            long v = strtol(val, &end, 10);
            if (end == val || *end != '\0') { bad = 1; break; }
            if (v != 0 && v != 1) { bad = 1; break; }
            want.bypass = (int)v;
            saw_bypass = 1;
        } else if (strcmp(key, "max_capacity") == 0) {
            if (*val == '\0') { bad = 1; break; }
            char *end = NULL;
            long v = strtol(val, &end, 10);
            if (end == val || *end != '\0') { bad = 1; break; }
            if (v < POWER_CAPACITY_MIN || v > POWER_CAPACITY_MAX) { bad = 1; break; }
            want.max_capacity = (int)v;
            saw_capacity = 1;
        } else {
            /* An unknown key means this is not a file we wrote. */
            bad = 1;
            break;
        }
    }

    if (!bad && ferror(f)) bad = 1;

    /* A file missing either key is incomplete, and an incomplete file must
     * not be allowed to carry bypass=1. The default has both keys, so a file
     * we wrote always passes this. */
    if (!saw_bypass || !saw_capacity) bad = 1;

    fclose(f);

    if (bad) {
        out->bypass = 0;
        out->max_capacity = POWER_CAPACITY_MAX;
        return 0;
    }

    *out = want;
    return 0;
}

/* The watcher thread and the connection threads both save. One writer at a
 * time, so they cannot fight over the same temporary name. */
static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;

int power_config_save(const char *path, const power_want_t *want) {
    if (!path || !want) return -1;

    /* Refuse to persist something the driver would reject or that could put
     * the device into bypass unexpectedly. */
    if (want->bypass != 0 && want->bypass != 1) return -1;
    if (want->max_capacity < POWER_CAPACITY_MIN || want->max_capacity > POWER_CAPACITY_MAX) {
        return -1;
    }

    char tmp[512];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;

    pthread_mutex_lock(&g_save_mu);

    /* Write beside the target and rename over it. Truncating in place would
     * let a load that lands mid-save see an empty file, which the loader
     * reads as the default: the user's charge limit lost, and a bypass-off
     * racing a bypass-on. */
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_save_mu);
        return -1;
    }

    int ok = dprintf(fd, "bypass=%d\nmax_capacity=%d\n", want->bypass, want->max_capacity) > 0;
    /* The rename must not publish contents that are still on their way to
     * disk. */
    if (fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;

    if (!ok) unlink(tmp);
    pthread_mutex_unlock(&g_save_mu);
    return ok ? 0 : -1;
}

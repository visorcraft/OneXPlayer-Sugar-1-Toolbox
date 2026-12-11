#define _POSIX_C_SOURCE 200809L

#include "config.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int config_load(const char *path, fan_config_t *out) {
    if (!path || !out) return -1;

    /* Start from the default. Every failure below leaves this untouched, so
     * the caller always gets a usable configuration and a duty inside the
     * driver's range. */
    fan_config_t cfg;
    fan_policy_default_config(&cfg);

    FILE *f = fopen(path, "r");
    if (!f) {
        *out = cfg;
        return 0;
    }

    int bad = 0;
    char line[256];

    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);

        /* A line that fills the buffer was cut by fgets, which would silently
         * split it into two lines and parse the second half as a key of its
         * own. No key this file holds is that long, so it is corrupt. */
        if (n == sizeof line - 1 && line[n - 1] != '\n') { bad = 1; break; }

        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (n == 0) continue;

        char *eq = strchr(line, '=');
        if (!eq) { bad = 1; break; }

        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;

        if (strcmp(key, "mode") == 0) {
            fan_mode_t m;
            if (fan_policy_parse_mode(val, &m) != 0) { bad = 1; break; }
            cfg.mode = m;
        } else if (strcmp(key, "manual_duty") == 0) {
            if (*val == '\0') { bad = 1; break; }
            char *end = NULL;
            long v = strtol(val, &end, 10);
            if (end == val || *end != '\0') { bad = 1; break; }
            if (v < 0 || v > FAN_DUTY_MAX) { bad = 1; break; }
            cfg.manual_duty = (int)v;
        } else {
            /* An unknown key means this is not a file we wrote. */
            bad = 1;
            break;
        }
    }

    /* A read that failed part-way is corrupt too, whatever the lines say. */
    if (!bad && ferror(f)) bad = 1;

    fclose(f);

    if (bad) {
        fan_policy_default_config(out);
        return 0;
    }

    *out = cfg;
    return 0;
}

/* One save at a time: this runs on connection threads. */
static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;

int config_save(const char *path, const fan_config_t *cfg) {
    if (!path || !cfg) return -1;

    char tmp[512];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;

    pthread_mutex_lock(&g_save_mu);

    /* Write beside the target and rename over it. Truncating in place would
     * let a load that lands mid-save see an empty file, which the loader
     * reads as the default: the user's fan mode lost. */
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_save_mu);
        return -1;
    }

    int ok = dprintf(fd, "mode=%s\nmanual_duty=%d\n", fan_policy_mode_name(cfg->mode),
                     cfg->manual_duty) > 0;
    /* The rename must not publish contents that are still on their way to
     * disk. */
    if (fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;

    if (!ok) unlink(tmp);
    pthread_mutex_unlock(&g_save_mu);
    return ok ? 0 : -1;
}

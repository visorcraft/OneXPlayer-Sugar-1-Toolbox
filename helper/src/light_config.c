#define _POSIX_C_SOURCE 200809L

#include "light_config.h"

#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void light_config_default(light_state_t *out) {
    out->on = 0;
    out->brightness = 1;
    out->model = 0xFD;
    out->r = 0;
    out->g = 0;
    out->b = 0;
}

static int light_config_load_inner(const char *path, light_state_t *out, int *discarded) {
    if (!path || !out) return -1;
    if (discarded) *discarded = 0;

    light_state_t st;
    light_config_default(&st);

    FILE *f = fopen(path, "r");
    if (!f) {
        *out = st;
        return 0;
    }
    /* From here there was a file to read, so a rejection below is a file that
     * was thrown away rather than one that was never there. */
    int present = 1;

    int bad = 0;
    int saw_on = 0;
    int saw_brightness = 0;
    int saw_model = 0;
    int saw_r = 0;
    int saw_g = 0;
    int saw_b = 0;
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
        if (*val == '\0') { bad = 1; break; }

        char *end = NULL;
        long v = strtol(val, &end, 10);
        if (end == val || *end != '\0' || v < INT_MIN || v > INT_MAX) { bad = 1; break; }

        if (strcmp(key, "on") == 0) {
            st.on = (int)v;
            saw_on = 1;
        } else if (strcmp(key, "brightness") == 0) {
            st.brightness = (int)v;
            saw_brightness = 1;
        } else if (strcmp(key, "model") == 0) {
            st.model = (int)v;
            saw_model = 1;
        } else if (strcmp(key, "r") == 0) {
            st.r = (int)v;
            saw_r = 1;
        } else if (strcmp(key, "g") == 0) {
            st.g = (int)v;
            saw_g = 1;
        } else if (strcmp(key, "b") == 0) {
            st.b = (int)v;
            saw_b = 1;
        } else {
            bad = 1;
            break;
        }
    }

    if (!bad && ferror(f)) bad = 1;
    if (!saw_on || !saw_brightness || !saw_model || !saw_r || !saw_g || !saw_b) bad = 1;
    if (!bad && light_policy_validate(&st) != 0) bad = 1;
    fclose(f);

    if (bad) {
        light_config_default(&st);
        if (discarded) *discarded = present;
    }
    *out = st;
    return 0;
}

int light_config_load(const char *path, light_state_t *out) {
    return light_config_load_inner(path, out, NULL);
}

int light_config_load_reporting(const char *path, light_state_t *out, int *discarded) {
    return light_config_load_inner(path, out, discarded);
}

static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;

int light_config_save(const char *path, const light_state_t *st) {
    if (!path || light_policy_validate(st) != 0) return -1;

    char tmp[512];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;

    pthread_mutex_lock(&g_save_mu);

    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_save_mu);
        return -1;
    }

    int ok = dprintf(fd, "on=%d\nbrightness=%d\nmodel=%d\nr=%d\ng=%d\nb=%d\n",
                     st->on, st->brightness, st->model, st->r, st->g, st->b) > 0;
    if (fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;

    if (!ok) unlink(tmp);
    pthread_mutex_unlock(&g_save_mu);
    return ok ? 0 : -1;
}

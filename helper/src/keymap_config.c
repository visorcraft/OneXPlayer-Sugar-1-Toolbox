#define _POSIX_C_SOURCE 200809L

#include "keymap_config.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *const button_names[] = {
    "btn_a", "btn_b", "btn_x", "btn_y", "btn_tl", "btn_tr",
    "btn_select", "btn_start", "btn_mode", "btn_thumbl", "btn_thumbr",
};

static int button_index(const char *name) {
    for (int i = 0; i < 11; i++) {
        if (strcmp(name, button_names[i]) == 0) return i;
    }
    return -1;
}

int keymap_config_load(const char *path, keymap_table_t *out) {
    if (!path || !out) return -1;

    keymap_table_t parsed;
    keymap_policy_defaults(&parsed);

    FILE *f = fopen(path, "r");
    if (!f) {
        *out = parsed;
        return 0;
    }

    char data[4096];
    size_t got = fread(data, 1, sizeof data - 1, f);
    int bad = ferror(f) != 0 || (got == sizeof data - 1 && !feof(f)) ||
              memchr(data, '\0', got) != NULL;
    fclose(f);
    if (bad) {
        *out = parsed;
        return 0;
    }
    data[got] = '\0';

    unsigned seen = 0;
    char *cursor = data;
    while (!bad && *cursor != '\0') {
        char *line = cursor;
        char *newline = strchr(cursor, '\n');
        if (newline) {
            *newline = '\0';
            cursor = newline + 1;
        } else {
            cursor += strlen(cursor);
        }

        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\r') line[len - 1] = '\0';
        if (*line == '\0') continue;

        char *equals = strchr(line, '=');
        if (!equals) {
            bad = 1;
            break;
        }
        *equals = '\0';
        int index = button_index(line);
        if (index < 0 || (seen & (1u << index)) != 0 ||
            keymap_parse_action(equals + 1, &parsed.entry[index]) != 0) {
            bad = 1;
        } else {
            seen |= 1u << index;
        }
    }

    if (seen != 0x7ffu || keymap_validate(&parsed) != 0) bad = 1;
    if (bad) keymap_policy_defaults(&parsed);
    *out = parsed;
    return 0;
}

static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;

int keymap_config_save(const char *path, const keymap_table_t *t) {
    if (!path || !t || keymap_validate(t) != 0) return -1;

    char tmp[512];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;

    pthread_mutex_lock(&g_save_mu);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_save_mu);
        return -1;
    }

    int ok = 1;
    for (int i = 0; i < 11; i++) {
        char action[64];
        if (keymap_format_action(&t->entry[i], action, sizeof action) != 0 ||
            dprintf(fd, "%s=%s\n", button_names[i], action) < 0) {
            ok = 0;
            break;
        }
    }
    if (fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;

    if (!ok) unlink(tmp);
    pthread_mutex_unlock(&g_save_mu);
    return ok ? 0 : -1;
}

#define _POSIX_C_SOURCE 200809L

#include "pad_config.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int parse_int(const char *text, int *out) {
    if (*text == '\0') return -1;
    errno = 0;
    char *end = NULL;
    long value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno == ERANGE || value < INT_MIN || value > INT_MAX) {
        return -1;
    }
    *out = (int)value;
    return 0;
}

static int parse_unsigned(const char *text, unsigned *out) {
    if (*text == '\0' || *text == '-') return -1;
    errno = 0;
    char *end = NULL;
    unsigned long value = strtoul(text, &end, 10);
    if (end == text || *end != '\0' || errno == ERANGE || value > UINT_MAX) return -1;
    *out = (unsigned)value;
    return 0;
}

static int parse_doubles(const char *text, double out[4]) {
    const char *p = text;
    for (int i = 0; i < 4; i++) {
        if (*p == '\0') return -1;
        errno = 0;
        char *end = NULL;
        out[i] = strtod(p, &end);
        if (end == p || errno == ERANGE) return -1;
        if (i < 3) {
            if (*end != ',') return -1;
            p = end + 1;
        } else if (*end != '\0') {
            return -1;
        }
    }
    return 0;
}

static int assign_value(pad_settings_t *st, const char *key, const char *value, unsigned *seen) {
    unsigned bit;
    if (strcmp(key, "abxy_style") == 0) {
        bit = 1u << 0;
        if (parse_int(value, &st->abxy_style) != 0) return -1;
    } else if (strcmp(key, "l1l2_swap") == 0) {
        bit = 1u << 1;
        if (parse_int(value, &st->l1l2_swap) != 0) return -1;
    } else if (strcmp(key, "locked_mask") == 0) {
        bit = 1u << 2;
        if (parse_unsigned(value, &st->locked_mask) != 0) return -1;
    } else if (strcmp(key, "deadzone") == 0) {
        bit = 1u << 3;
        if (parse_int(value, &st->deadzone) != 0) return -1;
    } else if (strcmp(key, "cal_scale") == 0) {
        bit = 1u << 4;
        if (parse_doubles(value, st->cal_scale) != 0) return -1;
    } else if (strcmp(key, "cal_offset") == 0) {
        bit = 1u << 5;
        if (parse_doubles(value, st->cal_offset) != 0) return -1;
    } else if (strcmp(key, "rapid_fire_mask") == 0) {
        bit = 1u << 6;
        if (parse_unsigned(value, &st->rapid_fire_mask) != 0) return -1;
    } else if (strcmp(key, "rapid_fire_hz") == 0) {
        bit = 1u << 7;
        if (parse_int(value, &st->rapid_fire_hz) != 0) return -1;
    } else if (strcmp(key, "mouse_mode") == 0) {
        bit = 1u << 8;
        if (parse_int(value, &st->mouse_mode) != 0) return -1;
    } else {
        return -1;
    }

    if ((*seen & bit) != 0) return -1;
    *seen |= bit;
    return 0;
}

int pad_config_load(const char *path, pad_settings_t *out) {
    if (!path || !out) return -1;

    pad_settings_t parsed;
    memset(&parsed, 0, sizeof parsed);
    pad_policy_defaults(&parsed);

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
        if (assign_value(&parsed, line, equals + 1, &seen) != 0) bad = 1;
    }

    if (seen != 0x1ffu || pad_policy_validate(&parsed) != 0) bad = 1;
    if (bad) pad_policy_defaults(&parsed);
    *out = parsed;
    return 0;
}

static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;

int pad_config_save(const char *path, const pad_settings_t *st) {
    if (!path || !st || pad_policy_validate(st) != 0) return -1;

    char tmp[512];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -1;

    pthread_mutex_lock(&g_save_mu);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        pthread_mutex_unlock(&g_save_mu);
        return -1;
    }

    int ok = dprintf(fd,
                     "abxy_style=%d\nl1l2_swap=%d\nlocked_mask=%u\ndeadzone=%d\n"
                     "cal_scale=%.17g,%.17g,%.17g,%.17g\n"
                     "cal_offset=%.17g,%.17g,%.17g,%.17g\n"
                     "rapid_fire_mask=%u\nrapid_fire_hz=%d\nmouse_mode=%d\n",
                     st->abxy_style, st->l1l2_swap, st->locked_mask, st->deadzone,
                     st->cal_scale[0], st->cal_scale[1], st->cal_scale[2], st->cal_scale[3],
                     st->cal_offset[0], st->cal_offset[1], st->cal_offset[2], st->cal_offset[3],
                     st->rapid_fire_mask, st->rapid_fire_hz, st->mouse_mode) > 0;
    if (fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;

    if (!ok) unlink(tmp);
    pthread_mutex_unlock(&g_save_mu);
    return ok ? 0 : -1;
}

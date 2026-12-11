#define _POSIX_C_SOURCE 200809L

#include "fusion_policy.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FUSION_MAX_DIMENSION 8192
#define FUSION_MAX_DPI 1600
#define FUSION_MAX_POINTER_ID 31
#define FUSION_MAX_TOOL 15
#define FUSION_MAX_ACTION 8
#define FUSION_MAX_COORDINATE 16384.0f
#define FUSION_MAX_STACK 63

static int parse_int(const char *s, const char **end, long lo, long hi, long *out) {
    if (!s || *s == '\0') return -1;
    errno = 0;
    char *e = NULL;
    long v = strtol(s, &e, 10);
    if (errno != 0 || e == s || v < lo || v > hi) return -1;
    *out = v;
    *end = e;
    return 0;
}

static int parse_float(const char *s, const char **end, float lo, float hi, float *out) {
    if (!s || *s == '\0') return -1;
    errno = 0;
    char *e = NULL;
    float v = strtof(s, &e);
    if (errno != 0 || e == s || !isfinite(v) || v < lo || v > hi) return -1;
    *out = v;
    *end = e;
    return 0;
}

int fusion_policy_parse_geometry(const char *arg, fusion_geometry_t *out) {
    if (!arg || !out) return -1;
    memset(out, 0, sizeof *out);

    const char *p = arg;
    long width = 0;
    long height = 0;
    long dpi = 0;
    if (parse_int(p, &p, 1, FUSION_MAX_DIMENSION, &width) != 0 || *p != ',') return -1;
    p++;
    if (parse_int(p, &p, 1, FUSION_MAX_DIMENSION, &height) != 0 || *p != ',') return -1;
    p++;
    if (parse_int(p, &p, 1, FUSION_MAX_DPI, &dpi) != 0 || *p != ',') return -1;
    p++;

    out->width = (int)width;
    out->height = (int)height;
    out->density_dpi = (int)dpi;

    for (int i = 0; i < FUSION_MAX_PANELS; i++) {
        long stack = 0;
        long panel_width = 0;
        if (parse_int(p, &p, 0, FUSION_MAX_STACK, &stack) != 0 || *p != ':') return -1;
        p++;
        if (parse_int(p, &p, 1, FUSION_MAX_DIMENSION, &panel_width) != 0) return -1;

        for (int seen = 0; seen < i; seen++) {
            if (out->panel_stack[seen] == (int)stack) return -1;
        }
        out->panel_stack[i] = (int)stack;
        out->panel_width[i] = (int)panel_width;
        out->panel_count = i + 1;

        if (*p == '\0') break;
        if (*p != ',') return -1;
        p++;
        if (i + 1 == FUSION_MAX_PANELS) return -1;
    }

    if (out->panel_count < 1) return -1;
    for (int i = 0; i < out->panel_count; i++) {
        if (out->panel_width[i] > out->width) return -1;
    }
    return 0;
}

int fusion_policy_parse_touch(const char *arg, fusion_touch_t *out) {
    if (!arg || !out) return -1;
    memset(out, 0, sizeof *out);

    const char *p = arg;
    long action = 0;
    long index = 0;
    long count = 0;
    if (parse_int(p, &p, 0, FUSION_MAX_ACTION, &action) != 0 || *p != ',') return -1;
    p++;
    if (parse_int(p, &p, 0, FUSION_MAX_POINTERS - 1, &index) != 0 || *p != ',') return -1;
    p++;
    if (parse_int(p, &p, 1, FUSION_MAX_POINTERS, &count) != 0 || *p != ',') return -1;
    p++;

    out->action = (int)action;
    out->action_index = (int)index;
    out->count = (int)count;
    if (out->action_index >= out->count) return -1;

    for (int i = 0; i < out->count; i++) {
        long id = 0;
        long tool = 0;
        float x = 0.0f;
        float y = 0.0f;
        float pressure = 0.0f;

        if (parse_int(p, &p, 0, FUSION_MAX_POINTER_ID, &id) != 0 || *p != ':') return -1;
        p++;
        if (parse_float(p, &p, 0.0f, FUSION_MAX_COORDINATE, &x) != 0 || *p != ':') return -1;
        p++;
        if (parse_float(p, &p, 0.0f, FUSION_MAX_COORDINATE, &y) != 0 || *p != ':') return -1;
        p++;
        if (parse_float(p, &p, 0.0f, 1.0f, &pressure) != 0 || *p != ':') return -1;
        p++;
        if (parse_int(p, &p, 0, FUSION_MAX_TOOL, &tool) != 0) return -1;

        for (int seen = 0; seen < i; seen++) {
            if (out->id[seen] == (int)id) return -1;
        }

        out->id[i] = (int)id;
        out->x[i] = x;
        out->y[i] = y;
        out->pressure[i] = pressure;
        out->tool[i] = (int)tool;

        if (i + 1 < out->count) {
            if (*p != ',') return -1;
            p++;
        } else if (*p != '\0') {
            return -1;
        }
    }
    return 0;
}

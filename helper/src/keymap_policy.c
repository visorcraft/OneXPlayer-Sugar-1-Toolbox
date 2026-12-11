#include "keymap_policy.h"

#include "pad_policy.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct {
    int max_x;
    int max_y;
} panels[] = {
    {1080, 2160},
    {1080, 1240},
};

static int parse_int(const char *text, int *out) {
    if (!text || !out || *text == '\0') return -1;
    errno = 0;
    char *end = NULL;
    long value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno == ERANGE || value < INT_MIN || value > INT_MAX) {
        return -1;
    }
    *out = (int)value;
    return 0;
}

static int valid_action(const keymap_action_t *a) {
    if (!a) return -1;
    if (a->kind == KEYMAP_NONE) return 0;
    if (a->kind == KEYMAP_BUTTON) {
        if (a->code <= 0 || a->code > USHRT_MAX) return -1;
        return pad_button_bit((unsigned short)a->code) >= 0 ? 0 : -1;
    }
    if (a->kind == KEYMAP_KEY) {
        if (a->code <= 0 || a->code > KEY_MAX || a->code == KEY_POWER ||
            a->code == KEY_SLEEP || a->code == KEY_WAKEUP) {
            return -1;
        }
        return 0;
    }
    if (a->kind != KEYMAP_TOUCH || a->panel < 0 ||
        a->panel >= (int)(sizeof panels / sizeof panels[0])) {
        return -1;
    }
    return a->x >= 0 && a->x <= panels[a->panel].max_x &&
           a->y >= 0 && a->y <= panels[a->panel].max_y ? 0 : -1;
}

void keymap_policy_defaults(keymap_table_t *out) {
    if (!out) return;
    memset(out, 0, sizeof *out);
}

int keymap_parse_action(const char *text, keymap_action_t *out) {
    if (!text || !out) return -1;

    keymap_action_t parsed;
    memset(&parsed, 0, sizeof parsed);
    if (strcmp(text, "none") == 0) {
        parsed.kind = KEYMAP_NONE;
    } else if (strncmp(text, "button:", 7) == 0) {
        parsed.kind = KEYMAP_BUTTON;
        if (parse_int(text + 7, &parsed.code) != 0) return -1;
    } else if (strncmp(text, "key:", 4) == 0) {
        parsed.kind = KEYMAP_KEY;
        if (parse_int(text + 4, &parsed.code) != 0) return -1;
    } else if (strncmp(text, "touch:", 6) == 0) {
        parsed.kind = KEYMAP_TOUCH;
        const char *first = text + 6;
        const char *second = strchr(first, ':');
        if (!second) return -1;
        const char *third = strchr(second + 1, ':');
        if (!third || strchr(third + 1, ':') != NULL) return -1;

        char panel[16];
        char x[16];
        size_t panel_len = (size_t)(second - first);
        size_t x_len = (size_t)(third - second - 1);
        if (panel_len == 0 || panel_len >= sizeof panel || x_len == 0 || x_len >= sizeof x) {
            return -1;
        }
        memcpy(panel, first, panel_len);
        panel[panel_len] = '\0';
        memcpy(x, second + 1, x_len);
        x[x_len] = '\0';
        if (parse_int(panel, &parsed.panel) != 0 || parse_int(x, &parsed.x) != 0 ||
            parse_int(third + 1, &parsed.y) != 0) {
            return -1;
        }
    } else {
        return -1;
    }

    if (valid_action(&parsed) != 0) return -1;
    *out = parsed;
    return 0;
}

int keymap_format_action(const keymap_action_t *a, char *buf, size_t n) {
    if (!a || !buf || n == 0 || valid_action(a) != 0) return -1;

    int written;
    if (a->kind == KEYMAP_NONE) {
        written = snprintf(buf, n, "none");
    } else if (a->kind == KEYMAP_BUTTON) {
        written = snprintf(buf, n, "button:%d", a->code);
    } else if (a->kind == KEYMAP_KEY) {
        written = snprintf(buf, n, "key:%d", a->code);
    } else {
        written = snprintf(buf, n, "touch:%d:%d:%d", a->panel, a->x, a->y);
    }
    return written >= 0 && (size_t)written < n ? 0 : -1;
}

int keymap_validate(const keymap_table_t *t) {
    if (!t) return -1;
    for (int i = 0; i < 11; i++) {
        if (valid_action(&t->entry[i]) != 0) return -1;
    }
    return 0;
}

int keymap_touch_down(const keymap_action_t *a, int slot, struct input_event *out,
                      int max, int *out_n) {
    if (!a || a->kind != KEYMAP_TOUCH || valid_action(a) != 0 || !out || !out_n ||
        slot < 0 || slot > 9 || max < 7) {
        return -1;
    }

    static unsigned int next_tracking_id = 1;
    memset(out, 0, 7 * sizeof *out);
    out[0].type = EV_ABS;
    out[0].code = ABS_MT_SLOT;
    out[0].value = slot;
    out[1].type = EV_ABS;
    out[1].code = ABS_MT_TRACKING_ID;
    out[1].value = (int)next_tracking_id;
    next_tracking_id = next_tracking_id >= 10 ? 1 : next_tracking_id + 1;
    out[2].type = EV_ABS;
    out[2].code = ABS_MT_POSITION_X;
    out[2].value = a->x;
    out[3].type = EV_ABS;
    out[3].code = ABS_MT_POSITION_Y;
    out[3].value = a->y;
    out[4].type = EV_ABS;
    out[4].code = ABS_MT_PRESSURE;
    out[4].value = 255;
    out[5].type = EV_KEY;
    out[5].code = BTN_TOUCH;
    out[5].value = 1;
    out[6].type = EV_SYN;
    out[6].code = SYN_REPORT;
    *out_n = 7;
    return 0;
}

static int keymap_touch_up_events(int slot, int final, struct input_event *out, int max, int *out_n) {
    int count = final ? 4 : 3;
    if (!out || !out_n || slot < 0 || slot > 9 || max < count) return -1;

    memset(out, 0, (size_t)count * sizeof *out);
    out[0].type = EV_ABS;
    out[0].code = ABS_MT_SLOT;
    out[0].value = slot;
    out[1].type = EV_ABS;
    out[1].code = ABS_MT_TRACKING_ID;
    out[1].value = -1;
    if (final) {
        out[2].type = EV_KEY;
        out[2].code = BTN_TOUCH;
        out[2].value = 0;
    }
    out[count - 1].type = EV_SYN;
    out[count - 1].code = SYN_REPORT;
    *out_n = count;
    return 0;
}

int keymap_touch_up(int slot, struct input_event *out, int max, int *out_n) {
    return keymap_touch_up_events(slot, 1, out, max, out_n);
}

int keymap_touch_up_partial(int slot, struct input_event *out, int max, int *out_n) {
    return keymap_touch_up_events(slot, 0, out, max, out_n);
}

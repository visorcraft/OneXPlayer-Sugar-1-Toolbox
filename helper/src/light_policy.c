#include "light_policy.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

int light_policy_validate(const light_state_t *st) {
    if (!st) return -1;
    if (st->on != 0 && st->on != 1) return -1;
    if (st->brightness < 1 || st->brightness > 4) return -1;
    if (st->model < 0x01 || st->model > 0xFF) return -1;
    if (st->r < 0 || st->r > 255 || st->g < 0 || st->g > 255 ||
        st->b < 0 || st->b > 255) {
        return -1;
    }
    return 0;
}

int light_policy_build(const light_state_t *st, unsigned char frame[64]) {
    if (!frame || light_policy_validate(st) != 0) return -1;

    memset(frame, 0, 64);
    frame[0] = 0xB8;
    frame[1] = 0x3F;
    frame[2] = 0x01;
    frame[3] = (unsigned char)st->model;
    frame[8] = (unsigned char)st->model;
    frame[9] = (unsigned char)st->model;
    frame[62] = 0x3F;
    frame[63] = 0xB8;

    if (st->model == 0xFD) {
        frame[4] = (unsigned char)st->on;
        frame[5] = 0x05;
        frame[6] = (unsigned char)st->brightness;
    } else if (st->model == 0xFE) {
        frame[12] = (unsigned char)st->r;
        frame[13] = (unsigned char)st->g;
        frame[14] = (unsigned char)st->b;
    }
    return 0;
}

int light_policy_build_sequence(const light_state_t *st, unsigned char frames[2][64]) {
    if (!frames || light_policy_validate(st) != 0) return -1;

    /* The switch frame is this state with its command byte set to 0xFD. It
     * is the only frame that carries the on/off bit and the brightness. */
    light_state_t sw = *st;
    sw.model = 0xFD;
    if (light_policy_build(&sw, frames[0]) != 0) return -1;

    /* Lights off: the mode frame is withheld whatever the model is. */
    if (!st->on || st->model == 0xFD) return 1;

    if (light_policy_build(st, frames[1]) != 0) return -1;
    return 2;
}

int light_policy_is_effect_id(int model) {
    if (model == 0xFD || model == 0xFE) return 0;
    return 1;
}

int light_policy_model_name(int model, const char **out) {
    if (!out) return -1;

    const char *name = NULL;
    switch (model) {
        case 0x01: name = "Lollipop"; break;
        case 0x02: name = "Juice"; break;
        case 0x03: name = "Fast Cycle"; break;
        case 0x04: name = "Color Step"; break;
        case 0x05: name = "Spectrum"; break;
        case 0x06: name = "Breathe"; break;
        case 0x07: name = "Ring Pulse"; break;
        case 0x08: name = "Orange"; break;
        case 0x09: name = "Devil"; break;
        case 0x0A: name = "Mint"; break;
        case 0x0B: name = "Berry Spin"; break;
        case 0x0C: name = "Rainbow"; break;
        case 0x0D: name = "Red Blink"; break;
        case 0x0E: name = "Green Blink"; break;
        case 0x0F: name = "Blue Blink"; break;
        case 0x10: name = "Yellow Blink"; break;
        case 0x11: name = "Cyan Blink"; break;
        case 0x12: name = "Purple Blink"; break;
        case 0x13: name = "White Blink"; break;
        case 0x14: name = "Solid Pink"; break;
        case 0xFD: name = "switch"; break;
        case 0xFE: name = "solid"; break;
        default: return -1;
    }

    *out = name;
    return 0;
}

/* Whole decimal number only, and only if it fits an int.
 *
 * strtol skips leading whitespace and accepts a sign, so leading whitespace
 * is refused here: the protocol is a fixed line and anything else is not a
 * value we were asked for. */
int light_policy_parse_int(const char *arg, int *out) {
    if (!arg || !out) return -1;
    if (*arg == '\0' || *arg == ' ' || *arg == '\t') return -1;

    errno = 0;
    char *end = NULL;
    long v = strtol(arg, &end, 10);

    if (end == arg || *end != '\0') return -1;
    if (errno == ERANGE || v < INT_MIN || v > INT_MAX) return -1;

    *out = (int)v;
    return 0;
}

int light_policy_parse_color(const char *arg, int rgb[3]) {
    if (!arg || !rgb) return -1;

    int v[3];
    const char *p = arg;

    for (int i = 0; i < 3; i++) {
        const char *comma = strchr(p, ',');
        /* A comma ends each of the first two channels. A third one means a
         * fourth channel, which is not a colour we were asked for. */
        if ((i < 2) != (comma != NULL)) return -1;

        size_t n = comma ? (size_t)(comma - p) : strlen(p);
        char piece[32];
        /* Longer than any number that fits an int, so it cannot be a channel. */
        if (n == 0 || n >= sizeof piece) return -1;

        memcpy(piece, p, n);
        piece[n] = '\0';
        if (light_policy_parse_int(piece, &v[i]) != 0) return -1;

        if (comma) p = comma + 1;
    }

    memcpy(rgb, v, sizeof v);
    return 0;
}

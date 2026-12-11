#include "pad_policy.h"

#include <linux/input.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

static const unsigned short button_codes[] = {
    BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR,
    BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR,
};

void pad_policy_defaults(pad_settings_t *out) {
    if (!out) return;

    out->abxy_style = 0;
    out->l1l2_swap = 0;
    out->locked_mask = 0;
    out->deadzone = 0;
    for (int i = 0; i < 4; i++) {
        out->cal_scale[i] = 1.0;
        out->cal_offset[i] = 0.0;
    }
    out->rapid_fire_mask = 0;
    out->rapid_fire_hz = 0;
    out->mouse_mode = 0;
}

int pad_button_bit(unsigned short code) {
    for (size_t i = 0; i < sizeof button_codes / sizeof button_codes[0]; i++) {
        if (button_codes[i] == code) return (int)i;
    }
    return -1;
}

int pad_policy_validate(const pad_settings_t *st) {
    if (!st) return -1;
    if ((st->abxy_style != 0 && st->abxy_style != 1) ||
        (st->l1l2_swap != 0 && st->l1l2_swap != 1) ||
        (st->mouse_mode != 0 && st->mouse_mode != 1)) {
        return -1;
    }
    if (st->deadzone < 0 || st->deadzone > 32768) return -1;
    if (st->rapid_fire_hz < 0 || st->rapid_fire_hz > 30) return -1;
    if ((st->locked_mask & ~PAD_BUTTON_MASK) != 0 ||
        (st->rapid_fire_mask & ~PAD_BUTTON_MASK) != 0) {
        return -1;
    }

    for (int i = 0; i < 4; i++) {
        if (!isfinite(st->cal_scale[i]) || st->cal_scale[i] < 0.25 ||
            st->cal_scale[i] > 4.0 || !isfinite(st->cal_offset[i])) {
            return -1;
        }
    }
    return 0;
}

int pad_policy_map_button(const pad_settings_t *st, unsigned short code, int *out_code) {
    if (!st || !out_code) return -1;

    /* The lock follows the physical button, which is how the picker shows it,
     * so it means the same thing under either face-button layout. */
    int bit = pad_button_bit(code);
    if (bit >= 0 && (st->locked_mask & (1u << bit)) != 0) {
        *out_code = -1;
        return 0;
    }

    unsigned short mapped = code;
    if (st->abxy_style) {
        if (code == BTN_A) mapped = BTN_B;
        if (code == BTN_B) mapped = BTN_A;
        if (code == BTN_X) mapped = BTN_Y;
        if (code == BTN_Y) mapped = BTN_X;
    }

    *out_code = mapped;
    return 0;
}

int pad_policy_button_action(const pad_settings_t *st, unsigned short code, pad_action_t *out) {
    if (!st || !out) return -1;

    memset(out, 0, sizeof *out);
    int mapped = (int)code;
    if (pad_policy_map_button(st, code, &mapped) != 0 || mapped < 0) return 0;

    if (st->mouse_mode && mapped == BTN_A) {
        out->code = BTN_LEFT;
        out->device = PAD_DEVICE_MOUSE;
    } else if (st->mouse_mode && mapped == BTN_B) {
        out->code = BTN_RIGHT;
        out->device = PAD_DEVICE_MOUSE;
    } else if (st->l1l2_swap && mapped == BTN_TL) {
        out->code = ABS_Z;
        out->press = 255;
    } else if (st->l1l2_swap && mapped == BTN_TR) {
        out->code = ABS_RZ;
        out->press = 255;
    } else {
        out->code = (unsigned short)mapped;
    }

    out->release = 0;
    if (out->press == 0) out->press = 1;
    return 0;
}

int pad_policy_trigger_action(const pad_settings_t *st, unsigned short code, pad_action_t *out) {
    if (!st || !out) return -1;
    if (!st->l1l2_swap || (code != ABS_Z && code != ABS_RZ)) return 0;

    memset(out, 0, sizeof *out);
    unsigned short bumper = code == ABS_Z ? BTN_TL : BTN_TR;
    out->code = bumper;
    if ((st->locked_mask & (1u << pad_button_bit(bumper))) != 0) out->code = 0;
    out->press = 1;
    out->release = 0;
    out->device = PAD_DEVICE_PAD;
    return 1;
}

static int stick_index(unsigned short code) {
    switch (code) {
        case ABS_X: return 0;
        case ABS_Y: return 1;
        case ABS_RX: return 2;
        case ABS_RY: return 3;
        default: return -1;
    }
}

static int calibrated(double value, int minimum, int maximum) {
    if (value >= maximum) return maximum;
    if (value <= minimum) return minimum;
    return (int)(value >= 0.0 ? value + 0.5 : value - 0.5);
}

int pad_policy_axis(const pad_settings_t *st, unsigned short code, int raw,
                    int *out_value, int *out_drop) {
    if (!st || !out_value || !out_drop) return -1;

    *out_drop = 0;
    int index = stick_index(code);
    if (index < 0) {
        if (code == ABS_Z || code == ABS_RZ) {
            *out_value = calibrated(raw, 0, 255);
        } else {
            *out_value = raw;
        }
        return 0;
    }

    /* Inside the deadzone the stick is at rest, and rest must be forwarded.
     * Dropping these events instead would hold the virtual stick at the last
     * value outside the zone for as long as the thumb took to cross it. */
    if (st->deadzone > 0 && raw >= -st->deadzone && raw <= st->deadzone) {
        *out_value = 0;
        return 0;
    }

    double value = raw * st->cal_scale[index] + st->cal_offset[index];
    *out_value = calibrated(value, -32768, 32768);
    return 0;
}

static int pointer_deadzone(const pad_settings_t *st) {
    return st->deadzone > PAD_POINTER_DEADZONE ? st->deadzone : PAD_POINTER_DEADZONE;
}

int pad_policy_pointer_active(const pad_settings_t *st, int x, int y) {
    if (!st) return 0;
    int zone = pointer_deadzone(st);
    return (x > zone || x < -zone || y > zone || y < -zone) ? 1 : 0;
}

/* How far one axis moves the pointer in one tick, in 256ths of a pixel, so
 * the part below a pixel is carried rather than lost. */
static long pointer_step(long value, int zone) {
    long magnitude = value < 0 ? -value : value;
    if (magnitude > 32768) magnitude = 32768;
    if (magnitude <= zone) return 0;

    double travel = (double)(magnitude - zone) / (double)(32768 - zone);
    double speed = PAD_POINTER_MIN_PX_S +
                   (PAD_POINTER_MAX_PX_S - PAD_POINTER_MIN_PX_S) * travel * travel;
    long step = (long)(speed * PAD_POINTER_TICK_MS * 256.0 / 1000.0 + 0.5);
    return value < 0 ? -step : step;
}

int pad_policy_pointer(const pad_settings_t *st, int x, int y, long accum[2],
                       int *out_dx, int *out_dy) {
    if (!st || !accum || !out_dx || !out_dy) return -1;

    int zone = pointer_deadzone(st);
    long steps[2] = {pointer_step(x, zone), pointer_step(y, zone)};
    int moved[2] = {0, 0};
    for (int i = 0; i < 2; i++) {
        if (steps[i] == 0) {
            /* At rest nothing is owed, so the next push starts from zero. */
            accum[i] = 0;
            continue;
        }
        accum[i] += steps[i];
        moved[i] = (int)(accum[i] / 256);
        accum[i] -= (long)moved[i] * 256;
    }

    *out_dx = moved[0];
    *out_dy = moved[1];
    return 0;
}

int pad_policy_wheel(unsigned short code, int value, unsigned short *out_code, int *out_value) {
    if (!out_code || !out_value) return -1;
    if (value == 0) return 0;

    if (code == ABS_HAT0Y) {
        *out_code = REL_WHEEL;
        *out_value = value < 0 ? 1 : -1;
        return 1;
    }
    if (code == ABS_HAT0X) {
        *out_code = REL_HWHEEL;
        *out_value = value < 0 ? -1 : 1;
        return 1;
    }
    return 0;
}

int pad_policy_neutral_frame(struct input_event *out, size_t capacity) {
    static const unsigned short axes[] = {
        ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y,
    };
    if (!out || capacity < PAD_NEUTRAL_FRAME_EVENTS) return -1;

    memset(out, 0, PAD_NEUTRAL_FRAME_EVENTS * sizeof *out);
    int at = 0;
    for (size_t i = 0; i < sizeof button_codes / sizeof button_codes[0]; i++) {
        out[at].type = EV_KEY;
        out[at].code = button_codes[i];
        at++;
    }
    for (size_t i = 0; i < sizeof axes / sizeof axes[0]; i++) {
        out[at].type = EV_ABS;
        out[at].code = axes[i];
        at++;
    }
    out[at].type = EV_SYN;
    out[at].code = SYN_REPORT;
    at++;
    return at;
}

int pad_policy_rapid_enabled(const pad_settings_t *st, unsigned short code) {
    if (!st) return 0;
    int bit = pad_button_bit(code);
    return bit >= 0 && st->rapid_fire_hz > 0 && (st->rapid_fire_mask & (1u << bit)) != 0;
}

/* Half a tap in milliseconds, carrying what falls below one. At 17 taps a
 * second it is 29.4 ms, so without the carry the burst would run fast; with
 * it, any whole number of taps lands exactly on its second. */
static long rapid_frame_step(int *carry, int hz) {
    *carry += 500;
    long step = *carry / hz;
    *carry %= hz;
    return step;
}

int pad_policy_rapid_start(pad_rapid_schedule_t *out, int hz, long now_ms) {
    if (!out || hz < 1) return -1;

    out->carry = 0;
    out->next_ms = now_ms + rapid_frame_step(&out->carry, hz);
    return 0;
}

int pad_policy_rapid_advance(pad_rapid_schedule_t *schedule, int hz, long now_ms) {
    if (!schedule || hz < 1) return -1;

    long step = rapid_frame_step(&schedule->carry, hz);
    schedule->next_ms += step;
    if (schedule->next_ms <= now_ms) {
        schedule->carry = 0;
        schedule->next_ms = now_ms + step;
    }
    return 0;
}

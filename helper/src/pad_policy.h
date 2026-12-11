#ifndef SUGARTOOLBOX_PAD_POLICY_H
#define SUGARTOOLBOX_PAD_POLICY_H

#include <linux/input.h>
#include <stddef.h>

#define PAD_NEUTRAL_FRAME_EVENTS 20

/* A mask names at most the eleven buttons the virtual pad carries. */
#define PAD_BUTTON_MASK 0x7FFu

/* A trigger standing in for a bumper counts as pressed past half travel. */
#define PAD_TRIGGER_PRESSED 128

/* Mouse mode: the left stick is a speed control on the pointer. It is read
 * every PAD_POINTER_TICK_MS and moves the pointer between the floor and the
 * ceiling, in pixels per second, according to how far it is pushed. */
#define PAD_POINTER_TICK_MS 20
#define PAD_POINTER_DEADZONE 5000
#define PAD_POINTER_MIN_PX_S 150
#define PAD_POINTER_MAX_PX_S 1440

typedef struct {
    int abxy_style;
    int l1l2_swap;
    unsigned locked_mask;
    int deadzone;
    double cal_scale[4];
    double cal_offset[4];
    unsigned rapid_fire_mask;
    int rapid_fire_hz;
    int mouse_mode;
} pad_settings_t;

#define PAD_DEVICE_PAD 0
#define PAD_DEVICE_MOUSE 1

/* Where one physical button's press and release go under the current
 * settings. A code of 0 means the button is suppressed and emits nothing. */
typedef struct {
    unsigned short code;  /* a BTN_* code, or ABS_Z / ABS_RZ for a trigger */
    int press;            /* the value written while it is held */
    int release;          /* the value written when it is let go */
    unsigned char device; /* PAD_DEVICE_PAD or PAD_DEVICE_MOUSE */
} pad_action_t;

void pad_policy_defaults(pad_settings_t *out);
int pad_policy_validate(const pad_settings_t *st);
int pad_button_bit(unsigned short code);
/* The face-button layout only. Locking, the shoulder trade and mouse mode
 * are expressed by pad_policy_button_action. */
int pad_policy_map_button(const pad_settings_t *st, unsigned short code, int *out_code);
int pad_policy_axis(const pad_settings_t *st, unsigned short code, int raw,
                    int *out_value, int *out_drop);
int pad_policy_neutral_frame(struct input_event *out, size_t capacity);

/* Rapid fire taps a held button hz times a second. A tap is two frames, one
 * that lifts the button and the next that presses it again, so a frame comes
 * every half a tap: every 500 / hz milliseconds. */
typedef struct {
    long next_ms; /* when the next frame is due */
    int carry;    /* what the last half a tap left below a millisecond */
} pad_rapid_schedule_t;

/* Whether a held button taps under these settings. */
int pad_policy_rapid_enabled(const pad_settings_t *st, unsigned short code);
/* The schedule of a burst that begins at now_ms, its first frame half a tap
 * away. Returns 0, or -1 and leaves *out alone when hz is not a rate. */
int pad_policy_rapid_start(pad_rapid_schedule_t *out, int hz, long now_ms);
/* The schedule once the frame due at now_ms has been sent. More than a frame
 * behind, as after a stall, it starts again from now rather than sending
 * every missed frame at once. Returns 0, or -1 for a rate that is not one. */
int pad_policy_rapid_advance(pad_rapid_schedule_t *schedule, int hz, long now_ms);

int pad_policy_button_action(const pad_settings_t *st, unsigned short code, pad_action_t *out);
/* With the shoulder trade on, a trigger stands in for its bumper. Returns 1
 * and fills *out with the bumper's action, whose code is 0 when that bumper
 * is locked, so the trigger is swallowed rather than forwarded as a trigger.
 * Returns 0 when this axis is not part of the trade and goes through as
 * itself. */
int pad_policy_trigger_action(const pad_settings_t *st, unsigned short code, pad_action_t *out);
/* Whether a calibrated stick position moves the pointer at all. */
int pad_policy_pointer_active(const pad_settings_t *st, int x, int y);
/* Pointer motion for one tick. accum carries each axis's sub-pixel remainder
 * and belongs to the caller, which zeroes it when the stick rests. */
int pad_policy_pointer(const pad_settings_t *st, int x, int y, long accum[2],
                       int *out_dx, int *out_dy);
/* A D-pad direction as one wheel notch. Returns 1 when it produced one. */
int pad_policy_wheel(unsigned short code, int value, unsigned short *out_code, int *out_value);

#endif

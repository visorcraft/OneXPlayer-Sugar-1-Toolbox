#include <math.h>
#include <stdio.h>
#include <string.h>
#include <linux/input.h>

#include "../src/pad_policy.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                    \
    } while (0)

#define CHECK_EQ(got, want)                                                  \
    do {                                                                     \
        checks++;                                                            \
        long g_ = (long)(got), w_ = (long)(want);                            \
        if (g_ != w_) {                                                      \
            failures++;                                                      \
            printf("FAIL %s:%d  %s == %ld, wanted %ld\n", __FILE__,          \
                   __LINE__, #got, g_, w_);                                  \
        }                                                                    \
    } while (0)

static const unsigned short buttons[] = {
    BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR,
    BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR,
};

static void test_defaults(void) {
    pad_settings_t st;
    memset(&st, 0xAA, sizeof st);
    pad_policy_defaults(&st);

    CHECK_EQ(st.abxy_style, 0);
    CHECK_EQ(st.l1l2_swap, 0);
    CHECK_EQ(st.locked_mask, 0);
    CHECK_EQ(st.deadzone, 0);
    for (int i = 0; i < 4; i++) {
        CHECK(st.cal_scale[i] == 1.0);
        CHECK(st.cal_offset[i] == 0.0);
    }
    CHECK_EQ(st.rapid_fire_mask, 0);
    CHECK_EQ(st.rapid_fire_hz, 0);
    CHECK_EQ(st.mouse_mode, 0);
    CHECK_EQ(pad_policy_validate(&st), 0);
}

static void test_default_button_mapping_is_identity(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);

    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        int out = -1;
        CHECK_EQ(pad_policy_map_button(&st, buttons[i], &out), 0);
        CHECK_EQ(out, buttons[i]);
        CHECK_EQ(pad_button_bit(buttons[i]), (int)i);
    }
    CHECK_EQ(pad_button_bit(BTN_0), -1);
}

static void test_abxy_style_swaps_only_the_face_buttons(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    st.abxy_style = 1;

    const unsigned short input[] = {BTN_A, BTN_B, BTN_X, BTN_Y};
    const unsigned short output[] = {BTN_B, BTN_A, BTN_Y, BTN_X};
    for (size_t i = 0; i < sizeof input / sizeof input[0]; i++) {
        int out = -1;
        CHECK_EQ(pad_policy_map_button(&st, input[i], &out), 0);
        CHECK_EQ(out, output[i]);
    }

    for (size_t i = 4; i < sizeof buttons / sizeof buttons[0]; i++) {
        int out = -1;
        CHECK_EQ(pad_policy_map_button(&st, buttons[i], &out), 0);
        CHECK_EQ(out, buttons[i]);
    }
}

/* The stock toggle is "change L1/L2 and R1/R2 location": each bumper trades
 * places with the trigger on its own side. It is not a left-for-right swap,
 * so the button-to-button map is unchanged by it; the trade is expressed as an
 * action, tested below. */
static void test_l1l2_swap_leaves_the_button_map_alone(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    st.l1l2_swap = 1;

    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        int out = -1;
        CHECK_EQ(pad_policy_map_button(&st, buttons[i], &out), 0);
        CHECK_EQ(out, buttons[i]);
    }

    st.abxy_style = 1;
    int out = -1;
    CHECK_EQ(pad_policy_map_button(&st, BTN_A, &out), 0);
    CHECK_EQ(out, BTN_B);
    CHECK_EQ(pad_policy_map_button(&st, BTN_TL, &out), 0);
    CHECK_EQ(out, BTN_TL);
}

static void test_l1l2_swap_trades_each_bumper_with_its_trigger(void) {
    pad_settings_t st;
    pad_action_t action;
    pad_policy_defaults(&st);
    st.l1l2_swap = 1;

    CHECK_EQ(pad_policy_button_action(&st, BTN_TL, &action), 0);
    CHECK_EQ(action.code, ABS_Z);
    CHECK_EQ(action.press, 255);
    CHECK_EQ(action.release, 0);
    CHECK_EQ(action.device, PAD_DEVICE_PAD);

    CHECK_EQ(pad_policy_button_action(&st, BTN_TR, &action), 0);
    CHECK_EQ(action.code, ABS_RZ);
    CHECK_EQ(action.press, 255);

    /* The face buttons and the stick clicks are not shoulder buttons. */
    CHECK_EQ(pad_policy_button_action(&st, BTN_A, &action), 0);
    CHECK_EQ(action.code, BTN_A);
    CHECK_EQ(action.press, 1);
    CHECK_EQ(pad_policy_button_action(&st, BTN_THUMBL, &action), 0);
    CHECK_EQ(action.code, BTN_THUMBL);

    /* The trigger that stands in for a bumper. */
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_Z, &action), 1);
    CHECK_EQ(action.code, BTN_TL);
    CHECK_EQ(action.press, 1);
    CHECK_EQ(action.release, 0);
    CHECK_EQ(action.device, PAD_DEVICE_PAD);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_RZ, &action), 1);
    CHECK_EQ(action.code, BTN_TR);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_X, &action), 0);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_RX, &action), 0);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_HAT0Y, &action), 0);

    /* A locked bumper is locked in both directions: its trigger is swallowed
     * rather than forwarded as a trigger. The other side is unaffected. */
    st.locked_mask = 1u << pad_button_bit(BTN_TL);
    CHECK_EQ(pad_policy_button_action(&st, BTN_TL, &action), 0);
    CHECK_EQ(action.code, 0);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_Z, &action), 1);
    CHECK_EQ(action.code, 0);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_RZ, &action), 1);
    CHECK_EQ(action.code, BTN_TR);

    st.locked_mask = 0;
    st.l1l2_swap = 0;
    CHECK_EQ(pad_policy_button_action(&st, BTN_TL, &action), 0);
    CHECK_EQ(action.code, BTN_TL);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_Z, &action), 0);
    CHECK_EQ(pad_policy_trigger_action(NULL, ABS_Z, &action), -1);
    CHECK_EQ(pad_policy_trigger_action(&st, ABS_Z, NULL), -1);
}

static void test_mouse_mode_routes_the_stick_and_two_face_buttons(void) {
    pad_settings_t st;
    pad_action_t action;
    pad_policy_defaults(&st);
    st.mouse_mode = 1;

    CHECK_EQ(pad_policy_button_action(&st, BTN_A, &action), 0);
    CHECK_EQ(action.code, BTN_LEFT);
    CHECK_EQ(action.press, 1);
    CHECK_EQ(action.release, 0);
    CHECK_EQ(action.device, PAD_DEVICE_MOUSE);

    CHECK_EQ(pad_policy_button_action(&st, BTN_B, &action), 0);
    CHECK_EQ(action.code, BTN_RIGHT);
    CHECK_EQ(action.device, PAD_DEVICE_MOUSE);

    /* Everything else stays a gamepad button. */
    const unsigned short still_pad[] = {BTN_X, BTN_Y, BTN_TL, BTN_TR, BTN_SELECT,
                                        BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR};
    for (size_t i = 0; i < sizeof still_pad / sizeof still_pad[0]; i++) {
        CHECK_EQ(pad_policy_button_action(&st, still_pad[i], &action), 0);
        CHECK_EQ(action.code, still_pad[i]);
        CHECK_EQ(action.device, PAD_DEVICE_PAD);
    }

    /* The clicks follow the swapped layout, so the button the owner thinks
     * of as A is the one that clicks. */
    st.abxy_style = 1;
    CHECK_EQ(pad_policy_button_action(&st, BTN_B, &action), 0);
    CHECK_EQ(action.code, BTN_LEFT);
    CHECK_EQ(pad_policy_button_action(&st, BTN_A, &action), 0);
    CHECK_EQ(action.code, BTN_RIGHT);

    /* The lock is by physical button, as the picker shows it, and it stops
     * the click like any other output. */
    st.locked_mask = 1u << pad_button_bit(BTN_B);
    CHECK_EQ(pad_policy_button_action(&st, BTN_B, &action), 0);
    CHECK_EQ(action.code, 0);
    CHECK_EQ(pad_policy_button_action(&st, BTN_A, &action), 0);
    CHECK_EQ(action.code, BTN_RIGHT);
}

static void test_button_actions_pass_unmapped_buttons_through(void) {
    pad_settings_t st;
    pad_action_t action;
    pad_policy_defaults(&st);

    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        CHECK_EQ(pad_policy_button_action(&st, buttons[i], &action), 0);
        CHECK_EQ(action.code, buttons[i]);
        CHECK_EQ(action.press, 1);
        CHECK_EQ(action.release, 0);
        CHECK_EQ(action.device, PAD_DEVICE_PAD);
    }
    CHECK_EQ(pad_policy_button_action(&st, 0x7fff, &action), 0);
    CHECK_EQ(action.code, 0x7fff);

    st.locked_mask = 1u << pad_button_bit(BTN_A);
    CHECK_EQ(pad_policy_button_action(&st, BTN_A, &action), 0);
    CHECK_EQ(action.code, 0);

    CHECK_EQ(pad_policy_button_action(NULL, BTN_A, &action), -1);
    CHECK_EQ(pad_policy_button_action(&st, BTN_A, NULL), -1);
}

static void test_locked_and_unknown_buttons(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    st.locked_mask = 1u << pad_button_bit(BTN_A);

    int out = BTN_A;
    CHECK_EQ(pad_policy_map_button(&st, BTN_A, &out), 0);
    CHECK_EQ(out, -1);

    out = -1;
    CHECK_EQ(pad_policy_map_button(&st, 0x7fff, &out), 0);
    CHECK_EQ(out, 0x7fff);
}

static void test_axis_identity(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    const unsigned short axes[] = {
        ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y,
    };

    for (size_t i = 0; i < sizeof axes / sizeof axes[0]; i++) {
        int out = -999;
        int drop = -1;
        CHECK_EQ(pad_policy_axis(&st, axes[i], 123, &out, &drop), 0);
        CHECK_EQ(out, 123);
        CHECK_EQ(drop, 0);
    }

    int out = -1;
    int drop = -1;
    CHECK_EQ(pad_policy_axis(&st, ABS_X, 0, &out, &drop), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(drop, 0);
}

/* A deadzone must let the stick come back to rest. Dropping the events
 * inside the zone leaves the virtual stick deflected at the last value
 * outside it, which is what a thumb crossing the zone on its way to centre
 * produces every time. */
static void test_deadzone_is_symmetric_and_limited_to_sticks(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    st.deadzone = 5000;

    int out = -999;
    int drop = -1;
    CHECK_EQ(pad_policy_axis(&st, ABS_X, 4000, &out, &drop), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(drop, 0);
    CHECK_EQ(pad_policy_axis(&st, ABS_Y, 5000, &out, &drop), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(drop, 0);
    CHECK_EQ(pad_policy_axis(&st, ABS_RX, -5000, &out, &drop), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(pad_policy_axis(&st, ABS_RY, -5001, &out, &drop), 0);
    CHECK_EQ(drop, 0);
    CHECK_EQ(out, -5001);
    CHECK_EQ(pad_policy_axis(&st, ABS_X, 0, &out, &drop), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(drop, 0);

    const unsigned short unaffected[] = {ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y};
    for (size_t i = 0; i < sizeof unaffected / sizeof unaffected[0]; i++) {
        drop = -1;
        CHECK_EQ(pad_policy_axis(&st, unaffected[i], 0, &out, &drop), 0);
        CHECK_EQ(drop, 0);
    }
}

static void test_calibration_and_axis_clamping(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    st.cal_scale[0] = 1.1;
    st.cal_offset[0] = 100.0;

    int out = -1;
    int drop = -1;
    CHECK_EQ(pad_policy_axis(&st, ABS_X, 1000, &out, &drop), 0);
    CHECK_EQ(out, 1200);
    CHECK_EQ(drop, 0);

    st.cal_scale[0] = 4.0;
    CHECK_EQ(pad_policy_axis(&st, ABS_X, 32767, &out, &drop), 0);
    CHECK_EQ(out, 32768);
    CHECK_EQ(pad_policy_axis(&st, ABS_X, -32768, &out, &drop), 0);
    CHECK_EQ(out, -32768);

    CHECK_EQ(pad_policy_axis(&st, ABS_Z, -10, &out, &drop), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(pad_policy_axis(&st, ABS_RZ, 300, &out, &drop), 0);
    CHECK_EQ(out, 255);
    CHECK_EQ(pad_policy_axis(&st, ABS_HAT0X, 1, &out, &drop), 0);
    CHECK_EQ(out, 1);
}

static void test_rapid_fire_schedule(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);

    /* A button taps once a rate and the button are both chosen, and the
     * button is the physical one. */
    CHECK(pad_policy_rapid_enabled(&st, BTN_A) == 0);
    st.rapid_fire_mask = 1u << pad_button_bit(BTN_A);
    CHECK(pad_policy_rapid_enabled(&st, BTN_A) == 0);
    st.rapid_fire_hz = 10;
    CHECK(pad_policy_rapid_enabled(&st, BTN_A) == 1);
    CHECK(pad_policy_rapid_enabled(&st, BTN_B) == 0);
    CHECK(pad_policy_rapid_enabled(&st, KEY_A) == 0);
    CHECK(pad_policy_rapid_enabled(NULL, BTN_A) == 0);

    /* A frame comes every half a tap, so hz taps take one second to the
     * millisecond at every rate the app offers, although half a tap is a
     * whole number of milliseconds at few of them. */
    for (int hz = 1; hz <= 30; hz++) {
        pad_rapid_schedule_t schedule;
        CHECK_EQ(pad_policy_rapid_start(&schedule, hz, 5000), 0);
        long due = schedule.next_ms;
        for (int frame = 1; frame < 2 * hz; frame++) {
            CHECK_EQ(pad_policy_rapid_advance(&schedule, hz, due), 0);
            long step = schedule.next_ms - due;
            CHECK(500 / hz <= step && step <= (500 + hz - 1) / hz);
            due = schedule.next_ms;
        }
        CHECK_EQ(due, 6000);
    }

    /* At 30 taps a second the half tap is 16.67 ms: 16, then 17, then 17. */
    pad_rapid_schedule_t schedule;
    CHECK_EQ(pad_policy_rapid_start(&schedule, 30, 0), 0);
    CHECK_EQ(schedule.next_ms, 16);
    CHECK_EQ(pad_policy_rapid_advance(&schedule, 30, 16), 0);
    CHECK_EQ(schedule.next_ms, 33);
    CHECK_EQ(pad_policy_rapid_advance(&schedule, 30, 33), 0);
    CHECK_EQ(schedule.next_ms, 50);

    /* More than a frame behind, it starts again from now: a stall must not
     * be followed by every missed frame at once. */
    CHECK_EQ(pad_policy_rapid_start(&schedule, 20, 1000), 0);
    CHECK_EQ(schedule.next_ms, 1025);
    CHECK_EQ(pad_policy_rapid_advance(&schedule, 20, 1025), 0);
    CHECK_EQ(schedule.next_ms, 1050);
    CHECK_EQ(pad_policy_rapid_advance(&schedule, 20, 5000), 0);
    CHECK_EQ(schedule.next_ms, 5025);

    /* A rate of nothing is refused and leaves the schedule as it was. */
    pad_rapid_schedule_t kept = {77, 3};
    schedule = kept;
    CHECK_EQ(pad_policy_rapid_start(&schedule, 0, 1000), -1);
    CHECK(schedule.next_ms == 77 && schedule.carry == 3);
    CHECK_EQ(pad_policy_rapid_advance(&schedule, -1, 1000), -1);
    CHECK(schedule.next_ms == 77 && schedule.carry == 3);
    CHECK_EQ(pad_policy_rapid_start(NULL, 10, 1000), -1);
    CHECK_EQ(pad_policy_rapid_advance(NULL, 10, 1000), -1);
}

static long pointer_travel(pad_settings_t *st, int x, int y, int ticks, long accum[2]) {
    long total = 0;
    for (int i = 0; i < ticks; i++) {
        int dx = -1, dy = -1;
        CHECK_EQ(pad_policy_pointer(st, x, y, accum, &dx, &dy), 0);
        total += dx + dy;
    }
    return total;
}

/* The stick is a speed control, not a position: a held deflection moves the
 * pointer a fixed distance per second, with a floor outside the deadzone and
 * the most speed reserved for the edge. Fifty ticks is one second. */
static void test_pointer_is_a_speed_not_a_position(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    long accum[2] = {0, 0};
    int dx = -1, dy = -1;

    CHECK_EQ(pad_policy_pointer(&st, 0, 0, accum, &dx, &dy), 0);
    CHECK_EQ(dx, 0);
    CHECK_EQ(dy, 0);

    CHECK_EQ(pad_policy_pointer(&st, 4999, -4999, accum, &dx, &dy), 0);
    CHECK_EQ(dx, 0);
    CHECK_EQ(dy, 0);

    CHECK_EQ(pad_policy_pointer(&st, 32767, 0, accum, &dx, &dy), 0);
    CHECK_EQ(dx, 28);
    CHECK_EQ(dy, 0);
    CHECK(accum[0] > 0);

    accum[0] = accum[1] = 0;
    long full = pointer_travel(&st, 32767, 0, 50, accum);
    CHECK(full >= 1439 && full <= 1441);

    accum[0] = accum[1] = 0;
    long back = pointer_travel(&st, -32768, 0, 50, accum);
    CHECK(back <= -1439 && back >= -1441);

    /* Half travel is well under half speed, which keeps the centre of the
     * stick precise. The remainders must be carried, not dropped. */
    accum[0] = accum[1] = 0;
    long half = pointer_travel(&st, 16384, 0, 50, accum);
    CHECK(half >= 365 && half <= 368);

    /* Just outside the deadzone there is still a floor, so a small push is a
     * slow crawl and not a dead stick. */
    accum[0] = accum[1] = 0;
    CHECK_EQ(pad_policy_pointer(&st, 5001, 0, accum, &dx, &dy), 0);
    CHECK_EQ(dx, 3);
    long crawl = pointer_travel(&st, 5001, 0, 49, accum);
    CHECK(crawl + 3 >= 149 && crawl + 3 <= 151);

    /* Both axes at once, each on its own remainder. */
    accum[0] = accum[1] = 0;
    CHECK_EQ(pad_policy_pointer(&st, 0, 32767, accum, &dx, &dy), 0);
    CHECK_EQ(dx, 0);
    CHECK_EQ(dy, 28);

    /* Resting again clears what was left over, so the next push starts clean. */
    accum[0] = 7173;
    CHECK_EQ(pad_policy_pointer(&st, 0, 0, accum, &dx, &dy), 0);
    CHECK_EQ(accum[0], 0);

    /* The owner's deadzone raises the pointer's. */
    st.deadzone = 20000;
    CHECK_EQ(pad_policy_pointer(&st, 15000, 0, accum, &dx, &dy), 0);
    CHECK_EQ(dx, 0);
    CHECK_EQ(pad_policy_pointer(&st, 20001, 0, accum, &dx, &dy), 0);
    CHECK_EQ(dx, 3);

    CHECK_EQ(pad_policy_pointer(NULL, 1, 1, accum, &dx, &dy), -1);
    CHECK_EQ(pad_policy_pointer(&st, 1, 1, NULL, &dx, &dy), -1);
}

static void test_dpad_becomes_one_wheel_notch_per_direction(void) {
    unsigned short code = 0;
    int value = 0;

    CHECK_EQ(pad_policy_wheel(ABS_HAT0Y, -1, &code, &value), 1);
    CHECK_EQ(code, REL_WHEEL);
    CHECK_EQ(value, 1);
    CHECK_EQ(pad_policy_wheel(ABS_HAT0Y, 1, &code, &value), 1);
    CHECK_EQ(code, REL_WHEEL);
    CHECK_EQ(value, -1);
    CHECK_EQ(pad_policy_wheel(ABS_HAT0X, 1, &code, &value), 1);
    CHECK_EQ(code, REL_HWHEEL);
    CHECK_EQ(value, 1);
    CHECK_EQ(pad_policy_wheel(ABS_HAT0X, -1, &code, &value), 1);
    CHECK_EQ(code, REL_HWHEEL);
    CHECK_EQ(value, -1);

    /* The release, and anything that is not the D-pad, scrolls nothing. */
    CHECK_EQ(pad_policy_wheel(ABS_HAT0Y, 0, &code, &value), 0);
    CHECK_EQ(pad_policy_wheel(ABS_HAT0X, 0, &code, &value), 0);
    CHECK_EQ(pad_policy_wheel(ABS_X, 1, &code, &value), 0);
    CHECK_EQ(pad_policy_wheel(ABS_RX, -1, &code, &value), 0);
    CHECK_EQ(pad_policy_wheel(ABS_HAT0Y, -1, NULL, &value), -1);
}

static void test_neutral_frame_covers_every_virtual_output(void) {
    struct input_event events[20];
    memset(events, 0x5a, sizeof events);
    CHECK_EQ(pad_policy_neutral_frame(events, 20), 20);

    for (size_t i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
        CHECK_EQ(events[i].type, EV_KEY);
        CHECK_EQ(events[i].code, buttons[i]);
        CHECK_EQ(events[i].value, 0);
        CHECK_EQ(events[i].time.tv_sec, 0);
        CHECK_EQ(events[i].time.tv_usec, 0);
    }

    const unsigned short axes[] = {
        ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y,
    };
    for (size_t i = 0; i < sizeof axes / sizeof axes[0]; i++) {
        size_t at = sizeof buttons / sizeof buttons[0] + i;
        CHECK_EQ(events[at].type, EV_ABS);
        CHECK_EQ(events[at].code, axes[i]);
        CHECK_EQ(events[at].value, 0);
    }
    CHECK_EQ(events[19].type, EV_SYN);
    CHECK_EQ(events[19].code, SYN_REPORT);
    CHECK_EQ(events[19].value, 0);

    CHECK_EQ(pad_policy_neutral_frame(NULL, 20), -1);
    CHECK_EQ(pad_policy_neutral_frame(events, 19), -1);
}

static void test_validation(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);

    st.deadzone = -1;
    CHECK_EQ(pad_policy_validate(&st), -1);
    st.deadzone = 32769;
    CHECK_EQ(pad_policy_validate(&st), -1);

    pad_policy_defaults(&st);
    st.cal_scale[0] = 0.24;
    CHECK_EQ(pad_policy_validate(&st), -1);
    st.cal_scale[0] = 4.01;
    CHECK_EQ(pad_policy_validate(&st), -1);
    st.cal_scale[0] = NAN;
    CHECK_EQ(pad_policy_validate(&st), -1);

    pad_policy_defaults(&st);
    st.cal_offset[3] = INFINITY;
    CHECK_EQ(pad_policy_validate(&st), -1);

    pad_policy_defaults(&st);
    st.rapid_fire_hz = 31;
    CHECK_EQ(pad_policy_validate(&st), -1);
    st.rapid_fire_hz = -1;
    CHECK_EQ(pad_policy_validate(&st), -1);

    pad_policy_defaults(&st);
    st.abxy_style = 2;
    CHECK_EQ(pad_policy_validate(&st), -1);
    st.abxy_style = 0;
    st.l1l2_swap = -1;
    CHECK_EQ(pad_policy_validate(&st), -1);
    st.l1l2_swap = 0;
    st.mouse_mode = 2;
    CHECK_EQ(pad_policy_validate(&st), -1);

    /* A mask can only name the eleven buttons. */
    pad_policy_defaults(&st);
    st.locked_mask = 0x7FF;
    CHECK_EQ(pad_policy_validate(&st), 0);
    st.locked_mask = 0x800;
    CHECK_EQ(pad_policy_validate(&st), -1);
    pad_policy_defaults(&st);
    st.rapid_fire_mask = 0x800;
    CHECK_EQ(pad_policy_validate(&st), -1);
    st.rapid_fire_mask = 0xFFFFFFFFu;
    CHECK_EQ(pad_policy_validate(&st), -1);

    CHECK_EQ(pad_policy_validate(NULL), -1);
}

int main(void) {
    test_defaults();
    test_default_button_mapping_is_identity();
    test_abxy_style_swaps_only_the_face_buttons();
    test_l1l2_swap_leaves_the_button_map_alone();
    test_l1l2_swap_trades_each_bumper_with_its_trigger();
    test_mouse_mode_routes_the_stick_and_two_face_buttons();
    test_button_actions_pass_unmapped_buttons_through();
    test_locked_and_unknown_buttons();
    test_axis_identity();
    test_deadzone_is_symmetric_and_limited_to_sticks();
    test_calibration_and_axis_clamping();
    test_pointer_is_a_speed_not_a_position();
    test_dpad_becomes_one_wheel_notch_per_direction();
    test_rapid_fire_schedule();
    test_neutral_frame_covers_every_virtual_output();
    test_validation();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

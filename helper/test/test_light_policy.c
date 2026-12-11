/* Lighting frame tests. Pure frame building and validation, no I/O. */
#include <stdio.h>
#include <string.h>

#include "../src/light_policy.h"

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

static void check_switch_frame(const light_state_t *st, int on) {
    unsigned char frame[64];
    memset(frame, 0xAA, sizeof frame);

    CHECK_EQ(light_policy_build(st, frame), 0);
    CHECK_EQ(frame[0], 0xB8);
    CHECK_EQ(frame[1], 0x3F);
    CHECK_EQ(frame[2], 0x01);
    CHECK_EQ(frame[3], 0xFD);
    CHECK_EQ(frame[4], on);
    CHECK_EQ(frame[5], 0x05);
    CHECK_EQ(frame[6], 0x03);
    CHECK_EQ(frame[7], 0x00);
    CHECK_EQ(frame[8], 0xFD);
    CHECK_EQ(frame[9], 0xFD);
    for (int i = 10; i <= 61; i++) CHECK_EQ(frame[i], 0x00);
    CHECK_EQ(frame[62], 0x3F);
    CHECK_EQ(frame[63], 0xB8);
}

static void test_switch_frame(void) {
    light_state_t st = {1, 3, 0xFD, 0, 0, 0};
    CHECK_EQ(light_policy_validate(&st), 0);
    check_switch_frame(&st, 1);

    st.on = 0;
    CHECK_EQ(light_policy_validate(&st), 0);
    check_switch_frame(&st, 0);
}

/* Every byte of a mode frame, not only the ones that carry the command. A
 * scratch copy that built colour or effect frames with a different header,
 * trailer, model mirroring or padding would have passed the checks that only
 * look at the model byte and the colour bytes. */
static void check_mode_frame(const light_state_t *st, int model) {
    unsigned char frame[64];
    memset(frame, 0xAA, sizeof frame);

    CHECK_EQ(light_policy_build(st, frame), 0);
    CHECK_EQ(frame[0], 0xB8);
    CHECK_EQ(frame[1], 0x3F);
    CHECK_EQ(frame[2], 0x01);
    CHECK_EQ(frame[3], model);
    CHECK_EQ(frame[8], model);
    CHECK_EQ(frame[9], model);

    for (int i = 4; i <= 7; i++) CHECK_EQ(frame[i], 0x00);
    for (int i = 10; i <= 11; i++) CHECK_EQ(frame[i], 0x00);
    for (int i = 15; i <= 61; i++) CHECK_EQ(frame[i], 0x00);

    CHECK_EQ(frame[62], 0x3F);
    CHECK_EQ(frame[63], 0xB8);
}

static void test_solid_frame_is_complete(void) {
    light_state_t st = {1, 1, 0xFE, 0x40, 0x80, 0xFF};
    unsigned char frame[64];

    check_mode_frame(&st, 0xFE);

    CHECK_EQ(light_policy_build(&st, frame), 0);
    CHECK_EQ(frame[12], 0x40);
    CHECK_EQ(frame[13], 0x80);
    CHECK_EQ(frame[14], 0xFF);
}

/* Named, unnamed and the top of the range: an effect frame carries no colour
 * and keeps the same layout whatever the id is. */
static void test_effect_frames_are_complete(void) {
    const int ids[] = {0x01, 0x03, 0x0C, 0xFF};

    for (size_t k = 0; k < sizeof ids / sizeof ids[0]; k++) {
        light_state_t st = {1, 1, ids[k], 0x40, 0x80, 0xFF};
        unsigned char frame[64];

        check_mode_frame(&st, ids[k]);

        CHECK_EQ(light_policy_build(&st, frame), 0);
        CHECK_EQ(frame[12], 0x00);
        CHECK_EQ(frame[13], 0x00);
        CHECK_EQ(frame[14], 0x00);
    }
}

static void test_solid_frame_has_no_brightness(void) {
    light_state_t st = {1, 1, 0xFE, 0x40, 0x80, 0xFF};
    unsigned char frame[64];

    CHECK_EQ(light_policy_validate(&st), 0);
    CHECK_EQ(light_policy_build(&st, frame), 0);
    CHECK_EQ(frame[3], 0xFE);
    CHECK_EQ(frame[4], 0x00);
    CHECK_EQ(frame[5], 0x00);
    CHECK_EQ(frame[6], 0x00);
    CHECK_EQ(frame[8], 0xFE);
    CHECK_EQ(frame[9], 0xFE);
    CHECK_EQ(frame[12], 0x40);
    CHECK_EQ(frame[13], 0x80);
    CHECK_EQ(frame[14], 0xFF);
}

static void test_effect_frame_has_no_colour(void) {
    light_state_t st = {1, 1, 0x09, 0x40, 0x80, 0xFF};
    unsigned char frame[64];

    CHECK_EQ(light_policy_validate(&st), 0);
    CHECK_EQ(light_policy_build(&st, frame), 0);
    CHECK_EQ(frame[3], 0x09);
    CHECK_EQ(frame[8], 0x09);
    CHECK_EQ(frame[9], 0x09);
    CHECK_EQ(frame[12], 0x00);
    CHECK_EQ(frame[13], 0x00);
    CHECK_EQ(frame[14], 0x00);
}

static void test_build_rejects_null_and_invalid_states(void) {
    light_state_t st = {1, 3, 0xFD, 0, 0, 0};
    unsigned char frame[64];

    CHECK_EQ(light_policy_build(NULL, frame), -1);
    CHECK_EQ(light_policy_build(&st, NULL), -1);

    st.brightness = 0;
    CHECK_EQ(light_policy_build(&st, frame), -1);
}

static void test_validate_rejects_out_of_range_fields(void) {
    light_state_t st = {1, 3, 0xFD, 0, 0, 0};

    CHECK_EQ(light_policy_validate(NULL), -1);

    st.brightness = 0;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.brightness = 5;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.brightness = 3;

    st.on = -1;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.on = 2;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.on = 1;

    st.model = 0;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.model = 256;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.model = 0xFD;

    st.r = -1;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.r = 256;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.r = 0;

    st.g = -1;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.g = 256;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.g = 0;

    st.b = -1;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.b = 256;
    CHECK_EQ(light_policy_validate(&st), -1);
    st.b = 0;
    CHECK_EQ(light_policy_validate(&st), 0);
}

/* The raw id field exists to find the effects this unit's UI never exposes,
 * so every byte the device accepts is an effect id except the two that are
 * commands: selecting those would not set an effect at all. */
static void test_command_bytes_are_not_effect_ids(void) {
    CHECK_EQ(light_policy_is_effect_id(0xFD), 0);
    CHECK_EQ(light_policy_is_effect_id(0xFE), 0);
    CHECK_EQ(light_policy_is_effect_id(253), 0);
    CHECK_EQ(light_policy_is_effect_id(254), 0);

    for (int m = 0x01; m <= 0xFF; m++) {
        if (m == 0xFD || m == 0xFE) continue;
        if (light_policy_is_effect_id(m) != 1) {
            printf("FAIL %s:%d  0x%02X should be an effect id\n", __FILE__, __LINE__, m);
            failures++;
        }
        checks++;
    }
}

static void test_model_names(void) {
    const int models[] = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
        0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14,
        0xFD, 0xFE,
    };
    const char *names[] = {
        "Lollipop", "Juice", "Fast Cycle", "Color Step", "Spectrum",
        "Breathe", "Ring Pulse", "Orange", "Devil", "Mint",
        "Berry Spin", "Rainbow", "Red Blink", "Green Blink", "Blue Blink",
        "Yellow Blink", "Cyan Blink", "Purple Blink", "White Blink", "Solid Pink",
        "switch", "solid",
    };

    for (size_t i = 0; i < sizeof models / sizeof models[0]; i++) {
        const char *name = NULL;
        CHECK_EQ(light_policy_model_name(models[i], &name), 0);
        CHECK(name != NULL);
        if (name) CHECK(strcmp(name, names[i]) == 0);
    }

    /* Bytes outside the 20 firmware effects (0x01..0x14) and two commands
     * (0xFD, 0xFE) have no name, and *out is left alone for all of them. */
    const char *name = "untouched";
    const int unknown[] = {0x00, 0x15, 0x2A, 0x7B, 0xFC, 0xFF};
    for (size_t i = 0; i < sizeof unknown / sizeof unknown[0]; i++) {
        CHECK_EQ(light_policy_model_name(unknown[i], &name), -1);
        CHECK(strcmp(name, "untouched") == 0);
    }
    CHECK_EQ(light_policy_model_name(0x09, NULL), -1);
}

static void test_sequence_switch_mode_is_one_frame(void) {
    /* Nothing to follow the switch frame with: the state is the switch. */
    light_state_t st = {1, 3, 0xFD, 0, 0, 0};
    unsigned char frames[2][64];
    memset(frames, 0xAA, sizeof frames);

    CHECK_EQ(light_policy_build_sequence(&st, frames), 1);

    unsigned char want[64];
    CHECK_EQ(light_policy_build(&st, want), 0);
    CHECK(memcmp(frames[0], want, sizeof want) == 0);
    CHECK_EQ(frames[0][3], 0xFD);
    CHECK_EQ(frames[0][4], 1);
    CHECK_EQ(frames[0][6], 3);
}

/* Lights off must send the switch frame whatever mode is selected. A colour
 * or effect frame carries no off bit, and sending one could light the lights
 * up again. */
static void test_sequence_off_never_sends_the_mode_frame(void) {
    const light_state_t states[] = {
        {0, 2, 0xFE, 64, 128, 255}, /* off, a colour selected */
        {0, 4, 0x09, 0, 0, 0},      /* off, an effect selected */
    };

    for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
        unsigned char frames[2][64];
        memset(frames, 0xAA, sizeof frames);

        CHECK_EQ(light_policy_build_sequence(&states[i], frames), 1);
        CHECK_EQ(frames[0][0], 0xB8);
        CHECK_EQ(frames[0][3], 0xFD);
        CHECK_EQ(frames[0][4], 0);
        CHECK_EQ(frames[0][6], states[i].brightness);
        /* No colour rides along in a switch frame. */
        CHECK_EQ(frames[0][12], 0);
        CHECK_EQ(frames[0][13], 0);
        CHECK_EQ(frames[0][14], 0);
    }
}

/* Only the switch frame carries the on bit and the brightness, so it goes
 * first; the colour or the effect is sent after it, which is the only frame
 * that carries that. */
static void test_sequence_on_sends_the_switch_frame_then_the_mode_frame(void) {
    const light_state_t states[] = {
        {1, 2, 0xFE, 64, 128, 255}, /* a colour */
        {1, 4, 0x09, 0, 0, 0},      /* a known effect */
        {1, 1, 0x7B, 9, 9, 9},      /* an id nothing names, still sent as given */
    };

    for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
        unsigned char frames[2][64];
        memset(frames, 0xAA, sizeof frames);

        CHECK_EQ(light_policy_build_sequence(&states[i], frames), 2);

        /* Frame 0 is the switch: the same state with its command byte set. */
        light_state_t sw = states[i];
        sw.model = 0xFD;
        unsigned char want_switch[64];
        CHECK_EQ(light_policy_build(&sw, want_switch), 0);
        CHECK(memcmp(frames[0], want_switch, sizeof want_switch) == 0);
        CHECK_EQ(frames[0][4], 1);
        CHECK_EQ(frames[0][6], states[i].brightness);

        /* Frame 1 is exactly the state's own frame. */
        unsigned char want_mode[64];
        CHECK_EQ(light_policy_build(&states[i], want_mode), 0);
        CHECK(memcmp(frames[1], want_mode, sizeof want_mode) == 0);
        CHECK_EQ(frames[1][3], states[i].model);
    }
}

static void test_sequence_rejects_null_and_invalid_states(void) {
    light_state_t st = {1, 3, 0xFE, 64, 128, 255};
    unsigned char frames[2][64];

    CHECK_EQ(light_policy_build_sequence(NULL, frames), -1);
    CHECK_EQ(light_policy_build_sequence(&st, NULL), -1);

    st.brightness = 9;
    CHECK_EQ(light_policy_build_sequence(&st, frames), -1);
}

static void test_parse_int_accepts_whole_decimal_numbers(void) {
    int out = -999;
    CHECK_EQ(light_policy_parse_int("0", &out), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(light_policy_parse_int("1", &out), 0);
    CHECK_EQ(out, 1);
    CHECK_EQ(light_policy_parse_int("4", &out), 0);
    CHECK_EQ(out, 4);
    CHECK_EQ(light_policy_parse_int("253", &out), 0);
    CHECK_EQ(out, 253);
    CHECK_EQ(light_policy_parse_int("255", &out), 0);
    CHECK_EQ(out, 255);

    /* Out of range for every field, but a number. The parse reports it as
     * it is and light_policy_validate refuses it, so every bad value gets
     * the one answer rather than being clamped into something valid. */
    CHECK_EQ(light_policy_parse_int("256", &out), 0);
    CHECK_EQ(out, 256);
    CHECK_EQ(light_policy_parse_int("-1", &out), 0);
    CHECK_EQ(out, -1);
}

static void test_parse_int_rejects_what_is_not_a_number(void) {
    const char *bad[] = {"", "abc", "1x", " 1", "1 ", "0x40", "1,2"};

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int out = 42;
        CHECK_EQ(light_policy_parse_int(bad[i], &out), -1);
        CHECK_EQ(out, 42); /* untouched */
    }
}

static void test_parse_int_refuses_values_that_do_not_fit_an_int(void) {
    /* 4294967297 truncates to 1 in an int, so a parser that casts before
     * validating turns a nonsense effect id into effect 1. */
    const char *bad[] = {"4294967297", "-4294967295", "99999999999999999999"};

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int out = 42;
        CHECK_EQ(light_policy_parse_int(bad[i], &out), -1);
        CHECK_EQ(out, 42); /* untouched */
    }
}

static void test_parse_int_rejects_null(void) {
    int out = 0;
    CHECK_EQ(light_policy_parse_int(NULL, &out), -1);
    CHECK_EQ(light_policy_parse_int("1", NULL), -1);
}

static void test_parse_color_accepts_three_channels(void) {
    int rgb[3] = {-1, -1, -1};
    CHECK_EQ(light_policy_parse_color("64,128,255", rgb), 0);
    CHECK_EQ(rgb[0], 64);
    CHECK_EQ(rgb[1], 128);
    CHECK_EQ(rgb[2], 255);

    CHECK_EQ(light_policy_parse_color("0,0,0", rgb), 0);
    CHECK_EQ(rgb[0], 0);
    CHECK_EQ(rgb[1], 0);
    CHECK_EQ(rgb[2], 0);
}

static void test_parse_color_rejects_everything_else(void) {
    const char *bad[] = {
        "",
        "64",           /* one channel */
        "64,128",       /* two channels */
        "64,128,255,1", /* four channels */
        ",64,128,255",
        "64,,128",
        "64,128,",
        "64, 128, 255", /* spaces are field separators in the line protocol */
        "64,128,0x1F",
        "64,128,ff",
        "4294967297,0,0",
        "64,128,-99999999999999999999",
    };

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int rgb[3] = {7, 8, 9};
        CHECK_EQ(light_policy_parse_color(bad[i], rgb), -1);
        /* Nothing is written when any channel fails. */
        CHECK_EQ(rgb[0], 7);
        CHECK_EQ(rgb[1], 8);
        CHECK_EQ(rgb[2], 9);
    }
}

static void test_parse_color_rejects_null(void) {
    int rgb[3] = {0, 0, 0};
    CHECK_EQ(light_policy_parse_color(NULL, rgb), -1);
    CHECK_EQ(light_policy_parse_color("1,2,3", NULL), -1);
}

int main(void) {
    test_switch_frame();
    test_solid_frame_is_complete();
    test_effect_frames_are_complete();
    test_solid_frame_has_no_brightness();
    test_effect_frame_has_no_colour();
    test_build_rejects_null_and_invalid_states();
    test_validate_rejects_out_of_range_fields();
    test_command_bytes_are_not_effect_ids();
    test_model_names();
    test_sequence_switch_mode_is_one_frame();
    test_sequence_off_never_sends_the_mode_frame();
    test_sequence_on_sends_the_switch_frame_then_the_mode_frame();
    test_sequence_rejects_null_and_invalid_states();
    test_parse_int_accepts_whole_decimal_numbers();
    test_parse_int_rejects_what_is_not_a_number();
    test_parse_int_refuses_values_that_do_not_fit_an_int();
    test_parse_int_rejects_null();
    test_parse_color_accepts_three_channels();
    test_parse_color_rejects_everything_else();
    test_parse_color_rejects_null();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

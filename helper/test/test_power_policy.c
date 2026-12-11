/* Power policy tests. Pure validation and permission, no I/O. */
#include <stdio.h>

#include "../src/power_policy.h"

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

static void test_capacity_accepts_the_valid_range(void) {
    int out = -999;
    CHECK_EQ(power_policy_clamp_capacity(1, &out), 0);
    CHECK_EQ(out, 1);
    CHECK_EQ(power_policy_clamp_capacity(50, &out), 0);
    CHECK_EQ(out, 50);
    CHECK_EQ(power_policy_clamp_capacity(100, &out), 0);
    CHECK_EQ(out, 100);
}

static void test_capacity_clamps_above_the_maximum(void) {
    /* The driver clamps these itself, but the helper clamps first so nothing
     * outside the range ever reaches the node. */
    int out = -999;
    CHECK_EQ(power_policy_clamp_capacity(101, &out), 0);
    CHECK_EQ(out, 100);
    CHECK_EQ(power_policy_clamp_capacity(120, &out), 0);
    CHECK_EQ(out, 100);
    CHECK_EQ(power_policy_clamp_capacity(255, &out), 0);
    CHECK_EQ(out, 100);
}

static void test_capacity_rejects_below_the_minimum(void) {
    /* The driver rejects 0 outright and the previous value stands, so a
     * request below the minimum cannot be honoured at all. */
    int out = 42;
    CHECK_EQ(power_policy_clamp_capacity(0, &out), -1);
    CHECK_EQ(out, 42); /* untouched */

    out = 42;
    CHECK_EQ(power_policy_clamp_capacity(-5, &out), -1);
    CHECK_EQ(out, 42);
}

static void test_capacity_rejects_null(void) {
    CHECK_EQ(power_policy_clamp_capacity(50, NULL), -1);
}

static void test_bypass_accepts_the_valid_range(void) {
    int out = -999;
    CHECK_EQ(power_policy_clamp_bypass(0, &out), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(power_policy_clamp_bypass(1, &out), 0);
    CHECK_EQ(out, 1);
}

static void test_bypass_clamps_either_side(void) {
    int out = -999;
    CHECK_EQ(power_policy_clamp_bypass(2, &out), 0);
    CHECK_EQ(out, 1);
    CHECK_EQ(power_policy_clamp_bypass(255, &out), 0);
    CHECK_EQ(out, 1);
    CHECK_EQ(power_policy_clamp_bypass(-1, &out), 0);
    CHECK_EQ(out, 0);
}

static void test_bypass_rejects_null(void) {
    CHECK_EQ(power_policy_clamp_bypass(1, NULL), -1);
}

static void test_bypass_allowed_tracks_the_charger(void) {
    CHECK_EQ(power_policy_bypass_allowed(1), 1);
    CHECK_EQ(power_policy_bypass_allowed(0), 0);
}

static void test_parse_bypass_accepts_what_the_driver_takes(void) {
    int out = -999;
    CHECK_EQ(power_policy_parse_bypass("0", &out), 0);
    CHECK_EQ(out, 0);
    CHECK_EQ(power_policy_parse_bypass("1", &out), 0);
    CHECK_EQ(out, 1);

    /* Out of range but representable: clamped, as the driver would. */
    out = -999;
    CHECK_EQ(power_policy_parse_bypass("7", &out), 0);
    CHECK_EQ(out, 1);
}

static void test_parse_bypass_rejects_text_that_is_not_a_number(void) {
    int out = 42;
    CHECK_EQ(power_policy_parse_bypass("", &out), -1);
    CHECK_EQ(power_policy_parse_bypass("abc", &out), -1);
    CHECK_EQ(power_policy_parse_bypass("1x", &out), -1);
    CHECK_EQ(power_policy_parse_bypass(" 1", &out), -1);
    CHECK_EQ(out, 42); /* untouched */
}

static void test_parse_bypass_refuses_values_that_do_not_fit_an_int(void) {
    /* 4294967297 and -4294967295 both truncate to 1 in an int, so a parser
     * that casts before validating turns a nonsense request into "bypass on".
     * These have to be refused, not silently honoured. */
    int out = 42;
    CHECK_EQ(power_policy_parse_bypass("4294967297", &out), -1);
    CHECK_EQ(out, 42);
    CHECK_EQ(power_policy_parse_bypass("-4294967295", &out), -1);
    CHECK_EQ(out, 42);
    CHECK_EQ(power_policy_parse_bypass("99999999999999999999", &out), -1);
    CHECK_EQ(out, 42);
}

static void test_parse_capacity_accepts_and_clamps(void) {
    int out = -999;
    CHECK_EQ(power_policy_parse_capacity("80", &out), 0);
    CHECK_EQ(out, 80);
    CHECK_EQ(power_policy_parse_capacity("1", &out), 0);
    CHECK_EQ(out, 1);

    /* The driver clamps above the maximum itself. */
    out = -999;
    CHECK_EQ(power_policy_parse_capacity("250", &out), 0);
    CHECK_EQ(out, 100);
}

static void test_parse_capacity_rejects_what_the_driver_rejects(void) {
    int out = 42;
    CHECK_EQ(power_policy_parse_capacity("0", &out), -1);
    CHECK_EQ(out, 42);
    CHECK_EQ(power_policy_parse_capacity("-5", &out), -1);
    CHECK_EQ(out, 42);
    CHECK_EQ(power_policy_parse_capacity("", &out), -1);
    CHECK_EQ(power_policy_parse_capacity("80abc", &out), -1);
    CHECK_EQ(out, 42);
}

static void test_parse_capacity_refuses_values_that_do_not_fit_an_int(void) {
    int out = 42;
    CHECK_EQ(power_policy_parse_capacity("4294967297", &out), -1);
    CHECK_EQ(out, 42);
    CHECK_EQ(power_policy_parse_capacity("-4294967295", &out), -1);
    CHECK_EQ(out, 42);
}

static void test_parse_rejects_null(void) {
    int out = 0;
    CHECK_EQ(power_policy_parse_bypass(NULL, &out), -1);
    CHECK_EQ(power_policy_parse_capacity(NULL, &out), -1);
    CHECK_EQ(power_policy_parse_bypass("1", NULL), -1);
    CHECK_EQ(power_policy_parse_capacity("50", NULL), -1);
}

static void test_watch_leaves_bypass_alone_while_a_charger_is_online(void) {
    CHECK_EQ(power_policy_watch(1, 1, 1, 1), POWER_WATCH_KEEP);
    CHECK_EQ(power_policy_watch(1, 1, 1, 0), POWER_WATCH_KEEP);
    /* Bypass state unreadable but the charger is online: nothing to fear. */
    CHECK_EQ(power_policy_watch(1, 1, 0, 0), POWER_WATCH_KEEP);
}

static void test_watch_turns_bypass_off_when_the_charger_goes_away(void) {
    CHECK_EQ(power_policy_watch(1, 0, 1, 1), POWER_WATCH_TURN_OFF);
    /* Bypass already off: nothing to write. */
    CHECK_EQ(power_policy_watch(1, 0, 1, 0), POWER_WATCH_KEEP);
}

static void test_watch_turns_bypass_off_when_the_charger_state_is_unknown(void) {
    /* An unreadable charger is treated as offline. Keeping the last known
     * value would hold bypass on through the one condition that matters. */
    CHECK_EQ(power_policy_watch(0, 0, 1, 1), POWER_WATCH_TURN_OFF);
}

static void test_watch_turns_bypass_off_when_bypass_itself_cannot_be_read(void) {
    /* Doubt resolves towards off. Writing 0 is always safe; leaving a node we
     * could not read alone is not. */
    CHECK_EQ(power_policy_watch(1, 0, 0, 0), POWER_WATCH_TURN_OFF);
    CHECK_EQ(power_policy_watch(0, 0, 0, 0), POWER_WATCH_TURN_OFF);
}

int main(void) {
    test_capacity_accepts_the_valid_range();
    test_capacity_clamps_above_the_maximum();
    test_capacity_rejects_below_the_minimum();
    test_capacity_rejects_null();
    test_bypass_accepts_the_valid_range();
    test_bypass_clamps_either_side();
    test_bypass_rejects_null();
    test_bypass_allowed_tracks_the_charger();
    test_parse_bypass_accepts_what_the_driver_takes();
    test_parse_bypass_rejects_text_that_is_not_a_number();
    test_parse_bypass_refuses_values_that_do_not_fit_an_int();
    test_parse_capacity_accepts_and_clamps();
    test_parse_capacity_rejects_what_the_driver_rejects();
    test_parse_capacity_refuses_values_that_do_not_fit_an_int();
    test_parse_rejects_null();
    test_watch_leaves_bypass_alone_while_a_charger_is_online();
    test_watch_turns_bypass_off_when_the_charger_goes_away();
    test_watch_turns_bypass_off_when_the_charger_state_is_unknown();
    test_watch_turns_bypass_off_when_bypass_itself_cannot_be_read();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

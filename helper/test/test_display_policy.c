/* Display-state argument policy tests. Pure validation, no I/O. */
#include <stdio.h>
#include <string.h>

#include "../src/display_policy.h"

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

static void test_parse_accepts_the_four_states(void) {
    for (int want = 0; want <= 3; want++) {
        char arg[2] = {(char)('0' + want), '\0'};
        int state = -999;
        int is_reset = -999;
        CHECK_EQ(display_policy_parse(arg, &state, &is_reset), 0);
        CHECK_EQ(state, want);
        CHECK_EQ(is_reset, 0);
    }
}

static void test_parse_accepts_reset(void) {
    int state = 42;
    int is_reset = 0;
    CHECK_EQ(display_policy_parse("reset", &state, &is_reset), 0);
    CHECK_EQ(state, -1);
    CHECK_EQ(is_reset, 1);
}

static void test_parse_rejects_everything_else(void) {
    const char *bad[] = {
        "", "4", "-1", "1.0", "01", "0x2", "2 ", "RESET", "resetting",
        "999999999999999999999999999999999999999999999999999999999999",
    };

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int state = 42;
        int is_reset = 42;
        CHECK_EQ(display_policy_parse(bad[i], &state, &is_reset), -1);
        CHECK_EQ(state, 42);
        CHECK_EQ(is_reset, 42);
    }
}

static void test_parse_rejects_null_without_touching_outputs(void) {
    int state = 42;
    int is_reset = 42;
    CHECK_EQ(display_policy_parse(NULL, &state, &is_reset), -1);
    CHECK_EQ(state, 42);
    CHECK_EQ(is_reset, 42);

    CHECK_EQ(display_policy_parse("2", NULL, &is_reset), -1);
    CHECK_EQ(is_reset, 42);
    CHECK_EQ(display_policy_parse("2", &state, NULL), -1);
    CHECK_EQ(state, 42);
}

static void test_names_match_the_platform_states(void) {
    const char *names[] = {
        "PRIMARY_MODE", "SECONDARY_MODE", "PRIMARY_ONLY", "SECONDARY_ONLY",
    };

    for (int state = 0; state <= 3; state++) {
        const char *name = NULL;
        CHECK_EQ(display_policy_name(state, &name), 0);
        CHECK(name != NULL);
        if (name) CHECK(strcmp(name, names[state]) == 0);
    }
}

static void test_name_rejects_unknown_states_and_null(void) {
    const char *name = "untouched";
    CHECK_EQ(display_policy_name(-1, &name), -1);
    CHECK(name != NULL && strcmp(name, "untouched") == 0);
    CHECK_EQ(display_policy_name(4, &name), -1);
    CHECK(name != NULL && strcmp(name, "untouched") == 0);
    CHECK_EQ(display_policy_name(0, NULL), -1);
}

static void test_focus_accepts_displays_zero_and_one(void) {
    int id = -1;
    CHECK_EQ(display_policy_parse_focus("0", &id), 0);
    CHECK_EQ(id, 0);
    CHECK_EQ(display_policy_parse_focus("1", &id), 0);
    CHECK_EQ(id, 1);
}

static void test_focus_rejects_everything_else(void) {
    const char *bad[] = {"", "2", "-1", "00", "01", "0 ", "1\n", "main"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int id = 42;
        CHECK_EQ(display_policy_parse_focus(bad[i], &id), -1);
        CHECK_EQ(id, 42);
    }
    int id = 42;
    CHECK_EQ(display_policy_parse_focus(NULL, &id), -1);
    CHECK_EQ(id, 42);
    CHECK_EQ(display_policy_parse_focus("0", NULL), -1);
}

int main(void) {
    test_parse_accepts_the_four_states();
    test_parse_accepts_reset();
    test_parse_rejects_everything_else();
    test_parse_rejects_null_without_touching_outputs();
    test_names_match_the_platform_states();
    test_name_rejects_unknown_states_and_null();
    test_focus_accepts_displays_zero_and_one();
    test_focus_rejects_everything_else();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

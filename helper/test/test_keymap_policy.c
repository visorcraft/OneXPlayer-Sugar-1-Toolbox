#include <linux/input.h>
#include <stdio.h>
#include <string.h>

#include "../src/keymap_policy.h"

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

static void test_defaults(void) {
    keymap_table_t table;
    memset(&table, 0x5a, sizeof table);
    keymap_policy_defaults(&table);
    for (int i = 0; i < 11; i++) CHECK_EQ(table.entry[i].kind, KEYMAP_NONE);
    CHECK_EQ(keymap_validate(&table), 0);
    keymap_policy_defaults(NULL);
}

static void test_parse_valid_actions(void) {
    keymap_action_t action;

    CHECK_EQ(keymap_parse_action("none", &action), 0);
    CHECK_EQ(action.kind, KEYMAP_NONE);

    CHECK_EQ(keymap_parse_action("button:305", &action), 0);
    CHECK_EQ(action.kind, KEYMAP_BUTTON);
    CHECK_EQ(action.code, 305);

    CHECK_EQ(keymap_parse_action("key:28", &action), 0);
    CHECK_EQ(action.kind, KEYMAP_KEY);
    CHECK_EQ(action.code, 28);

    CHECK_EQ(keymap_parse_action("touch:1:540:620", &action), 0);
    CHECK_EQ(action.kind, KEYMAP_TOUCH);
    CHECK_EQ(action.panel, 1);
    CHECK_EQ(action.x, 540);
    CHECK_EQ(action.y, 620);
}

static void test_parse_rejects_bad_actions_without_touching_output(void) {
    const char *bad[] = {
        "", "button", "button:", "button:abc", "button:0", "key:0",
        "key:116", "key:142", "key:143",
        "touch:2:0:0", "touch:1:1081:0", "touch:0:0:2161",
        "touch:1:540", "touch:1:540:620:9", "TOUCH:1:0:0",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        keymap_action_t action;
        keymap_action_t before;
        memset(&action, 0x5a, sizeof action);
        before = action;
        CHECK_EQ(keymap_parse_action(bad[i], &action), -1);
        CHECK_EQ(memcmp(&action, &before, sizeof action), 0);
    }

    keymap_action_t action;
    memset(&action, 0x5a, sizeof action);
    keymap_action_t before = action;
    CHECK_EQ(keymap_parse_action(NULL, &action), -1);
    CHECK_EQ(memcmp(&action, &before, sizeof action), 0);
    CHECK_EQ(keymap_parse_action("none", NULL), -1);
}

static void test_format_round_trips_every_kind(void) {
    const char *forms[] = {"none", "button:305", "key:28", "touch:1:540:620"};
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        keymap_action_t action;
        char buf[64];
        CHECK_EQ(keymap_parse_action(forms[i], &action), 0);
        CHECK_EQ(keymap_format_action(&action, buf, sizeof buf), 0);
        CHECK(strcmp(buf, forms[i]) == 0);
    }

    keymap_action_t action = {KEYMAP_TOUCH, 0, 1, 540, 620};
    char tiny[4];
    CHECK_EQ(keymap_format_action(&action, NULL, 64), -1);
    CHECK_EQ(keymap_format_action(&action, tiny, 0), -1);
    CHECK_EQ(keymap_format_action(&action, tiny, sizeof tiny), -1);
    CHECK_EQ(keymap_format_action(NULL, tiny, sizeof tiny), -1);
}

static void test_validation(void) {
    keymap_table_t table;
    keymap_policy_defaults(&table);
    CHECK_EQ(keymap_parse_action("button:305", &table.entry[0]), 0);
    CHECK_EQ(keymap_parse_action("key:28", &table.entry[1]), 0);
    CHECK_EQ(keymap_parse_action("touch:0:100:200", &table.entry[2]), 0);
    CHECK_EQ(keymap_parse_action("touch:1:1080:1240", &table.entry[3]), 0);
    CHECK_EQ(keymap_validate(&table), 0);

    table.entry[4].kind = KEYMAP_TOUCH;
    table.entry[4].panel = 0;
    table.entry[4].x = 1081;
    table.entry[4].y = 0;
    CHECK_EQ(keymap_validate(&table), -1);
    CHECK_EQ(keymap_validate(NULL), -1);
}

static void check_event(const struct input_event *event, int type, int code, int value) {
    CHECK_EQ(event->type, type);
    CHECK_EQ(event->code, code);
    CHECK_EQ(event->value, value);
    CHECK_EQ(event->time.tv_sec, 0);
    CHECK_EQ(event->time.tv_usec, 0);
}

static void test_touch_down_sequence(void) {
    keymap_action_t action;
    CHECK_EQ(keymap_parse_action("touch:1:540:620", &action), 0);
    struct input_event events[7];
    int count = -1;
    CHECK_EQ(keymap_touch_down(&action, 2, events, 7, &count), 0);
    CHECK_EQ(count, 7);
    check_event(&events[0], EV_ABS, ABS_MT_SLOT, 2);
    CHECK_EQ(events[1].type, EV_ABS);
    CHECK_EQ(events[1].code, ABS_MT_TRACKING_ID);
    CHECK(events[1].value != 0);
    check_event(&events[2], EV_ABS, ABS_MT_POSITION_X, 540);
    check_event(&events[3], EV_ABS, ABS_MT_POSITION_Y, 620);
    CHECK_EQ(events[4].type, EV_ABS);
    CHECK_EQ(events[4].code, ABS_MT_PRESSURE);
    CHECK(events[4].value != 0);
    check_event(&events[5], EV_KEY, BTN_TOUCH, 1);
    check_event(&events[6], EV_SYN, SYN_REPORT, 0);
}

static void test_touch_up_sequence(void) {
    struct input_event events[4];
    int count = -1;
    CHECK_EQ(keymap_touch_up(2, events, 4, &count), 0);
    CHECK_EQ(count, 4);
    check_event(&events[0], EV_ABS, ABS_MT_SLOT, 2);
    check_event(&events[1], EV_ABS, ABS_MT_TRACKING_ID, -1);
    check_event(&events[2], EV_KEY, BTN_TOUCH, 0);
    check_event(&events[3], EV_SYN, SYN_REPORT, 0);
}

static void test_touch_rejects_bad_arguments(void) {
    keymap_action_t action;
    CHECK_EQ(keymap_parse_action("touch:1:540:620", &action), 0);
    struct input_event events[7];
    int count = 0;

    CHECK_EQ(keymap_touch_down(&action, 0, NULL, 7, &count), -1);
    CHECK_EQ(keymap_touch_down(&action, 0, events, 0, &count), -1);
    CHECK_EQ(keymap_touch_down(&action, 0, events, 6, &count), -1);
    CHECK_EQ(keymap_touch_down(&action, -1, events, 7, &count), -1);
    CHECK_EQ(keymap_touch_down(&action, 10, events, 7, &count), -1);
    CHECK_EQ(keymap_touch_down(NULL, 0, events, 7, &count), -1);
    CHECK_EQ(keymap_touch_down(&action, 0, events, 7, NULL), -1);

    CHECK_EQ(keymap_touch_up(0, NULL, 4, &count), -1);
    CHECK_EQ(keymap_touch_up(0, events, 0, &count), -1);
    CHECK_EQ(keymap_touch_up(0, events, 3, &count), -1);
    CHECK_EQ(keymap_touch_up(-1, events, 4, &count), -1);
    CHECK_EQ(keymap_touch_up(10, events, 4, &count), -1);
    CHECK_EQ(keymap_touch_up(0, events, 4, NULL), -1);
}

static void test_tracking_ids_are_distinct(void) {
    keymap_action_t action;
    CHECK_EQ(keymap_parse_action("touch:1:540:620", &action), 0);
    struct input_event first[7];
    struct input_event second[7];
    int first_count = 0;
    int second_count = 0;
    CHECK_EQ(keymap_touch_down(&action, 1, first, 7, &first_count), 0);
    CHECK_EQ(keymap_touch_down(&action, 2, second, 7, &second_count), 0);
    CHECK(first[1].value != second[1].value);
}

static void test_tracking_ids_stay_within_declared_range(void) {
    keymap_action_t action;
    CHECK_EQ(keymap_parse_action("touch:1:540:620", &action), 0);
    int ids[12];
    for (int i = 0; i < 12; i++) {
        struct input_event events[7];
        int count = 0;
        CHECK_EQ(keymap_touch_down(&action, 1, events, 7, &count), 0);
        ids[i] = events[1].value;
        CHECK(ids[i] >= 1 && ids[i] <= 10);
    }
    CHECK_EQ(ids[10], ids[0]);
    CHECK_EQ(ids[11], ids[1]);
}

int main(void) {
    test_defaults();
    test_parse_valid_actions();
    test_parse_rejects_bad_actions_without_touching_output();
    test_format_round_trips_every_kind();
    test_validation();
    test_touch_down_sequence();
    test_touch_up_sequence();
    test_touch_rejects_bad_arguments();
    test_tracking_ids_are_distinct();
    test_tracking_ids_stay_within_declared_range();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

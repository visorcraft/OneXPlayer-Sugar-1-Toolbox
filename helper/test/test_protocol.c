/* Line protocol tests. Pure parsing and formatting, no sockets. */
#include <stdio.h>
#include <string.h>

#include "../src/fan_policy.h"
#include "../src/protocol.h"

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

static void test_parse_simple(void) {
    proto_req_t r;
    memset(&r, 0, sizeof r);

    CHECK_EQ(proto_parse("abc123 status", &r), 0);
    CHECK(strcmp(r.token, "abc123") == 0);
    CHECK(strcmp(r.cmd, "status") == 0);
    CHECK(strcmp(r.arg, "") == 0);
}

static void test_parse_with_argument(void) {
    proto_req_t r;
    memset(&r, 0, sizeof r);

    CHECK_EQ(proto_parse("abc123 set-mode manual", &r), 0);
    CHECK(strcmp(r.token, "abc123") == 0);
    CHECK(strcmp(r.cmd, "set-mode") == 0);
    CHECK(strcmp(r.arg, "manual") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-manual 42", &r), 0);
    CHECK(strcmp(r.cmd, "set-manual") == 0);
    CHECK(strcmp(r.arg, "42") == 0);
}

static void test_parse_rejects_malformed(void) {
    proto_req_t r;

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("", &r), -1);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123", &r), -1);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-mode manual extra", &r), -1);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse(" status", &r), -1);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 ", &r), -1);
}

static void test_parse_rejects_overlong_line(void) {
    char line[PROTO_MAX_LINE + 64];
    memset(line, 'a', sizeof line);
    line[sizeof line - 1] = '\0';

    proto_req_t r;
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse(line, &r), -1);
}

static void test_parse_overlay_command(void) {
    proto_req_t r;
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 grant-overlay com.visorcraft.sugar1toolbox", &r), 0);
    CHECK(strcmp(r.cmd, "grant-overlay") == 0);
    CHECK(strcmp(r.arg, "com.visorcraft.sugar1toolbox") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 grant-overlay", &r), -1);
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 grant-overlay ", &r), -1);
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 grant-overlay com.visorcraft.sugar1toolbox extra", &r), -1);
}

static void test_valid_package_accepts_dot_separated_segments(void) {
    CHECK_EQ(proto_valid_package("com.visorcraft.sugar1toolbox"), 0);
    CHECK_EQ(proto_valid_package("a"), 0);
    CHECK_EQ(proto_valid_package("a.b_C9.Z_0"), 0);

    char longest[256];
    memset(longest, 'a', sizeof longest - 1);
    longest[sizeof longest - 1] = '\0';
    CHECK_EQ(proto_valid_package(longest), 0);
}

static void test_valid_package_rejects_malformed_names(void) {
    const char *bad[] = {"", ".a", "a.", "a..b", "1a", "a-b", "a/b", "a b", "a.1b"};
    CHECK_EQ(proto_valid_package(NULL), -1);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(proto_valid_package(bad[i]), -1);
    }

    char too_long[257];
    memset(too_long, 'a', sizeof too_long - 1);
    too_long[sizeof too_long - 1] = '\0';
    CHECK_EQ(proto_valid_package(too_long), -1);
}

static void test_valid_component_accepts_package_and_activity(void) {
    char package[PROTO_MAX_PACKAGE];

    CHECK_EQ(proto_valid_component("com.visorcraft.fusionspike/com.visorcraft.fusionspike.TouchActivity",
                                   package, sizeof package), 0);
    CHECK(strcmp(package, "com.visorcraft.fusionspike") == 0);

    /* An inner class is a real activity name. */
    CHECK_EQ(proto_valid_component("com.foo/com.foo.Bar$Inner", package, sizeof package), 0);
    CHECK(strcmp(package, "com.foo") == 0);

    CHECK_EQ(proto_valid_component("a/B", package, sizeof package), 0);
    CHECK(strcmp(package, "a") == 0);
}

static void test_valid_component_rejects_malformed_names(void) {
    const char *bad[] = {"",      "/",       "com.foo/",   "com.foo/a.b/c",
                         "/com.foo.TouchActivity", "com.foo/.Touch",
                         "com.foo/Touch.",          "com.foo/1Touch",
                         "com.foo/Touch Activity",  "1com.foo/Touch",
                         "com-foo/Touch",           "com.foo//Touch"};
    char package[PROTO_MAX_PACKAGE];

    CHECK_EQ(proto_valid_component(NULL, package, sizeof package), -1);
    CHECK_EQ(proto_valid_component("com.foo/Touch", NULL, 0), -1);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_EQ(proto_valid_component(bad[i], package, sizeof package), -1);
    }

    /* A package that does not fit the caller's buffer is refused rather than
     * truncated. */
    char tiny[4];
    CHECK_EQ(proto_valid_component("com.visorcraft.fusionspike/Touch", tiny, sizeof tiny), -1);
}

static void test_parse_rejects_overlong_token(void) {
    char line[256];
    char token[PROTO_TOKEN_LEN + 10];
    memset(token, 't', sizeof token);
    token[sizeof token - 1] = '\0';
    snprintf(line, sizeof line, "%s status", token);

    proto_req_t r;
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse(line, &r), -1);
}

static void test_token_ok(void) {
    proto_req_t r;
    memset(&r, 0, sizeof r);
    proto_parse("abc123 status", &r);

    CHECK_EQ(proto_token_ok(&r, "abc123"), 1);
    CHECK_EQ(proto_token_ok(&r, "abc124"), 0);
    /* A prefix of the real token must not pass. */
    CHECK_EQ(proto_token_ok(&r, "abc12"), 0);
    /* Neither must a longer string that starts with it. */
    CHECK_EQ(proto_token_ok(&r, "abc1234"), 0);
    CHECK_EQ(proto_token_ok(&r, ""), 0);
}

static void test_token_ok_null_safe(void) {
    proto_req_t r;
    memset(&r, 0, sizeof r);
    proto_parse("abc123 status", &r);

    CHECK_EQ(proto_token_ok(&r, NULL), 0);
    CHECK_EQ(proto_token_ok(NULL, "abc123"), 0);
}

static void test_format_status(void) {
    proto_status_t st;
    memset(&st, 0, sizeof st);
    st.mode = FAN_MODE_AUTO;
    st.hottest_mc = 45600;
    st.duty = 35;
    st.rpm = 2200;
    st.floor = 35;
    st.manual_duty = 20;

    char buf[512];
    int n = proto_format_status(buf, sizeof buf, &st);
    CHECK(n > 0);
    CHECK(strcmp(buf, "status mode=auto hottest=45600 duty=35 rpm=2200 floor=35 manual=20") == 0);
}

static void test_format_status_every_mode(void) {
    const fan_mode_t modes[4] = {FAN_MODE_AUTO, FAN_MODE_QUIET, FAN_MODE_QUICK, FAN_MODE_MANUAL};
    const char *names[4] = {"auto", "quiet", "quick", "manual"};

    for (int i = 0; i < 4; i++) {
        proto_status_t st;
        memset(&st, 0, sizeof st);
        st.mode = modes[i];

        char buf[512];
        int n = proto_format_status(buf, sizeof buf, &st);
        CHECK(n > 0);

        char want[64];
        snprintf(want, sizeof want, "status mode=%s", names[i]);
        CHECK(strncmp(buf, want, strlen(want)) == 0);
    }
}

static void test_format_status_refuses_to_truncate(void) {
    proto_status_t st;
    memset(&st, 0, sizeof st);
    st.mode = FAN_MODE_AUTO;
    st.hottest_mc = 45600;

    char buf[8];
    CHECK_EQ(proto_format_status(buf, sizeof buf, &st), -1);
}

static void test_format_power(void) {
    proto_power_t pw;
    memset(&pw, 0, sizeof pw);
    pw.bypass = 0;
    pw.max_capacity = 100;
    pw.charger_online = 1;
    pw.bypass_allowed = 1;

    char buf[512];
    int n = proto_format_power(buf, sizeof buf, &pw);
    CHECK(n > 0);
    CHECK(strcmp(buf, "power bypass=0 max_capacity=100 charger_online=1 bypass_allowed=1") == 0);
}

static void test_format_power_every_field(void) {
    proto_power_t pw;
    memset(&pw, 0, sizeof pw);
    pw.bypass = 1;
    pw.max_capacity = 80;
    pw.charger_online = 0;
    pw.bypass_allowed = 0;

    char buf[512];
    CHECK(proto_format_power(buf, sizeof buf, &pw) > 0);
    CHECK(strcmp(buf, "power bypass=1 max_capacity=80 charger_online=0 bypass_allowed=0") == 0);
}

static void test_format_power_refuses_to_truncate(void) {
    proto_power_t pw;
    memset(&pw, 0, sizeof pw);
    pw.max_capacity = 100;

    char buf[8];
    CHECK_EQ(proto_format_power(buf, sizeof buf, &pw), -1);
}

static void test_parse_power_commands(void) {
    proto_req_t r;

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-bypass 1", &r), 0);
    CHECK(strcmp(r.cmd, "set-bypass") == 0);
    CHECK(strcmp(r.arg, "1") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-charge-limit 80", &r), 0);
    CHECK(strcmp(r.cmd, "set-charge-limit") == 0);
    CHECK(strcmp(r.arg, "80") == 0);
}

static void test_parse_perf_commands(void) {
    proto_req_t r;

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 perf", &r), 0);
    CHECK(strcmp(r.cmd, "perf") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-perf-mode quiet", &r), 0);
    CHECK(strcmp(r.cmd, "set-perf-mode") == 0);
    CHECK(strcmp(r.arg, "quiet") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-perf-mode", &r), -1);
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-perf-mode ", &r), -1);
}

static void test_format_perf(void) {
    proto_perf_t perf = {0, 1, 1, 1};
    char buf[512];
    int n = proto_format_perf(buf, sizeof buf, &perf);
    CHECK(n > 0);
    CHECK(strcmp(buf, "mode=quiet cpu_capped=1 gpu_capped=1 power_save=1") == 0);
}

static void test_format_perf_unknown_mode(void) {
    proto_perf_t perf = {-1, 0, 0, 0};
    char buf[512];
    CHECK(proto_format_perf(buf, sizeof buf, &perf) > 0);
    CHECK(strcmp(buf, "mode=unknown cpu_capped=0 gpu_capped=0 power_save=0") == 0);
}

static void test_format_perf_rejects_bad_buffers(void) {
    proto_perf_t perf = {0, 1, 1, 1};
    char buf[8];
    CHECK_EQ(proto_format_perf(NULL, sizeof buf, &perf), -1);
    CHECK_EQ(proto_format_perf(buf, 0, &perf), -1);
    CHECK_EQ(proto_format_perf(buf, sizeof buf, &perf), -1);
    CHECK_EQ(proto_format_perf(buf, sizeof buf, NULL), -1);
}

static void test_parse_light_commands(void) {
    proto_req_t r;

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 light", &r), 0);
    CHECK(strcmp(r.cmd, "light") == 0);
    CHECK(strcmp(r.arg, "") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-light-power 1", &r), 0);
    CHECK(strcmp(r.cmd, "set-light-power") == 0);
    CHECK(strcmp(r.arg, "1") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-light-brightness 3", &r), 0);
    CHECK(strcmp(r.cmd, "set-light-brightness") == 0);
    CHECK(strcmp(r.arg, "3") == 0);

    /* The colour is one argument. The channels are separated by commas,
     * because a space would make it a third field. */
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-light-color 64,128,255", &r), 0);
    CHECK(strcmp(r.cmd, "set-light-color") == 0);
    CHECK(strcmp(r.arg, "64,128,255") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-light-effect 9", &r), 0);
    CHECK(strcmp(r.cmd, "set-light-effect") == 0);
    CHECK(strcmp(r.arg, "9") == 0);
}

static void test_parse_rejects_light_setters_without_an_argument(void) {
    /* Each setter is meaningless without the value it sets. */
    const char *commands[] = {"set-light-power", "set-light-brightness", "set-light-color",
                              "set-light-effect"};
    char line[64];

    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        proto_req_t r;
        memset(&r, 0, sizeof r);
        snprintf(line, sizeof line, "abc123 %s", commands[i]);
        CHECK_EQ(proto_parse(line, &r), -1);

        memset(&r, 0, sizeof r);
        snprintf(line, sizeof line, "abc123 %s ", commands[i]);
        CHECK_EQ(proto_parse(line, &r), -1);
    }
}

static void test_format_light(void) {
    /* The model is sent as a decimal, not a name: an id this app does not
     * know must still reach the screen as the byte it is. */
    light_state_t st = {1, 3, 0xFD, 0, 0, 0};
    char buf[512];
    int n = proto_format_light(buf, sizeof buf, &st);
    CHECK(n > 0);
    CHECK(strcmp(buf, "on=1 brightness=3 model=253 r=0 g=0 b=0") == 0);

    light_state_t solid = {1, 1, 0xFE, 64, 128, 255};
    n = proto_format_light(buf, sizeof buf, &solid);
    CHECK(n > 0);
    CHECK(strcmp(buf, "on=1 brightness=1 model=254 r=64 g=128 b=255") == 0);
}

static void test_format_light_refuses_to_truncate(void) {
    light_state_t st = {1, 3, 0xFE, 64, 128, 255};
    char buf[8];
    CHECK_EQ(proto_format_light(buf, sizeof buf, &st), -1);
}

static void test_format_light_rejects_bad_buffers(void) {
    light_state_t st = {1, 3, 0xFD, 0, 0, 0};
    char buf[512];
    CHECK_EQ(proto_format_light(NULL, sizeof buf, &st), -1);
    CHECK_EQ(proto_format_light(buf, 0, &st), -1);
    CHECK_EQ(proto_format_light(buf, sizeof buf, NULL), -1);
}

static void test_parse_display_commands(void) {
    proto_req_t r;
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 display-state", &r), 0);
    CHECK(strcmp(r.cmd, "display-state") == 0);
    CHECK(strcmp(r.arg, "") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-display-state 2", &r), 0);
    CHECK(strcmp(r.cmd, "set-display-state") == 0);
    CHECK(strcmp(r.arg, "2") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-display-state", &r), -1);
}

static void test_format_display_state(void) {
    char buf[128];
    CHECK(proto_format_display_state(buf, sizeof buf, 2) > 0);
    CHECK(strcmp(buf, "display-state 2 PRIMARY_ONLY") == 0);

    CHECK(proto_format_display_state(buf, sizeof buf, 3) > 0);
    CHECK(strcmp(buf, "display-state 3 SECONDARY_ONLY") == 0);
}

static void test_format_display_state_rejects_bad_input(void) {
    char buf[128];
    char tiny[8];
    CHECK_EQ(proto_format_display_state(NULL, sizeof buf, 0), -1);
    CHECK_EQ(proto_format_display_state(buf, 0, 0), -1);
    CHECK_EQ(proto_format_display_state(tiny, sizeof tiny, 0), -1);
    CHECK_EQ(proto_format_display_state(buf, sizeof buf, -1), -1);
    CHECK_EQ(proto_format_display_state(buf, sizeof buf, 4), -1);
}

static void test_parse_pad_commands(void) {
    proto_req_t r;

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 gamepad", &r), 0);
    CHECK(strcmp(r.cmd, "gamepad") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 gamepad-reset", &r), 0);
    CHECK(strcmp(r.cmd, "gamepad-reset") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-gamepad deadzone 5000", &r), 0);
    CHECK(strcmp(r.cmd, "set-gamepad") == 0);
    CHECK(strcmp(r.arg, "deadzone") == 0);
    CHECK(strcmp(r.arg2, "5000") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-gamepad cal_scale 1.1,1.0,1.0,1.0", &r), 0);
    CHECK(strcmp(r.arg, "cal_scale") == 0);
    CHECK(strcmp(r.arg2, "1.1,1.0,1.0,1.0") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-gamepad", &r), -1);
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-gamepad deadzone", &r), -1);
}

static void test_format_pad(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    char buf[512];

    int n = proto_format_pad(buf, sizeof buf, &st, 1);
    CHECK(n > 0);
    CHECK(strcmp(buf, "present=1 abxy_style=0 l1l2_swap=0 locked=0 deadzone=0 "
                      "cal_scale=1,1,1,1 cal_offset=0,0,0,0 "
                      "rapid_fire_hz=0 rapid_fire_mask=0 mouse_mode=0") == 0);

    n = proto_format_pad(buf, sizeof buf, &st, 0);
    CHECK(n > 0);
    CHECK(strncmp(buf, "present=0 ", 10) == 0);
    CHECK(strstr(buf, "abxy_style=0") != NULL);
    CHECK(strstr(buf, "mouse_mode=0") != NULL);
}

static void test_format_pad_rejects_bad_buffers(void) {
    pad_settings_t st;
    pad_policy_defaults(&st);
    char buf[8];
    CHECK_EQ(proto_format_pad(NULL, sizeof buf, &st, 1), -1);
    CHECK_EQ(proto_format_pad(buf, 0, &st, 1), -1);
    CHECK_EQ(proto_format_pad(buf, sizeof buf, &st, 1), -1);
    CHECK_EQ(proto_format_pad(buf, sizeof buf, NULL, 1), -1);
}

static void test_parse_keymap_commands(void) {
    proto_req_t r;

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 keymap", &r), 0);
    CHECK(strcmp(r.cmd, "keymap") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 keymap-reset", &r), 0);
    CHECK(strcmp(r.cmd, "keymap-reset") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-keymap btn_a touch:1:540:620", &r), 0);
    CHECK(strcmp(r.cmd, "set-keymap") == 0);
    CHECK(strcmp(r.arg, "btn_a") == 0);
    CHECK(strcmp(r.arg2, "touch:1:540:620") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-keymap btn_b key:28", &r), 0);
    CHECK(strcmp(r.arg, "btn_b") == 0);
    CHECK(strcmp(r.arg2, "key:28") == 0);

    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-keymap", &r), -1);
    memset(&r, 0, sizeof r);
    CHECK_EQ(proto_parse("abc123 set-keymap btn_a", &r), -1);
}

static void test_format_keymap(void) {
    keymap_table_t table;
    keymap_policy_defaults(&table);
    char buf[512];
    CHECK(proto_format_keymap(buf, sizeof buf, &table) > 0);
    CHECK(strcmp(buf,
                 "btn_a=none btn_b=none btn_x=none btn_y=none btn_tl=none "
                 "btn_tr=none btn_select=none btn_start=none btn_mode=none "
                 "btn_thumbl=none btn_thumbr=none") == 0);

    CHECK_EQ(proto_format_keymap(NULL, sizeof buf, &table), -1);
    CHECK_EQ(proto_format_keymap(buf, 0, &table), -1);
    CHECK_EQ(proto_format_keymap(buf, sizeof buf, NULL), -1);
    char tiny[8];
    CHECK_EQ(proto_format_keymap(tiny, sizeof tiny, &table), -1);
}

int main(void) {
    test_parse_simple();
    test_parse_with_argument();
    test_parse_rejects_malformed();
    test_parse_rejects_overlong_line();
    test_parse_overlay_command();
    test_valid_package_accepts_dot_separated_segments();
    test_valid_package_rejects_malformed_names();
    test_valid_component_accepts_package_and_activity();
    test_valid_component_rejects_malformed_names();
    test_parse_rejects_overlong_token();
    test_token_ok();
    test_token_ok_null_safe();
    test_format_status();
    test_format_status_every_mode();
    test_format_status_refuses_to_truncate();
    test_format_power();
    test_format_power_every_field();
    test_format_power_refuses_to_truncate();
    test_parse_power_commands();
    test_parse_perf_commands();
    test_format_perf();
    test_format_perf_unknown_mode();
    test_format_perf_rejects_bad_buffers();
    test_parse_light_commands();
    test_parse_rejects_light_setters_without_an_argument();
    test_format_light();
    test_format_light_refuses_to_truncate();
    test_format_light_rejects_bad_buffers();
    test_parse_display_commands();
    test_format_display_state();
    test_format_display_state_rejects_bad_input();
    test_parse_pad_commands();
    test_format_pad();
    test_format_pad_rejects_bad_buffers();
    test_parse_keymap_commands();
    test_format_keymap();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

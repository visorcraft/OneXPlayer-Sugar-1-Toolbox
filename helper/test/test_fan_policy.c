/* Fan policy tests. Plain C, no framework: a CHECK macro that counts
 * failures so one run reports every broken case rather than the first. */
#include <stdio.h>
#include <string.h>

#include "../src/fan_policy.h"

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

static void test_default_config(void) {
    fan_config_t cfg;
    memset(&cfg, 0, sizeof cfg);
    CHECK_EQ(fan_policy_default_config(&cfg), 0);
    CHECK_EQ(cfg.mode, FAN_MODE_AUTO);
    CHECK_EQ(cfg.curve_len, 6);

    /* Zero-RPM idle below 50 C, smooth ramp, 99% at 80 C matching guard v1.4. */
    const int want[6][2] = {{0, 0}, {50, 20}, {58, 35}, {65, 50}, {72, 70}, {80, 99}};
    for (int i = 0; i < 6; i++) {
        CHECK_EQ(cfg.curve[i].temp_c, want[i][0]);
        CHECK_EQ(cfg.curve[i].duty, want[i][1]);
    }
}

static void test_floor_without_hysteresis(void) {
    fan_config_t cfg;
    fan_policy_default_config(&cfg);

    CHECK_EQ(fan_policy_floor(&cfg, 30000, -1), 0);
    CHECK_EQ(fan_policy_floor(&cfg, 49999, -1), 0);
    CHECK_EQ(fan_policy_floor(&cfg, 50000, -1), 20);
    CHECK_EQ(fan_policy_floor(&cfg, 57999, -1), 20);
    CHECK_EQ(fan_policy_floor(&cfg, 58000, -1), 35);
    CHECK_EQ(fan_policy_floor(&cfg, 65000, -1), 50);
    CHECK_EQ(fan_policy_floor(&cfg, 72000, -1), 70);
    CHECK_EQ(fan_policy_floor(&cfg, 80000, -1), 99);
    CHECK_EQ(fan_policy_floor(&cfg, 120000, -1), 99);
}

static void test_auto_equals_floor(void) {
    fan_config_t cfg;
    fan_policy_default_config(&cfg);

    const int temps[] = {30000, 49999, 50000, 57999, 58000, 64999,
                         65000, 71999, 72000, 79999, 80000, 120000};
    for (unsigned i = 0; i < sizeof temps / sizeof temps[0]; i++) {
        CHECK_EQ(fan_policy_duty(&cfg, temps[i], -1),
                 fan_policy_floor(&cfg, temps[i], -1));
    }
}

static void test_floor_overrides_low_manual(void) {
    fan_config_t cfg;
    fan_policy_default_config(&cfg);
    cfg.mode = FAN_MODE_MANUAL;
    cfg.manual_duty = 0;

    /* Manual 0% stays silent below 50 C, and the safety floor takes over above. */
    CHECK_EQ(fan_policy_duty(&cfg, 40000, -1), 0);
    CHECK_EQ(fan_policy_duty(&cfg, 50000, -1), 20);
    CHECK_EQ(fan_policy_duty(&cfg, 65000, -1), 50);
    CHECK_EQ(fan_policy_duty(&cfg, 80000, -1), 99);

    cfg.manual_duty = 40;
    CHECK_EQ(fan_policy_duty(&cfg, 40000, -1), 40);
    CHECK_EQ(fan_policy_duty(&cfg, 65000, -1), 50);
}

static void test_quiet_and_quick(void) {
    fan_config_t cfg;
    fan_policy_default_config(&cfg);

    /* Dedicated Quiet curve stays zero-RPM below 58 C and still hits 99% at 80 C. */
    cfg.mode = FAN_MODE_QUIET;
    CHECK_EQ(fan_policy_duty(&cfg, 35000, -1), 0);
    CHECK_EQ(fan_policy_duty(&cfg, 57999, -1), 0);
    CHECK_EQ(fan_policy_duty(&cfg, 58000, -1), 20);
    CHECK_EQ(fan_policy_duty(&cfg, 66000, -1), 35);
    CHECK_EQ(fan_policy_duty(&cfg, 73000, -1), 60);
    CHECK_EQ(fan_policy_duty(&cfg, 80000, -1), 99);

    /* Auto fan paired with Quiet performance mode uses the same zero-RPM Quiet curve. */
    cfg.mode = FAN_MODE_AUTO;
    CHECK_EQ(fan_policy_duty_for_perf(&cfg, 1, 55000, -1), 0);
    CHECK_EQ(fan_policy_duty_for_perf(&cfg, 0, 55000, -1), 20);
    CHECK_EQ(fan_policy_duty_for_perf(&cfg, 1, 58000, -1), 20);
    CHECK_EQ(fan_policy_duty_for_perf(&cfg, 1, 80000, -1), 99);

    /* Quick mode always commands 99%, even if performance mode is quiet. */
    cfg.mode = FAN_MODE_QUICK;
    CHECK_EQ(fan_policy_duty_for_perf(&cfg, 1, 30000, -1), 99);
    CHECK_EQ(fan_policy_duty(&cfg, 60000, -1), 99);
    CHECK_EQ(fan_policy_duty(&cfg, 80000, -1), 99);
}

static void test_hysteresis(void) {
    fan_config_t cfg;
    fan_policy_default_config(&cfg);

    /* Sitting at 20 means the 50 C step produced it. Stepping down to 0% needs
     * the temperature to fall FAN_HYSTERESIS_C (4 C) below 50 C. */
    CHECK_EQ(fan_policy_floor(&cfg, 49000, 20), 20);
    CHECK_EQ(fan_policy_floor(&cfg, 46000, 20), 20);
    CHECK_EQ(fan_policy_floor(&cfg, 45999, 20), 0);

    /* Stepping up is never delayed. */
    CHECK_EQ(fan_policy_floor(&cfg, 50000, 0), 20);
    CHECK_EQ(fan_policy_floor(&cfg, 58000, 20), 35);
    CHECK_EQ(fan_policy_floor(&cfg, 80000, 0), 99);

    /* The emergency band is never held back by hysteresis. */
    CHECK_EQ(fan_policy_floor(&cfg, 80000, 20), 99);
    CHECK_EQ(fan_policy_floor(&cfg, 103000, 20), 99);
    CHECK_EQ(fan_policy_floor(&cfg, 110000, 20), 99);

    /* An unknown current duty means no hysteresis. */
    CHECK_EQ(fan_policy_floor(&cfg, 49000, -1), 0);
}

static void test_parse_mode(void) {
    fan_mode_t m = FAN_MODE_AUTO;

    CHECK_EQ(fan_policy_parse_mode("auto", &m), 0);
    CHECK_EQ(m, FAN_MODE_AUTO);
    CHECK_EQ(fan_policy_parse_mode("quiet", &m), 0);
    CHECK_EQ(m, FAN_MODE_QUIET);
    CHECK_EQ(fan_policy_parse_mode("quick", &m), 0);
    CHECK_EQ(m, FAN_MODE_QUICK);
    CHECK_EQ(fan_policy_parse_mode("manual", &m), 0);
    CHECK_EQ(m, FAN_MODE_MANUAL);

    CHECK_EQ(fan_policy_parse_mode("", &m), -1);
    CHECK_EQ(fan_policy_parse_mode("AUTO", &m), -1);
    CHECK_EQ(fan_policy_parse_mode("turbo", &m), -1);
    CHECK_EQ(fan_policy_parse_mode("auto ", &m), -1);
}

static void test_mode_names_round_trip(void) {
    CHECK(strcmp(fan_policy_mode_name(FAN_MODE_AUTO), "auto") == 0);
    CHECK(strcmp(fan_policy_mode_name(FAN_MODE_QUIET), "quiet") == 0);
    CHECK(strcmp(fan_policy_mode_name(FAN_MODE_QUICK), "quick") == 0);
    CHECK(strcmp(fan_policy_mode_name(FAN_MODE_MANUAL), "manual") == 0);
}

static void test_out_of_range_manual_duty_is_clamped(void) {
    fan_config_t cfg;
    fan_policy_default_config(&cfg);
    cfg.mode = FAN_MODE_MANUAL;
    cfg.manual_duty = 150;

    CHECK_EQ(fan_policy_duty(&cfg, 30000, -1), FAN_DUTY_MAX);
}

int main(void) {
    test_default_config();
    test_floor_without_hysteresis();
    test_auto_equals_floor();
    test_floor_overrides_low_manual();
    test_quiet_and_quick();
    test_hysteresis();
    test_parse_mode();
    test_mode_names_round_trip();
    test_out_of_range_manual_duty_is_clamped();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

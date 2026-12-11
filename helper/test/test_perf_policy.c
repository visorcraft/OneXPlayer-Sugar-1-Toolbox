/* Performance policy tests. Pure mode selection and cap arithmetic, no I/O. */
#include <stdio.h>
#include <string.h>

#include "../src/perf_policy.h"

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

static const long gpu_bins[] = {
    1050000000, 1000000000, 903000000, 834000000, 770000000, 720000000, 680000000,
    629000000, 578000000, 500000000, 422000000, 366000000, 310000000, 231000000,
};

static void check_mode(const char *name, int cpu_percent, long gpu_hz, int power_save,
                       perf_tuning_mode_t tuning) {
    perf_mode_t mode;
    memset(&mode, 0, sizeof mode);
    CHECK_EQ(perf_policy_lookup(name, &mode), 0);
    CHECK(strcmp(mode.name, name) == 0);
    CHECK_EQ(mode.cpu_percent, cpu_percent);
    CHECK_EQ(mode.gpu_hz, gpu_hz);
    CHECK_EQ(mode.power_save, power_save);
    CHECK_EQ(mode.tuning, tuning);
}

static void test_mode_table(void) {
    CHECK_EQ(perf_policy_mode_count(), 3);
    check_mode("quiet", 50, 366000000, 1, PERF_TUNING_QUIET);
    check_mode("balanced", 78, 680000000, 0, PERF_TUNING_BALANCED);
    check_mode("performance", 100, 1050000000, 0, PERF_TUNING_PERFORMANCE);

    perf_mode_t mode;
    for (int i = 0; i < perf_policy_mode_count(); i++) {
        memset(&mode, 0, sizeof mode);
        CHECK_EQ(perf_policy_mode_at(i, &mode), 0);
        perf_mode_t by_name;
        CHECK_EQ(perf_policy_lookup(mode.name, &by_name), 0);
        CHECK(strcmp(mode.name, by_name.name) == 0);
    }

    memset(&mode, 0x5A, sizeof mode);
    perf_mode_t before = mode;
    CHECK_EQ(perf_policy_mode_at(-1, &mode), -1);
    CHECK_EQ(perf_policy_mode_at(3, &mode), -1);
    CHECK(memcmp(&mode, &before, sizeof mode) == 0);
}

static void test_unknown_modes_leave_the_output_untouched(void) {
    const char *names[] = {"turbo", "", "QUIET"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        perf_mode_t mode;
        memset(&mode, 0x5A, sizeof mode);
        perf_mode_t before = mode;
        CHECK_EQ(perf_policy_lookup(names[i], &mode), -1);
        CHECK(memcmp(&mode, &before, sizeof mode) == 0);
    }

    perf_mode_t mode;
    memset(&mode, 0x5A, sizeof mode);
    perf_mode_t before = mode;
    CHECK_EQ(perf_policy_lookup(NULL, &mode), -1);
    CHECK(memcmp(&mode, &before, sizeof mode) == 0);
}

static void test_cpu_caps_use_each_policys_maximum(void) {
    perf_mode_t quiet;
    perf_mode_t balanced;
    perf_mode_t performance;
    perf_policy_lookup("quiet", &quiet);
    perf_policy_lookup("balanced", &balanced);
    perf_policy_lookup("performance", &performance);

    long cap = -1;
    CHECK_EQ(perf_policy_cpu_cap(&quiet, 364800, 2265600, &cap), 0);
    CHECK_EQ(cap, 1132800);
    CHECK_EQ(perf_policy_cpu_cap(&performance, 364800, 2265600, &cap), 0);
    CHECK_EQ(cap, 2265600);

    /* Per-cluster OPP-calibrated targets on SG8350P. */
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&quiet, 0, 364800, 2265600, &cap), 0);
    CHECK_EQ(cap, 1344000);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&quiet, 2, 499200, 3148800, &cap), 0);
    CHECK_EQ(cap, 1612800);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&quiet, 5, 499200, 2956800, &cap), 0);
    CHECK_EQ(cap, 1497600);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&quiet, 7, 480000, 3302400, &cap), 0);
    CHECK_EQ(cap, 1593600);

    CHECK_EQ(perf_policy_cpu_cap_for_policy(&balanced, 0, 364800, 2265600, &cap), 0);
    CHECK_EQ(cap, 1804800);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&balanced, 2, 499200, 3148800, &cap), 0);
    CHECK_EQ(cap, 2438400);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&balanced, 5, 499200, 2956800, &cap), 0);
    CHECK_EQ(cap, 2246400);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&balanced, 7, 480000, 3302400, &cap), 0);
    CHECK_EQ(cap, 2630400);

    /* Performance remains 100% uncapped on every policy. */
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&performance, 0, 364800, 2265600, &cap), 0);
    CHECK_EQ(cap, 2265600);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&performance, 7, 480000, 3302400, &cap), 0);
    CHECK_EQ(cap, 3302400);

    /* Unknown policy indices fall back to percentage arithmetic; out-of-range
     * targets clamp to the policy's own [min, max] bounds. */
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&quiet, 4, 364800, 2000000, &cap), 0);
    CHECK_EQ(cap, 1000000);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&balanced, 7, 480000, 2000000, &cap), 0);
    CHECK_EQ(cap, 2000000);
}

static void test_cpu_cap_rejects_an_invalid_policy_range(void) {
    perf_mode_t quiet;
    perf_policy_lookup("quiet", &quiet);

    long cap = 42;
    CHECK_EQ(perf_policy_cpu_cap(&quiet, 556800, 500000, &cap), -1);
    CHECK_EQ(cap, 42);
    CHECK_EQ(perf_policy_cpu_cap(&quiet, 0, 2265600, &cap), -1);
    CHECK_EQ(perf_policy_cpu_cap(&quiet, -1, 2265600, &cap), -1);
    CHECK_EQ(perf_policy_cpu_cap_for_policy(&quiet, 0, 556800, 500000, &cap), -1);
    CHECK_EQ(cap, 42);
}

static void test_cpu_cap_is_raised_to_the_policy_minimum(void) {
    perf_mode_t tiny = {"tiny", 1, 231000000, 0, PERF_TUNING_QUIET, 0, 0, 0, 0};
    long cap = -1;
    CHECK_EQ(perf_policy_cpu_cap(&tiny, 672000, 3302400, &cap), 0);
    CHECK_EQ(cap, 672000);
}

static void test_gpu_cap_snaps_down_to_a_real_bin(void) {
    perf_mode_t quiet;
    perf_mode_t balanced;
    perf_policy_lookup("quiet", &quiet);
    perf_policy_lookup("balanced", &balanced);
    long cap = -1;
    CHECK_EQ(perf_policy_gpu_cap(&quiet, gpu_bins,
                                 sizeof gpu_bins / sizeof gpu_bins[0], &cap), 0);
    CHECK_EQ(cap, 366000000);
    CHECK_EQ(perf_policy_gpu_cap(&balanced, gpu_bins,
                                 sizeof gpu_bins / sizeof gpu_bins[0], &cap), 0);
    CHECK_EQ(cap, 680000000);

    perf_mode_t between = quiet;
    between.gpu_hz = 700000000;
    CHECK_EQ(perf_policy_gpu_cap(&between, gpu_bins,
                                 sizeof gpu_bins / sizeof gpu_bins[0], &cap), 0);
    CHECK_EQ(cap, 680000000);
}

static void test_gpu_cap_handles_either_bin_order_and_values_above_the_table(void) {
    perf_mode_t high = {"high", 100, 2000000000, 0, PERF_TUNING_PERFORMANCE, 0, 0, 0, 0};
    long cap = -1;
    size_t count = sizeof gpu_bins / sizeof gpu_bins[0];
    CHECK_EQ(perf_policy_gpu_cap(&high, gpu_bins, count, &cap), 0);
    CHECK_EQ(cap, 1050000000);

    long ascending[14];
    for (size_t i = 0; i < count; i++) ascending[i] = gpu_bins[count - i - 1];
    perf_mode_t quiet;
    perf_policy_lookup("quiet", &quiet);
    CHECK_EQ(perf_policy_gpu_cap(&quiet, ascending, count, &cap), 0);
    CHECK_EQ(cap, 366000000);
}

static void test_gpu_cap_rejects_an_empty_bin_list(void) {
    perf_mode_t quiet;
    perf_policy_lookup("quiet", &quiet);
    long cap = 42;
    CHECK_EQ(perf_policy_gpu_cap(&quiet, gpu_bins, 0, &cap), -1);
    CHECK_EQ(cap, 42);
}

static void test_a_cap_the_kernel_snapped_down_is_accepted(void) {
    CHECK_EQ(perf_policy_cap_accepted(1344000, 1248000), 0);
    CHECK_EQ(perf_policy_cap_accepted(1344000, 1344000), 0);
    CHECK_EQ(perf_policy_cap_accepted(2265600, 2265600), 0);
}

static void test_a_cap_the_kernel_raised_is_refused(void) {
    CHECK_EQ(perf_policy_cap_accepted(1344000, 2265600), -1);
    CHECK_EQ(perf_policy_cap_accepted(1, 2), -1);
}

static void test_cap_accepted_rejects_nonsense(void) {
    CHECK_EQ(perf_policy_cap_accepted(0, 0), -1);
    CHECK_EQ(perf_policy_cap_accepted(-1, -1), -1);
    CHECK_EQ(perf_policy_cap_accepted(1000, 0), -1);
}

int main(void) {
    test_mode_table();
    test_unknown_modes_leave_the_output_untouched();
    test_cpu_caps_use_each_policys_maximum();
    test_cpu_cap_rejects_an_invalid_policy_range();
    test_cpu_cap_is_raised_to_the_policy_minimum();
    test_gpu_cap_snaps_down_to_a_real_bin();
    test_gpu_cap_handles_either_bin_order_and_values_above_the_table();
    test_gpu_cap_rejects_an_empty_bin_list();
    test_a_cap_the_kernel_snapped_down_is_accepted();
    test_a_cap_the_kernel_raised_is_refused();
    test_cap_accepted_rejects_nonsense();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

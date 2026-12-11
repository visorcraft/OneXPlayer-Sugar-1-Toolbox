/* Frequency cap and kernel tuning tests against temporary sysfs trees. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/perf.h"
#include "test_util.h"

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

static char root[256];
static char cpufreq[320];
static char gpu[320];
static char walt[320];
static char cpuctl[320];
static char cpu[320];
static char bus_dcvs[320];

static void write_at(const char *dir, const char *name, const char *body) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL cannot write %s\n", path);
        failures++;
        return;
    }
    fputs(body, f);
    fclose(f);
}

static long read_at(const char *dir, const char *name) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f) return -999999;
    long v = -999999;
    if (fscanf(f, "%ld", &v) != 1) v = -999999;
    fclose(f);
    return v;
}

static void read_text_at(const char *dir, const char *name, char *out, size_t n) {
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(out, n, "<missing>");
        return;
    }
    size_t got = fread(out, 1, n - 1, f);
    fclose(f);
    out[got] = '\0';
    while (got > 0 && (out[got - 1] == '\n' || out[got - 1] == '\r')) out[--got] = '\0';
}

static void make_policy(int index, long cpuinfo_min, long min, long max, long cpuinfo_max) {
    char dir[400];
    char body[64];
    snprintf(dir, sizeof dir, "%s/policy%d", cpufreq, index);
    mkdir(dir, 0755);

    if (cpuinfo_min > 0) {
        snprintf(body, sizeof body, "%ld\n", cpuinfo_min);
        write_at(dir, "cpuinfo_min_freq", body);
    }
    snprintf(body, sizeof body, "%ld\n", min);
    write_at(dir, "scaling_min_freq", body);
    snprintf(body, sizeof body, "%ld\n", max);
    write_at(dir, "scaling_max_freq", body);
    snprintf(body, sizeof body, "%ld\n", cpuinfo_max);
    write_at(dir, "cpuinfo_max_freq", body);
}

static void reset_tree(void) {
    if (test_rmtree(root) != 0) {
        printf("FAIL could not clear %s\n", root);
        failures++;
    }
    mkdir(root, 0755);
    snprintf(cpufreq, sizeof cpufreq, "%s/cpufreq", root);
    snprintf(gpu, sizeof gpu, "%s/kgsl-3d0", root);
    mkdir(cpufreq, 0755);
    mkdir(gpu, 0755);

    char devfreq[512];
    snprintf(devfreq, sizeof devfreq, "%s/devfreq", gpu);
    mkdir(devfreq, 0755);
    write_at(devfreq, "max_freq", "1050000000\n");
    write_at(devfreq, "available_frequencies",
             "1050000000 1000000000 903000000 834000000 770000000 720000000 "
             "680000000 629000000 578000000 500000000 422000000 366000000 "
             "310000000 231000000\n");

    /* Create out of order so the test proves perf_open sorts by policy number. */
    make_policy(7, 480000, 672000, 3302400, 3302400);
    make_policy(0, 364800, 556800, 2265600, 2265600);
}

enum tuning_root {
    TUNING_WALT,
    TUNING_CPUCTL,
    TUNING_CPU,
    TUNING_BUS_DCVS,
    TUNING_GPU,
};

typedef struct {
    enum tuning_root root;
    const char *relative_path;
    const char *quiet_value;
    const char *balanced_value;
    const char *performance_value;
} tuning_test_node_t;

static const tuning_test_node_t tuning_nodes[] = {
    {TUNING_WALT, "sched_fmax_cap",
     "1344000 1612800 1497600 1593600",
     "1804800 2438400 2246400 2630400",
     "2147483647 2147483647 2147483647 2147483647"},
    {TUNING_WALT, "sched_max_freq_partial_halt", "960000", "1190400", "2147483647"},
    {TUNING_WALT, "sched_ravg_window_nr_ticks", "5", "4", "2"},
    {TUNING_WALT, "sched_min_task_util_for_uclamp", "100", "51", "0"},
    {TUNING_WALT, "sched_busy_hysteresis_enable_cpus", "0", "0", "255"},
    {TUNING_WALT, "sched_downmigrate", "90 90 90", "85 85 85", "75 75 75"},
    {TUNING_WALT, "sched_upmigrate", "98 98 98", "95 95 95", "85 85 85"},
    {TUNING_WALT, "sched_group_downmigrate", "85", "80", "75"},
    {TUNING_WALT, "sched_group_upmigrate", "95", "90", "85"},
    {TUNING_WALT, "input_boost/input_boost_freq",
     "0 0 0 0 0 0 0 0", "1248000 0 0 0 0 0 0 0", "1248000 0 0 0 0 0 0 0"},
    {TUNING_WALT, "input_boost/input_boost_ms", "0", "100", "100"},
    {TUNING_CPUCTL, "top-app/cpu.uclamp.min", "0", "0", "10"},
    {TUNING_CPUCTL, "top-app/cpu.uclamp.latency_sensitive", "0", "0", "1"},
    {TUNING_CPUCTL, "background/cpu.uclamp.max", "40", "60", "max"},
    {TUNING_CPUCTL, "system-background/cpu.uclamp.max", "40", "60", "max"},
    {TUNING_CPU, "cpu7/core_ctl/max_cpus", "0", "1", "1"},
    {TUNING_CPU, "cpu7/core_ctl/min_cpus", "0", "0", "1"},
    {TUNING_CPU, "cpu7/core_ctl/not_preferred", "1", "1", "0"},
    {TUNING_CPU, "cpu7/core_ctl/busy_up_thres", "85", "70", "60"},
    {TUNING_CPU, "cpu7/core_ctl/busy_down_thres", "50", "35", "30"},
    {TUNING_CPU, "cpu5/core_ctl/busy_up_thres", "80 80", "65 65", "60 60"},
    {TUNING_CPU, "cpu5/core_ctl/busy_down_thres", "45 45", "35 35", "30 30"},
    {TUNING_BUS_DCVS, "DDR/24091000.qcom,bwmon-ddr/max_freq", "1708000", "2736000", "4224000"},
    {TUNING_BUS_DCVS, "LLCC/240b7400.qcom,bwmon-llcc/max_freq", "600000", "806000", "1066000"},
    {TUNING_GPU, "idle_timer", "50", "64", "80"},
};

static const char *tuning_root_path(enum tuning_root which) {
    switch (which) {
        case TUNING_WALT: return walt;
        case TUNING_CPUCTL: return cpuctl;
        case TUNING_CPU: return cpu;
        case TUNING_BUS_DCVS: return bus_dcvs;
        case TUNING_GPU: return gpu;
    }
    return NULL;
}

static perf_tuning_paths_t tuning_paths(void) {
    perf_tuning_paths_t paths = {
        .walt_root = walt,
        .cpuctl_root = cpuctl,
        .cpu_root = cpu,
        .bus_dcvs_root = bus_dcvs,
        .gpu_root = gpu,
    };
    return paths;
}

static const char *expected_value(const tuning_test_node_t *node, perf_tuning_mode_t mode) {
    switch (mode) {
        case PERF_TUNING_QUIET: return node->quiet_value;
        case PERF_TUNING_BALANCED: return node->balanced_value;
        case PERF_TUNING_PERFORMANCE: return node->performance_value;
    }
    return "";
}

static void reset_tuning_tree(perf_tuning_mode_t initial_mode) {
    reset_tree();
    snprintf(walt, sizeof walt, "%s/walt", root);
    snprintf(cpuctl, sizeof cpuctl, "%s/cpuctl", root);
    snprintf(cpu, sizeof cpu, "%s/cpu", root);
    snprintf(bus_dcvs, sizeof bus_dcvs, "%s/bus_dcvs", root);

    char cmd[4096];
    snprintf(cmd, sizeof cmd,
             "mkdir -p '%s/input_boost' '%s/top-app' '%s/background' '%s/system-background' "
             "'%s/cpu5/core_ctl' '%s/cpu7/core_ctl' "
             "'%s/DDR/24091000.qcom,bwmon-ddr' '%s/LLCC/240b7400.qcom,bwmon-llcc'",
             walt, cpuctl, cpuctl, cpuctl, cpu, cpu, bus_dcvs, bus_dcvs);
    CHECK_EQ(system(cmd), 0);

    for (size_t i = 0; i < sizeof tuning_nodes / sizeof tuning_nodes[0]; i++) {
        const tuning_test_node_t *node = &tuning_nodes[i];
        write_at(tuning_root_path(node->root), node->relative_path,
                 expected_value(node, initial_mode));
    }
}

static void check_tuning_values(perf_tuning_mode_t mode) {
    for (size_t i = 0; i < sizeof tuning_nodes / sizeof tuning_nodes[0]; i++) {
        const tuning_test_node_t *node = &tuning_nodes[i];
        const char *base = tuning_root_path(node->root);
        if (!base) continue;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", base, node->relative_path);
        if (access(path, F_OK) != 0) continue;

        char actual[128];
        read_text_at(base, node->relative_path, actual, sizeof actual);
        const char *want = expected_value(node, mode);
        CHECK(strcmp(actual, want) == 0);
        if (strcmp(actual, want) != 0) {
            printf("  node %s: got %s, wanted %s\n", node->relative_path, actual, want);
        }
    }
}

static void test_tuning_all_three_modes(void) {
    perf_tuning_paths_t paths = tuning_paths();

    reset_tuning_tree(PERF_TUNING_BALANCED);
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_PERFORMANCE), 25);
    check_tuning_values(PERF_TUNING_PERFORMANCE);

    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_QUIET), 25);
    check_tuning_values(PERF_TUNING_QUIET);

    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_BALANCED), 25);
    check_tuning_values(PERF_TUNING_BALANCED);
}

static void test_tuning_skips_missing_nodes(void) {
    reset_tuning_tree(PERF_TUNING_BALANCED);
    char path[512];
    snprintf(path, sizeof path, "%s/sched_fmax_cap", walt);
    unlink(path);
    snprintf(path, sizeof path, "%s/top-app/cpu.uclamp.min", cpuctl);
    unlink(path);
    snprintf(path, sizeof path, "%s/LLCC/240b7400.qcom,bwmon-llcc/max_freq", bus_dcvs);
    unlink(path);

    perf_tuning_paths_t paths = tuning_paths();
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_PERFORMANCE), 22);
    CHECK(access(path, F_OK) != 0);
    snprintf(path, sizeof path, "%s/sched_fmax_cap", walt);
    CHECK(access(path, F_OK) != 0);
    snprintf(path, sizeof path, "%s/top-app/cpu.uclamp.min", cpuctl);
    CHECK(access(path, F_OK) != 0);
    check_tuning_values(PERF_TUNING_PERFORMANCE);
}

static void test_tuning_empty_tree_and_null_guard(void) {
    reset_tuning_tree(PERF_TUNING_BALANCED);
    char idle_timer[512];
    snprintf(idle_timer, sizeof idle_timer, "%s/idle_timer", gpu);
    const char *gone[] = {walt, cpuctl, cpu, bus_dcvs, idle_timer};
    for (size_t i = 0; i < sizeof gone / sizeof gone[0]; i++) {
        CHECK_EQ(test_rmtree(gone[i]), 0);
    }

    perf_tuning_paths_t paths = tuning_paths();
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_PERFORMANCE), 0);
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_BALANCED), 0);
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_QUIET), 0);
    CHECK_EQ(perf_apply_tuning(NULL, PERF_TUNING_PERFORMANCE), -1);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_PERFORMANCE), 0);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_QUIET), 0);
    CHECK_EQ(perf_tuning_needs_reapply(NULL, PERF_TUNING_PERFORMANCE), 0);
}

static void test_tuning_detects_post_boot_drift_for_all_modes(void) {
    perf_tuning_paths_t paths = tuning_paths();

    /* Performance drift detection */
    reset_tuning_tree(PERF_TUNING_PERFORMANCE);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_PERFORMANCE), 0);
    write_at(walt, "sched_fmax_cap", "1804800 2707200 2707200 2147483647");
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_PERFORMANCE), 1);
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_PERFORMANCE), 25);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_PERFORMANCE), 0);

    /* Quiet drift detection (e.g. input_boost or cpu7 max_cpus reset) */
    reset_tuning_tree(PERF_TUNING_QUIET);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_QUIET), 0);
    write_at(cpu, "cpu7/core_ctl/max_cpus", "1");
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_QUIET), 1);
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_QUIET), 25);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_QUIET), 0);

    /* Balanced drift detection */
    reset_tuning_tree(PERF_TUNING_BALANCED);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_BALANCED), 0);
    write_at(gpu, "idle_timer", "80");
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_BALANCED), 1);
    CHECK_EQ(perf_apply_tuning(&paths, PERF_TUNING_BALANCED), 25);
    CHECK_EQ(perf_tuning_needs_reapply(&paths, PERF_TUNING_BALANCED), 0);
}

static void test_open_finds_sorted_policies_and_gpu(void) {
    reset_tree();
    perf_dev_t dev;
    memset(&dev, 0, sizeof dev);
    CHECK_EQ(perf_open(&dev, cpufreq, gpu), 0);
    CHECK_EQ(dev.policy_count, 2);
    CHECK_EQ(dev.policies[0].index, 0);
    CHECK_EQ(dev.policies[1].index, 7);
    CHECK(strstr(dev.gpu_max_path, "devfreq/max_freq") != NULL);
}

static void test_open_rejects_a_tree_without_policies(void) {
    reset_tree();
    char policy0[512];
    char policy7[512];
    snprintf(policy0, sizeof policy0, "%s/policy0", cpufreq);
    snprintf(policy7, sizeof policy7, "%s/policy7", cpufreq);
    CHECK_EQ(test_rmtree(policy0), 0);
    CHECK_EQ(test_rmtree(policy7), 0);

    perf_dev_t dev;
    CHECK_EQ(perf_open(&dev, cpufreq, gpu), -1);
}

static void test_open_rejects_a_missing_gpu_maximum(void) {
    reset_tree();
    char path[512];
    snprintf(path, sizeof path, "%s/devfreq/max_freq", gpu);
    unlink(path);

    perf_dev_t dev;
    CHECK_EQ(perf_open(&dev, cpufreq, gpu), -1);
}

static void test_policy_reads(void) {
    reset_tree();
    perf_dev_t dev;
    perf_open(&dev, cpufreq, gpu);

    long value = -1;
    CHECK_EQ(perf_read_policy_max(&dev, 0, &value), 0);
    CHECK_EQ(value, 2265600);
    CHECK_EQ(perf_read_policy_min(&dev, 0, &value), 0);
    CHECK_EQ(value, 556800);
    CHECK_EQ(perf_read_policy_cpuinfo_min(&dev, 0, &value), 0);
    CHECK_EQ(value, 364800);
    CHECK_EQ(perf_read_policy_cpuinfo_max(&dev, 1, &value), 0);
    CHECK_EQ(value, 3302400);

    /* If cpuinfo_min_freq is absent in a minimal tree, fall back to scaling_min_freq. */
    char min_path[512];
    snprintf(min_path, sizeof min_path, "%s/policy0/cpuinfo_min_freq", cpufreq);
    unlink(min_path);
    CHECK_EQ(perf_open(&dev, cpufreq, gpu), 0);
    CHECK_EQ(perf_read_policy_cpuinfo_min(&dev, 0, &value), 0);
    CHECK_EQ(value, 556800);
}

static void test_policy_write_is_verbatim(void) {
    reset_tree();
    perf_dev_t dev;
    perf_open(&dev, cpufreq, gpu);

    CHECK_EQ(perf_write_policy_max(&dev, 0, 999999999), 0);
    CHECK_EQ(read_at(cpufreq, "policy0/scaling_max_freq"), 999999999);
    CHECK_EQ(perf_write_policy_max(&dev, 1, 1246080), 0);
    CHECK_EQ(read_at(cpufreq, "policy7/scaling_max_freq"), 1246080);
}

static void test_gpu_read_and_write(void) {
    reset_tree();
    perf_dev_t dev;
    perf_open(&dev, cpufreq, gpu);

    long value = -1;
    CHECK_EQ(perf_read_gpu_max(&dev, &value), 0);
    CHECK_EQ(value, 1050000000);
    CHECK_EQ(perf_write_gpu_max(&dev, 422000000), 0);
    CHECK_EQ(read_at(gpu, "devfreq/max_freq"), 422000000);
    CHECK_EQ(perf_write_gpu_max(&dev, 999999999), 0);
    CHECK_EQ(read_at(gpu, "devfreq/max_freq"), 999999999);
}

static void test_gpu_bins_match_the_driver_list(void) {
    reset_tree();
    perf_dev_t dev;
    perf_open(&dev, cpufreq, gpu);

    long bins[14];
    size_t count = 0;
    CHECK_EQ(perf_read_gpu_bins(&dev, bins, 14, &count), 0);
    CHECK_EQ(count, 14);
    for (size_t i = 0; i < count; i++) CHECK_EQ(bins[i], gpu_bins[i]);
}

static void test_gpu_bins_reports_missing_and_oversized_lists(void) {
    reset_tree();
    perf_dev_t dev;
    perf_open(&dev, cpufreq, gpu);

    long bins[14];
    size_t count = 0;
    CHECK_EQ(perf_read_gpu_bins(&dev, bins, 13, &count), -1);

    char path[512];
    snprintf(path, sizeof path, "%s/devfreq/available_frequencies", gpu);
    unlink(path);
    CHECK_EQ(perf_read_gpu_bins(&dev, bins, 14, &count), -1);
}

static void test_null_and_out_of_range_arguments(void) {
    reset_tree();
    perf_dev_t dev;
    perf_open(&dev, cpufreq, gpu);
    long value = 0;
    size_t count = 0;

    CHECK_EQ(perf_open(NULL, cpufreq, gpu), -1);
    CHECK_EQ(perf_open(&dev, NULL, gpu), -1);
    CHECK_EQ(perf_open(&dev, cpufreq, NULL), -1);
    CHECK_EQ(perf_read_policy_max(&dev, 2, &value), -1);
    CHECK_EQ(perf_read_policy_max(&dev, -1, &value), -1);
    CHECK_EQ(perf_read_policy_max(NULL, 0, &value), -1);
    CHECK_EQ(perf_read_policy_max(&dev, 0, NULL), -1);
    CHECK_EQ(perf_read_gpu_bins(&dev, NULL, 14, &count), -1);
    CHECK_EQ(perf_read_gpu_bins(&dev, (long[]){0}, 1, NULL), -1);
}

int main(void) {
    snprintf(root, sizeof root, "/tmp/perf-test-%d", (int)getpid());

    test_open_finds_sorted_policies_and_gpu();
    test_open_rejects_a_tree_without_policies();
    test_open_rejects_a_missing_gpu_maximum();
    test_policy_reads();
    test_policy_write_is_verbatim();
    test_gpu_read_and_write();
    test_gpu_bins_match_the_driver_list();
    test_gpu_bins_reports_missing_and_oversized_lists();
    test_null_and_out_of_range_arguments();
    test_tuning_all_three_modes();
    test_tuning_skips_missing_nodes();
    test_tuning_empty_tree_and_null_guard();
    test_tuning_detects_post_boot_drift_for_all_modes();

    (void)test_rmtree(root);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

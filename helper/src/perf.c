#define _POSIX_C_SOURCE 200809L

#include "perf.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int read_small(const char *path, char *buf, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;

    size_t got = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[got] = '\0';

    while (got > 0 && (buf[got - 1] == '\n' || buf[got - 1] == '\r' || buf[got - 1] == ' ')) {
        buf[--got] = '\0';
    }
    return 0;
}

static int read_long(const char *path, long *out) {
    char buf[64];
    if (read_small(path, buf, sizeof buf) != 0) return -1;
    if (buf[0] == '\0') return -1;

    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf || *end != '\0') return -1;

    *out = v;
    return 0;
}

static int write_long(const char *path, long value) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;

    int ok = fprintf(f, "%ld\n", value) > 0;
    if (fclose(f) != 0) ok = 0;
    return ok ? 0 : -1;
}

enum perf_tuning_root {
    PERF_TUNING_WALT,
    PERF_TUNING_CPUCTL,
    PERF_TUNING_CPU,
    PERF_TUNING_BUS_DCVS,
    PERF_TUNING_GPU,
};

typedef struct {
    enum perf_tuning_root root;
    const char *relative_path;
    const char *value;
} perf_tuning_node_t;

/* Quiet: silent/zero-RPM maximum battery profile.
 * Write order is safe from every other mode:
 *   - upmigrate (98) before downmigrate (90); group_up (95) before group_down (85)
 *   - cpu7 min_cpus (0) before max_cpus (0) so min <= max always holds */
static const perf_tuning_node_t quiet_tuning[] = {
    {PERF_TUNING_WALT, "sched_fmax_cap", "1344000 1612800 1497600 1593600"},
    {PERF_TUNING_WALT, "sched_max_freq_partial_halt", "960000"},
    {PERF_TUNING_WALT, "sched_ravg_window_nr_ticks", "5"},
    {PERF_TUNING_WALT, "sched_min_task_util_for_uclamp", "100"},
    {PERF_TUNING_WALT, "sched_busy_hysteresis_enable_cpus", "0"},
    {PERF_TUNING_WALT, "sched_upmigrate", "98 98 98"},
    {PERF_TUNING_WALT, "sched_downmigrate", "90 90 90"},
    {PERF_TUNING_WALT, "sched_group_upmigrate", "95"},
    {PERF_TUNING_WALT, "sched_group_downmigrate", "85"},
    {PERF_TUNING_WALT, "input_boost/input_boost_freq", "0 0 0 0 0 0 0 0"},
    {PERF_TUNING_WALT, "input_boost/input_boost_ms", "0"},
    {PERF_TUNING_CPUCTL, "top-app/cpu.uclamp.min", "0"},
    {PERF_TUNING_CPUCTL, "top-app/cpu.uclamp.latency_sensitive", "0"},
    {PERF_TUNING_CPUCTL, "background/cpu.uclamp.max", "40"},
    {PERF_TUNING_CPUCTL, "system-background/cpu.uclamp.max", "40"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/min_cpus", "0"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/max_cpus", "0"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/not_preferred", "1"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/busy_up_thres", "85"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/busy_down_thres", "50"},
    {PERF_TUNING_CPU, "cpu5/core_ctl/busy_up_thres", "80 80"},
    {PERF_TUNING_CPU, "cpu5/core_ctl/busy_down_thres", "45 45"},
    {PERF_TUNING_BUS_DCVS, "DDR/24091000.qcom,bwmon-ddr/max_freq", "1708000"},
    {PERF_TUNING_BUS_DCVS, "LLCC/240b7400.qcom,bwmon-llcc/max_freq", "600000"},
    {PERF_TUNING_GPU, "idle_timer", "50"},
};

/* Balanced: Odin-2-Standard-style efficiency knee for cool sustained gaming.
 * Write order is safe from both Quiet (98/90, max_cpus=0) and Performance (85/75, min=1):
 *   - upmigrate (95 >= 90 and >= 75) before downmigrate (85); group_up (90 >= 85 and >= 75) before group_down (80)
 *   - cpu7 max_cpus (1) before min_cpus (0) */
static const perf_tuning_node_t balanced_tuning[] = {
    {PERF_TUNING_WALT, "sched_fmax_cap", "1804800 2438400 2246400 2630400"},
    {PERF_TUNING_WALT, "sched_max_freq_partial_halt", "1190400"},
    {PERF_TUNING_WALT, "sched_ravg_window_nr_ticks", "4"},
    {PERF_TUNING_WALT, "sched_min_task_util_for_uclamp", "51"},
    {PERF_TUNING_WALT, "sched_busy_hysteresis_enable_cpus", "0"},
    {PERF_TUNING_WALT, "sched_upmigrate", "95 95 95"},
    {PERF_TUNING_WALT, "sched_downmigrate", "85 85 85"},
    {PERF_TUNING_WALT, "sched_group_upmigrate", "90"},
    {PERF_TUNING_WALT, "sched_group_downmigrate", "80"},
    {PERF_TUNING_WALT, "input_boost/input_boost_freq", "1248000 0 0 0 0 0 0 0"},
    {PERF_TUNING_WALT, "input_boost/input_boost_ms", "100"},
    {PERF_TUNING_CPUCTL, "top-app/cpu.uclamp.min", "0"},
    {PERF_TUNING_CPUCTL, "top-app/cpu.uclamp.latency_sensitive", "0"},
    {PERF_TUNING_CPUCTL, "background/cpu.uclamp.max", "60"},
    {PERF_TUNING_CPUCTL, "system-background/cpu.uclamp.max", "60"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/max_cpus", "1"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/min_cpus", "0"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/not_preferred", "1"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/busy_up_thres", "70"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/busy_down_thres", "35"},
    {PERF_TUNING_CPU, "cpu5/core_ctl/busy_up_thres", "65 65"},
    {PERF_TUNING_CPU, "cpu5/core_ctl/busy_down_thres", "35 35"},
    {PERF_TUNING_BUS_DCVS, "DDR/24091000.qcom,bwmon-ddr/max_freq", "2736000"},
    {PERF_TUNING_BUS_DCVS, "LLCC/240b7400.qcom,bwmon-llcc/max_freq", "806000"},
    {PERF_TUNING_GPU, "idle_timer", "64"},
};

/* Performance: full unlocked SG8350P Qualcomm pineapple performance profile.
 * Write order is safe from Quiet and Balanced:
 *   - downmigrate (75) before upmigrate (85); group_down (75) before group_up (85)
 *   - cpu7 max_cpus (1) before min_cpus (1) */
static const perf_tuning_node_t performance_tuning[] = {
    {PERF_TUNING_WALT, "sched_fmax_cap", "2147483647 2147483647 2147483647 2147483647"},
    {PERF_TUNING_WALT, "sched_max_freq_partial_halt", "2147483647"},
    {PERF_TUNING_WALT, "sched_ravg_window_nr_ticks", "2"},
    {PERF_TUNING_WALT, "sched_min_task_util_for_uclamp", "0"},
    {PERF_TUNING_WALT, "sched_busy_hysteresis_enable_cpus", "255"},
    {PERF_TUNING_WALT, "sched_downmigrate", "75 75 75"},
    {PERF_TUNING_WALT, "sched_upmigrate", "85 85 85"},
    {PERF_TUNING_WALT, "sched_group_downmigrate", "75"},
    {PERF_TUNING_WALT, "sched_group_upmigrate", "85"},
    {PERF_TUNING_WALT, "input_boost/input_boost_freq", "1248000 0 0 0 0 0 0 0"},
    {PERF_TUNING_WALT, "input_boost/input_boost_ms", "100"},
    {PERF_TUNING_CPUCTL, "top-app/cpu.uclamp.min", "10"},
    {PERF_TUNING_CPUCTL, "top-app/cpu.uclamp.latency_sensitive", "1"},
    {PERF_TUNING_CPUCTL, "background/cpu.uclamp.max", "max"},
    {PERF_TUNING_CPUCTL, "system-background/cpu.uclamp.max", "max"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/max_cpus", "1"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/min_cpus", "1"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/not_preferred", "0"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/busy_up_thres", "60"},
    {PERF_TUNING_CPU, "cpu7/core_ctl/busy_down_thres", "30"},
    {PERF_TUNING_CPU, "cpu5/core_ctl/busy_up_thres", "60 60"},
    {PERF_TUNING_CPU, "cpu5/core_ctl/busy_down_thres", "30 30"},
    {PERF_TUNING_BUS_DCVS, "DDR/24091000.qcom,bwmon-ddr/max_freq", "4224000"},
    {PERF_TUNING_BUS_DCVS, "LLCC/240b7400.qcom,bwmon-llcc/max_freq", "1066000"},
    {PERF_TUNING_GPU, "idle_timer", "80"},
};

static const char *tuning_root(const perf_tuning_paths_t *paths, enum perf_tuning_root root) {
    switch (root) {
        case PERF_TUNING_WALT: return paths->walt_root;
        case PERF_TUNING_CPUCTL: return paths->cpuctl_root;
        case PERF_TUNING_CPU: return paths->cpu_root;
        case PERF_TUNING_BUS_DCVS: return paths->bus_dcvs_root;
        case PERF_TUNING_GPU: return paths->gpu_root;
    }
    return NULL;
}

static int write_tuning_node(const perf_tuning_paths_t *paths, const perf_tuning_node_t *node) {
    const char *root = tuning_root(paths, node->root);
    if (!root) return 0;

    char path[1024];
    int length = snprintf(path, sizeof path, "%s/%s", root, node->relative_path);
    if (length < 0 || length >= (int)sizeof path || access(path, F_OK) != 0) return 0;

    FILE *f = fopen(path, "w");
    if (!f) return 0;
    int ok = fprintf(f, "%s\n", node->value) > 0;
    if (fclose(f) != 0) ok = 0;
    return ok;
}

int perf_apply_tuning(const perf_tuning_paths_t *paths, perf_tuning_mode_t mode) {
    if (!paths) return -1;

    const perf_tuning_node_t *nodes = NULL;
    size_t count = 0;
    switch (mode) {
        case PERF_TUNING_QUIET:
            nodes = quiet_tuning;
            count = sizeof quiet_tuning / sizeof quiet_tuning[0];
            break;
        case PERF_TUNING_BALANCED:
            nodes = balanced_tuning;
            count = sizeof balanced_tuning / sizeof balanced_tuning[0];
            break;
        case PERF_TUNING_PERFORMANCE:
            nodes = performance_tuning;
            count = sizeof performance_tuning / sizeof performance_tuning[0];
            break;
        default:
            return -1;
    }

    int written = 0;
    for (size_t i = 0; i < count; i++) written += write_tuning_node(paths, &nodes[i]);
    return written;
}

static int node_prefix_drifted(const char *root, const char *rel, const char *want_prefix) {
    if (!root) return 0;

    char path[1024];
    int length = snprintf(path, sizeof path, "%s/%s", root, rel);
    if (length < 0 || length >= (int)sizeof path || access(path, F_OK) != 0) return 0;

    char buf[128];
    if (read_small(path, buf, sizeof buf) != 0) return 0;
    return strncmp(buf, want_prefix, strlen(want_prefix)) != 0;
}

int perf_tuning_needs_reapply(const perf_tuning_paths_t *paths, perf_tuning_mode_t mode) {
    if (!paths) return 0;
    switch (mode) {
        case PERF_TUNING_QUIET:
            if (node_prefix_drifted(paths->walt_root, "sched_fmax_cap", "1344000")) return 1;
            if (node_prefix_drifted(paths->cpu_root, "cpu7/core_ctl/max_cpus", "0")) return 1;
            if (node_prefix_drifted(paths->bus_dcvs_root, "DDR/24091000.qcom,bwmon-ddr/max_freq",
                                    "1708000")) {
                return 1;
            }
            if (node_prefix_drifted(paths->walt_root, "input_boost/input_boost_ms", "0")) {
                return 1;
            }
            return 0;
        case PERF_TUNING_BALANCED:
            if (node_prefix_drifted(paths->cpu_root, "cpu7/core_ctl/busy_up_thres", "70")) return 1;
            if (node_prefix_drifted(paths->cpu_root, "cpu7/core_ctl/max_cpus", "1")) return 1;
            if (node_prefix_drifted(paths->bus_dcvs_root, "DDR/24091000.qcom,bwmon-ddr/max_freq",
                                    "2736000")) {
                return 1;
            }
            if (node_prefix_drifted(paths->gpu_root, "idle_timer", "64")) return 1;
            return 0;
        case PERF_TUNING_PERFORMANCE:
            if (node_prefix_drifted(paths->walt_root, "sched_fmax_cap", "2147483647")) return 1;
            if (node_prefix_drifted(paths->cpu_root, "cpu7/core_ctl/min_cpus", "1")) return 1;
            if (node_prefix_drifted(paths->bus_dcvs_root, "DDR/24091000.qcom,bwmon-ddr/max_freq",
                                    "4224000")) {
                return 1;
            }
            return 0;
    }
    return 0;
}

static int valid_policy_index(const perf_dev_t *dev, int index) {
    return dev && index >= 0 && index < dev->policy_count;
}

int perf_open(perf_dev_t *out, const char *cpufreq_root, const char *gpu_root) {
    if (!out || !cpufreq_root || !gpu_root) return -1;

    perf_dev_t candidate;
    memset(&candidate, 0, sizeof candidate);

    DIR *d = opendir(cpufreq_root);
    if (!d) return -1;

    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "policy", 6) != 0) continue;

        char *end = NULL;
        long index = strtol(e->d_name + 6, &end, 10);
        if (end == e->d_name + 6 || *end != '\0' || index < 0 || index > 9999) continue;
        if (candidate.policy_count >= PERF_MAX_POLICIES) {
            closedir(d);
            return -1;
        }
        candidate.policies[candidate.policy_count++].index = (int)index;
    }
    closedir(d);

    if (candidate.policy_count == 0) return -1;

    for (int i = 1; i < candidate.policy_count; i++) {
        perf_policy_dev_t policy = candidate.policies[i];
        int j = i;
        while (j > 0 && candidate.policies[j - 1].index > policy.index) {
            candidate.policies[j] = candidate.policies[j - 1];
            j--;
        }
        candidate.policies[j] = policy;
    }

    for (int i = 0; i < candidate.policy_count; i++) {
        perf_policy_dev_t *policy = &candidate.policies[i];
        int a = snprintf(policy->max_path, sizeof policy->max_path, "%s/policy%d/scaling_max_freq",
                         cpufreq_root, policy->index);
        int b = snprintf(policy->min_path, sizeof policy->min_path, "%s/policy%d/scaling_min_freq",
                         cpufreq_root, policy->index);
        int c = snprintf(policy->cpuinfo_max_path, sizeof policy->cpuinfo_max_path,
                         "%s/policy%d/cpuinfo_max_freq", cpufreq_root, policy->index);
        int d = snprintf(policy->cpuinfo_min_path, sizeof policy->cpuinfo_min_path,
                         "%s/policy%d/cpuinfo_min_freq", cpufreq_root, policy->index);
        if (a < 0 || a >= (int)sizeof policy->max_path ||
            b < 0 || b >= (int)sizeof policy->min_path ||
            c < 0 || c >= (int)sizeof policy->cpuinfo_max_path ||
            d < 0 || d >= (int)sizeof policy->cpuinfo_min_path ||
            access(policy->max_path, F_OK) != 0 || access(policy->min_path, F_OK) != 0 ||
            access(policy->cpuinfo_max_path, F_OK) != 0) {
            return -1;
        }
        if (access(policy->cpuinfo_min_path, F_OK) != 0) {
            policy->cpuinfo_min_path[0] = '\0';
        }
    }

    int a = snprintf(candidate.gpu_max_path, sizeof candidate.gpu_max_path,
                     "%s/devfreq/max_freq", gpu_root);
    int b = snprintf(candidate.gpu_bins_path, sizeof candidate.gpu_bins_path,
                     "%s/devfreq/available_frequencies", gpu_root);
    if (a < 0 || a >= (int)sizeof candidate.gpu_max_path ||
        b < 0 || b >= (int)sizeof candidate.gpu_bins_path ||
        access(candidate.gpu_max_path, F_OK) != 0) {
        return -1;
    }

    *out = candidate;
    return 0;
}

int perf_read_policy_max(const perf_dev_t *dev, int index, long *out_khz) {
    if (!valid_policy_index(dev, index) || !out_khz) return -1;
    return read_long(dev->policies[index].max_path, out_khz);
}

int perf_read_policy_min(const perf_dev_t *dev, int index, long *out_khz) {
    if (!valid_policy_index(dev, index) || !out_khz) return -1;
    return read_long(dev->policies[index].min_path, out_khz);
}

int perf_read_policy_cpuinfo_min(const perf_dev_t *dev, int index, long *out_khz) {
    if (!valid_policy_index(dev, index) || !out_khz) return -1;
    if (dev->policies[index].cpuinfo_min_path[0] != '\0') {
        return read_long(dev->policies[index].cpuinfo_min_path, out_khz);
    }
    return read_long(dev->policies[index].min_path, out_khz);
}

int perf_read_policy_cpuinfo_max(const perf_dev_t *dev, int index, long *out_khz) {
    if (!valid_policy_index(dev, index) || !out_khz) return -1;
    return read_long(dev->policies[index].cpuinfo_max_path, out_khz);
}

int perf_write_policy_max(const perf_dev_t *dev, int index, long khz) {
    if (!valid_policy_index(dev, index)) return -1;
    return write_long(dev->policies[index].max_path, khz);
}

int perf_read_gpu_max(const perf_dev_t *dev, long *out_hz) {
    if (!dev || !out_hz) return -1;
    return read_long(dev->gpu_max_path, out_hz);
}

int perf_write_gpu_max(const perf_dev_t *dev, long hz) {
    if (!dev) return -1;
    return write_long(dev->gpu_max_path, hz);
}

int perf_read_gpu_bins(const perf_dev_t *dev, long *bins, size_t n, size_t *out_count) {
    if (!dev || !bins || !out_count || n == 0) return -1;

    char buf[2048];
    if (read_small(dev->gpu_bins_path, buf, sizeof buf) != 0 || buf[0] == '\0') return -1;

    size_t count = 0;
    char *save = NULL;
    for (char *token = strtok_r(buf, " \t", &save); token;
         token = strtok_r(NULL, " \t", &save)) {
        if (count >= n) return -1;

        char *end = NULL;
        long value = strtol(token, &end, 10);
        if (end == token || *end != '\0') return -1;
        bins[count++] = value;
    }

    if (count == 0) return -1;
    *out_count = count;
    return 0;
}

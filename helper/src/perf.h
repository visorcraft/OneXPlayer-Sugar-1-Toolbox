#ifndef SUGARTOOLBOX_PERF_H
#define SUGARTOOLBOX_PERF_H

#include <stddef.h>

#include "perf_policy.h"

#define PERF_MAX_POLICIES 16

typedef struct {
    int index;
    char max_path[512];
    char min_path[512];
    char cpuinfo_min_path[512];
    char cpuinfo_max_path[512];
} perf_policy_dev_t;

typedef struct {
    perf_policy_dev_t policies[PERF_MAX_POLICIES];
    int policy_count;
    char gpu_max_path[512];
    char gpu_bins_path[512];
} perf_dev_t;

typedef struct {
    const char *walt_root;     /* /proc/sys/walt */
    const char *cpuctl_root;   /* /dev/cpuctl */
    const char *cpu_root;      /* /sys/devices/system/cpu */
    const char *bus_dcvs_root; /* /sys/devices/system/cpu/bus_dcvs */
    const char *gpu_root;      /* /sys/class/kgsl/kgsl-3d0 */
} perf_tuning_paths_t;

/* Thin sysfs access only. Validation and cap arithmetic belong to perf_policy. */
int perf_open(perf_dev_t *out, const char *cpufreq_root, const char *gpu_root);
int perf_read_policy_max(const perf_dev_t *dev, int index, long *out_khz);
int perf_read_policy_min(const perf_dev_t *dev, int index, long *out_khz);
int perf_read_policy_cpuinfo_min(const perf_dev_t *dev, int index, long *out_khz);
int perf_read_policy_cpuinfo_max(const perf_dev_t *dev, int index, long *out_khz);
int perf_write_policy_max(const perf_dev_t *dev, int index, long khz);
int perf_read_gpu_max(const perf_dev_t *dev, long *out_hz);
int perf_write_gpu_max(const perf_dev_t *dev, long hz);
int perf_read_gpu_bins(const perf_dev_t *dev, long *bins, size_t n, size_t *out_count);
int perf_apply_tuning(const perf_tuning_paths_t *paths, perf_tuning_mode_t mode);
int perf_tuning_needs_reapply(const perf_tuning_paths_t *paths, perf_tuning_mode_t mode);

#endif /* SUGARTOOLBOX_PERF_H */

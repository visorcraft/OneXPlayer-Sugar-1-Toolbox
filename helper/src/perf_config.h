#ifndef SUGARTOOLBOX_PERF_CONFIG_H
#define SUGARTOOLBOX_PERF_CONFIG_H

#include <stddef.h>

/* Missing, unreadable or corrupt mode files fall back to the mode that caps
 * nothing, so a bad file can never slow the device. */
int perf_config_load(const char *path, int *out_mode_index);
int perf_config_save(const char *path, int mode_index);

/* Publishes actual cpufreq policy IDs and caps for the thermal guard. */
int perf_restore_publish(const char *path, const int *policy_indices,
                         const long *policy_khz, size_t n_policy, long gpu_hz);
int perf_restore_clear(const char *path);

#endif /* SUGARTOOLBOX_PERF_CONFIG_H */

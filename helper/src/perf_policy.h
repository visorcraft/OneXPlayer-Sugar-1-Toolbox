#ifndef SUGARTOOLBOX_PERF_POLICY_H
#define SUGARTOOLBOX_PERF_POLICY_H

#include <stddef.h>

typedef enum {
    PERF_TUNING_QUIET = 0,
    PERF_TUNING_BALANCED = 1,
    PERF_TUNING_PERFORMANCE = 2,
} perf_tuning_mode_t;

/* Pure performance-mode selection and frequency cap arithmetic. */
typedef struct {
    const char *name;
    int cpu_percent;          /* 1..100 fallback and uncapped check (100) */
    long gpu_hz;              /* requested GPU cap; snapped down to a real bin */
    int power_save;           /* 0 or 1, for `cmd power set-mode` */
    perf_tuning_mode_t tuning;
    /* Per-cluster SG8350P OPP-exact ceilings in kHz (0 = fall back to cpu_percent). */
    long policy0_max_khz;
    long policy2_max_khz;
    long policy5_max_khz;
    long policy7_max_khz;
} perf_mode_t;

typedef struct {
    int mode_index;    /* index into the mode table, -1 when unknown */
    int power_save;
} perf_caps_t;

int perf_policy_mode_count(void);
int perf_policy_mode_at(int index, perf_mode_t *out);
int perf_policy_lookup(const char *name, perf_mode_t *out);

int perf_policy_cpu_cap(const perf_mode_t *mode, long policy_min_khz,
                        long policy_max_khz, long *out_khz);
int perf_policy_cpu_cap_for_policy(const perf_mode_t *mode, int policy_index,
                                   long policy_min_khz, long policy_max_khz,
                                   long *out_khz);
int perf_policy_gpu_cap(const perf_mode_t *mode, const long *bins, size_t n_bins,
                        long *out_hz);

/* Whether the value the kernel holds after a write is acceptable.
 *
 * A cap may only ever come back at or below what was asked for: the kernel
 * snaps a written maximum down to the nearest OPP it actually supports, and
 * the thermal guard may hold a lower floor clamp during an overtemperature
 * event. A value above the request is refused, because it means the write
 * did not take (for example, while a transient perf boost held the floor up).
 *
 * Returns 0 when acceptable and -1 otherwise. */
int perf_policy_cap_accepted(long requested, long actual);

#endif /* SUGARTOOLBOX_PERF_POLICY_H */

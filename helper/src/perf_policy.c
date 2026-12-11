#include "perf_policy.h"

#include <string.h>

/* Calibrated against measured SG8350P (Snapdragon G3 Gen 3 / pineapple) OPP
 * tables:
 *   policy0 (2x A520):  364.8..2265.6 MHz
 *   policy2 (3x A720):  499.2..3148.8 MHz
 *   policy5 (2x A720):  499.2..2956.8 MHz
 *   policy7 (1x X4):    480.0..3302.4 MHz
 *   Adreno 750 GPU:     231..1050 MHz (14 bins)
 *
 * Quiet targets silent zero-RPM operation and maximum battery life (Power Save
 * enabled, Cortex-X4 paused via core_ctl, sub-knee OPPs cutting CPU load draw
 * by ~80%). Balanced targets the TSMC N4P voltage/efficiency knee (~85% peak
 * CPU throughput at ~27 C lower core hotspot, matching handheld ~5-6 W gaming).
 * Performance leaves every cluster and GPU fully uncapped. */
static const perf_mode_t modes[] = {
    {"quiet", 50, 366000000, 1, PERF_TUNING_QUIET, 1344000, 1612800, 1497600, 1593600},
    {"balanced", 78, 680000000, 0, PERF_TUNING_BALANCED, 1804800, 2438400, 2246400, 2630400},
    {"performance", 100, 1050000000, 0, PERF_TUNING_PERFORMANCE, 0, 0, 0, 0},
};

int perf_policy_mode_count(void) {
    return (int)(sizeof modes / sizeof modes[0]);
}

int perf_policy_mode_at(int index, perf_mode_t *out) {
    if (!out || index < 0 || index >= perf_policy_mode_count()) return -1;
    *out = modes[index];
    return 0;
}

int perf_policy_lookup(const char *name, perf_mode_t *out) {
    if (!name || !out) return -1;

    for (int i = 0; i < perf_policy_mode_count(); i++) {
        if (strcmp(name, modes[i].name) == 0) {
            *out = modes[i];
            return 0;
        }
    }
    return -1;
}

int perf_policy_cpu_cap(const perf_mode_t *mode, long policy_min_khz,
                        long policy_max_khz, long *out_khz) {
    if (!mode || !out_khz || policy_min_khz <= 0 || policy_max_khz < policy_min_khz ||
        mode->cpu_percent < 1 || mode->cpu_percent > 100) {
        return -1;
    }

    long cap = policy_max_khz * mode->cpu_percent / 100;
    if (cap < policy_min_khz) cap = policy_min_khz;
    if (cap > policy_max_khz) cap = policy_max_khz;
    *out_khz = cap;
    return 0;
}

int perf_policy_cpu_cap_for_policy(const perf_mode_t *mode, int policy_index,
                                   long policy_min_khz, long policy_max_khz,
                                   long *out_khz) {
    if (!mode || !out_khz || policy_min_khz <= 0 || policy_max_khz < policy_min_khz ||
        mode->cpu_percent < 1 || mode->cpu_percent > 100) {
        return -1;
    }

    long target = 0;
    switch (policy_index) {
        case 0: target = mode->policy0_max_khz; break;
        case 2: target = mode->policy2_max_khz; break;
        case 5: target = mode->policy5_max_khz; break;
        case 7: target = mode->policy7_max_khz; break;
        default: target = 0; break;
    }

    if (target <= 0) {
        return perf_policy_cpu_cap(mode, policy_min_khz, policy_max_khz, out_khz);
    }

    if (target < policy_min_khz) target = policy_min_khz;
    if (target > policy_max_khz) target = policy_max_khz;
    *out_khz = target;
    return 0;
}

int perf_policy_gpu_cap(const perf_mode_t *mode, const long *bins, size_t n_bins,
                        long *out_hz) {
    if (!mode || !bins || !out_hz || n_bins == 0) return -1;

    int found = 0;
    long cap = 0;
    for (size_t i = 0; i < n_bins; i++) {
        if (bins[i] > mode->gpu_hz) continue;
        if (!found || bins[i] > cap) {
            cap = bins[i];
            found = 1;
        }
    }

    if (!found) return -1;
    *out_hz = cap;
    return 0;
}

int perf_policy_cap_accepted(long requested, long actual) {
    if (requested <= 0 || actual <= 0) return -1;
    return actual <= requested ? 0 : -1;
}

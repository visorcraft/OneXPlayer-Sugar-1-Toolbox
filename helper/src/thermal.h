#ifndef SUGARTOOLBOX_THERMAL_H
#define SUGARTOOLBOX_THERMAL_H

/*
 * Thermal zone discovery and reading.
 *
 * Zones are matched by their `type` file, never by their number: the
 * numbering shifts between kernels and the names do not. Only cpuss-*,
 * cpu-<n>-* and gpuss-* are kept. That is 27 zones on this device, and it
 * deliberately excludes cam-flash-therm, which reports 107 C on a unit with
 * no camera.
 */

#define THERMAL_MAX_ZONES 64

typedef struct {
    char path[512]; /* e.g. /sys/class/thermal/thermal_zone10 */
    char type[64];  /* e.g. cpuss-0 */
} thermal_zone_t;

typedef struct {
    thermal_zone_t zones[THERMAL_MAX_ZONES];
    int count;
    /* Set when the scan stopped at THERMAL_MAX_ZONES with more thermal_zone*
     * directories still to look at. The set is then short of what the kernel
     * exposes, and the caller has to say so rather than read a hottest value
     * that quietly ignores the rest. */
    int truncated;
} thermal_set_t;

/* Scans root (normally /sys/class/thermal) for thermal_zone* directories.
 * Returns 0 on success, -1 on a null argument or an unreadable root. */
int thermal_discover(thermal_set_t *out, const char *root);

/* Reads every zone and leaves the hottest sane value in *out_mc,
 * millidegrees. Readings at or below 1 C and at or above 150 C are dropped:
 * an absent sensor reports 0 or a large negative, and no real die reads past
 * 150 C. Returns 0 on success, -1 when no zone gave a sane reading, in which
 * case *out_mc is set to 0. */
int thermal_read_hottest(const thermal_set_t *set, int *out_mc);

#endif /* SUGARTOOLBOX_THERMAL_H */

#include "fan_policy.h"

#include <string.h>

static int clamp_duty(int d) {
    if (d < 0) return 0;
    if (d > FAN_DUTY_MAX) return FAN_DUTY_MAX;
    return d;
}

/* Silent zero-RPM curve used for FAN_MODE_QUIET and when Auto fan is paired
 * with Quiet performance mode: keeps the fans completely off below 58 C and
 * still hits 99% at 80 C to agree with Thermal Guard v1.4. */
static const fan_curve_point_t quiet_curve[] = {
    {0, 0},
    {58, 20},
    {66, 35},
    {73, 60},
    {80, 99},
};

int fan_policy_default_config(fan_config_t *out) {
    if (!out) return -1;

    memset(out, 0, sizeof *out);
    out->mode = FAN_MODE_AUTO;
    out->manual_duty = 20;

    /* Zero-RPM idle below 50 C, smooth ramp under sustained load, and 99% at
     * 80 C matching Thermal Guard v1.4's fan override band. */
    out->curve_len = 6;
    out->curve[0] = (fan_curve_point_t){0, 0};
    out->curve[1] = (fan_curve_point_t){50, 20};
    out->curve[2] = (fan_curve_point_t){58, 35};
    out->curve[3] = (fan_curve_point_t){65, 50};
    out->curve[4] = (fan_curve_point_t){72, 70};
    out->curve[5] = (fan_curve_point_t){80, 99};
    return 0;
}

/* Index of the curve point that applies at t degrees, or -1 when t is below
 * the first bound. The curve is ascending by temp_c, so the first point above
 * t ends the search. */
static int point_index_for(const fan_curve_point_t *curve, int curve_len, int t) {
    int idx = -1;
    for (int i = 0; i < curve_len; i++) {
        if (curve[i].temp_c > t) break;
        idx = i;
    }
    return idx;
}

static int eval_curve(const fan_curve_point_t *curve, int curve_len,
                      int hottest_mc, int current_duty) {
    if (!curve || curve_len <= 0) return 0;

    int t = hottest_mc / 1000;
    int idx = point_index_for(curve, curve_len, t);
    int base = (idx < 0) ? curve[0].duty : curve[idx].duty;

    /* Nothing to hold back: unknown current duty, or the temperature wants
     * at least as much as is already being written. Stepping up is immediate,
     * which is what keeps the 80 C band from ever being delayed. */
    if (current_duty < 0 || base >= current_duty) return clamp_duty(base);

    /* Stepping down. Find the boundary that produced current_duty and only
     * drop once the temperature is FAN_HYSTERESIS_C below it. */
    for (int i = 0; i < curve_len; i++) {
        if (curve[i].duty != current_duty) continue;
        if (t < curve[i].temp_c - FAN_HYSTERESIS_C) return clamp_duty(base);
        return clamp_duty(current_duty);
    }

    /* current_duty is not a duty this curve produces, so there is no
     * boundary to wait on. */
    return clamp_duty(base);
}

static int use_quiet_curve(const fan_config_t *cfg, int perf_quiet) {
    if (cfg->mode == FAN_MODE_QUIET) return 1;
    if (cfg->mode == FAN_MODE_AUTO && perf_quiet) return 1;
    return 0;
}

int fan_policy_floor_for_perf(const fan_config_t *cfg, int perf_quiet,
                              int hottest_mc, int current_duty) {
    if (!cfg || cfg->curve_len <= 0) return 0;
    if (use_quiet_curve(cfg, perf_quiet)) {
        return eval_curve(quiet_curve, (int)(sizeof quiet_curve / sizeof quiet_curve[0]),
                          hottest_mc, current_duty);
    }
    return eval_curve(cfg->curve, cfg->curve_len, hottest_mc, current_duty);
}

int fan_policy_floor(const fan_config_t *cfg, int hottest_mc, int current_duty) {
    return fan_policy_floor_for_perf(cfg, 0, hottest_mc, current_duty);
}

int fan_policy_duty_for_perf(const fan_config_t *cfg, int perf_quiet,
                             int hottest_mc, int current_duty) {
    if (!cfg) return 0;

    int floor_duty = fan_policy_floor_for_perf(cfg, perf_quiet, hottest_mc, current_duty);
    int mode_duty;

    switch (cfg->mode) {
        case FAN_MODE_QUIET:
            mode_duty = floor_duty;
            break;
        case FAN_MODE_QUICK:
            mode_duty = FAN_DUTY_MAX;
            break;
        case FAN_MODE_MANUAL:
            mode_duty = clamp_duty(cfg->manual_duty);
            break;
        case FAN_MODE_AUTO:
        default:
            mode_duty = floor_duty;
            break;
    }

    return clamp_duty(mode_duty > floor_duty ? mode_duty : floor_duty);
}

int fan_policy_duty(const fan_config_t *cfg, int hottest_mc, int current_duty) {
    return fan_policy_duty_for_perf(cfg, 0, hottest_mc, current_duty);
}

int fan_policy_parse_mode(const char *s, fan_mode_t *out) {
    if (!s || !out) return -1;

    if (strcmp(s, "auto") == 0) { *out = FAN_MODE_AUTO; return 0; }
    if (strcmp(s, "quiet") == 0) { *out = FAN_MODE_QUIET; return 0; }
    if (strcmp(s, "quick") == 0) { *out = FAN_MODE_QUICK; return 0; }
    if (strcmp(s, "manual") == 0) { *out = FAN_MODE_MANUAL; return 0; }
    return -1;
}

const char *fan_policy_mode_name(fan_mode_t mode) {
    switch (mode) {
        case FAN_MODE_QUIET:
            return "quiet";
        case FAN_MODE_QUICK:
            return "quick";
        case FAN_MODE_MANUAL:
            return "manual";
        case FAN_MODE_AUTO:
        default:
            return "auto";
    }
}

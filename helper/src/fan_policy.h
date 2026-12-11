#ifndef SUGARTOOLBOX_FAN_POLICY_H
#define SUGARTOOLBOX_FAN_POLICY_H

/*
 * Fan policy: given a configuration and the hottest CPU or GPU temperature,
 * what duty cycle should be written to fan1_state?
 *
 * Pure decision logic with no I/O, so it can be tested on the host without
 * a device. The caller owns reading sensors and writing the fan.
 */

/* fan1_state clamps to 0..99. Writing 100 reads back 99; there is no 100. */
#define FAN_DUTY_MAX 99

/* Stepping the duty down needs the temperature to fall this far below the
 * boundary that produced it, so a device idling on a zero-RPM or step boundary
 * does not cycle the fan every few seconds. Stepping up is never delayed. */
#define FAN_HYSTERESIS_C 4

#define FAN_CURVE_MAX_POINTS 8

typedef enum {
    FAN_MODE_AUTO = 0,
    FAN_MODE_QUIET,
    FAN_MODE_QUICK,
    FAN_MODE_MANUAL
} fan_mode_t;

typedef struct {
    int temp_c; /* lower bound, inclusive */
    int duty;   /* 0..FAN_DUTY_MAX */
} fan_curve_point_t;

typedef struct {
    fan_mode_t mode;
    int manual_duty; /* 0..FAN_DUTY_MAX, used only by FAN_MODE_MANUAL */
    fan_curve_point_t curve[FAN_CURVE_MAX_POINTS];
    int curve_len; /* ascending by temp_c */
} fan_config_t;

/* Fills the default configuration. Returns 0 on success, -1 on a null out. */
int fan_policy_default_config(fan_config_t *out);

/* The duty the temperature demands, ignoring the selected mode.
 * current_duty may be -1 when unknown, which disables hysteresis. */
int fan_policy_floor(const fan_config_t *cfg, int hottest_mc, int current_duty);

/* Temperature floor taking performance mode into account: when Fan mode is
 * auto and Performance mode is quiet (perf_quiet != 0), uses the quieter
 * zero-RPM curve (0% below 58 C) while preserving the 80 C -> 99% ceiling. */
int fan_policy_floor_for_perf(const fan_config_t *cfg, int perf_quiet,
                              int hottest_mc, int current_duty);

/* The duty to write: the larger of the mode's own duty and the floor. */
int fan_policy_duty(const fan_config_t *cfg, int hottest_mc, int current_duty);
int fan_policy_duty_for_perf(const fan_config_t *cfg, int perf_quiet,
                             int hottest_mc, int current_duty);

/* Exact, case-sensitive match. Returns 0 on success, -1 for an unknown name. */
int fan_policy_parse_mode(const char *s, fan_mode_t *out);

/* Never NULL. */
const char *fan_policy_mode_name(fan_mode_t mode);

#endif /* SUGARTOOLBOX_FAN_POLICY_H */

#ifndef SUGARTOOLBOX_POWER_POLICY_H
#define SUGARTOOLBOX_POWER_POLICY_H

/*
 * Validation for the two battery nodes, before anything reaches the driver.
 *
 * The driver clamps and rejects on its own, but this module clamps first so
 * nothing outside the accepted range is ever written, and so the caller can
 * tell the user what actually happened rather than what was asked for.
 *
 * Measured on this device:
 *   max_capacity  accepts 1-100. Above 100 clamps to 100. Writing 0 is
 *                 rejected outright and the previous value stands.
 *   bypass_mode   accepts 0-1. 2 clamps to 1.
 *   The two are independent: bypass_mode=1 was accepted at max_capacity 100,
 *                 80 and 60, with no precondition between them.
 */

#define POWER_CAPACITY_MIN 1
#define POWER_CAPACITY_MAX 100

typedef struct {
    int bypass;       /* 0 or 1, what the user asked for */
    int max_capacity; /* 1..100, what the user asked for */
} power_want_t;

/* Clamp a requested charge limit into the range the driver accepts.
 * Returns 0 on success and leaves the clamped value in *out.
 * Returns -1 when the request cannot be honoured at all — anything below
 * POWER_CAPACITY_MIN, which the driver rejects — and leaves *out untouched. */
int power_policy_clamp_capacity(int requested, int *out);

/* Clamp a requested bypass mode into 0..1. Returns 0 on success. */
int power_policy_clamp_bypass(int requested, int *out);

/* Whether bypass may be on at all.
 *
 * Bypass routes power around the battery, so with no charger the device has
 * no source. This is 1 when a charger is online and 0 otherwise, and the
 * helper refuses to enable bypass without it. */
int power_policy_bypass_allowed(int charger_online);

/* Parse a command argument and clamp it, without the truncation a cast
 * would introduce.
 *
 * A caller that does `strtol` and casts the result to int before validating
 * turns 4294967297 into 1, so a nonsense request becomes "bypass on". These
 * refuse anything that does not fit an int, and clamp what does.
 *
 * Returns 0 on success with the clamped value in *out, and -1 for a null
 * argument, text that is not a whole decimal number, a value that does not
 * fit an int, or a capacity below POWER_CAPACITY_MIN. *out is untouched on
 * failure. */
int power_policy_parse_bypass(const char *arg, int *out);
int power_policy_parse_capacity(const char *arg, int *out);

/* What the charger watcher should do about bypass this round. */
typedef enum {
    POWER_WATCH_KEEP = 0,  /* leave bypass alone */
    POWER_WATCH_TURN_OFF,  /* write bypass_mode 0 now */
} power_watch_t;

/* Decide whether bypass has to be turned off.
 *
 * charger_known is 0 when the supply directory could not be read, in which
 * case charger_online is ignored and treated as offline. bypass_known is 0
 * when bypass_mode could not be read.
 *
 * A charger that is online settles it: keep. Otherwise bypass goes off if it
 * is on, and also if it could not be read — doubt resolves towards off,
 * because writing 0 is always safe and leaving an unreadable node alone is
 * not. */
power_watch_t power_policy_watch(int charger_known, int charger_online,
                                 int bypass_known, int bypass_now);

#endif /* SUGARTOOLBOX_POWER_POLICY_H */

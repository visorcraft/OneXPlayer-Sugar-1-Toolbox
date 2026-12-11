#include "power_policy.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>

int power_policy_clamp_capacity(int requested, int *out) {
    if (!out) return -1;

    /* Below the minimum the driver rejects the write and the previous value
     * stands, so there is nothing to clamp to. */
    if (requested < POWER_CAPACITY_MIN) return -1;

    *out = requested > POWER_CAPACITY_MAX ? POWER_CAPACITY_MAX : requested;
    return 0;
}

int power_policy_clamp_bypass(int requested, int *out) {
    if (!out) return -1;

    *out = requested > 1 ? 1 : (requested < 0 ? 0 : requested);
    return 0;
}

int power_policy_bypass_allowed(int charger_online) {
    return charger_online ? 1 : 0;
}

/* Whole decimal number only, and only if it fits an int.
 *
 * strtol skips leading whitespace and accepts a sign, so both are refused
 * here: the protocol is a fixed two-word line and anything else is not a
 * value we were asked for. */
static int parse_int(const char *arg, int *out) {
    if (!arg || !out) return -1;
    if (*arg == '\0' || *arg == ' ' || *arg == '\t') return -1;

    errno = 0;
    char *end = NULL;
    long v = strtol(arg, &end, 10);

    if (end == arg || *end != '\0') return -1;
    if (errno == ERANGE || v < INT_MIN || v > INT_MAX) return -1;

    *out = (int)v;
    return 0;
}

int power_policy_parse_bypass(const char *arg, int *out) {
    int v = 0;
    if (parse_int(arg, &v) != 0) return -1;
    return power_policy_clamp_bypass(v, out);
}

int power_policy_parse_capacity(const char *arg, int *out) {
    int v = 0;
    if (parse_int(arg, &v) != 0) return -1;
    return power_policy_clamp_capacity(v, out);
}

power_watch_t power_policy_watch(int charger_known, int charger_online,
                                 int bypass_known, int bypass_now) {
    if (charger_known && charger_online) return POWER_WATCH_KEEP;

    /* No charger, or no way to tell. Off is always safe to write, so an
     * unreadable node is treated as possibly on. */
    if (!bypass_known || bypass_now) return POWER_WATCH_TURN_OFF;
    return POWER_WATCH_KEEP;
}

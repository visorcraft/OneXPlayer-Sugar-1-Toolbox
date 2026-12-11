#include "display_policy.h"

#include <string.h>

int display_policy_parse(const char *arg, int *out_state, int *out_is_reset) {
    if (!arg || !out_state || !out_is_reset) return -1;

    if (strcmp(arg, "reset") == 0) {
        *out_state = -1;
        *out_is_reset = 1;
        return 0;
    }

    if (arg[0] < '0' || arg[0] > '3' || arg[1] != '\0') return -1;

    *out_state = arg[0] - '0';
    *out_is_reset = 0;
    return 0;
}

int display_policy_name(int state, const char **out) {
    static const char *const names[] = {
        "PRIMARY_MODE", "SECONDARY_MODE", "PRIMARY_ONLY", "SECONDARY_ONLY",
    };

    if (!out || state < 0 || state >= (int)(sizeof names / sizeof names[0])) return -1;

    *out = names[state];
    return 0;
}

int display_policy_parse_focus(const char *arg, int *out_display_id) {
    if (!arg || !out_display_id) return -1;
    if ((arg[0] != '0' && arg[0] != '1') || arg[1] != '\0') return -1;

    *out_display_id = arg[0] - '0';
    return 0;
}

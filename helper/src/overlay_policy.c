#include "overlay_policy.h"

#include <string.h>

int overlay_policy_package_allowed(const char *package_name) {
    if (!package_name) return -1;
    return strcmp(package_name, "com.visorcraft.sugar1toolbox") == 0 ? 0 : -1;
}

int overlay_policy_readback_allowed(const char *output) {
    static const char allowed[] = "SYSTEM_ALERT_WINDOW: allow";
    if (!output || strncmp(output, allowed, sizeof allowed - 1) != 0) return -1;

    const char *suffix = output + sizeof allowed - 1;
    if (*suffix == '\0') return 0;
    if (*suffix == '\n') return suffix[1] == '\0' ? 0 : -1;
    if (*suffix != ';' && *suffix != ' ') return -1;

    const char *newline = strchr(suffix, '\n');
    return !newline || newline[1] == '\0' ? 0 : -1;
}

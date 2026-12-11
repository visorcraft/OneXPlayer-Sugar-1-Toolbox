#define _POSIX_C_SOURCE 200809L

#include "display.h"

#include <stdio.h>
#include <string.h>

#include "command.h"

int display_set_state(const char *cmd_path, int state) {
    if (!cmd_path) return -1;

    char arg[32];
    snprintf(arg, sizeof arg, "%d", state);
    char *argv[] = {"cmd", "device_state", "state", arg, NULL};
    return run_command(cmd_path, argv, NULL, 0) == 0 ? 0 : -1;
}

int display_reset_state(const char *cmd_path) {
    if (!cmd_path) return -1;

    char *argv[] = {"cmd", "device_state", "state", "reset", NULL};
    return run_command(cmd_path, argv, NULL, 0) == 0 ? 0 : -1;
}

int display_read_state(const char *cmd_path, int *out_state) {
    if (!cmd_path || !out_state) return -1;

    char output[64];
    char *argv[] = {"cmd", "device_state", "print-state", NULL};
    if (run_command(cmd_path, argv, output, sizeof output) != 0) return -1;

    size_t len = strlen(output);
    if (len == 2 && output[1] == '\n') len = 1;
    if (len != 1 || output[0] < '0' || output[0] > '3') return -1;

    *out_state = output[0] - '0';
    return 0;
}

static int parse_positive_tx(const char *s, int *out_tx) {
    if (!s || !out_tx) return -1;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) len--;
    if (len == 0 || len > 5) return -1;
    int val = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        val = val * 10 + (s[i] - '0');
    }
    if (val <= 0 || val > 9999) return -1;
    *out_tx = val;
    return 0;
}

int display_focus(const char *service_path, const char *env_path,
                  const char *app_process_path, const char *jar_path,
                  int display_id, int *cached_tx) {
    if (!service_path || !env_path || !app_process_path || !jar_path) return -1;
    if (display_id != 0 && display_id != 1) return -1;

    char classpath[512];
    int cp_len = snprintf(classpath, sizeof classpath, "CLASSPATH=%s", jar_path);
    if (cp_len <= 0 || (size_t)cp_len >= sizeof classpath) return -1;

    int tx = (cached_tx && *cached_tx > 0) ? *cached_tx : 0;
    if (tx <= 0) {
        char tx_out[64];
        char *tx_argv[] = {
            "env", classpath, (char *)app_process_path, "/system/bin",
            "DisplayFocus", "tx", NULL,
        };
        if (run_command(env_path, tx_argv, tx_out, sizeof tx_out) == 0 &&
            parse_positive_tx(tx_out, &tx) == 0) {
            if (cached_tx) *cached_tx = tx;
        } else {
            tx = 0;
        }
    }

    char disp_arg[8];
    snprintf(disp_arg, sizeof disp_arg, "%d", display_id);

    if (tx > 0) {
        char tx_arg[16];
        snprintf(tx_arg, sizeof tx_arg, "%d", tx);
        char *svc_argv[] = {
            "service", "call", "activity_task", tx_arg, "i32", disp_arg, NULL,
        };
        if (run_command(service_path, svc_argv, NULL, 0) == 0) return 0;
        if (cached_tx) *cached_tx = 0;
    }

    char *fallback_argv[] = {
        "env", classpath, (char *)app_process_path, "/system/bin",
        "DisplayFocus", "focus", disp_arg, NULL,
    };
    return run_command(env_path, fallback_argv, NULL, 0) == 0 ? 0 : -1;
}

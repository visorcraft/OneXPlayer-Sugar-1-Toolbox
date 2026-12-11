#include "protocol.h"

#include "display_policy.h"
#include "perf_policy.h"

#include <stdio.h>
#include <string.h>

/* Commands that mean nothing without their argument. A line that carries one
 * of them alone is not a request this protocol defines, so it is refused
 * here rather than passed on for the daemon to guess at. */
static int needs_argument(const char *cmd) {
    return strcmp(cmd, "set-perf-mode") == 0 ||
           strcmp(cmd, "set-light-power") == 0 ||
           strcmp(cmd, "set-light-brightness") == 0 ||
           strcmp(cmd, "set-light-color") == 0 ||
           strcmp(cmd, "set-light-effect") == 0 ||
           strcmp(cmd, "set-display-state") == 0 ||
           strcmp(cmd, "focus-display") == 0 ||
           strcmp(cmd, "set-gamepad") == 0 ||
           strcmp(cmd, "grant-overlay") == 0 ||
           strcmp(cmd, "set-keymap") == 0 ||
           strcmp(cmd, "fusion-touch") == 0 ||
           strcmp(cmd, "fusion-panels") == 0;
}

static int needs_two_arguments(const char *cmd) {
    return strcmp(cmd, "set-gamepad") == 0 || strcmp(cmd, "set-keymap") == 0 ||
           strcmp(cmd, "fusion-start") == 0;
}

int proto_parse(const char *line, proto_req_t *out) {
    if (!line || !out) return -1;

    size_t len = strlen(line);
    if (len == 0 || len >= PROTO_MAX_LINE) return -1;

    memset(out, 0, sizeof *out);

    const char *sp1 = strchr(line, ' ');
    if (!sp1) return -1;

    size_t token_len = (size_t)(sp1 - line);
    if (token_len == 0 || token_len > PROTO_TOKEN_LEN) return -1;
    memcpy(out->token, line, token_len);
    out->token[token_len] = '\0';

    const char *rest = sp1 + 1;
    const char *sp2 = strchr(rest, ' ');

    if (!sp2) {
        /* "<token> <command>" with no argument. */
        size_t cmd_len = strlen(rest);
        if (cmd_len == 0 || cmd_len >= sizeof out->cmd) return -1;
        memcpy(out->cmd, rest, cmd_len);
        out->cmd[cmd_len] = '\0';
        out->arg[0] = '\0';
        if (needs_argument(out->cmd)) return -1;
        return 0;
    }

    size_t cmd_len = (size_t)(sp2 - rest);
    if (cmd_len == 0 || cmd_len >= sizeof out->cmd) return -1;
    memcpy(out->cmd, rest, cmd_len);
    out->cmd[cmd_len] = '\0';

    const char *arg = sp2 + 1;
    const char *sp3 = strchr(arg, ' ');
    if (sp3) {
        if (!needs_two_arguments(out->cmd)) return -1;

        size_t arg_len = (size_t)(sp3 - arg);
        const char *arg2 = sp3 + 1;
        size_t arg2_len = strlen(arg2);
        if (arg_len == 0 || arg_len >= sizeof out->arg ||
            arg2_len == 0 || arg2_len >= sizeof out->arg2 || strchr(arg2, ' ') != NULL) {
            return -1;
        }

        memcpy(out->arg, arg, arg_len);
        out->arg[arg_len] = '\0';
        memcpy(out->arg2, arg2, arg2_len);
        out->arg2[arg2_len] = '\0';
        return 0;
    }

    size_t arg_len = strlen(arg);
    if (arg_len == 0 || arg_len >= sizeof out->arg) return -1;
    if (needs_two_arguments(out->cmd)) return -1;

    memcpy(out->arg, arg, arg_len);
    out->arg[arg_len] = '\0';
    return 0;
}

/* Dot-separated segments of at most 255 bytes, each starting with an ASCII
 * letter. A dollar is allowed only where a class name can carry one. */
static int valid_name(const char *s, size_t len, int allow_dollar) {
    if (len == 0 || len > 255) return -1;

    int segment_start = 1;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        int letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (segment_start) {
            if (!letter) return -1;
            segment_start = 0;
        } else if (c == '.') {
            segment_start = 1;
        } else if (!letter && !(c >= '0' && c <= '9') && c != '_' &&
                   !(allow_dollar && c == '$')) {
            return -1;
        }
    }
    return segment_start ? -1 : 0;
}

int proto_valid_component(const char *s, char *package, size_t package_size) {
    if (!s || !package || package_size == 0) return -1;

    const char *slash = strchr(s, '/');
    if (!slash || slash == s) return -1;

    size_t package_len = (size_t)(slash - s);
    if (package_len >= package_size) return -1;
    if (valid_name(s, package_len, 0) != 0) return -1;

    const char *activity = slash + 1;
    if (strchr(activity, '/') != NULL) return -1;
    if (valid_name(activity, strlen(activity), 1) != 0) return -1;

    memcpy(package, s, package_len);
    package[package_len] = '\0';
    return 0;
}

int proto_valid_package(const char *s) {
    if (!s) return -1;
    return valid_name(s, strlen(s), 0);
}

int proto_token_ok(const proto_req_t *req, const char *expected) {
    if (!req || !expected) return 0;

    /* Constant time: always walk the full expected length, and fold the
     * length difference in rather than returning early. A prefix of the real
     * token must not match, and the time taken must not say how much of it
     * was right. */
    size_t want = strlen(expected);
    size_t got = strlen(req->token);

    unsigned char diff = (unsigned char)((want ^ got) != 0);
    for (size_t i = 0; i < want; i++) {
        unsigned char a = (i < got) ? (unsigned char)req->token[i] : 0u;
        diff |= (unsigned char)(a ^ (unsigned char)expected[i]);
    }
    return diff == 0;
}

int proto_format_status(char *buf, size_t n, const proto_status_t *st) {
    if (!buf || !st || n == 0) return -1;

    int written = snprintf(buf, n,
                           "status mode=%s hottest=%d duty=%d rpm=%d floor=%d manual=%d",
                           fan_policy_mode_name(st->mode), st->hottest_mc, st->duty, st->rpm,
                           st->floor, st->manual_duty);

    /* Refuse rather than hand back a truncated line the app would misparse. */
    if (written < 0 || (size_t)written >= n) return -1;
    return written;
}

int proto_format_power(char *buf, size_t n, const proto_power_t *pw) {
    if (!buf || !pw || n == 0) return -1;

    int written = snprintf(buf, n, "power bypass=%d max_capacity=%d charger_online=%d "
                                     "bypass_allowed=%d",
                           pw->bypass, pw->max_capacity, pw->charger_online, pw->bypass_allowed);

    /* Refuse rather than hand back a truncated line the app would misparse. */
    if (written < 0 || (size_t)written >= n) return -1;
    return written;
}

int proto_format_perf(char *buf, size_t n, const proto_perf_t *perf) {
    if (!buf || !perf || n == 0) return -1;

    const char *name = "unknown";
    perf_mode_t mode;
    if (perf_policy_mode_at(perf->mode_index, &mode) == 0) name = mode.name;

    int written = snprintf(buf, n, "mode=%s cpu_capped=%d gpu_capped=%d power_save=%d",
                           name, perf->cpu_capped, perf->gpu_capped, perf->power_save);
    if (written < 0 || (size_t)written >= n) return -1;
    return written;
}

int proto_format_pad(char *buf, size_t n, const pad_settings_t *st, int present) {
    if (!buf || !st || n == 0) return -1;

    int written = snprintf(buf, n,
                           "present=%d abxy_style=%d l1l2_swap=%d locked=%u deadzone=%d "
                           "cal_scale=%.17g,%.17g,%.17g,%.17g "
                           "cal_offset=%.17g,%.17g,%.17g,%.17g "
                           "rapid_fire_hz=%d rapid_fire_mask=%u mouse_mode=%d",
                           present, st->abxy_style, st->l1l2_swap, st->locked_mask,
                           st->deadzone,
                           st->cal_scale[0], st->cal_scale[1], st->cal_scale[2], st->cal_scale[3],
                           st->cal_offset[0], st->cal_offset[1], st->cal_offset[2],
                           st->cal_offset[3], st->rapid_fire_hz, st->rapid_fire_mask,
                           st->mouse_mode);
    if (written < 0 || (size_t)written >= n) return -1;
    return written;
}

int proto_format_keymap(char *buf, size_t n, const keymap_table_t *t) {
    static const char *const names[] = {
        "btn_a", "btn_b", "btn_x", "btn_y", "btn_tl", "btn_tr",
        "btn_select", "btn_start", "btn_mode", "btn_thumbl", "btn_thumbr",
    };
    if (!buf || !t || n == 0 || keymap_validate(t) != 0) return -1;

    size_t used = 0;
    buf[0] = '\0';
    for (int i = 0; i < 11; i++) {
        char action[64];
        if (keymap_format_action(&t->entry[i], action, sizeof action) != 0) return -1;
        int written = snprintf(buf + used, n - used, "%s%s=%s", i == 0 ? "" : " ",
                               names[i], action);
        if (written < 0 || (size_t)written >= n - used) return -1;
        used += (size_t)written;
    }
    return (int)used;
}

int proto_format_light(char *buf, size_t n, const light_state_t *light) {
    if (!buf || !light || n == 0) return -1;

    int written = snprintf(buf, n, "on=%d brightness=%d model=%d r=%d g=%d b=%d",
                           light->on, light->brightness, light->model, light->r, light->g,
                           light->b);

    /* Refuse rather than hand back a truncated line the app would misparse. */
    if (written < 0 || (size_t)written >= n) return -1;
    return written;
}

int proto_format_display_state(char *buf, size_t n, int state) {
    if (!buf || n == 0) return -1;

    const char *name = NULL;
    if (display_policy_name(state, &name) != 0) return -1;

    int written = snprintf(buf, n, "display-state %d %s", state, name);
    if (written < 0 || (size_t)written >= n) return -1;
    return written;
}

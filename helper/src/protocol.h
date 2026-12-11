#ifndef SUGARTOOLBOX_PROTOCOL_H
#define SUGARTOOLBOX_PROTOCOL_H

#include <stddef.h>

#include "fan_policy.h"
#include "keymap_policy.h"
#include "light_policy.h"
#include "pad_policy.h"

/*
 * Line protocol between the app and the helper.
 *
 * One request per line:  <token> <command>[ <argument>]\n
 * One response per line: OK <payload>\n   or   ERR <message>\n
 *
 * Commands cover fan status and control, battery power, performance modes,
 * lighting, display state and this app's overlay permission. The token is the
 * shared secret the helper writes into the app's files directory at start; the
 * helper listens on loopback, so the
 * token is what stops another app on the device from driving the hardware.
 */

#define PROTO_MAX_LINE 512
#define PROTO_TOKEN_LEN 64
#define PROTO_MAX_PACKAGE 256

typedef struct {
    char token[PROTO_TOKEN_LEN + 1];
    char cmd[32];
    char arg[PROTO_MAX_LINE];
    char arg2[PROTO_MAX_LINE];
} proto_req_t;

typedef struct {
    fan_mode_t mode;
    int hottest_mc;
    int duty;
    int rpm;
    int floor;
    int manual_duty;
} proto_status_t;

typedef struct {
    int bypass;         /* what the driver reports now, 0 or 1 */
    int max_capacity;   /* what the driver reports now, 1..100 */
    int charger_online; /* 0 or 1 */
    int bypass_allowed; /* 0 or 1 */
} proto_power_t;

typedef struct {
    int mode_index;
    int cpu_capped;
    int gpu_capped;
    int power_save;
} proto_perf_t;

/* Parses one request line, without its trailing newline. Returns 0 on
 * success, -1 when the line is empty, has no command, has the wrong number
 * of fields for its command, or is too long. */
int proto_parse(const char *line, proto_req_t *out);

/* Returns 0 for a dot-separated package name of at most 255 bytes. Every
 * segment starts with an ASCII letter; the rest are letters, digits or
 * underscores. Returns -1 for a null, empty or malformed name. */
int proto_valid_package(const char *s);

/* Returns 0 for "<package>/<activity>", where the package is a valid package
 * name and the activity a dot-separated class name of at most 255 bytes whose
 * segments start with a letter or an underscore. The package is copied into
 * package, which must hold PROTO_MAX_PACKAGE bytes. Returns -1 for a null,
 * empty or malformed component, or a buffer too small for the package. */
int proto_valid_component(const char *s, char *package, size_t package_size);

/* Length-aware token comparison. Returns 1 only on an exact match, so a
 * prefix of the real token does not pass. Returns 0 for a null argument. */
int proto_token_ok(const proto_req_t *req, const char *expected);

/* Writes the status payload, without the "OK " prefix the caller prepends.
 * Returns the number of bytes written, or -1 rather than truncating. */
int proto_format_status(char *buf, size_t n, const proto_status_t *st);

/* Writes the power payload, without the "OK " prefix. Same contract as
 * proto_format_status. */
int proto_format_power(char *buf, size_t n, const proto_power_t *pw);

/* Writes the performance payload, without the "OK perf " prefix. */
int proto_format_perf(char *buf, size_t n, const proto_perf_t *perf);

/* Writes the lighting payload, without the "OK light " prefix. The model
 * goes out as a decimal, so an effect id this side has no name for still
 * arrives as the byte it is. */
int proto_format_light(char *buf, size_t n, const light_state_t *light);

/* Writes "display-state <n> <NAME>" without the "OK " prefix. */
int proto_format_display_state(char *buf, size_t n, int state);

/* Writes the gamepad settings and controller presence. */
int proto_format_pad(char *buf, size_t n, const pad_settings_t *st, int present);

/* Writes every button's mapping as space-separated name=action fields. */
int proto_format_keymap(char *buf, size_t n, const keymap_table_t *t);

#endif /* SUGARTOOLBOX_PROTOCOL_H */

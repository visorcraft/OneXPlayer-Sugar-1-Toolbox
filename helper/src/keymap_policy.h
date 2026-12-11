#ifndef SUGARTOOLBOX_KEYMAP_POLICY_H
#define SUGARTOOLBOX_KEYMAP_POLICY_H

#include <linux/input.h>
#include <stddef.h>

typedef enum {
    KEYMAP_NONE = 0,
    KEYMAP_BUTTON,
    KEYMAP_KEY,
    KEYMAP_TOUCH,
} keymap_kind_t;

typedef struct {
    keymap_kind_t kind;
    int code;
    int panel;
    int x, y;
} keymap_action_t;

typedef struct {
    keymap_action_t entry[11];
} keymap_table_t;

void keymap_policy_defaults(keymap_table_t *out);
int keymap_parse_action(const char *text, keymap_action_t *out);
int keymap_format_action(const keymap_action_t *a, char *buf, size_t n);
int keymap_validate(const keymap_table_t *t);
int keymap_touch_down(const keymap_action_t *a, int slot, struct input_event *out,
                      int max, int *out_n);
int keymap_touch_up(int slot, struct input_event *out, int max, int *out_n);
int keymap_touch_up_partial(int slot, struct input_event *out, int max, int *out_n);

#endif

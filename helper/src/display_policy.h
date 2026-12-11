#ifndef SUGARTOOLBOX_DISPLAY_POLICY_H
#define SUGARTOOLBOX_DISPLAY_POLICY_H

/* Validation for the device-state override. States 0 and 1 have both panels
 * on, state 2 has only the main panel on, and state 3 has only the lower one.
 * "reset" removes the override and returns to the device's own state. */
int display_policy_parse(const char *arg, int *out_state, int *out_is_reset);

/* The platform's name for a state. Returns -1 for an unknown state or a null
 * output pointer, which is left untouched on failure. */
int display_policy_name(int state, const char **out);

/* Validation for cross-display focus transfer. Accepts only the two internal
 * panels ("0" for top/main, "1" for lower). Leaves *out_display_id untouched
 * on failure. */
int display_policy_parse_focus(const char *arg, int *out_display_id);

#endif /* SUGARTOOLBOX_DISPLAY_POLICY_H */

#ifndef SUGARTOOLBOX_DISPLAY_H
#define SUGARTOOLBOX_DISPLAY_H

/* Thin process layer for the platform's device-state command and cross-display
 * focus handoff. Validation is display_policy's job; this layer executes the
 * arguments it is given. */
int display_set_state(const char *cmd_path, int state);
int display_reset_state(const char *cmd_path);
int display_read_state(const char *cmd_path, int *out_state);

/* Moves Android's focused display to display_id (0 or 1) via
 * IActivityTaskManager.focusTopTask. Resolves and caches the binder
 * transaction code once through display-focus.jar so subsequent switches run
 * in a few milliseconds via service_path; falls back to direct reflection via
 * display-focus.jar if transaction resolution fails. */
int display_focus(const char *service_path, const char *env_path,
                  const char *app_process_path, const char *jar_path,
                  int display_id, int *cached_tx);

#endif /* SUGARTOOLBOX_DISPLAY_H */

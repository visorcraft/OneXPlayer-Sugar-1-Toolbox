#ifndef SUGARTOOLBOX_CONFIG_H
#define SUGARTOOLBOX_CONFIG_H

#include "fan_policy.h"

/*
 * Persistence for the user's fan mode and manual duty, at
 * /data/adb/sugar-toolbox/fan.conf.
 *
 * The rule that matters: a missing, truncated, corrupt or hostile file must
 * never stop the helper starting, and must never put a duty outside the
 * driver's 0..99 range on the fan. Any parse failure falls back to the whole
 * default configuration rather than a partial one.
 */

/* Returns 0 on success, having filled *out. An absent or unreadable file is
 * not an error: *out gets the default configuration and the return is 0.
 * Returns -1 only for a null argument. */
int config_load(const char *path, fan_config_t *out);

/* Writes mode and manual_duty. The curve is not user-editable and is not
 * persisted. Returns 0 on success, -1 on a null argument or a write failure. */
int config_save(const char *path, const fan_config_t *cfg);

#endif /* SUGARTOOLBOX_CONFIG_H */

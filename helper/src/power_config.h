#ifndef SUGARTOOLBOX_POWER_CONFIG_H
#define SUGARTOOLBOX_POWER_CONFIG_H

#include "power_policy.h"

/*
 * Persistence for the user's bypass and charge-limit settings, at
 * /data/adb/sugar-toolbox/power.conf.
 *
 * The driver resets both nodes to bypass=0 max_capacity=100 on every boot,
 * so without this the setting is silently lost. The helper re-applies it at
 * start, which is also where the bypass guard matters: a persisted bypass=1
 * must not be re-applied unless a charger is online.
 *
 * The rule that matters: no file on disk may put the device into bypass by
 * accident. Any parse failure falls back to bypass off and no charge limit,
 * never to a partial value.
 */

/* Returns 0 on success, having filled *out. An absent, unreadable or corrupt
 * file is not an error: *out gets bypass off and max_capacity 100.
 * Returns -1 only for a null argument. */
int power_config_load(const char *path, power_want_t *out);

/* Writes bypass and max_capacity. Returns 0 on success, -1 on a null
 * argument, an out-of-range value, or a write failure. */
int power_config_save(const char *path, const power_want_t *want);

#endif /* SUGARTOOLBOX_POWER_CONFIG_H */

#ifndef SUGARTOOLBOX_LIGHT_CONFIG_H
#define SUGARTOOLBOX_LIGHT_CONFIG_H

#include "light_policy.h"

/* Loads all six lighting fields. An absent, unreadable or invalid file loads
 * lights off, brightness 1 and switch mode. Returns -1 only for null input. */
int light_config_load(const char *path, light_state_t *out);

/* The same, and reports whether a file was there and had to be thrown away.
 * *discarded is set to 1 for a file that was read and rejected, and to 0 for
 * one that loaded or was not there at all: the first is worth a line in the
 * log, the second is an ordinary first boot. */
int light_config_load_reporting(const char *path, light_state_t *out, int *discarded);

/* Validates and atomically saves all six lighting fields. */
int light_config_save(const char *path, const light_state_t *st);

#endif /* SUGARTOOLBOX_LIGHT_CONFIG_H */

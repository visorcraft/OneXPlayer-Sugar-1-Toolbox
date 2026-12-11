#ifndef SUGARTOOLBOX_KEYMAP_CONFIG_H
#define SUGARTOOLBOX_KEYMAP_CONFIG_H

#include "keymap_policy.h"

int keymap_config_load(const char *path, keymap_table_t *out);
int keymap_config_save(const char *path, const keymap_table_t *t);

#endif

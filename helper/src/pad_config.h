#ifndef SUGARTOOLBOX_PAD_CONFIG_H
#define SUGARTOOLBOX_PAD_CONFIG_H

#include "pad_policy.h"

int pad_config_load(const char *path, pad_settings_t *out);
int pad_config_save(const char *path, const pad_settings_t *st);

#endif

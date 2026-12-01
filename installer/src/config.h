/* Install configuration: named values and the users, saved as a JSON object.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_CONFIG_H
#define WMOS_CONFIG_H

#include "users.h"

enum { WMOS_VALUE = 4096, WMOS_MAX_KEYS = 64 };

typedef struct {
	const char *key;	/* static */
	char value[WMOS_VALUE];
} WMOSEntry;

typedef struct {
	WMOSEntry entries[WMOS_MAX_KEYS];
	int count;
	WMOSUsers users;
} WMOSConfig;

void wmos_config_init(WMOSConfig *cfg);
const char *wmos_get(const WMOSConfig *cfg, const char *key);
void wmos_set(WMOSConfig *cfg, const char *key, const char *value);
int wmos_is(const WMOSConfig *cfg, const char *key, const char *value);
int wmos_on(const WMOSConfig *cfg, const char *key);
int wmos_config_write(const WMOSConfig *cfg, int fd);
int wmos_config_save_json(const WMOSConfig *cfg, const char *path);
int wmos_config_load_json(WMOSConfig *cfg, const char *path);

#endif

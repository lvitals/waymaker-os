/* What can be chosen, read from the live system.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_SYSDATA_H
#define WMOS_SYSDATA_H

#include <stddef.h>

typedef struct {
	char *value, *label;
} WMOSOption;

typedef struct {
	WMOSOption *items;
	int count, size;
} WMOSOptions;

void wmos_options_add(WMOSOptions *o, const char *value, const char *label);
void wmos_options_free(WMOSOptions *o);
void wmos_list_locales(WMOSOptions *o);
void wmos_list_zone_regions(WMOSOptions *o);
void wmos_list_zone_cities(WMOSOptions *o, const char *region);
void wmos_list_disks(WMOSOptions *o);
/* the graphics that work here, the label of each the cards found (gfx.c) */
void wmos_list_gfx(WMOSOptions *o);
/* the packages of a choice, in one line */
void wmos_gfx_packages(const char *choice, const char *kernel, char *buf, size_t size);
const char *wmos_script(const char *name);
/* wmos-probe: beside this program, or the one of the system */
const char *wmos_probe(void);
int wmos_has_uefi(void);
int wmos_is_32bit(void);

#endif

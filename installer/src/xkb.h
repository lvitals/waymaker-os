/* The keyboard layouts the system knows, and the user's choice. No widgets here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_XKB_H
#define WMOS_XKB_H

#include "config.h"
#include "sysdata.h"

enum { XKB_MAX_LAYOUTS = 4 };

typedef struct {
	char layout[32], variant[64];
} XkbChoice;

/* value: the XKB name, label: what it is; layouts sorted by their label */
void xkb_list_layouts(WMOSOptions *o);
void xkb_list_variants(WMOSOptions *o, const char *layout);
void xkb_list_models(WMOSOptions *o);
/* group: "grp" (switching layouts) or "compose" */
void xkb_list_options(WMOSOptions *o, const char *group);
/* the label of a layout, with its variant's when it has one */
void xkb_describe(const XkbChoice *c, char *buf, size_t size);

/* the layouts of the configuration (xkb_layout, xkb_variant), in order */
int xkb_get(const WMOSConfig *cfg, XkbChoice *out);
/* kept in the configuration, with the console's keymap that fits the first one */
void xkb_set(WMOSConfig *cfg, const XkbChoice *c, int n);
/* the keymap of the console nearest to a layout (systemd's kbd-model-map) */
void xkb_console_keymap(const char *layout, const char *variant, char *buf, size_t size);
/* the keyboard of the live session, at once; never outside the live medium */
void xkb_apply_live(const WMOSConfig *cfg);

#endif

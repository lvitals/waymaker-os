/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_PARTS_H
#define WMOS_PARTS_H

#include "app.h"

/* What the pages are made of; text: a key of the catalog. */

/* a push button at the end of the box, that takes the keys */
WMButton *wmos_button(WMBox *box, const char *text, WMAction *action, void *data, Bool expand, Bool fill);
/* a switch or a radio button; its place in a box is the caller's */
WMButton *wmos_toggle(WMBox *box, WMButtonType type, const char *text, int on, WMAction *action, void *data);
/* the box closes up over what is hidden; the keys never stay in it */
void wmos_show(WMOSApp *app, WMWidget *w, int shown);
/* as much of a text as there is room for, whole letters of UTF-8, "…" for the rest */
void wmos_paint_cut(WMPainter *p, WMFont *font, WMColor *color, int x, int y, const char *text, int room);

#endif

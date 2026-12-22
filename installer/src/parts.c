/* What the pages are made of.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "parts.h"
#include "i18n.h"

#include <string.h>

WMButton *wmos_button(WMBox *box, const char *text, WMAction *action, void *data, Bool expand, Bool fill)
{
	WMButton *b = WMCreateButtonWithText(box, WBTMomentaryPush, wmos_i18n_tr(text), action, data);

	WMSetViewAcceptsFocus(WMWidgetView(b), True);
	WMAddBoxWidget(box, b, expand, fill);
	return b;
}

WMButton *wmos_toggle(WMBox *box, WMButtonType type, const char *text, int on, WMAction *action, void *data)
{
	WMButton *b = WMCreateButtonWithText(box, type, wmos_i18n_tr(text), action, data);

	WMSetButtonSelected(b, on);
	WMSetViewAcceptsFocus(WMWidgetView(b), True);
	return b;
}

void wmos_show(WMOSApp *app, WMWidget *w, int shown)
{
	WMView *v = WMGetFocusedView(app->win);

	if (shown) {
		WMMapWidget(w);
		return;
	}
	while (v && v != WMWidgetView(w))
		v = WMGetViewParent(v);
	if (v)
		WMSetFocusToWidget(app->next);
	WMUnmapWidget(w);
}

void wmos_paint_cut(WMPainter *p, WMFont *font, WMColor *color, int x, int y, const char *text, int room)
{
	static const char more[] = "…";
	int n = (int)strlen(text), dots = (int)sizeof more - 1;

	if (WMWidthOfString(font, text, n) <= room) {
		WMPaintString(p, font, color, x, y, text, n);
		return;
	}
	room -= WMWidthOfString(font, more, dots);
	while (n > 0 && WMWidthOfString(font, text, n) > room)
		do
			n--;
		while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80);
	WMPaintString(p, font, color, x, y, text, n);
	WMPaintString(p, font, color, x + WMWidthOfString(font, text, n), y, more, dots);
}

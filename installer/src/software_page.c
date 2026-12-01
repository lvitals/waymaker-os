/* The page of the programs: found on the left, to be installed on the right.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "i18n.h"
#include "software.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define tr wmos_i18n_tr
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define ROW 46
#define ICON 32
#define SHOWN 400	/* rows of a search: more than anybody reads */
#define FLASH_MS 1500

static const char *const groups[][2] = {
	{ "sw_all", "" },
	{ "sw_internet", "Network" },
	{ "sw_media", "AudioVideo Audio Video" },
	{ "sw_graphics", "Graphics" },
	{ "sw_office", "Office" },
	{ "sw_games", "Game" },
	{ "sw_dev", "Development" },
	{ "sw_edu", "Education Science" },
	{ "sw_system", "System Settings Utility" },
};

static struct {
	WMOSApp *app;
	WMTextField *search;
	WMPopUpButton *group;
	WMList *results, *added;
	WMButton *add, *remove;
	WMLabel *heading, *message, *total;
	WMColor *good;
	WMHandlerID flash;
	int found[SHOWN], count, fit;
	int flashing;	/* the item just added, -1 none */
	char text[128];
	int chosen_group;
	/* icons already read, by item */
	WMPixmap **icons;
	const SoftwareItem *icons_of;
	int icon_count;
} pg;

static void forget_icons(void)
{
	int i;

	for (i = 0; i < pg.icon_count; i++)
		if (pg.icons[i])
			WMReleasePixmap(pg.icons[i]);
	free(pg.icons);
	pg.icons = NULL;
	pg.icon_count = 0;
	pg.icons_of = NULL;
}

/* read when its row is first drawn */
static WMPixmap *icon_of(int item)
{
	const Software *s = software();
	const SoftwareItem *it = &s->items[item];
	RImage *image, *small;

	if (pg.icons_of != s->items || pg.icon_count != s->count) {
		forget_icons();
		pg.icons = calloc((size_t)s->count + 1, sizeof *pg.icons);
		pg.icons_of = s->items;
		pg.icon_count = pg.icons ? s->count : 0;
	}
	if (item >= pg.icon_count)
		return NULL;
	if (pg.icons[item] || !*it->icon)
		return pg.icons[item];
	image = RLoadImage(it->icon, 0);
	if (!image)
		return NULL;
	small = RSmoothScaleImage(image, ICON, ICON);
	RReleaseImage(image);
	if (small) {
		pg.icons[item] = WMCreatePixmapFromRImage(pg.app->scr, small, 0);
		RReleaseImage(small);
	}
	return pg.icons[item];
}

/* --- drawing --- */

/* as much of a text as there is room for, whole letters of UTF-8 */
static void paint_text(WMPainter *p, WMFont *font, WMColor *color, int x, int y, const char *text, int room)
{
	char cut[400];
	size_t n = strlen(text);

	if (n >= sizeof cut - 4)
		n = sizeof cut - 5;
	while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80)
		n--;
	if (WMWidthOfString(font, text, (int)n) <= room && !text[n]) {
		WMPaintString(p, font, color, x, y, text, (int)n);
		return;
	}
	room -= WMWidthOfString(font, "…", 3);
	while (n > 0 && WMWidthOfString(font, text, (int)n) > room)
		do
			n--;
		while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80);
	memcpy(cut, text, n);
	memcpy(cut + n, "…", 4);
	WMPaintString(p, font, color, x, y, cut, (int)strlen(cut));
}

static int action_width(void)
{
	WMFont *f = WMDefaultSystemFont(pg.app->scr);
	const char *a = tr("sw_add"), *b = tr("sw_is_added");
	int x = WMWidthOfString(f, a, (int)strlen(a)), y = WMWidthOfString(f, b, (int)strlen(b));

	return (x > y ? x : y) + 34;
}

static void paint_mark(WMPainter *p, WMColor *c, int x, int cy, int kind)
{
	if (kind == 0) {	/* plus */
		WMPaintFillRect(p, c, x, cy - 1, 11, 2);
		WMPaintFillRect(p, c, x + 5, cy - 5, 2, 11);
	} else if (kind == 1) {	/* done */
		WMPaintCapsule(p, c, x, cy, x + 4, cy + 4, 1.2);
		WMPaintCapsule(p, c, x + 4, cy + 4, x + 11, cy - 4, 1.2);
	} else {	/* away */
		WMPaintCapsule(p, c, x, cy - 4, x + 8, cy + 4, 1.1);
		WMPaintCapsule(p, c, x, cy + 4, x + 8, cy - 4, 1.1);
	}
}

static void draw(WMPainter *p, int item, int state, WMRect *r, int right, const char *action, int mark)
{
	const SoftwareItem *it = &software()->items[item];
	WMScreen *scr = pg.app->scr;
	int selected = (state & WLDSSelected) != 0, x = r->pos.x + 8, w = (int)r->size.width;
	WMColor *fg = selected ? WMSelectedTextColor(scr) : WMTextColor(scr);
	WMColor *dim = selected ? fg : WMSecondaryTextColor(scr);
	WMColor *done = selected ? fg : pg.good;
	WMFont *font = WMDefaultSystemFont(scr);
	int fh = (int)WMFontHeight(font), top = r->pos.y + (ROW - 2 * fh) / 2, cy = r->pos.y + ROW / 2;
	WMPixmap *icon = icon_of(item);
	const char *summary = it->kind == SoftwareGroup ? tr("sw_group") : it->summary;

	if (!selected && item == pg.flashing)
		WMPaintFillRect(p, pg.good, r->pos.x, r->pos.y, 4, r->size.height);
	if (icon) {
		WMPaintPixmap(p, icon, x, r->pos.y + (ROW - ICON) / 2);
	} else {
		/* no icon of its own: its first letter */
		char letter[2] = { it->name[0], 0 };

		if (letter[0] >= 'a' && letter[0] <= 'z')
			letter[0] = (char)(letter[0] - 'a' + 'A');
		WMPaintRect(p, WMSeparatorColor(scr), x + 1, r->pos.y + (ROW - ICON) / 2 + 1, ICON - 2, ICON - 2);
		WMPaintString(p, pg.app->bold_font, dim, x + (ICON - WMWidthOfString(pg.app->bold_font, letter, 1)) / 2,
			      cy - fh / 2, letter, 1);
	}
	x += ICON + 10;
	paint_text(p, pg.app->bold_font, fg, x, top, it->name, w - (x - r->pos.x) - right - 6);
	paint_text(p, font, dim, x, top + fh, *summary ? summary : it->package, w - (x - r->pos.x) - right - 6);
	if (mark >= 0)
		paint_mark(p, mark == 1 ? done : fg, r->pos.x + w - right + 4, cy, mark);
	if (action)
		WMPaintString(p, font, mark == 1 ? done : fg, r->pos.x + w - right + 22, cy - fh / 2, action, (int)strlen(action));
}

static void draw_result(WMList *l, int index, WMPainter *p, char *text, int state, WMRect *r)
{
	(void)l;
	(void)text;
	if (index < pg.count) {
		int added = software()->items[pg.found[index]].added;

		draw(p, pg.found[index], state, r, action_width(), tr(added ? "sw_is_added" : "sw_add"), added);
	}
}

static void draw_added(WMList *l, int index, WMPainter *p, char *text, int state, WMRect *r)
{
	(void)l;
	(void)text;
	if (index < software()->added_count)
		draw(p, software()->added[index], state, r, 24, NULL, 2);
}

/* --- what is shown --- */
static int selected_result(void)
{
	int row = WMGetListSelectedItemRow(pg.results);

	return row >= 0 && row < pg.count ? pg.found[row] : -1;
}

static int selected_added(void)
{
	int row = WMGetListSelectedItemRow(pg.added);

	return row >= 0 && row < software()->added_count ? software()->added[row] : -1;
}

static void show_buttons(void)
{
	const Software *s = software();
	int item = selected_result();

	if (s->state == SoftwareFailed) {
		WMSetButtonText(pg.add, tr("sw_retry"));
		wmos_enable_button(pg.add, 1);
	} else {
		WMSetButtonText(pg.add, tr("sw_add"));
		wmos_enable_button(pg.add, item >= 0 && !s->items[item].added);
	}
	wmos_enable_button(pg.remove, selected_added() >= 0);
}

static void show_total(void)
{
	const Software *s = software();
	char text[512];

	snprintf(text, sizeof text, "%s (%d)", tr("sw_added"), s->added_count);
	WMSetLabelText(pg.heading, text);
	text[0] = '\0';
	if (*s->problem)
		snprintf(text, sizeof text, "%s", s->problem);
	else if (s->counting)
		snprintf(text, sizeof text, "%s", tr("sw_counting"));
	else if (s->added_count == 0)
		snprintf(text, sizeof text, "%s", tr("sw_none"));
	else if (s->total >= 0)
		snprintf(text, sizeof text, "%d %s %.0f MiB", s->total, tr("sw_total"), s->bytes / 1048576.0);
	WMSetLabelText(pg.total, text);
}

static void show_added(void)
{
	const Software *s = software();
	int i, top = WMGetListPosition(pg.added), sel = WMGetListSelectedItemRow(pg.added);

	WMClearList(pg.added);
	for (i = 0; i < s->added_count; i++)
		WMInsertListItem(pg.added, i, s->items[s->added[i]].name);
	if (sel >= 0 && s->added_count)
		WMSelectListItem(pg.added, sel < s->added_count ? sel : s->added_count - 1);
	WMSetListPosition(pg.added, top < s->added_count ? top : 0);
}

static void show_results(void)
{
	const Software *s = software();
	char text[96];
	int i;

	WMClearList(pg.results);
	pg.count = pg.fit = 0;
	if (s->state == SoftwareReady)
		pg.fit = software_search(pg.text, groups[pg.chosen_group][1], pg.found, SHOWN, &pg.count);
	for (i = 0; i < pg.count; i++)
		WMInsertListItem(pg.results, i, s->items[pg.found[i]].name);
	if (pg.count) {
		WMSelectListItem(pg.results, 0);
		WMSetListPosition(pg.results, 0);
	}
	if (s->state == SoftwareReady) {
		if (pg.fit)
			snprintf(text, sizeof text, "%d %s", pg.fit, tr("sw_found"));
		else
			snprintf(text, sizeof text, "%s", tr("empty_list"));
		WMSetLabelText(pg.message, text);
	} else {
		WMSetLabelText(pg.message, tr(s->state == SoftwareFailed ? "sw_failed" : "sw_loading"));
	}
}

static void flash_ended(void *data)
{
	(void)data;
	pg.flash = NULL;
	pg.flashing = -1;
	WMRedisplayWidget(pg.added);
}

static void say(int item, const char *what)
{
	char text[256];

	snprintf(text, sizeof text, "%s: %s", software()->items[item].name, tr(what));
	WMSetLabelText(pg.message, text);
}

static void changed(void *data)
{
	static SoftwareState last;
	SoftwareState now = software()->state;

	(void)data;
	if (now != last || now != SoftwareReady) {
		show_results();
		show_added();
	}
	last = now;
	show_total();
	show_buttons();
}

/* --- actions --- */
static void add(int item)
{
	if (item < 0 || software()->items[item].added)
		return;
	if (!software_add(&pg.app->cfg, item)) {
		WMSetLabelText(pg.message, tr("sw_full"));
		return;
	}
	show_added();
	/* the new one is at the end: seen, and marked a moment */
	WMSetListPosition(pg.added, software()->added_count > 5 ? software()->added_count - 5 : 0);
	pg.flashing = item;
	if (pg.flash)
		WMDeleteTimerHandler(pg.flash);
	pg.flash = WMAddTimerHandler(FLASH_MS, flash_ended, NULL);
	say(item, "sw_just_added");
	WMRedisplayWidget(pg.results);
	show_total();
	show_buttons();
}

static void drop(int item)
{
	if (item < 0)
		return;
	software_remove(&pg.app->cfg, item);
	show_added();
	say(item, "sw_just_removed");
	WMRedisplayWidget(pg.results);
	show_total();
	show_buttons();
}

static void do_add(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	if (software()->state == SoftwareFailed) {
		software_start(&pg.app->cfg, changed, NULL);
		changed(NULL);
	} else {
		add(selected_result());
	}
}

static void do_remove(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	drop(selected_added());
}

static void chosen(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	show_buttons();
}

/* a click on the action drawn at the right of a row */
static void released(WMEvent *event, void *data)
{
	WMList *l = data;
	int width = (int)WMWidgetWidth(l), right = l == pg.results ? action_width() : 26;

	if (event->button != 1 || event->x < width - right - 8)
		return;
	if (l == pg.results)
		add(selected_result());
	else
		drop(selected_added());
}

static void typed(void *observer, WMNotification *n)
{
	char *t = WMGetTextFieldText(pg.search);

	(void)observer;
	(void)n;
	snprintf(pg.text, sizeof pg.text, "%s", t ? t : "");
	if (t)
		wfree(t);
	show_results();
	show_buttons();
}

static void group_chosen(WMWidget *w, void *data)
{
	(void)data;
	pg.chosen_group = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w);
	show_results();
	show_buttons();
}

/* the arrows of the search field go through what was found */
static void search_key(WMEvent *event, void *data)
{
	int row = WMGetListSelectedItemRow(pg.results);

	(void)data;
	if (event->keysym != WK_Down && event->keysym != WK_Up)
		return;
	row += event->keysym == WK_Down ? 1 : -1;
	if (row < 0 || row >= pg.count)
		return;
	WMSelectListItem(pg.results, row);
	if (row < WMGetListPosition(pg.results) || row > WMGetListPosition(pg.results) + 3)
		WMSetListPosition(pg.results, row > 3 ? row - 3 : 0);
	show_buttons();
}

/* --- the page --- */
static WMList *list(WMBox *box, WMListDrawProc *proc, WMAction *twice)
{
	WMList *l = WMCreateList(box);

	WMSetListOverlayScroller(l, True);
	WMSetListUserDrawProc(l, proc);
	WMSetListUserDrawItemHeight(l, ROW);
	WMSetListAction(l, chosen, NULL);
	WMSetListDoubleAction(l, twice, NULL);
	WMCreateEventHandler(WMWidgetView(l), ButtonReleaseMask, released, l);
	WMAddBoxWidget(box, l, True, True);
	return l;
}

static WMButton *button(WMBox *box, const char *text, WMAction *action)
{
	WMButton *b = WMCreateButton(box, WBTMomentaryPush);

	WMSetButtonText(b, tr(text));
	WMSetButtonAction(b, action, NULL);
	WMAddBoxWidget(box, b, False, True);
	return b;
}

void wmos_software_build(WMOSApp *app, WMBox *box)
{
	WMBox *line, *both, *left, *right;
	int i;

	pg.app = app;
	pg.flashing = -1;
	if (!pg.good)
		pg.good = WMCreateRGBColor(app->scr, 0x3500, 0xa800, 0x5400, False);

	line = WMCreateRowBox(box);
	pg.search = WMCreateTextField(line);
	WMSetTextFieldPlaceholder(pg.search, tr("sw_search"));
	WMSetTextFieldText(pg.search, pg.text);
	WMAddNotificationObserver(typed, &pg, WMTextDidChangeNotification, pg.search);
	WMCreateEventHandler(WMWidgetView(pg.search), KeyPressMask, search_key, NULL);
	WMAddBoxWidget(line, pg.search, True, True);
	pg.group = WMCreatePopUpButton(line);
	for (i = 0; i < COUNT(groups); i++)
		WMAddPopUpButtonItem(pg.group, tr(groups[i][0]));
	WMSetPopUpButtonSelectedItem(pg.group, pg.chosen_group);
	WMSetPopUpButtonAction(pg.group, group_chosen, NULL);
	WMAddBoxWidget(line, pg.group, False, False);
	WMAddBoxWidget(box, line, False, True);

	both = WMCreateRowBox(box);
	WMSetBoxSpacing(both, 12);
	left = WMCreateColumnBox(both);
	WMSetWidgetPreferredSize(left, 350, 0);
	WMAddBoxWidget(both, left, True, True);
	right = WMCreateColumnBox(both);
	WMSetWidgetPreferredSize(right, 240, 0);
	WMAddBoxWidget(both, right, False, True);

	pg.message = WMCreateLabel(left);
	WMSetLabelFont(pg.message, app->bold_font);
	WMAddBoxWidget(left, pg.message, False, True);
	pg.results = list(left, draw_result, do_add);
	pg.add = button(left, "sw_add", do_add);

	pg.heading = WMCreateLabel(right);
	WMSetLabelFont(pg.heading, app->bold_font);
	WMAddBoxWidget(right, pg.heading, False, True);
	pg.added = list(right, draw_added, do_remove);
	pg.remove = button(right, "sw_remove", do_remove);
	WMAddBoxWidget(box, both, True, True);

	pg.total = WMCreateLabel(box);
	WMSetLabelTextColor(pg.total, WMSecondaryTextColor(app->scr));
	WMAddBoxWidget(box, pg.total, False, True);

	software_start(&app->cfg, changed, NULL);
	show_results();
	show_added();
	show_total();
	show_buttons();
}

void wmos_software_close(WMOSApp *app)
{
	(void)app;
	software_stop();
	WMRemoveNotificationObserver(&pg);
	if (pg.flash)
		WMDeleteTimerHandler(pg.flash);
	pg.flash = NULL;
	pg.search = NULL;
}

void wmos_software_summary(WMOSApp *app, char *buf, size_t size)
{
	const char *list = wmos_get(&app->cfg, "packages");

	snprintf(buf, size, "%s:  %s", tr("software"), *list ? list : tr("none"));
}

/* Return in the search adds what is selected, not goes on */
int wmos_software_field(WMTextField *t)
{
	if (!t || t != pg.search)
		return 0;
	add(selected_result());
	return 1;
}

int wmos_software_is_search(const void *widget)
{
	return widget && widget == (const void *)pg.search;
}

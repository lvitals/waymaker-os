/* The window of the installer: the steps at the left, a page at the right.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "app.h"
#include "disks.h"
#include "hostname.h"
#include "i18n.h"
#include "parts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define tr wmos_i18n_tr
#define WIN_WIDTH 860
#define WIN_HEIGHT 560
#define SIDE_TEXT 48	/* where the names of the steps start */
#define SIDE_MARGIN 20	/* and what is left after the longest */
#define SIDE_ICON 72
#define ASK_WAIT_MS 1000
#define ICON_TOP 12
#define NAME_GAP 8	/* the icon, the name of the system, the steps */
#define STEP_GAP 12	/* a step: its line of text and this much */
#define MARK 20

static void show_page(WMOSApp *app);

/* --- the steps --- */
static void paint_centered(WMPainter *p, WMFont *font, WMColor *c, int x, int y, int w, const char *s)
{
	WMPaintString(p, font, c, x + (w - WMWidthOfString(font, s, (int)strlen(s))) / 2, y, s, (int)strlen(s));
}

static int line_height(WMOSApp *app)
{
	return (int)WMFontHeight(app->bold_font);
}

static int step_height(WMOSApp *app)
{
	return line_height(app) + STEP_GAP;
}

static int steps_top(WMOSApp *app)
{
	return ICON_TOP + SIDE_ICON + NAME_GAP + line_height(app) + 2 * NAME_GAP;
}

/* as wide as the longest step in this language, in the letters of the step shown */
static WMSize sidebar_size(WMWidget *w)
{
	WMOSApp *app = WMGetHangedData(w);
	int i, widest = 0;
	WMSize size;

	for (i = 0; i < wmos_page_count; i++) {
		const char *s = tr(wmos_pages[i].id);
		int width = WMWidthOfString(app->bold_font, s, (int)strlen(s));

		if (width > widest)
			widest = width;
	}
	size.width = (unsigned)(SIDE_TEXT + widest + SIDE_MARGIN);
	size.height = (unsigned)(steps_top(app) + wmos_page_count * step_height(app) + ICON_TOP);
	return size;
}

static const WMMeasureProcs sidebar_measure = { NULL, sidebar_size, NULL };

static void paint_sidebar(WMView *view, WMPainter *p, void *data)
{
	WMOSApp *app = data;
	WMSize size = WMGetViewSize(view);
	WMFont *font = WMDefaultSystemFont(app->scr);
	WMColor *text = WMTextColor(app->scr), *dim = WMSecondaryTextColor(app->scr);
	WMColor *accent = WMAccentColor(app->scr), *on = WMSelectedTextColor(app->scr);
	int fh = (int)WMFontHeight(font), top = steps_top(app), step = step_height(app), i, radius = WMInterfaceCornerRadius(app->scr, WICSmall);

	WMPaintFillRect(p, WMSidebarColor(app->scr), 0, 0, size.width, size.height);
	WMPaintLine(p, WMSeparatorColor(app->scr), (int)size.width - 1, 0, (int)size.width - 1, (int)size.height);
	if (app->icon)
		WMPaintPixmap(p, app->icon, ((int)size.width - SIDE_ICON) / 2, ICON_TOP);
	paint_centered(p, app->bold_font, text, 0, ICON_TOP + SIDE_ICON + NAME_GAP, (int)size.width, "Waymaker OS");

	for (i = 0; i < wmos_page_count; i++) {
		int y = top + i * step, current = i == app->page && !app->installing;
		int done = i < app->page || app->installing;
		double cx = 28, cy = y + step / 2.0;
		char number[12];

		/* the step shown: in the soft look a rounded mark inside the column, as a source list; else the whole row */
		if (current && radius > 0)
			WMPaintRoundRect(p, accent, 8, y + 2, (double)size.width - 17, step - 4, radius);
		else if (current)
			WMPaintFillRect(p, accent, 0, y + 1, size.width - 1, (unsigned)step - 2);
		if (done) {
			WMPaintCapsule(p, accent, cx, cy, cx, cy, MARK / 2.0);
			WMPaintCapsule(p, on, cx - 4, cy, cx - 1, cy + 3.5, 1.1);
			WMPaintCapsule(p, on, cx - 1, cy + 3.5, cx + 4.5, cy - 3.5, 1.1);
		} else {
			snprintf(number, sizeof number, "%d", i + 1);
			paint_centered(p, font, current ? on : dim, 18, y + (step - fh) / 2, MARK, number);
		}
		WMPaintString(p, current ? app->bold_font : font, current ? on : done ? text : dim, SIDE_TEXT,
			      y + (step - fh) / 2, tr(wmos_pages[i].id), (int)strlen(tr(wmos_pages[i].id)));
	}
}

static void paint_line(WMView *view, WMPainter *p, void *data)
{
	WMOSApp *app = data;

	WMPaintFillRect(p, WMSeparatorColor(app->scr), 0, 0, WMGetViewSize(view).width, 1);
}

/* a step already seen can be gone back to */
static void sidebar_pressed(WMEvent *event, void *data)
{
	WMOSApp *app = data;
	int top = steps_top(app), i = event->y < top ? -1 : (event->y - top) / step_height(app);

	if (app->installing || i < 0 || i >= wmos_page_count || i > app->reached || i == app->page)
		return;
	wmos_collect_page(app);
	if (i > app->page && wmos_pages[app->page].check && wmos_pages[app->page].check(app)) {
		WMSetLabelText(app->error, wmos_pages[app->page].check(app));
		return;
	}
	app->page = i;
	wmos_rebuild_later(app);
}

/* --- navigation --- */

/* libwings' buttons take the keys only when told to */
void wmos_enable_button(WMButton *b, int enabled)
{
	WMSetButtonEnabled(b, enabled != 0);
	WMSetViewAcceptsFocus(WMWidgetView(b), enabled != 0);
}

static void ask_ready(void *data)
{
	WMOSApp *app = data;

	app->ask_timer = NULL;
	if (app->panel)
		wmos_enable_button(app->panel->defBtn, 1);
	if (app->panel)
		WMSetFocusToWidget(app->panel->defBtn);
}

/*
 * The answer at the right, with the sign of Return; Cancel at the left, and
 * Escape. The answer waits a moment: a Return held, or pressed twice on the
 * page under the panel, erases no disk.
 */
static int ask(WMOSApp *app, const char *title, const char *text, const char *yes)
{
	WMAlertPanel *p = WMCreateAlertPanel(app->scr, app->win, title, text, yes, NULL, tr("cancel"));
	int result;

	WMSetViewAcceptsFocus(WMWidgetView(p->othBtn), True);
	wmos_enable_button(p->defBtn, 0);
	p->result = WAPRError;
	app->panel = p;
	app->ask_timer = WMAddTimerHandler(ASK_WAIT_MS, ask_ready, app);
	WMMapWidget(p->win);
	WMRunModalLoop(app->scr, WMWidgetView(p->win));
	if (app->ask_timer)
		WMDeleteTimerHandler(app->ask_timer);
	app->ask_timer = NULL;
	app->panel = NULL;
	result = p->result;
	WMDestroyAlertPanel(p);
	return result == WAPRDefault;
}

static void on_quit(WMWidget *w, void *data)
{
	WMOSApp *app = data;

	(void)w;
	if (app->installing && !app->finished)
		return;	/* a disk half written: not by a key */
	if (app->finished && !app->failed)
		exit(0);
	if (ask(app, tr("quit_title"), tr("quit_body"), tr("quit")))
		exit(0);
}

static void on_back(WMWidget *w, void *data)
{
	WMOSApp *app = data;

	(void)w;
	if (app->installing) {
		if (!app->failed)
			return;
		app->installing = app->finished = app->failed = 0;
		/* the disks are read again, and what to do with them is asked again */
		disks_forget();
		for (app->page = 0; strcmp(wmos_pages[app->page].id, "storage"); app->page++)
			;
	} else if (app->page > 0) {
		wmos_collect_page(app);
		app->page--;
	}
	wmos_rebuild_later(app);
}

static void start_install(WMOSApp *app)
{
	int i;

	for (i = 0; i < wmos_page_count; i++) {
		if (wmos_pages[i].check && wmos_pages[i].check(app)) {
			app->page = i;
			wmos_rebuild_later(app);
			return;
		}
	}
	if (!ask(app, tr("confirm_title"),
		 tr("confirm_body"), tr("install")))
		return;
	app->installing = 1;
	app->finished = app->failed = 0;
	show_page(app);
	if (wmos_backend_start(app) != 0) {
		app->finished = app->failed = 1;
		WMSetLabelText(app->stage_label, tr("install_failed_title"));
		show_page(app);
	}
}

/* Only the live medium may be restarted: never the computer of who runs the tests */
static int may_reboot(void)
{
	return geteuid() == 0 && access("/run/archiso", F_OK) == 0 && !getenv("WMOS_INSTALL_SCRIPT");
}

static void on_next(WMWidget *w, void *data)
{
	WMOSApp *app = data;
	const char *problem = NULL;

	(void)w;
	if (app->installing) {
		if (app->finished && !app->failed && may_reboot() && fork() == 0) {
			execlp("systemctl", "systemctl", "reboot", (char *)NULL);
			_exit(127);
		}
		return;
	}
	if (app->rebuild_pending)
		return;
	wmos_collect_page(app);
	if (wmos_pages[app->page].check)
		problem = wmos_pages[app->page].check(app);
	if (problem) {
		WMSetLabelText(app->error, problem);
		return;
	}
	if (app->page + 1 < wmos_page_count) {
		app->page++;
		if (app->page > app->reached)
			app->reached = app->page;
		wmos_rebuild_later(app);
	} else {
		start_install(app);
	}
}

/* Return goes on, Escape asks to leave: the keys no widget of the page took */
static void keys(WMEvent *event, void *data)
{
	WMOSApp *app = data;

	if (event->type != KeyPress)
		return;
	if (app->return_taken) {
		app->return_taken = 0;
		if (event->keysym == WK_Return || event->keysym == WK_KP_Enter)
			return;
	}
	if (event->keysym == WK_Escape)
		on_quit(NULL, data);
	else if (event->keysym == WK_Return || event->keysym == WK_KP_Enter)
		on_next(NULL, data);
}

/* a field ended with Return or Escape: as the window's keys */
static void field_ended(void *observer, WMNotification *n)
{
	long how = (long)WMGetNotificationClientData(n);
	WMOSApp *app = observer;
	int i;

	if (how == WMReturnTextMovement && (wmos_net_field(WMGetNotificationObject(n)) ||
					    wmos_disk_field(WMGetNotificationObject(n)) ||
					    wmos_software_field(WMGetNotificationObject(n)))) {
		app->return_taken = 1;
		return;
	}
	for (i = 0; i < app->row_count && app->rows[i].widget != WMGetNotificationObject(n); i++)
		;
	/* a row, or a field of a page of its own that keeps no Return for itself */
	if (i == app->row_count && !app->built)
		return;
	if (how == WMReturnTextMovement)
		on_next(NULL, app);
	else if (how == WMEscapeTextMovement)
		on_quit(NULL, app);
}

/* --- pages --- */
static void rebuild_now(void *data)
{
	WMOSApp *app = data;

	app->rebuild_pending = 0;
	show_page(app);
}

/* not inside the action of a widget that goes away */
void wmos_rebuild_later(WMOSApp *app)
{
	if (app->rebuild_pending)
		return;
	app->rebuild_pending = 1;
	WMAddTimerHandler(1, rebuild_now, app);
}

static void show_page(WMOSApp *app)
{
	static int last_page = -1;
	int last = app->page == wmos_page_count - 1, i, focus = -1;
	WMView *focused = WMGetFocusedView(app->win);
	char hint[64];

	/* a page opens with the keys on Next: Return takes what is shown, Tab goes to the fields.
	 * The same row keeps them when the page is made again. */
	if (last_page == app->page)
		for (i = 0; i < app->row_count; i++)
			if (app->rows[i].widget && WMWidgetView(app->rows[i].widget) == focused)
				focus = i;
	last_page = app->page;

	wmos_forget_page(app);
	if (app->page_box) {
		WMView *old = WMWidgetView(app->page_box);

		WMRemoveBoxSubview(app->body, old);
		WMDestroyWidget(app->page_box);
	}
	app->bar = NULL;
	app->percent_label = app->stage_label = app->elapsed_label = NULL;
	app->log = NULL;
	app->page_box = WMCreateColumnBox(app->body);
	WMAddBoxWidget(app->body, app->page_box, True, True);

	WMSetWindowTitle(app->win, tr("app_title"));
	if (app->installing) {
		WMSetLabelText(app->title, tr(app->failed ? "install_failed_title" :
					      app->finished ? "install_done_title" : "installing"));
		WMSetLabelText(app->hint, tr(app->failed ? "install_failed_body" :
					     app->finished ? "install_done_body" : "installing_hint"));
		wmos_install_page(app, app->page_box);
	} else {
		snprintf(hint, sizeof hint, "%s_hint", wmos_pages[app->page].id);
		WMSetLabelText(app->title, tr(wmos_pages[app->page].id));
		WMSetLabelText(app->hint, tr(hint));
		if (last)
			wmos_summary(app, app->page_box);
		else
			wmos_build_page(app, app->page_box);
	}
	WMSetLabelText(app->error, "");
	WMSetButtonText(app->quit, tr(app->installing && app->finished && !app->failed ? "close" : "quit"));
	WMSetButtonText(app->back, tr("back"));
	WMSetButtonText(app->next, tr(app->installing ? "reboot" : last ? "install" : "next"));
	wmos_enable_button(app->quit, !app->installing || app->finished);
	wmos_enable_button(app->back, app->installing ? app->failed : app->page > 0);
	wmos_enable_button(app->next, !app->installing || (app->finished && !app->failed));

	WMRealizeWidget(app->page_box);
	WMRelayoutWindow(app->win);
	WMRedisplayWidget(app->sidebar);
	if (focus >= 0 && focus < app->row_count && app->rows[focus].widget)
		WMSetFocusToWidget(app->rows[focus].widget);
	else if (WMGetButtonEnabled(app->next))
		WMSetFocusToWidget(app->next);
}

static void load_icon(WMOSApp *app)
{
	static const char *const paths[] = {
		"/usr/share/icons/hicolor/scalable/apps/waymaker-os-installer.svg",
		"data/waymaker-os-installer.svg", "installer/data/waymaker-os-installer.svg", NULL
	};
	RImage *image;
	int i;

	for (i = 0; paths[i]; i++) {
		image = RLoadSVG(paths[i], SIDE_ICON, SIDE_ICON);
		if (!image)
			continue;
		app->icon = WMCreatePixmapFromRImage(app->scr, image, 0);
		WMSetApplicationIconImage(app->scr, image);
		RReleaseImage(image);
		return;
	}
}

void wmos_app_open(WMOSApp *app)
{
	WMBox *content, *page, *nav;
	WMWidget *line;

	app->title_font = WMBoldSystemFontOfSize(app->scr, WMPanelTitlePixels);
	app->bold_font = WMDefaultBoldSystemFont(app->scr);
	load_icon(app);
	if (!*wmos_get(&app->cfg, "hostname")) {
		char name[64];

		hostname_suggest(hostname_dmi, name, sizeof name);
		wmos_set(&app->cfg, "hostname", name);
	}

	app->win = WMCreateWindow(app->scr, "wmos-installer");
	WMSetWindowCloseAction(app->win, on_quit, app);
	WMCreateEventHandler(WMWidgetView(app->win), KeyPressMask, keys, app);
	WMAddNotificationObserver(field_ended, app, WMTextDidEndEditingNotification, NULL);

	content = WMCreateRowBox(app->win);
	WMSetBoxSpacing(content, 0);
	WMSetWindowLayout(app->win, content);

	app->sidebar = WMCreateDrawingArea(content);
	WMHangData(app->sidebar, app);
	WMSetWidgetMeasureProcs(app->sidebar, &sidebar_measure);
	WMSetViewPaintProc(WMWidgetView(app->sidebar), paint_sidebar, app);
	WMCreateEventHandler(WMWidgetView(app->sidebar), ButtonPressMask, sidebar_pressed, app);
	WMAddBoxWidget(content, app->sidebar, False, True);

	page = WMCreateColumnBox(content);
	WMSetBoxBorderWidth(page, 18);
	WMAddBoxWidget(content, page, True, True);
	app->title = WMCreateLabel(page);
	WMSetLabelFont(app->title, app->title_font);
	WMAddBoxWidget(page, app->title, False, True);
	app->hint = WMCreateLabel(page);
	WMSetLabelWraps(app->hint, True);
	WMSetLabelTextColor(app->hint, WMSecondaryTextColor(app->scr));
	WMAddBoxWidget(page, app->hint, False, True);
	line = WMCreateDrawingArea(page);
	WMSetWidgetPreferredSize(line, 1, 2);
	WMSetViewPaintProc(WMWidgetView(line), paint_line, app);
	WMAddBoxWidget(page, line, False, True);

	app->body = WMCreateColumnBox(page);
	WMAddBoxWidget(page, app->body, True, True);
	WMSetLayoutSpaceAfter(app->body, WMCompactSpacing);

	/* what is missing is said beside the buttons, in as many lines as it takes */
	nav = WMAddBoxRow(page, False);
	app->quit = wmos_button(nav, "quit", on_quit, app, False, False);
	app->error = WMCreateLabel(nav);
	WMSetLabelTextColor(app->error, WMCreateRGBColor(app->scr, 0xb000, 0x2000, 0x2000, False));
	WMSetLabelFont(app->error, app->bold_font);
	WMSetLabelWraps(app->error, True);
	WMAddBoxWidget(nav, app->error, True, False);
	app->back = wmos_button(nav, "back", on_back, app, False, False);
	app->next = wmos_button(nav, "next", on_next, app, False, False);
	WMSetLayoutSameWidth(app->back, app->next);

	snprintf(app->zone_region, sizeof app->zone_region, "%.*s",
		 (int)strcspn(wmos_get(&app->cfg, "timezone"), "/"), wmos_get(&app->cfg, "timezone"));
	show_page(app);
	WMRealizeWidget(app->win);
	WMResizeWidget(app->win, WIN_WIDTH, WIN_HEIGHT);
	WMSetWindowMinSize(app->win, 760, 520);
	WMMapSubwidgets(app->win);
	WMMapWidget(app->win);
}

int wmos_app_run(WMOSApp *app)
{
	wmos_app_open(app);
	WMScreenMainLoop(app->scr);
	return 0;
}

int wmos_app_snapshot(WMOSApp *app, const char *page, const char *path)
{
	RImage *img;
	int i, ok;

	wmos_app_open(app);
	for (i = 0; i < wmos_page_count; i++)
		if (strcmp(wmos_pages[i].id, page) == 0)
			app->page = app->reached = i;
	if (strncmp(page, "install", 7) == 0) {
		app->page = wmos_page_count - 1;
		app->installing = 1;
	}
	show_page(app);
	/* a page that reads the system fills itself a moment later */
	for (i = 0; app->built && i < 150; i++) {
		struct timespec t = { 0, 10000000 };

		nanosleep(&t, NULL);
		WMProcessEvents(app->scr, 0);
		WHandleEvents(0);
	}
	if (app->installing) {
		wmos_install_output(app, "@@PROGRESS 58 stage_packages");
		wmos_install_output(app, "(184/312) installing mesa");
		if (strcmp(page, "installed") == 0) {
			wmos_install_output(app, "@@PROGRESS 100 stage_done");
			app->finished = 1;
			show_page(app);
		}
	}
	img = WMSnapshotWindow(app->win);
	ok = img && RSaveImage(img, path, "PNG");
	if (img)
		RReleaseImage(img);
	return ok ? 0 : 1;
}

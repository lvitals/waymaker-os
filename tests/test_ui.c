/* Drives the installer by the keyboard on the headless backend, up to a (fake) installation.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../installer/src/app.h"
#include "../installer/src/i18n.h"
#include "../installer/src/disks.h"
#include "../installer/src/net.h"
#include "../installer/src/software.h"
#include "../installer/src/users.h"

#include <WINGs/WBackend.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static WMOSApp app;
static int failures;

static void check(int ok, const char *what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	failures += !ok;
}

static void queue(unsigned keysym, const char *text, unsigned state)
{
	WMEvent e;

	memset(&e, 0, sizeof e);
	e.type = KeyPress;
	e.window = WMWidgetView(app.win);	/* as the compositor gives the keys back after a panel */
	e.keysym = keysym;
	e.state = state;
	snprintf(e.text, sizeof e.text, "%s", text);
	WMHeadlessQueueEvent(WMScreenBackend(app.scr), &e);
	e.type = KeyRelease;
	WMHeadlessQueueEvent(WMScreenBackend(app.scr), &e);
}

static void settle(int rounds)
{
	struct timespec t = { 0, 4000000 };

	while (rounds--) {
		nanosleep(&t, NULL);
		WMProcessEvents(app.scr, 0);
		WHandleEvents(0);
		WMFlushScreen(app.scr);
	}
}

static void key(unsigned keysym, const char *text)
{
	queue(keysym, text, 0);
	settle(6);
}

static WMWidget *widget(const char *k)
{
	int i;

	for (i = 0; i < app.row_count; i++)
		if (strcmp(app.rows[i].field->key, k) == 0)
			return app.rows[i].widget;
	return NULL;
}

static int focused(WMWidget *w)
{
	return w && WMGetFocusedView(app.win) == WMWidgetView(w);
}

/* Tab, as a person, until w has the keys */
static int tab_to(WMWidget *w)
{
	int i;

	for (i = 0; i < 40 && !focused(w); i++)
		key(WK_Tab, "\t");
	return focused(w);
}

static void type(const char *text)
{
	char c[2] = "";

	for (; *text; text++) {
		c[0] = *text;
		key((unsigned char)*text, c);
	}
}

static const char *here(void)
{
	return wmos_pages[app.page].id;
}

/* Return on a pop-up opens it: Tab to Next first, as a person does */
static void go_on(void)
{
	int i;

	for (i = 0; i < 40 && !focused(app.next); i++)
		key(WK_Tab, "\t");
	key(WK_Return, "\r");
}

static int order_wrong;

/* from the left of the panel */
static int left_of(WMButton *b)
{
	return WMGetViewScreenPosition(WMWidgetView(b)).x;
}

/* Next, and a key waiting for the panel it opens */
static void answer(void *data)
{
	unsigned k = *(unsigned *)data;

	if (!app.panel)
		return;
	order_wrong |= left_of(app.panel->defBtn) <= left_of(app.panel->othBtn) ||
		strcmp(WMGetButtonText(app.panel->defBtn), wmos_i18n_tr("install")) != 0;
	{
		WMEvent e;

		memset(&e, 0, sizeof e);
		e.type = KeyPress;
		e.keysym = k;
		e.window = WMWidgetView(app.panel->win);
		WMHeadlessQueueEvent(WMScreenBackend(app.scr), &e);
		e.type = KeyRelease;
		WMHeadlessQueueEvent(WMScreenBackend(app.scr), &e);
	}
}

static void key_then(unsigned k, int ms)
{
	WMAddTimerHandler(ms, answer, &k);
	key(WK_Return, "\r");
	settle(6);
}

int main(int argc, char **argv)
{
	/* TEST_SCREEN_HEIGHT: a small screen */
	const char *tall = getenv("TEST_SCREEN_HEIGHT");
	int height = tall ? atoi(tall) : 768;
	int i, page;

	WMInitializeApplication("WMOSInstallerTest", &argc, argv);
	wmos_config_init(&app.cfg);
	wmos_i18n_set_language("en");
	app.scr = WMCreateScreen(WMCreateHeadlessBackend(1024, height));
	wmos_app_open(&app);
	/* the room the compositor says there is */
	W_ViewSurface(WMWidgetView(app.win))->boundsWidth = 1024;
	W_ViewSurface(WMWidgetView(app.win))->boundsHeight = height;
	settle(10);

	check(strcmp(here(), "language") == 0, "starts on the language");
	check(focused(app.next), "a page opens with the keys on Next");
	check(tab_to(widget("ui_language")), "Tab reaches the list");
	key(WK_Down, "");
	check(wmos_is(&app.cfg, "ui_language", "pt_BR"), "Down chooses the next language");
	check(wmos_is(&app.cfg, "timezone", "America/Sao_Paulo"), "the language brings its time zone");
	check(wmos_is(&app.cfg, "keymap", "br-abnt2") && wmos_is(&app.cfg, "xkb_layout", "br"), "the language brings its keyboard");
	check(focused(widget("ui_language")), "the list keeps the keys when the page changes");
	key(WK_Return, "\r");
	check(strcmp(here(), "region") == 0, "Return on a list goes on");
	check(widget("timezone") != NULL, "the cities of the region are shown");
	check(focused(app.next), "the next page opens on Next too");
	check(tab_to(widget("timezone")), "Tab goes to the fields");

	/* Escape asks (the modal loop ends by itself without more input): nothing is left */
	key(WK_Escape, "");
	settle(5);
	check(strcmp(here(), "region") == 0, "Escape does not lose the page");

	/* the network: no Internet, no next page; then the packages can be reached */
	while (strcmp(here(), "connection") && app.page < 5) {
		page = app.page;
		go_on();
		if (app.page == page)
			break;
	}
	check(strcmp(here(), "connection") == 0, "reaches the network");
	settle(80);
	go_on();
	check(strcmp(here(), "connection") == 0, "without the Internet it does not go on");
	/* the laptop: a protected network, and an open one */
	if (getenv("FAKE_NMCLI_LAPTOP")) {
		WMWidget *field = wmos_net_widget("password");

		check(!tab_to(field), "no password to type before a network is chosen");
		check(tab_to(wmos_net_widget("list")), "Tab reaches the networks");
		key(WK_Down, "");
		check(wmos_net_widget("password") == field && focused(wmos_net_widget("list")),
		      "choosing a network keeps the page and the keys");
		check(tab_to(field), "a protected network asks for its password");
		type("abc");
		/* the list read again: what is typed stays */
		settle(80);
		{
			char *t = WMGetTextFieldText(field);

			check(focused(field) && strcmp(t, "abc") == 0, "the password typed outlives a new reading");
			wfree(t);
		}
		tab_to(wmos_net_widget("list"));
		key(WK_Down, "");
		check(!tab_to(field), "an open network asks for none");
		check(tab_to(wmos_net_widget("hidden")), "Tab reaches the hidden network");
		key(WK_space, " ");
		check(focused(wmos_net_widget("hidden")) && tab_to(field), "a hidden network asks for its password");
		tab_to(wmos_net_widget("hidden"));
		key(WK_space, " ");
		check(!tab_to(field), "and no more when it is not hidden");
	}
	if (getenv("TEST_ONLINE_FILE"))
		fclose(fopen(getenv("TEST_ONLINE_FILE"), "w"));
	for (i = 0; i < 1500 && net_state()->online != 1; i++)
		settle(1);
	check(net_state()->online == 1, "the connection is noticed by itself");

	go_on();
	check(strcmp(here(), "storage") == 0 && focused(app.next), "reaches the storage, on Next");
	for (i = 0; i < 300 && disks_state() == DisksLoading; i++)
		settle(1);
	check(disks_state() == DisksReady && disks_count() == 4, "the disks are read");
	check((int)WMWidgetHeight(app.win) <= height, "the storage fits the screen");
	go_on();
	check(strcmp(here(), "storage") == 0 && disks_pending(NULL, 0) == 0, "without a place for the system it does not go on");
	check(!tab_to(wmos_disk_widget("luks_password")), "no password to type without encryption");
	check(tab_to(wmos_disk_widget("encrypt")), "Tab reaches encryption");
	key(WK_space, " ");
	check(wmos_on(&app.cfg, "encrypt"), "Space switches encryption on");
	check((int)WMWidgetHeight(app.win) <= height, "it still fits with the password shown");
	check(disk_auto(0, &app.cfg, wmos_has_uefi(), 1) == NULL, "beside Windows, encrypted");
	go_on();
	check(strcmp(here(), "storage") == 0, "an empty disk password does not go on");
	check(tab_to(wmos_disk_widget("luks_password")), "the password can be typed");
	type("abcd");
	check(tab_to(wmos_disk_widget("luks_confirm")), "and again");
	type("abce");
	go_on();
	check(strcmp(here(), "storage") == 0, "passwords that differ do not go on");
	tab_to(wmos_disk_widget("luks_confirm"));
	key(WK_BackSpace, "");
	type("d");
	key(WK_Return, "\r");
	check(strcmp(here(), "memory") == 0 && wmos_is(&app.cfg, "luks_password", "abcd"), "Return in the password goes on");
	/* back, without encryption */
	app.page--;
	wmos_rebuild_later(&app);
	settle(6);
	check(strcmp(here(), "storage") == 0 && tab_to(wmos_disk_widget("encrypt")), "back in the storage");
	key(WK_space, " ");
	check(!wmos_on(&app.cfg, "encrypt"), "encryption switched off");
	disks_reset();
	check(disk_auto(0, &app.cfg, wmos_has_uefi(), 1) == NULL, "beside Windows");
	go_on();
	check(strcmp(here(), "memory") == 0, "goes on without encryption");
	check(widget("zram_algorithm") != NULL, "zram settings are shown");
	for (i = 0; i < 20 && !focused(widget("swap_zram")); i++)
		key(WK_Tab, "\t");
	key(WK_space, " ");
	check(!wmos_on(&app.cfg, "swap_zram") && !widget("zram_algorithm"), "and hidden without zram");
	for (i = 0; i < 12 && strcmp(here(), "software"); i++)
		go_on();
	check(strcmp(here(), "software") == 0, "reaches the programs");
	for (i = 0; i < 500 && software()->state == SoftwareLoading; i++)
		settle(1);
	check(software()->state == SoftwareReady && software()->count == 5, "the list of programs is read");
	{
		int found[16], n, fit = software_search("", "", found, 16, &n);

		check(fit == 2 && n == 2, "without a search, only programs");
		check(software_search("NAVEG", "", found, 16, &n) == 1 &&
		      strcmp(software()->items[found[0]].package, "firefox") == 0, "found by what it does");
		check(software_search("", "Graphics", found, 16, &n) == 1, "found by its category");
		software_search("gimp", "", found, 16, &n);
		check(n == 2 && strcmp(software()->items[found[0]].package, "gimp") == 0, "the program before its library");
		/* as a person: the field, the letters, Return */
		for (i = 0; i < 30 && !(WMGetFocusedView(app.win) && WMWidgetOfView(WMGetFocusedView(app.win)) &&
					wmos_software_is_search(WMWidgetOfView(WMGetFocusedView(app.win)))); i++)
			key(WK_Tab, "\t");
		key('g', "g");
		key('i', "i");
		key('m', "m");
		key(WK_Return, "\r");
		check(strcmp(here(), "software") == 0 && wmos_is(&app.cfg, "packages", "gimp"), "Return adds what was found");
		key(WK_Return, "\r");
		check(wmos_is(&app.cfg, "packages", "gimp"), "nothing is added twice");
		settle(40);
		check(software()->total == 42, "the total is calculated");
		software_search("firefox", "", found, 16, &n);
		software_add(&app.cfg, found[0]);
		check(wmos_is(&app.cfg, "packages", "gimp firefox"), "kept in the order they were added");
		software_remove(&app.cfg, software()->added[0]);
		check(wmos_is(&app.cfg, "packages", "firefox") && software()->added_count == 1, "and taken away");
	}
	for (i = 0; i < 2 && strcmp(here(), "users"); i++)
		go_on();
	check(strcmp(here(), "users") == 0, "reaches the users");
	check(strstr(wmos_get(&app.cfg, "partition_plan"), "resize /dev/sda 3 ntfs") != NULL &&
	      wmos_is(&app.cfg, "disk_device", "/dev/sda"), "the plan is kept");
	go_on();
	check(strcmp(here(), "users") == 0, "a user without a name does not go on");
	WMSetLabelText(app.error, wmos_i18n_tr("bad_username"));
	settle(2);
	check(WMWidgetHeight(app.error) >= WMGetLabelTextHeight(app.error, WMWidgetWidth(app.error)) &&
	      WMWidgetHeight(app.error) >= 2 * WMFontHeight(app.bold_font), "a long problem is said whole, in more lines");
	/* as a person: the full name makes the login */
	WMSetFocusToWidget(app.next);
	for (i = 0; i < 40 && !(WMGetFocusedView(app.win) && wmos_users_is_name(WMWidgetOfView(WMGetFocusedView(app.win)))); i++)
		key(WK_Tab, "\t");
	key('A', "A");
	key('n', "n");
	key('a', "a");
	key(' ', " ");
	key('B', "B");
	check(strcmp(app.cfg.users.user[0].name, "Ana B") == 0 && strcmp(app.cfg.users.user[0].login, "ana") == 0,
	      "the full name suggests the login");
	go_on();
	check(strcmp(here(), "users") == 0, "a user without a password does not go on");
	app.cfg.users.user[0].later = 1;
	go_on();
	check(strcmp(here(), "computer") == 0, "unless it is chosen at the first login");
	check(app.rows[1].options.count == 1 && app.rows[2].options.count == 2,
	      "who has no password yet is not let in by itself, nor gives root's");
	app.cfg.users.user[0].later = 0;
	strcpy(app.cfg.users.user[0].password, "secret");
	strcpy(app.cfg.users.user[0].again, "other");
	check(wmos_users_check(&app) != NULL, "passwords that differ are refused");
	strcpy(app.cfg.users.user[0].again, "secret");
	check(users_add(&app.cfg.users) == 1, "another user");
	strcpy(app.cfg.users.user[1].login, "bia");
	app.cfg.users.user[1].later = 1;
	check(wmos_users_check(&app) == NULL, "two users");
	wmos_rebuild_later(&app);
	settle(6);
	check(app.rows[1].options.count == 2 && app.rows[2].options.count == 3, "who has a password can");
	check(*wmos_get(&app.cfg, "hostname") && widget("hostname"), "a name for the computer is suggested");
	WMSetTextFieldText(widget("hostname"), "my computer");
	go_on();
	check(strcmp(here(), "computer") == 0, "a name with a space does not go on");
	WMSetTextFieldText(widget("hostname"), "Ideapad-42");
	if (failures)
		return 1;
	go_on();
	check(strcmp(here(), "review") == 0, "reaches the review");
	check(wmos_is(&app.cfg, "hostname", "ideapad-42"), "the name typed is kept, in lower case");

	/* the confirmation: Cancel at the left, Install at the right, with Return */
	go_on();
	check(!app.installing, "the question alone does not install");
	key_then(WK_Escape, 8);
	check(!app.installing, "Escape in the question does not install");
	key_then(WK_Escape, 1500);
	check(!app.installing, "nor when it can be answered");
	key_then(WK_Return, 8);
	check(!app.installing, "a Return at once does not install");
	check(!order_wrong, "Cancel is at the left, Install at the right");
	if (failures)
		return 1;
	key_then(WK_Return, 1500);
	check(app.installing, "Return installs once it can be answered");

	/* the installation: the script of the test stands for wmos-install */
	check(app.child > 0, "the backend starts");
	for (i = 0; i < 400 && !app.finished; i++)
		settle(1);
	check(app.finished && !app.failed, "the installation finishes");
	check(app.percent == 100 && WMGetProgressIndicatorValue(app.bar) == 100, "the bar reaches 100%");
	check(WMGetButtonEnabled(app.next), "it can be restarted");
	/* Return on the restart button: the test must never restart the computer */
	go_on();
	printf("%d failures\n", failures);
	return failures != 0;
}

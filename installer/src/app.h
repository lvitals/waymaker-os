/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_APP_H
#define WMOS_APP_H

#include <WINGs/WINGs.h>
#include <WINGs/WUtil.h>

#include <sys/types.h>

#include "config.h"
#include "sysdata.h"

typedef struct WMOSApp WMOSApp;

typedef enum { FieldChoice, FieldSwitch, FieldList, FieldText, FieldSecret, FieldNote } WMOSFieldKind;

/* One row of a page. Nothing is typed but the user's name and the passwords. */
typedef struct {
	WMOSFieldKind kind;
	const char *key;	/* in the configuration; a note's text */
	const char *label;
	/* "value:text key|value:text key"; a text not in the catalog is shown as it is */
	const char *options;
	void (*fill)(WMOSApp *app, WMOSOptions *o);	/* instead of options */
	int (*shown)(WMOSApp *app);	/* NULL: always */
} WMOSField;

typedef struct {
	const char *id;	/* its title; id_hint: what it is for */
	const WMOSField *fields;
	int count;
	/* a text to show when the page is not complete, NULL when it is */
	const char *(*check)(WMOSApp *app);
	/* a page with widgets of its own instead of fields; close: they are going away */
	void (*build)(WMOSApp *app, WMBox *box);
	void (*close)(WMOSApp *app);
	void (*summary)(WMOSApp *app, char *buf, size_t size);	/* its line in the review */
} WMOSPage;

enum { WMOS_MAX_ROWS = 16 };

typedef struct {
	WMOSApp *app;
	const WMOSField *field;
	WMOSOptions options;
	WMWidget *widget;
} WMOSRow;

struct WMOSApp {
	WMScreen *scr;
	WMWindow *win;
	WMBox *body;	/* sidebar and page */
	WMBox *page_box;	/* what changes from page to page */
	WMWidget *sidebar;
	WMLabel *title, *hint, *error;
	WMFont *title_font, *bold_font;
	WMPixmap *icon;
	WMButton *quit, *back, *next;
	WMOSConfig cfg;
	char luks_confirm[WMOS_VALUE], root_confirm[WMOS_VALUE];
	char zone_region[64];
	WMOSRow rows[WMOS_MAX_ROWS];
	int row_count;
	int page, reached;
	const WMOSPage *built;	/* the page of its own being shown */
	int rebuild_pending;
	int show_secrets;
	int return_taken;	/* by a field of the page: the window gets it next */

	/* the installation */
	int installing, finished, failed;
	pid_t child;
	int pipe_fd;
	WMHandlerID pipe_handler, clock;
	char line[1024];
	size_t line_len;
	long started;
	int percent;
	WMProgressIndicator *bar;
	WMLabel *percent_label, *stage_label, *elapsed_label;
	WMText *log;
	WMHandlerID ask_timer;
	WMAlertPanel *panel;	/* the question being asked */
};

extern const WMOSPage wmos_pages[];
extern const int wmos_page_count;

void wmos_app_open(WMOSApp *app);
int wmos_app_run(WMOSApp *app);
int wmos_app_snapshot(WMOSApp *app, const char *page, const char *path);
/* the language, and the usual choices of its country */
void wmos_apply_language(WMOSApp *app, const char *lang);
void wmos_enable_button(WMButton *b, int enabled);
void wmos_rebuild_later(WMOSApp *app);
/* rows of a page; the first row that can take the keys */
void wmos_build_page(WMOSApp *app, WMBox *box);
void wmos_collect_page(WMOSApp *app);
void wmos_forget_page(WMOSApp *app);
void wmos_summary(WMOSApp *app, WMBox *box);

/* net_page.c */
void wmos_net_build(WMOSApp *app, WMBox *box);
void wmos_net_close(WMOSApp *app);
const char *wmos_net_check(WMOSApp *app);
void wmos_net_summary(WMOSApp *app, char *buf, size_t size);
int wmos_net_field(WMTextField *t);
/* "list", "password", "hidden"; NULL when the page has none (the cable) */
WMWidget *wmos_net_widget(const char *key);
/* keyboard_page.c */
void wmos_keyboard_build(WMOSApp *app, WMBox *box);
void wmos_keyboard_close(WMOSApp *app);
void wmos_keyboard_summary(WMOSApp *app, char *buf, size_t size);

/* disk_page.c */
void wmos_disk_build(WMOSApp *app, WMBox *box);
void wmos_disk_close(WMOSApp *app);
const char *wmos_disk_check(WMOSApp *app);
void wmos_disk_summary(WMOSApp *app, char *buf, size_t size);
int wmos_disk_field(WMTextField *t);
/* its switches and fields, by the key they set: "trim", "encrypt", "luks_password"... */
WMWidget *wmos_disk_widget(const char *key);
/* users_page.c */
void wmos_users_build(WMOSApp *app, WMBox *box);
void wmos_users_close(WMOSApp *app);
const char *wmos_users_check(WMOSApp *app);
int wmos_users_is_name(const void *widget);
void wmos_users_summary(WMOSApp *app, char *buf, size_t size);
/* software_page.c */
void wmos_software_build(WMOSApp *app, WMBox *box);
void wmos_software_close(WMOSApp *app);
void wmos_software_summary(WMOSApp *app, char *buf, size_t size);
int wmos_software_field(WMTextField *t);
int wmos_software_is_search(const void *widget);

int wmos_backend_start(WMOSApp *app);
void wmos_install_page(WMOSApp *app, WMBox *box);
void wmos_install_output(WMOSApp *app, const char *line);

#endif

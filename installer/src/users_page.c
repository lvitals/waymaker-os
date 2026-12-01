/* The page of the users: who there are at the left, the one chosen at the right.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "faces.h"
#include "i18n.h"
#include "users.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define tr wmos_i18n_tr
#define ROW 48
#define THUMB 32
#define PER_LINE 8
#define MAX_FACES 32
#define LABEL_LETTERS 16

static struct {
	WMOSApp *app;
	int chosen, filling, show_password;
	WMList *list;
	WMButton *add, *remove, *admin, *later, *none, *thumb[MAX_FACES];
	WMTextField *name, *login, *password, *again;
	WMWidget *picture;
	WMLabel *said;
	WMPixmap *faces[MAX_FACES];	/* kept from one showing to the next */
	WMOSOptions names;
	WMColor *initials[6], *white;
} pg;

static WMOSUsers *users(void) { return &pg.app->cfg.users; }
static WMOSUser *chosen(void) { return &users()->user[pg.chosen]; }

/* --- pictures --- */
static int face_index(const char *face)
{
	int i;

	for (i = 0; *face && i < pg.names.count && i < MAX_FACES; i++)
		if (strcmp(pg.names.items[i].value, face) == 0)
			return i;
	return -1;
}

static void load_faces(void)
{
	int i;

	if (pg.names.count)
		return;
	faces_list(&pg.names);
	for (i = 0; i < pg.names.count && i < MAX_FACES; i++) {
		RImage *image = face_image(pg.names.items[i].value, THUMB);

		if (image) {
			pg.faces[i] = WMCreatePixmapFromRImage(pg.app->scr, image, 0);
			RReleaseImage(image);
		}
	}
}

/* the first letters of the name, as login screens show who has no picture */
static void initials_of(const WMOSUser *u, char *buf, size_t size)
{
	const char *p = *u->name ? u->name : *u->login ? u->login : "?";
	size_t n = 0;
	int words = 0;

	while (*p && words < 2 && n + 5 < size) {
		p += strspn(p, " ");
		if (!*p)
			break;
		buf[n++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 'a' + 'A' : *p);
		for (p++; ((unsigned char)*p & 0xC0) == 0x80 && n + 5 < size; p++)
			buf[n++] = *p;
		p += strcspn(p, " ");
		words++;
	}
	buf[n] = '\0';
}

static void paint_person(WMPainter *p, const WMOSUser *u, int x, int y)
{
	static const unsigned rgb[] = { 0x3B6EA5, 0x2E8B57, 0xB5651D, 0x8E4585, 0xC0392B, 0x4B5D67 };
	int face = face_index(u->face);
	char text[16];
	unsigned sum = 0, i;
	WMFont *f = pg.app->bold_font;

	if (face >= 0 && pg.faces[face]) {
		WMPaintPixmap(p, pg.faces[face], x, y);
		return;
	}
	for (i = 0; u->login[i]; i++)
		sum = sum * 31 + (unsigned char)u->login[i];
	sum %= 6;
	if (!pg.initials[sum])
		pg.initials[sum] = WMCreateRGBColor(pg.app->scr, (unsigned short)((rgb[sum] >> 16) * 257),
						    (unsigned short)((rgb[sum] >> 8 & 255) * 257),
						    (unsigned short)((rgb[sum] & 255) * 257), False);
	if (!pg.white)
		pg.white = WMCreateRGBColor(pg.app->scr, 0xFFFF, 0xFFFF, 0xFFFF, False);
	initials_of(u, text, sizeof text);
	WMPaintFillRect(p, pg.initials[sum], x, y, THUMB, THUMB);
	WMPaintString(p, f, pg.white, x + (THUMB - WMWidthOfString(f, text, (int)strlen(text))) / 2,
		      y + (THUMB - (int)WMFontHeight(f)) / 2, text, (int)strlen(text));
}

/* --- the list --- */
static void paint_cut(WMPainter *p, WMFont *f, WMColor *c, int x, int y, const char *text, int room)
{
	int n = (int)strlen(text);

	while (n > 0 && WMWidthOfString(f, text, n) > room)
		do
			n--;
		while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80);
	WMPaintString(p, f, c, x, y, text, n);
}

static void draw_user(WMList *l, int i, WMPainter *p, char *unused, int state, WMRect *r)
{
	const WMOSUser *u = &users()->user[i];
	WMScreen *scr = pg.app->scr;
	WMFont *font = WMDefaultSystemFont(scr);
	int selected = (state & WLDSSelected) != 0, fh = (int)WMFontHeight(font), x = r->pos.x + 6;
	int top = r->pos.y + ((int)r->size.height - 2 * fh) / 2, room = (int)r->size.width - THUMB - 22;
	WMColor *fg = selected ? WMSelectedTextColor(scr) : WMTextColor(scr);
	char text[160];

	(void)l;
	(void)unused;
	if (i >= users()->count)
		return;
	paint_person(p, u, x, r->pos.y + ((int)r->size.height - THUMB) / 2);
	x += THUMB + 8;
	paint_cut(p, pg.app->bold_font, fg, x, top, *u->name ? u->name : *u->login ? u->login : tr("us_new"), room);
	snprintf(text, sizeof text, "%s%s%s", u->login, *u->login && u->admin ? "  -  " : "", u->admin ? tr("us_admin_tag") : "");
	paint_cut(p, font, selected ? fg : WMSecondaryTextColor(scr), x, top + fh, text, room);
}

static void show_list(void)
{
	int i;

	WMClearList(pg.list);
	for (i = 0; i < users()->count; i++)
		WMInsertListItem(pg.list, i, "");
	WMSelectListItem(pg.list, pg.chosen);
	wmos_enable_button(pg.add, users()->count < USERS_MAX);
	wmos_enable_button(pg.remove, users()->count > 1);
}

/* --- the one chosen --- */
static void paint_picture(WMView *view, WMPainter *p, void *data)
{
	WMSize s = WMGetViewSize(view);

	(void)data;
	paint_person(p, chosen(), ((int)s.width - THUMB) / 2, ((int)s.height - THUMB) / 2);
}

static void show_thumbs(void)
{
	int i, face = face_index(chosen()->face);

	for (i = 0; i < pg.names.count && i < MAX_FACES; i++)
		WMSetButtonSelected(pg.thumb[i], i == face);
	wmos_enable_button(pg.none, face >= 0);
	WMRedisplayWidget(pg.picture);
	WMRedisplayWidget(pg.list);
}

static void show_chosen(void)
{
	const WMOSUser *u = chosen();

	pg.filling = 1;
	WMSetTextFieldText(pg.name, u->name);
	WMSetTextFieldText(pg.login, u->login);
	WMSetTextFieldText(pg.password, u->password);
	WMSetTextFieldText(pg.again, u->again);
	WMSetTextFieldEditable(pg.password, !u->later);
	WMSetTextFieldEditable(pg.again, !u->later);
	WMSetButtonSelected(pg.admin, u->admin);
	WMSetButtonSelected(pg.later, u->later);
	pg.filling = 0;
	show_thumbs();
}

static void take(WMTextField *t, char *to, size_t size)
{
	char *text = WMGetTextFieldText(t);

	snprintf(to, size, "%s", text ? text : "");
	if (text) {
		memset(text, 0, strlen(text));
		wfree(text);
	}
}

/* as it is typed */
static void typed(void *observer, WMNotification *n)
{
	WMTextField *t = WMGetNotificationObject(n);
	WMOSUser *u = chosen();

	(void)observer;
	if (pg.filling)
		return;
	WMSetLabelText(pg.said, "");
	if (t == pg.name) {
		take(t, u->name, sizeof u->name);
		if (!u->own_login) {
			users_suggest_login(users(), pg.chosen, u->name, u->login, sizeof u->login);
			pg.filling = 1;
			WMSetTextFieldText(pg.login, u->login);
			pg.filling = 0;
		}
	} else if (t == pg.login) {
		take(t, u->login, sizeof u->login);
		u->own_login = *u->login != '\0';
	} else if (t == pg.password) {
		take(t, u->password, sizeof u->password);
	} else if (t == pg.again) {
		take(t, u->again, sizeof u->again);
	}
	WMRedisplayWidget(pg.list);
	WMRedisplayWidget(pg.picture);
}

/* --- actions --- */
static void choose(int i)
{
	pg.chosen = i;
	WMSetLabelText(pg.said, "");
	show_list();
	show_chosen();
}

static void row_chosen(WMWidget *w, void *data)
{
	int row = WMGetListSelectedItemRow((WMList *)w);

	(void)data;
	if (row >= 0 && row < users()->count && row != pg.chosen)
		choose(row);
}

static void do_add(WMWidget *w, void *data)
{
	int i = users_add(users());

	(void)w;
	(void)data;
	if (i < 0)
		return;
	choose(i);
	WMSetFocusToWidget(pg.name);
}

static void do_remove(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	if (users_remove(users(), pg.chosen))
		choose(pg.chosen < users()->count ? pg.chosen : users()->count - 1);
}

static void face_chosen(WMWidget *w, void *data)
{
	int i = WMGetButtonTag((WMButton *)w);

	(void)data;
	if (i >= 0 && i < pg.names.count)
		snprintf(chosen()->face, sizeof chosen()->face, "%s", pg.names.items[i].value);
	show_thumbs();
}

static void no_face(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	chosen()->face[0] = '\0';
	show_thumbs();
}

static void switched(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	chosen()->admin = WMGetButtonSelected(pg.admin) != 0;
	chosen()->later = WMGetButtonSelected(pg.later) != 0;
	if (chosen()->later) {
		memset(chosen()->password, 0, sizeof chosen()->password);
		memset(chosen()->again, 0, sizeof chosen()->again);
	}
	WMSetLabelText(pg.said, "");
	show_chosen();
}

static void show_password(WMWidget *w, void *data)
{
	(void)data;
	pg.show_password = WMGetButtonSelected((WMButton *)w) != 0;
	WMSetTextFieldSecure(pg.password, !pg.show_password);
	WMSetTextFieldSecure(pg.again, !pg.show_password);
}

/* --- the page --- */
static WMBox *row(WMBox *box, const char *label)
{
	WMBox *line = WMCreateRowBox(box);
	WMLabel *l = WMCreateLabel(line);

	WMSetLabelText(l, *label ? tr(label) : "");
	WMSetLabelTextAlignment(l, WARight);
	WMSetWidgetPreferredSize(l, (unsigned)WMLettersWidth(WMDefaultSystemFont(pg.app->scr), LABEL_LETTERS), 0);
	WMAddBoxWidget(line, l, False, False);
	WMAddBoxWidget(box, line, False, True);
	return line;
}

static WMTextField *field(WMBox *box, const char *label, int secret)
{
	WMBox *line = row(box, label);
	WMTextField *t = WMCreateTextField(line);

	WMSetTextFieldSecure(t, secret != 0);
	WMAddNotificationObserver(typed, &pg, WMTextDidChangeNotification, t);
	WMAddBoxWidget(line, t, True, True);
	return t;
}

static WMButton *toggle(WMBox *box, const char *text, WMAction *action)
{
	WMBox *line = row(box, "");
	WMButton *b = WMCreateButton(line, WBTSwitch);

	WMSetButtonText(b, tr(text));
	WMSetButtonAction(b, action, NULL);
	WMSetViewAcceptsFocus(WMWidgetView(b), True);
	WMAddBoxWidget(line, b, True, True);
	return b;
}

static WMButton *button(WMBox *line, const char *text, WMAction *action)
{
	WMButton *b = WMCreateButton(line, WBTMomentaryPush);

	WMSetButtonText(b, tr(text));
	WMSetButtonAction(b, action, NULL);
	WMAddBoxWidget(line, b, True, True);
	return b;
}

static void build_gallery(WMBox *box)
{
	WMBox *line = row(box, "us_picture"), *all = WMCreateColumnBox(line), *thumbs = NULL;
	WMWidget *shown = WMCreateDrawingArea(line);
	int i;

	pg.picture = shown;
	WMSetWidgetPreferredSize(shown, THUMB + 8, THUMB + 8);
	WMSetViewPaintProc(WMWidgetView(shown), paint_picture, NULL);
	WMAddBoxWidget(line, shown, False, False);
	WMSetBoxSpacing(all, 2);
	for (i = 0; i < pg.names.count && i < MAX_FACES; i++) {
		if (i % PER_LINE == 0) {
			thumbs = WMCreateRowBox(all);
			WMSetBoxSpacing(thumbs, 2);
			WMAddBoxWidget(all, thumbs, False, True);
		}
		pg.thumb[i] = WMCreateButton(thumbs, WBTOnOff);
		if (pg.faces[i])
			WMSetButtonImage(pg.thumb[i], pg.faces[i]);
		WMSetButtonImagePosition(pg.thumb[i], WIPImageOnly);
		WMSetWidgetPreferredSize(pg.thumb[i], THUMB + 6, THUMB + 6);
		WMSetButtonTag(pg.thumb[i], i);
		WMSetButtonAction(pg.thumb[i], face_chosen, NULL);
		WMAddBoxWidget(thumbs, pg.thumb[i], False, False);
	}
	thumbs = WMCreateRowBox(all);
	pg.none = button(thumbs, "us_no_picture", no_face);
	WMAddBoxWidget(all, thumbs, False, True);
	WMAddBoxWidget(line, all, True, True);
}

void wmos_users_build(WMOSApp *app, WMBox *box)
{
	WMBox *both, *left, *right, *line;
	WMButton *b;

	pg.app = app;
	load_faces();
	if (pg.chosen >= users()->count)
		pg.chosen = 0;
	both = WMCreateRowBox(box);
	WMSetBoxSpacing(both, 10);
	left = WMCreateColumnBox(both);
	WMSetWidgetPreferredSize(left, 190, 0);
	WMAddBoxWidget(both, left, False, True);
	right = WMCreateColumnBox(both);
	WMAddBoxWidget(both, right, True, True);
	WMAddBoxWidget(box, both, True, True);

	pg.list = WMCreateList(left);
	WMSetListOverlayScroller(pg.list, True);
	WMSetListUserDrawProc(pg.list, draw_user);
	WMSetListUserDrawItemHeight(pg.list, ROW);
	WMSetListAction(pg.list, row_chosen, NULL);
	WMAddBoxWidget(left, pg.list, True, True);
	line = WMCreateRowBox(left);
	pg.add = button(line, "us_add", do_add);
	pg.remove = button(line, "us_remove", do_remove);
	WMAddBoxWidget(left, line, False, True);

	pg.name = field(right, "us_name", 0);
	pg.login = field(right, "username", 0);
	build_gallery(right);
	pg.admin = toggle(right, "us_admin", switched);
	pg.later = toggle(right, "us_later", switched);
	pg.password = field(right, "user_password", !pg.show_password);
	pg.again = field(right, "confirm", !pg.show_password);
	b = toggle(right, "show_passwords", show_password);
	WMSetButtonSelected(b, pg.show_password);
	pg.said = WMCreateLabel(right);
	WMSetLabelFont(pg.said, app->bold_font);
	WMAddBoxWidget(right, pg.said, False, True);
	show_list();
	show_chosen();
}

void wmos_users_close(WMOSApp *app)
{
	(void)app;
	WMRemoveNotificationObserver(&pg);
	pg.list = NULL;
}

const char *wmos_users_check(WMOSApp *app)
{
	int who;
	const char *why = users_check(&app->cfg.users, &who);

	/* the one it is about is shown */
	if (why && who >= 0 && who != pg.chosen) {
		if (pg.list)
			choose(who);
		pg.chosen = who;
	}
	return why ? tr(why) : NULL;
}

void wmos_users_summary(WMOSApp *app, char *buf, size_t size)
{
	const WMOSUsers *u = &app->cfg.users;
	size_t n = (size_t)snprintf(buf, size, "%s:  ", tr("users"));
	int i;

	for (i = 0; i < u->count && n < size; i++)
		n += (size_t)snprintf(buf + n, size - n, "%s%s%s%s%s", i ? ", " : "", u->user[i].login,
				      u->user[i].admin || u->user[i].later ? " (" : "",
				      u->user[i].admin && u->user[i].later ? tr("us_both_tags") :
				      u->user[i].admin ? tr("us_admin_tag") : u->user[i].later ? tr("us_later_tag") : "",
				      u->user[i].admin || u->user[i].later ? ")" : "");
}

int wmos_users_is_name(const void *widget)
{
	return widget && widget == (const void *)pg.name;
}

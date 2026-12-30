/* The page of the network: the cable or Wi-Fi, before anything is downloaded.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "i18n.h"
#include "net.h"
#include "parts.h"

#include <stdio.h>
#include <string.h>

#define tr wmos_i18n_tr
#define ROW_HEIGHT 28
#define BARS 4

static struct {
	WMOSApp *app;
	WMLabel *status, *message, *details;
	WMList *list;
	WMButton *connect, *disconnect, *forget, *rescan, *radio, *hidden_button;
	WMTextField *name, *password;
	WMBox *name_row, *password_row, *show_row;	/* of Wi-Fi, shown when they are asked for */
	int wifi;	/* what is shown: Wi-Fi, or the cable */
	int built_wifi;	/* what the widgets of the page were made for */
	int chosen;	/* the user chose it */
	int hidden, show_password;
	char ssid[128];	/* the network selected, kept while the list changes */
	char device[32];
	char text[320];	/* the last message */
} np;

static int has(const char *type) { return net_device(type) != NULL; }

static const NetNetwork *selected_network(void)
{
	const NetState *s = net_state();
	int i;

	for (i = 0; i < s->network_count; i++)
		if (strcmp(s->networks[i].ssid, np.ssid) == 0)
			return &s->networks[i];
	return NULL;
}

static const NetDevice *selected_device(void)
{
	const NetState *s = net_state();
	int i;

	if (np.wifi)
		return net_device("wifi");
	for (i = 0; i < s->device_count; i++)
		if (strcmp(s->devices[i].type, "ethernet") == 0 && strcmp(s->devices[i].name, np.device) == 0)
			return &s->devices[i];
	return net_device("ethernet");
}

static const char *state_text(const NetDevice *d)
{
	if (net_connected(d))
		return tr("net_connected");
	if (strncmp(d->state, "connecting", 10) == 0)
		return tr("net_connecting");
	if (strcmp(d->state, "unavailable") == 0)
		return tr(strcmp(d->type, "wifi") == 0 ? "net_radio_off" : "net_unplugged");
	return tr("net_disconnected");
}

static int is_secured(const NetNetwork *n) { return *n->security && strcmp(n->security, "--") != 0; }
static int is_enterprise(const NetNetwork *n) { return strstr(n->security, "802.1X") != NULL; }

/* a network that asks for a password not known yet, or a hidden one */
static int wants_password(void)
{
	const NetNetwork *n = selected_network();

	return np.wifi && (np.hidden || (n && is_secured(n) && !n->saved && !n->in_use && !is_enterprise(n)));
}

/* --- drawing --- */
static void draw_row(WMList *l, int index, WMPainter *p, char *text, int state, WMRect *r)
{
	const NetState *s = net_state();
	WMScreen *scr = np.app->scr;
	int selected = (state & WLDSSelected) != 0;
	WMColor *fg = selected ? WMSelectedTextColor(scr) : WMTextColor(scr);
	WMColor *dim = selected ? fg : WMSecondaryTextColor(scr);
	WMFont *font = WMDefaultSystemFont(scr);
	int y = r->pos.y + ((int)r->size.height - (int)WMFontHeight(font)) / 2, i, x = r->pos.x + 10;
	char right[200] = "";

	(void)l;
	if (np.wifi && index < s->network_count) {
		const NetNetwork *n = &s->networks[index];

		for (i = 0; i < BARS; i++) {
			unsigned h = 4 + 3 * (unsigned)i;

			WMPaintFillRect(p, n->signal > i * 100 / BARS ? fg : WMSeparatorColor(scr), x + i * 5,
					r->pos.y + ((int)r->size.height + 13) / 2 - (int)h, 3, h);
		}
		x += BARS * 5 + 10;
		snprintf(right, sizeof right, "%s%s%d%%", n->in_use ? tr("net_connected") : n->saved ? tr("net_saved") :
			 is_secured(n) ? n->security : tr("net_open"), "    ", n->signal);
		font = n->in_use ? np.app->bold_font : font;
	} else if (!np.wifi) {
		int k = 0;

		for (i = 0; i < s->device_count; i++)
			if (strcmp(s->devices[i].type, "ethernet") == 0 && k++ == index)
				snprintf(right, sizeof right, "%s", state_text(&s->devices[i]));
	}
	WMPaintString(p, font, fg, x, y, text, (int)strlen(text));
	WMPaintString(p, WMDefaultSystemFont(scr), dim,
		      r->pos.x + (int)r->size.width - 10 - WMWidthOfString(WMDefaultSystemFont(scr), right, (int)strlen(right)),
		      y, right, (int)strlen(right));
}

/* --- what is shown, from what was read --- */

/* another network, or none asks for it any more */
static void clear_password(void)
{
	if (np.password)
		WMSetTextFieldText(np.password, "");
}

/* the name of a hidden network, and the password of one that asks for it */
static void show_fields(void)
{
	if (!np.wifi)
		return;
	if (!wants_password())
		clear_password();
	WMSetButtonSelected(np.hidden_button, np.hidden);
	wmos_show(np.app, np.name_row, np.hidden);
	wmos_show(np.app, np.password_row, wants_password());
	wmos_show(np.app, np.show_row, wants_password());
}

static void show_buttons(void)
{
	const NetState *s = net_state();
	const NetDevice *d = selected_device();
	const NetNetwork *n = selected_network();
	int busy = net_busy(), can = s->running && d && !busy;

	if (np.wifi != np.built_wifi)
		return;
	if (np.wifi) {
		wmos_enable_button(np.connect, can && s->radio && (np.hidden || (n && !n->in_use && !is_enterprise(n))));
		wmos_enable_button(np.forget, can && n && n->saved);
		wmos_enable_button(np.rescan, can && s->radio);
	} else {
		wmos_enable_button(np.connect, can && !net_connected(d) && strcmp(d->state, "unavailable"));
	}
	wmos_enable_button(np.disconnect, can && net_connected(d));
}

static void show_state(void *data)
{
	const NetState *s = net_state();
	char text[512];
	int i, k = 0, sel = -1;

	(void)data;
	/* the page is made again for the other kind: its widgets are not those yet */
	if (np.wifi != np.built_wifi)
		return;
	/* until the user chooses: the cable when it is connected, Wi-Fi when there is no other */
	if (!np.chosen) {
		const NetDevice *e = net_device("ethernet");
		int wifi = has("wifi") && !(e && net_connected(e));

		if (wifi != np.wifi) {
			np.wifi = wifi;
			wmos_rebuild_later(np.app);
			return;
		}
	}
	show_fields();
	WMSetLabelText(np.status, tr(s->online == 1 ? "net_online" : s->online == 0 ? "net_offline" : "net_checking"));
	WMBeginListUpdate(np.list);
	WMClearList(np.list);
	if (np.wifi) {
		for (i = 0; i < s->network_count; i++) {
			WMInsertListItem(np.list, i, s->networks[i].ssid);
			if (strcmp(s->networks[i].ssid, np.ssid) == 0)
				sel = i;
		}
		k = s->network_count;
	} else {
		for (i = 0; i < s->device_count; i++) {
			if (strcmp(s->devices[i].type, "ethernet"))
				continue;
			if (sel < 0 && (!*np.device || strcmp(s->devices[i].name, np.device) == 0))
				sel = k;
			snprintf(text, sizeof text, "%s    %s", s->devices[i].name, s->devices[i].connection);
			WMInsertListItem(np.list, k++, text);
		}
	}
	if (sel >= 0)
		WMSelectListItem(np.list, sel);
	WMEndListUpdate(np.list);
	if (np.radio)
		WMSetButtonSelected(np.radio, s->radio);
	text[0] = '\0';
	if (*s->address)
		snprintf(text, sizeof text, "IPv4 %s      %s %s      DNS %s", s->address, tr("net_gateway"), s->gateway, s->dns);
	WMSetLabelText(np.details, text);
	if (s->online >= 0 && !s->running && !*np.text)
		WMSetLabelText(np.message, tr("net_no_manager"));
	else if (!k && !*np.text)
		WMSetLabelText(np.message, tr(np.wifi ? "net_no_networks" : "net_no_adapter"));
	else if (np.wifi && selected_network() && is_enterprise(selected_network()))
		WMSetLabelText(np.message, tr("net_enterprise"));
	else
		WMSetLabelText(np.message, np.text);
	show_buttons();
}

static void say(const char *text)
{
	snprintf(np.text, sizeof np.text, "%s", text);
	WMSetLabelText(np.message, np.text);
}

static void done(const char *problem, void *data)
{
	(void)data;
	if (!np.message)
		return;	/* it ended after the page was left */
	say(problem);
	show_buttons();
}

/* --- actions --- */
static void row_chosen(WMWidget *w, void *data)
{
	const NetState *s = net_state();
	int row = WMGetListSelectedItemRow((WMList *)w), i, k = 0;

	(void)data;
	if (row < 0)
		return;
	if (np.wifi) {
		if (row >= s->network_count)
			return;
		if (np.hidden || strcmp(np.ssid, s->networks[row].ssid))
			clear_password();
		snprintf(np.ssid, sizeof np.ssid, "%s", s->networks[row].ssid);
		np.hidden = 0;
	} else {
		for (i = 0; i < s->device_count; i++)
			if (strcmp(s->devices[i].type, "ethernet") == 0 && k++ == row)
				snprintf(np.device, sizeof np.device, "%s", s->devices[i].name);
	}
	np.text[0] = '\0';
	show_state(NULL);
}

static void do_connect(WMWidget *w, void *data)
{
	const NetDevice *d = selected_device();
	const NetNetwork *n = selected_network();
	char *name = NULL, *password = NULL;

	(void)w;
	(void)data;
	if (!d || net_busy())
		return;
	say(tr("net_connecting"));
	if (!np.wifi) {
		net_connect_device(d->name, done, NULL);
	} else {
		if (wants_password())
			password = WMGetTextFieldText(np.password);
		if (np.hidden)
			name = WMGetTextFieldText(np.name);
		if (np.hidden && !(name && *name))
			say(tr("net_need_name"));
		else if (wants_password() && !np.hidden && strlen(password ? password : "") < 5)
			say(tr("net_need_password"));
		else if (np.hidden)
			net_join(name, "WPA2", password, 1, done, NULL);
		else if (n)
			net_join(n->ssid, n->security, password, 0, done, NULL);
	}
	if (password) {
		memset(password, 0, strlen(password));
		wfree(password);
	}
	if (name)
		wfree(name);
	show_buttons();
}

static void do_disconnect(WMWidget *w, void *data)
{
	const NetDevice *d = selected_device();

	(void)w;
	(void)data;
	if (d)
		net_disconnect_device(d->name, done, NULL);
	show_buttons();
}

static void do_forget(WMWidget *w, void *data)
{
	const NetNetwork *n = selected_network();

	(void)w;
	(void)data;
	if (n && n->saved)
		net_forget(n->uuid, done, NULL);
	show_buttons();
}

static void do_rescan(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	say(tr("net_scanning"));
	net_rescan(done, NULL);
	show_buttons();
}

static void do_radio(WMWidget *w, void *data)
{
	(void)data;
	net_radio(WMGetButtonSelected((WMButton *)w), done, NULL);
	show_buttons();
}

static void kind_chosen(WMWidget *w, void *data)
{
	(void)w;
	np.wifi = data != NULL;
	np.chosen = 1;
	np.text[0] = '\0';
	wmos_rebuild_later(np.app);
}

static void hidden_switched(WMWidget *w, void *data)
{
	(void)data;
	np.hidden = WMGetButtonSelected((WMButton *)w) != 0;
	clear_password();
	show_state(NULL);
}

static void show_switched(WMWidget *w, void *data)
{
	(void)data;
	np.show_password = WMGetButtonSelected((WMButton *)w) != 0;
	WMSetTextFieldSecure(np.password, !np.show_password);
}

/* --- the page --- */
static WMTextField *field(WMBox *box, const char *label, int secure, WMBox **row)
{
	WMTextField *t = WMCreateTextField(box);

	WMSetTextFieldSecure(t, secure != 0);
	*row = WMAddFormRow(box, tr(label), t, True);
	return t;
}

static WMLabel *label(WMBox *box, int dim)
{
	WMLabel *l = WMCreateLabel(box);

	WMSetLabelWraps(l, True);
	if (dim)
		WMSetLabelTextColor(l, WMSecondaryTextColor(np.app->scr));
	WMAddBoxWidget(box, l, False, True);
	return l;
}

void wmos_net_build(WMOSApp *app, WMBox *box)
{
	WMBox *line;
	WMButton *cable, *wifi, *b;

	np.app = app;
	np.built_wifi = np.wifi;
	np.radio = NULL;
	np.name = np.password = NULL;
	np.forget = np.rescan = np.hidden_button = NULL;

	line = WMAddBoxRow(box, False);
	cable = wmos_toggle(line, WBTRadio, "net_cable", !np.wifi, kind_chosen, NULL);
	WMAddBoxWidget(line, cable, False, False);
	wifi = wmos_toggle(line, WBTRadio, "Wi-Fi", np.wifi, kind_chosen, app);
	WMAddBoxWidget(line, wifi, False, False);
	WMGroupButtons(cable, wifi);
	np.status = WMCreateLabel(line);
	WMSetLabelFont(np.status, app->bold_font);
	WMSetLabelTextAlignment(np.status, WARight);
	WMAddBoxWidget(line, np.status, True, True);

	np.list = WMCreateList(box);
	WMSetListUserDrawProc(np.list, draw_row);
	WMSetListUserDrawItemHeight(np.list, ROW_HEIGHT);
	WMSetListAction(np.list, row_chosen, NULL);
	WMSetListDoubleAction(np.list, do_connect, NULL);
	WMAddBoxWidget(box, np.list, True, True);

	if (np.wifi) {
		np.name = field(box, "net_name", 0, &np.name_row);
		np.password = field(box, "net_password", !np.show_password, &np.password_row);
		b = wmos_toggle(box, WBTSwitch, "show_passwords", np.show_password, show_switched, NULL);
		np.show_row = WMAddFormRow(box, "", b, True);
		line = WMAddBoxRow(box, False);
		np.radio = wmos_toggle(line, WBTSlideSwitch, "net_radio", net_state()->radio, do_radio, NULL);
		WMAddBoxWidget(line, np.radio, False, False);
		np.hidden_button = wmos_toggle(line, WBTSwitch, "net_hidden", np.hidden, hidden_switched, NULL);
		WMAddBoxWidget(line, np.hidden_button, False, False);
	}
	line = WMCreateWrapBox(box);
	np.connect = wmos_button(line, "net_connect", do_connect, NULL, False, False);
	np.disconnect = wmos_button(line, "net_disconnect", do_disconnect, NULL, False, False);
	if (np.wifi) {
		np.forget = wmos_button(line, "net_forget", do_forget, NULL, False, False);
		np.rescan = wmos_button(line, "net_rescan", do_rescan, NULL, False, False);
	}
	WMAddBoxWidget(box, line, False, True);
	np.details = label(box, 1);
	np.message = label(box, 0);
	show_state(NULL);
	net_start(show_state, NULL);
}

void wmos_net_close(WMOSApp *app)
{
	(void)app;
	net_stop();
	/* a field of another page may be made where these were: Return in it is not theirs */
	np.name = np.password = NULL;
	np.message = NULL;
}

const char *wmos_net_check(WMOSApp *app)
{
	(void)app;
	return net_state()->online == 1 ? NULL :
		tr(net_state()->online == 0 ? "need_network" : "net_checking");
}

void wmos_net_summary(WMOSApp *app, char *buf, size_t size)
{
	const NetDevice *d = NULL;
	const NetState *s = net_state();
	int i;

	(void)app;
	for (i = 0; i < s->device_count && !d; i++)
		if (net_connected(&s->devices[i]))
			d = &s->devices[i];
	snprintf(buf, size, "%s:  %s", tr("connection"), d ? d->connection : tr("net_connected"));
}

WMWidget *wmos_net_widget(const char *key)
{
	return strcmp(key, "list") == 0 ? (WMWidget *)np.list : strcmp(key, "password") == 0 ? (WMWidget *)np.password :
		strcmp(key, "hidden") == 0 ? (WMWidget *)np.hidden_button : NULL;
}

/* Return in a field of this page connects, not goes on */
int wmos_net_field(WMTextField *t)
{
	if (!t || (t != np.name && t != np.password))
		return 0;
	do_connect(NULL, NULL);
	return 1;
}

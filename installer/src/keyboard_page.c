/* The page of the keyboard: the layouts in order, each with its variant.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "i18n.h"
#include "xkb.h"

#include <stdio.h>
#include <string.h>

#define tr wmos_i18n_tr

static struct {
	WMOSApp *app;
	WMList *mine, *all;
	WMPopUpButton *variant;
	WMButton *remove, *up, *add;
	WMOSOptions layouts, variants, models, switches, composes;
	XkbChoice chosen[XKB_MAX_LAYOUTS];
	int count, selected;
} kb;

static void save(void)
{
	xkb_set(&kb.app->cfg, kb.chosen, kb.count);
	xkb_apply_live(&kb.app->cfg);
}

static void show_variants(void)
{
	int i, sel = 0;

	while (WMGetPopUpButtonNumberOfItems(kb.variant) > 0)
		WMRemovePopUpButtonItem(kb.variant, 0);
	wmos_options_free(&kb.variants);
	xkb_list_variants(&kb.variants, kb.chosen[kb.selected].layout);
	WMAddPopUpButtonItem(kb.variant, tr("kbd_default"));
	for (i = 0; i < kb.variants.count; i++) {
		WMAddPopUpButtonItem(kb.variant, kb.variants.items[i].label);
		if (strcmp(kb.variants.items[i].value, kb.chosen[kb.selected].variant) == 0)
			sel = i + 1;
	}
	WMSetPopUpButtonSelectedItem(kb.variant, sel);
}

static void show_mine(void)
{
	char text[160];
	int i;

	WMClearList(kb.mine);
	for (i = 0; i < kb.count; i++) {
		xkb_describe(&kb.chosen[i], text, sizeof text);
		WMInsertListItem(kb.mine, i, text);
	}
	WMSelectListItem(kb.mine, kb.selected);
	show_variants();
	/* there is always one */
	wmos_enable_button(kb.remove, kb.count > 1);
	wmos_enable_button(kb.up, kb.selected > 0);
	wmos_enable_button(kb.add, kb.count < XKB_MAX_LAYOUTS);
}

static void mine_chosen(WMWidget *w, void *data)
{
	int row = WMGetListSelectedItemRow((WMList *)w);

	(void)data;
	if (row < 0 || row >= kb.count || row == kb.selected)
		return;
	kb.selected = row;
	show_mine();
}

static void variant_chosen(WMWidget *w, void *data)
{
	int row = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w);

	(void)data;
	if (row < 0 || row > kb.variants.count)
		return;
	snprintf(kb.chosen[kb.selected].variant, sizeof kb.chosen[0].variant, "%s",
		 row ? kb.variants.items[row - 1].value : "");
	save();
	show_mine();
}

static void do_add(WMWidget *w, void *data)
{
	int row = WMGetListSelectedItemRow(kb.all);
	XkbChoice *c = &kb.chosen[kb.count];

	(void)w;
	(void)data;
	if (row < 0 || row >= kb.layouts.count || kb.count == XKB_MAX_LAYOUTS)
		return;
	snprintf(c->layout, sizeof c->layout, "%s", kb.layouts.items[row].value);
	c->variant[0] = '\0';
	kb.selected = kb.count++;
	save();
	show_mine();
}

static void do_remove(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	if (kb.count < 2)
		return;
	memmove(&kb.chosen[kb.selected], &kb.chosen[kb.selected + 1],
		(size_t)(kb.count - kb.selected - 1) * sizeof kb.chosen[0]);
	kb.count--;
	if (kb.selected == kb.count)
		kb.selected--;
	save();
	show_mine();
}

static void do_up(WMWidget *w, void *data)
{
	XkbChoice c;

	(void)w;
	(void)data;
	if (kb.selected < 1)
		return;
	c = kb.chosen[kb.selected];
	kb.chosen[kb.selected] = kb.chosen[kb.selected - 1];
	kb.chosen[--kb.selected] = c;
	save();
	show_mine();
}

/* --- model, switching, compose: the first item is none of the list --- */
static void model_chosen(WMWidget *w, void *data)
{
	int row = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w);

	(void)data;
	wmos_set(&kb.app->cfg, "xkb_model", row > 0 ? kb.models.items[row - 1].value : "");
	save();
}

static WMPopUpButton *switch_pop, *compose_pop;

static void option_chosen(WMWidget *w, void *data)
{
	int s = WMGetPopUpButtonSelectedItem(switch_pop), c = WMGetPopUpButtonSelectedItem(compose_pop);
	char text[WMOS_VALUE];

	(void)w;
	(void)data;
	snprintf(text, sizeof text, "%s%s%s", s > 0 ? kb.switches.items[s - 1].value : "", s > 0 && c > 0 ? "," : "",
		 c > 0 ? kb.composes.items[c - 1].value : "");
	wmos_set(&kb.app->cfg, "xkb_options", text);
	save();
}

static int in_options(const char *value)
{
	const char *list = wmos_get(&kb.app->cfg, "xkb_options");
	size_t n = strlen(value);

	while (*list) {
		size_t len = strcspn(list, ",");

		if (len == n && strncmp(list, value, n) == 0)
			return 1;
		list += len + (list[len] == ',');
	}
	return 0;
}

static WMPopUpButton *row(WMBox *box, const char *label, const WMOSOptions *o, const char *first, const char *value,
			  WMAction *action)
{
	WMBox *line = WMCreateRowBox(box);
	WMLabel *l = WMCreateLabel(line);
	WMPopUpButton *p = WMCreatePopUpButton(line);
	int i, sel = 0;

	WMSetLabelText(l, tr(label));
	WMSetWidgetPreferredSize(l, (unsigned)WMLettersWidth(WMDefaultSystemFont(kb.app->scr), 20), 0);
	WMAddBoxWidget(line, l, False, False);
	WMAddPopUpButtonItem(p, tr(first));
	for (i = 0; i < o->count; i++) {
		WMAddPopUpButtonItem(p, o->items[i].label);
		if (value ? strcmp(o->items[i].value, value) == 0 : in_options(o->items[i].value))
			sel = i + 1;
	}
	WMSetPopUpButtonSelectedItem(p, sel);
	WMSetPopUpButtonAction(p, action, NULL);
	WMSetWidgetPreferredSize(p, 160, 0);
	WMAddBoxWidget(line, p, True, False);
	WMAddBoxWidget(box, line, False, True);
	return p;
}

static WMButton *button(WMBox *col, const char *text, WMAction *action)
{
	WMButton *b = WMCreateButton(col, WBTMomentaryPush);

	WMSetButtonText(b, tr(text));
	WMSetButtonAction(b, action, NULL);
	WMAddBoxWidget(col, b, False, True);
	return b;
}

static void heading(WMBox *box, const char *text)
{
	WMLabel *l = WMCreateLabel(box);

	WMSetLabelText(l, tr(text));
	WMSetLabelFont(l, kb.app->bold_font);
	WMAddBoxWidget(box, l, False, True);
}

/* a list, and the column of what is done to it */
static WMList *list(WMBox *box, WMBox **col, unsigned height, Bool grows)
{
	WMBox *line = WMCreateRowBox(box);
	WMList *l = WMCreateList(line);

	WMSetListOverlayScroller(l, True);
	WMSetWidgetPreferredSize(l, 160, height);
	WMAddBoxWidget(line, l, True, True);
	*col = WMCreateColumnBox(line);
	WMSetWidgetPreferredSize(*col, (unsigned)WMLettersWidth(WMDefaultSystemFont(kb.app->scr), 26), 0);
	WMAddBoxWidget(line, *col, False, True);
	WMAddBoxWidget(box, line, grows, True);
	return l;
}

void wmos_keyboard_build(WMOSApp *app, WMBox *box)
{
	WMBox *col, *line;
	WMLabel *l;
	WMTextField *t;
	int i;

	kb.app = app;
	kb.count = xkb_get(&app->cfg, kb.chosen);
	if (!kb.count) {
		memset(kb.chosen, 0, sizeof kb.chosen);
		snprintf(kb.chosen[0].layout, sizeof kb.chosen[0].layout, "us");
		kb.count = 1;
		xkb_set(&app->cfg, kb.chosen, kb.count);
	}
	if (kb.selected >= kb.count)
		kb.selected = 0;
	xkb_list_layouts(&kb.layouts);
	xkb_list_models(&kb.models);
	xkb_list_options(&kb.switches, "grp");
	xkb_list_options(&kb.composes, "compose");

	heading(box, "kbd_mine");
	kb.mine = list(box, &col, 88, False);
	WMSetListAction(kb.mine, mine_chosen, NULL);
	kb.remove = button(col, "kbd_remove", do_remove);
	kb.up = button(col, "kbd_up", do_up);
	kb.variant = WMCreatePopUpButton(col);
	WMSetPopUpButtonAction(kb.variant, variant_chosen, NULL);
	WMAddBoxWidget(col, kb.variant, False, True);

	heading(box, "kbd_all");
	kb.all = list(box, &col, 80, True);
	WMSetListDoubleAction(kb.all, do_add, NULL);
	for (i = 0; i < kb.layouts.count; i++)
		WMInsertListItem(kb.all, i, kb.layouts.items[i].label);
	kb.add = button(col, "kbd_add", do_add);

	row(box, "kbd_model", &kb.models, "kbd_system", wmos_get(&app->cfg, "xkb_model"), model_chosen);
	switch_pop = row(box, "kbd_switch", &kb.switches, "none", NULL, option_chosen);
	compose_pop = row(box, "kbd_compose", &kb.composes, "none", NULL, option_chosen);

	line = WMCreateRowBox(box);
	l = WMCreateLabel(line);
	WMSetLabelText(l, tr("kbd_try"));
	WMSetWidgetPreferredSize(l, (unsigned)WMLettersWidth(WMDefaultSystemFont(app->scr), 20), 0);
	WMAddBoxWidget(line, l, False, False);
	t = WMCreateTextField(line);
	WMAddBoxWidget(line, t, True, True);
	WMAddBoxWidget(box, line, False, True);
	show_mine();
	xkb_apply_live(&app->cfg);
}

void wmos_keyboard_close(WMOSApp *app)
{
	(void)app;
	wmos_options_free(&kb.layouts);
	wmos_options_free(&kb.variants);
	wmos_options_free(&kb.models);
	wmos_options_free(&kb.switches);
	wmos_options_free(&kb.composes);
}

void wmos_keyboard_summary(WMOSApp *app, char *buf, size_t size)
{
	XkbChoice c[XKB_MAX_LAYOUTS];
	char text[160];
	int i, n = xkb_get(&app->cfg, c);
	size_t len = (size_t)snprintf(buf, size, "%s:  ", tr("keyboard"));

	for (i = 0; i < n && len < size; i++) {
		xkb_describe(&c[i], text, sizeof text);
		len += (size_t)snprintf(buf + len, size - len, "%s%s", i ? ", " : "", text);
	}
}

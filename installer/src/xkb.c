/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "xkb.h"

#include <WINGs/WUtil.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define RULES "/usr/share/X11/xkb/rules/evdev.lst"
#define MODEL_MAP "/usr/share/systemd/kbd-model-map"

/* "! section" lines, then "  name   description" */
static void each_rule(const char *section, void (*fn)(const char *name, char *desc, void *data), void *data)
{
	char line[512], title[64];
	FILE *fp = fopen(RULES, "r");
	int in = 0;

	if (!fp)
		return;
	snprintf(title, sizeof title, "! %s", section);
	while (fgets(line, sizeof line, fp)) {
		char *name, *desc;

		line[strcspn(line, "\n")] = '\0';
		if (line[0] == '!') {
			in = strcmp(line, title) == 0;
			continue;
		}
		name = line + strspn(line, " \t");
		if (!in || !*name)
			continue;
		desc = name + strcspn(name, " \t");
		if (*desc)
			*desc++ = '\0';
		desc += strspn(desc, " \t");
		fn(name, desc, data);
	}
	fclose(fp);
}

static void add(const char *name, char *desc, void *data)
{
	wmos_options_add(data, name, desc);
}

static int by_label(const void *a, const void *b)
{
	return strcasecmp(((const WMOSOption *)a)->label, ((const WMOSOption *)b)->label);
}

void xkb_list_layouts(WMOSOptions *o)
{
	each_rule("layout", add, o);
	if (!o->count)
		wmos_options_add(o, "us", "English (US)");
	qsort(o->items, (size_t)o->count, sizeof o->items[0], by_label);
}

void xkb_list_models(WMOSOptions *o)
{
	each_rule("model", add, o);
}

typedef struct {
	WMOSOptions *o;
	const char *what;
} Filter;

/* "us: English (US, intl.)": the layout, then the description */
static void add_variant(const char *name, char *desc, void *data)
{
	Filter *f = data;
	size_t n = strlen(f->what);

	if (strncmp(desc, f->what, n) == 0 && strncmp(desc + n, ": ", 2) == 0)
		wmos_options_add(f->o, name, desc + n + 2);
}

void xkb_list_variants(WMOSOptions *o, const char *layout)
{
	Filter f = { o, layout };

	each_rule("variant", add_variant, &f);
}

static void add_option(const char *name, char *desc, void *data)
{
	Filter *f = data;
	size_t n = strlen(f->what);

	if (strncmp(name, f->what, n) == 0 && name[n] == ':')
		wmos_options_add(f->o, name, desc);
}

void xkb_list_options(WMOSOptions *o, const char *group)
{
	Filter f = { o, group };

	each_rule("option", add_option, &f);
}

static const char *label_of(const WMOSOptions *o, const char *value)
{
	int i;

	for (i = 0; i < o->count; i++)
		if (strcmp(o->items[i].value, value) == 0)
			return o->items[i].label;
	return value;
}

void xkb_describe(const XkbChoice *c, char *buf, size_t size)
{
	WMOSOptions o;

	memset(&o, 0, sizeof o);
	if (*c->variant)
		xkb_list_variants(&o, c->layout);
	else
		xkb_list_layouts(&o);
	snprintf(buf, size, "%s", label_of(&o, *c->variant ? c->variant : c->layout));
	wmos_options_free(&o);
}

/* the n-th part of "a,b,c" */
static void part(const char *list, int n, char *buf, size_t size)
{
	while (n-- > 0 && list) {
		list = strchr(list, ',');
		if (list)
			list++;
	}
	snprintf(buf, size, "%.*s", list ? (int)strcspn(list, ",") : 0, list ? list : "");
}

int xkb_get(const WMOSConfig *cfg, XkbChoice *out)
{
	int n;

	for (n = 0; n < XKB_MAX_LAYOUTS; n++) {
		part(wmos_get(cfg, "xkb_layout"), n, out[n].layout, sizeof out[n].layout);
		part(wmos_get(cfg, "xkb_variant"), n, out[n].variant, sizeof out[n].variant);
		if (!*out[n].layout)
			break;
	}
	return n;
}

void xkb_set(WMOSConfig *cfg, const XkbChoice *c, int n)
{
	char layouts[WMOS_VALUE] = "", variants[WMOS_VALUE] = "", keymap[64];
	size_t l = 0, v = 0;
	int i, any = 0;

	for (i = 0; i < n; i++) {
		l += (size_t)snprintf(layouts + l, sizeof layouts - l, "%s%s", i ? "," : "", c[i].layout);
		v += (size_t)snprintf(variants + v, sizeof variants - v, "%s%s", i ? "," : "", c[i].variant);
		any |= *c[i].variant;
	}
	wmos_set(cfg, "xkb_layout", layouts);
	wmos_set(cfg, "xkb_variant", any ? variants : "");
	if (n) {
		xkb_console_keymap(c[0].layout, c[0].variant, keymap, sizeof keymap);
		wmos_set(cfg, "keymap", keymap);
	}
}

/* columns: console keymap, layouts, model, variants, options; the best line wins */
void xkb_console_keymap(const char *layout, const char *variant, char *buf, size_t size)
{
	char line[512], keymap[64], layouts[64], model[64], variants[64], first[64], v[64];
	FILE *fp = fopen(MODEL_MAP, "r");
	int best = 0;

	snprintf(buf, size, "us");
	while (fp && fgets(line, sizeof line, fp)) {
		int score;

		if (line[0] == '#' || sscanf(line, "%63s %63s %63s %63s", keymap, layouts, model, variants) != 4)
			continue;
		part(layouts, 0, first, sizeof first);
		part(strcmp(variants, "-") ? variants : "", 0, v, sizeof v);
		if (strcmp(first, layout))
			continue;
		score = 1 + 4 * (strcmp(v, variant) == 0) + 2 * (strcmp(layouts, layout) == 0);
		/* "br-abnt2" and not "br-latin1-us": a keymap of the same name, or a full PC's */
		score += strncmp(keymap, layout, strlen(layout)) == 0;
		if (score > best) {
			best = score;
			snprintf(buf, size, "%s", keymap);
		}
	}
	if (fp)
		fclose(fp);
}

static void put(WMPropList *dict, const char *key, const char *value)
{
	WMPropList *k = WMCreatePLString(key), *v = WMCreatePLString(value);

	WMPutInPLDictionary(dict, k, v);
	WMReleasePropList(k);
	WMReleasePropList(v);
}

/* the preferences of the compositor, which reads them again when they change */
void xkb_apply_live(const WMOSConfig *cfg)
{
	const char *config = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	char dir[512], path[600];
	WMPropList *prefs;

	if (access("/run/archiso", F_OK) != 0 || !home)
		return;
	if (config && *config)
		snprintf(dir, sizeof dir, "%s", config);
	else
		snprintf(dir, sizeof dir, "%s/.config", home);
	mkdir(dir, 0700);
	snprintf(path, sizeof path, "%s/waymaker", dir);
	mkdir(path, 0700);
	snprintf(path, sizeof path, "%s/waymaker/Waymaker", dir);
	prefs = WMReadPropListFromFile(path);
	if (prefs && !WMIsPLDictionary(prefs)) {
		WMReleasePropList(prefs);
		prefs = NULL;
	}
	if (!prefs)
		prefs = WMCreatePLDictionary(NULL, NULL);
	put(prefs, "KeyboardLayout", wmos_get(cfg, "xkb_layout"));
	put(prefs, "KeyboardVariant", wmos_get(cfg, "xkb_variant"));
	put(prefs, "KeyboardModel", wmos_get(cfg, "xkb_model"));
	put(prefs, "KeyboardOptions", wmos_get(cfg, "xkb_options"));
	WMWritePropListToFile(prefs, path);
	WMReleasePropList(prefs);
}

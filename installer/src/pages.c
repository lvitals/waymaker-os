/* The pages of the installer: what archinstall asks, chosen from lists.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "hostname.h"
#include "i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define tr wmos_i18n_tr
#define LABEL_LETTERS 26
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* --- what is shown when --- */
static int btrfs(WMOSApp *a) { return wmos_is(&a->cfg, "filesystem", "btrfs"); }
static int encrypted(WMOSApp *a) { return wmos_on(&a->cfg, "encrypt"); }
static int zram(WMOSApp *a) { return wmos_on(&a->cfg, "swap_zram"); }
static int root_password(WMOSApp *a) { return wmos_is(&a->cfg, "root_mode", "password"); }
static int has_city(WMOSApp *a) { return strcmp(a->zone_region, "UTC") != 0; }
static int is_64(WMOSApp *a) { (void)a; return !wmos_is_32bit(); }
static int grub_uefi(WMOSApp *a) { return wmos_has_uefi() && wmos_is(&a->cfg, "bootloader", "grub"); }
static int grub(WMOSApp *a) { return wmos_is(&a->cfg, "bootloader", "grub"); }

/* --- lists read from the system --- */
static void fill_locales(WMOSApp *a, WMOSOptions *o) { (void)a; wmos_list_locales(o); }
static void fill_regions(WMOSApp *a, WMOSOptions *o) { (void)a; wmos_list_zone_regions(o); }
static void fill_cities(WMOSApp *a, WMOSOptions *o) { wmos_list_zone_cities(o, a->zone_region); }
static void fill_boot_disks(WMOSApp *a, WMOSOptions *o)
{
	WMOSOptions disks;
	int i;

	memset(&disks, 0, sizeof disks);
	wmos_options_add(o, "same", tr("boot_same"));
	wmos_list_disks(&disks);
	for (i = 0; i < disks.count; i++)
		if (!wmos_is(&a->cfg, "disk_device", disks.items[i].value))
			wmos_options_add(o, disks.items[i].value, disks.items[i].label);
	wmos_options_free(&disks);
}

static void fill_bootloaders(WMOSApp *a, WMOSOptions *o)
{
	(void)a;
	wmos_options_add(o, "grub", "GRUB");
	/* it keeps the kernels in the EFI partition of the same disk */
	if (wmos_has_uefi() && !wmos_is_32bit() && wmos_is(&a->cfg, "boot_disk", "same"))
		wmos_options_add(o, "systemd-boot", "systemd-boot");
}

static void fill_kernels(WMOSApp *a, WMOSOptions *o)
{
	(void)a;
	wmos_options_add(o, "linux-lts", tr("kernel_lts"));
	wmos_options_add(o, "linux", tr("kernel_linux"));
	if (!wmos_is_32bit()) {
		wmos_options_add(o, "linux-zen", tr("kernel_zen"));
		wmos_options_add(o, "linux-hardened", tr("kernel_hardened"));
	}
}

static void fill_mirrors(WMOSApp *a, WMOSOptions *o)
{
	static const char *const c[][2] = {
		{ "AR", "Argentina" }, { "AU", "Australia" }, { "AT", "Austria" }, { "BR", "Brasil" },
		{ "CA", "Canada" }, { "CL", "Chile" }, { "CN", "China" }, { "CO", "Colombia" },
		{ "CZ", "Czechia" }, { "DK", "Denmark" }, { "EC", "Ecuador" }, { "FI", "Finland" },
		{ "FR", "France" }, { "DE", "Germany" }, { "IN", "India" }, { "IT", "Italy" },
		{ "JP", "Japan" }, { "MX", "Mexico" }, { "NL", "Netherlands" }, { "NO", "Norway" },
		{ "PL", "Poland" }, { "PT", "Portugal" }, { "RU", "Russia" }, { "ES", "Spain" },
		{ "SE", "Sweden" }, { "CH", "Switzerland" }, { "GB", "United Kingdom" }, { "US", "United States" },
	};
	int i;

	(void)a;
	wmos_options_add(o, "auto", tr("mirror_auto"));
	wmos_options_add(o, "keep", tr("mirror_keep"));
	for (i = 0; i < COUNT(c); i++)
		wmos_options_add(o, c[i][0], c[i][1]);
}

/* only what works here: nvidia-open is not offered to the cards it does not drive */
static void fill_gfx(WMOSApp *a, WMOSOptions *o)
{
	static const char *const names[][2] = {
		{ "auto", "detect" }, { "all", "gfx_all" }, { "intel", "Intel" }, { "amd", "AMD / ATI" },
		{ "nouveau", "Nvidia (nouveau)" }, { "nvidia", "gfx_nvidia_open" }, { "vm", "gfx_vm" },
	};
	WMOSOptions found;
	char text[256];
	int i, k;

	(void)a;
	memset(&found, 0, sizeof found);
	wmos_list_gfx(&found);
	for (i = 0; i < found.count; i++)
		for (k = 0; k < COUNT(names); k++) {
			if (strcmp(names[k][0], found.items[i].value))
				continue;
			snprintf(text, sizeof text, "%s", tr(names[k][1]));
			if (k == 0)
				snprintf(text, sizeof text, "%s: %s", tr("detect"),
					 *found.items[i].label ? found.items[i].label : tr("gfx_unknown"));
			wmos_options_add(o, names[k][0], text);
		}
	wmos_options_free(&found);
}

static void fill_gfx_packages(WMOSApp *a, WMOSOptions *o)
{
	char list[384], text[512];

	wmos_gfx_packages(wmos_get(&a->cfg, "gfx_driver"), wmos_get(&a->cfg, "kernel"), list, sizeof list);
	snprintf(text, sizeof text, "%s: %s", tr("gfx_packages"), list);
	wmos_options_add(o, "", text);
}

/* who can be let in without a password has one */
static void fill_autologin(WMOSApp *a, WMOSOptions *o)
{
	const WMOSUsers *u = &a->cfg.users;
	int i;

	wmos_options_add(o, "", tr("autologin_nobody"));
	for (i = 0; i < u->count; i++)
		if (!u->user[i].later && *u->user[i].login)
			wmos_options_add(o, u->user[i].login, *u->user[i].name ? u->user[i].name : u->user[i].login);
}

/* root's password may be that of the first administrator, when it is known now */
static void fill_root(WMOSApp *a, WMOSOptions *o)
{
	const WMOSUsers *u = &a->cfg.users;
	char text[256];
	int i;

	wmos_options_add(o, "locked", tr("root_locked"));
	for (i = 0; i < u->count && !u->user[i].admin; i++)
		;
	if (i < u->count && !u->user[i].later) {
		snprintf(text, sizeof text, "%s %s", tr("root_same"), u->user[i].login);
		wmos_options_add(o, "same", text);
	}
	wmos_options_add(o, "password", tr("root_own"));
}

#define ON_OFF NULL, NULL

static const WMOSField language_fields[] = {
	{ FieldList, "ui_language", "ui_language",
	  "en:English|pt_BR:Português (Brasil)|es:Español|de:Deutsch|fr:Français|it:Italiano|ru:Русский|ja:日本語",
	  NULL, NULL },
};
static const WMOSField region_fields[] = {
	{ FieldChoice, "zone_region", "zone_region", NULL, fill_regions, NULL },
	{ FieldList, "timezone", "timezone", NULL, fill_cities, has_city },
	{ FieldChoice, "rtc", "rtc", "utc:rtc_utc|local:rtc_local", NULL, NULL },
	{ FieldSwitch, "ntp", "enable_ntp", ON_OFF, NULL },
};
static const WMOSField locale_fields[] = {
	{ FieldList, "locale", "locale", NULL, fill_locales, NULL },
	{ FieldChoice, "console_font", "console_font",
	  "default8x16:font_default|ter-116n:Terminus 16|ter-120n:Terminus 20|ter-124n:Terminus 24|ter-132n:Terminus 32",
	  NULL, NULL },
};
static const WMOSField storage_fields[] = {
	{ FieldChoice, "filesystem", "filesystem", "ext4:ext4|btrfs:btrfs|xfs:xfs|f2fs:f2fs", NULL, NULL },
	{ FieldSwitch, "btrfs_compress", "btrfs_compress", NULL, NULL, btrfs },
	{ FieldChoice, "boot_size", "boot_size", "512:512 MiB|1024:1 GiB|2048:2 GiB", NULL, NULL },
	{ FieldChoice, "home_layout", "home_layout",
	  "none:home_none|50:home_50|70:home_70|other:home_other", NULL, NULL },
	{ FieldSwitch, "trim", "trim", ON_OFF, NULL },
	{ FieldSwitch, "encrypt", "encrypt_disk", ON_OFF, NULL },
	{ FieldSecret, "luks_password", "luks_password", NULL, NULL, encrypted },
	{ FieldSecret, "luks_confirm", "confirm", NULL, NULL, encrypted },
};
static const WMOSField memory_fields[] = {
	{ FieldSwitch, "swap_zram", "swap_zram", ON_OFF, NULL },
	{ FieldChoice, "zram_algorithm", "zram_algorithm",
	  "zstd:zstd|lz4:lz4|lz4hc:lz4hc|lzo-rle:lzo-rle|lzo:lzo", NULL, zram },
	{ FieldChoice, "zram_size", "zram_size", "quarter:zram_quarter|half:zram_half|full:zram_full", NULL, zram },
	{ FieldChoice, "swap_disk", "swap_disk", "0:none|1:1 GiB|2:2 GiB|4:4 GiB|8:8 GiB|16:16 GiB", NULL, NULL },
};
static const WMOSField boot_fields[] = {
	{ FieldChoice, "boot_disk", "boot_disk", NULL, fill_boot_disks, NULL },
	{ FieldChoice, "bootloader", "bootloader", NULL, fill_bootloaders, NULL },
	{ FieldChoice, "boot_timeout", "boot_timeout", "0:0 s|3:3 s|5:5 s|10:10 s", NULL, NULL },
	{ FieldSwitch, "boot_removable", "boot_removable", NULL, NULL, grub_uefi },
	{ FieldChoice, "kernel", "kernel", NULL, fill_kernels, NULL },
	{ FieldNote, "boot_other_note", NULL, NULL, NULL, grub },
};
static const WMOSField hardware_fields[] = {
	{ FieldChoice, "gfx_driver", "gfx_driver",
	  NULL, fill_gfx, NULL },
	{ FieldNote, "gfx_packages", NULL, NULL, fill_gfx_packages, NULL },
	{ FieldChoice, "microcode", "microcode", "auto:detect|intel:Intel|amd:AMD|none:none", NULL, NULL },
	{ FieldChoice, "firmware", "firmware", "full:firmware_full|none:none", NULL, NULL },
	{ FieldChoice, "audio", "audio", "pipewire:PipeWire|none:none", NULL, NULL },
	{ FieldChoice, "bluetooth", "bluetooth", "auto:detect|on:enabled|off:disabled", NULL, NULL },
	{ FieldSwitch, "printing", "printing", ON_OFF, NULL },
	{ FieldSwitch, "power", "power", ON_OFF, NULL },
};
static const WMOSField network_fields[] = {
	{ FieldChoice, "network_mode", "network_mode",
	  "networkmanager:NetworkManager|networkd:net_networkd|none:none", NULL, NULL },
	{ FieldChoice, "firewall", "firewall", "none:none|ufw:ufw|firewalld:firewalld", NULL, NULL },
	{ FieldChoice, "mirror_region", "mirror_region", NULL, fill_mirrors, is_64 },
	{ FieldChoice, "parallel_downloads", "parallel_downloads", "1:1|3:3|5:5|8:8|10:10", NULL, NULL },
	{ FieldSwitch, "multilib", "multilib", NULL, NULL, is_64 },
	{ FieldChoice, "fonts", "fonts", "basic:fonts_basic|emoji:fonts_emoji|all:fonts_all", NULL, NULL },
};
static const WMOSField computer_fields[] = {
	{ FieldText, "hostname", "hostname", NULL, NULL, NULL },
	{ FieldChoice, "autologin", "autologin", NULL, fill_autologin, NULL },
	{ FieldChoice, "root_mode", "root_mode", NULL, fill_root, NULL },
	{ FieldSecret, "root_password", "root_password", NULL, NULL, root_password },
	{ FieldSecret, "root_confirm", "confirm", NULL, NULL, root_password },
};

static const char *check_storage(WMOSApp *a)
{
	if (!encrypted(a))
		return NULL;
	if (strlen(wmos_get(&a->cfg, "luks_password")) < 4)
		return tr("short_password");
	return strcmp(wmos_get(&a->cfg, "luks_password"), a->luks_confirm) ? tr("password_mismatch") : NULL;
}

static const char *check_computer(WMOSApp *a)
{
	if (!hostname_valid(wmos_get(&a->cfg, "hostname")))
		return tr("bad_hostname");
	if (root_password(a)) {
		if (strlen(wmos_get(&a->cfg, "root_password")) < 4)
			return tr("short_password");
		if (strcmp(wmos_get(&a->cfg, "root_password"), a->root_confirm))
			return tr("password_mismatch");
	}
	if (wmos_is(&a->cfg, "root_mode", "locked") && !users_have_admin(&a->cfg.users))
		return tr("no_admin");
	return NULL;
}

#define PAGE(name, check) { #name, name##_fields, COUNT(name##_fields), check, NULL, NULL, NULL }
const WMOSPage wmos_pages[] = {
	PAGE(language, NULL), PAGE(region, NULL), PAGE(locale, NULL),
	{ "keyboard", NULL, 0, NULL, wmos_keyboard_build, wmos_keyboard_close, wmos_keyboard_summary },
	{ "connection", NULL, 0, wmos_net_check, wmos_net_build, wmos_net_close, wmos_net_summary },
	PAGE(storage, check_storage),
	{ "disk", NULL, 0, wmos_disk_check, wmos_disk_build, wmos_disk_close, wmos_disk_summary },
	 PAGE(memory, NULL), PAGE(boot, NULL),
	PAGE(hardware, NULL), PAGE(network, NULL),
	{ "software", NULL, 0, NULL, wmos_software_build, wmos_software_close, wmos_software_summary },
	{ "users", NULL, 0, wmos_users_check, wmos_users_build, wmos_users_close, wmos_users_summary },
	PAGE(computer, check_computer),
	{ "review", NULL, 0, NULL, NULL, NULL, NULL },
};
const int wmos_page_count = COUNT(wmos_pages);

/* --- values: some are kept by the interface only --- */
static char *own_value(WMOSApp *app, const char *key)
{
	if (strcmp(key, "luks_confirm") == 0)
		return app->luks_confirm;
	if (strcmp(key, "root_confirm") == 0)
		return app->root_confirm;
	return NULL;
}

static const char *value_of(WMOSApp *app, const char *key)
{
	char *own = own_value(app, key);

	if (own)
		return own;
	return strcmp(key, "zone_region") == 0 ? app->zone_region : wmos_get(&app->cfg, key);
}

/* the language brings the usual choices of its country */
void wmos_apply_language(WMOSApp *app, const char *lang)
{
	static const char *const d[][10] = {
		{ "en", "en_US.UTF-8", "us", "America/New_York", "auto", "default8x16",
		  "us", "", "", NULL },
		{ "pt_BR", "pt_BR.UTF-8", "br-abnt2", "America/Sao_Paulo", "BR", "default8x16",
		  "br", "abnt2", "", NULL },
		{ "es", "es_ES.UTF-8", "es", "Europe/Madrid", "ES", "default8x16",
		  "es", "", "", NULL },
		{ "de", "de_DE.UTF-8", "de-latin1", "Europe/Berlin", "DE", "default8x16",
		  "de", "", "", NULL },
		{ "fr", "fr_FR.UTF-8", "fr-latin1", "Europe/Paris", "FR", "default8x16",
		  "fr", "", "", NULL },
		{ "it", "it_IT.UTF-8", "it", "Europe/Rome", "IT", "default8x16",
		  "it", "", "", NULL },
		{ "ru", "ru_RU.UTF-8", "ru", "Europe/Moscow", "RU", "ter-116n",
		  "us,ru", "", "grp:alt_shift_toggle", NULL },
		{ "ja", "ja_JP.UTF-8", "jp106", "Asia/Tokyo", "JP", "default8x16",
		  "jp", "jp106", "", NULL },
	};
	int i;

	wmos_i18n_set_language(lang);
	for (i = 0; i < COUNT(d); i++) {
		if (strcmp(d[i][0], lang))
			continue;
		wmos_set(&app->cfg, "locale", d[i][1]);
		wmos_set(&app->cfg, "keymap", d[i][2]);
		wmos_set(&app->cfg, "timezone", d[i][3]);
		wmos_set(&app->cfg, "mirror_region", d[i][4]);
		wmos_set(&app->cfg, "console_font", d[i][5]);
		wmos_set(&app->cfg, "xkb_layout", d[i][6]);
		wmos_set(&app->cfg, "xkb_model", d[i][7]);
		wmos_set(&app->cfg, "xkb_options", d[i][8]);
		wmos_set(&app->cfg, "xkb_variant", "");
		snprintf(app->zone_region, sizeof app->zone_region, "%.*s", (int)strcspn(d[i][3], "/"), d[i][3]);
	}
}

static void change(WMOSApp *app, const char *key, const char *value)
{
	char *own = own_value(app, key);

	if (own) {
		snprintf(own, WMOS_VALUE, "%s", value);
		return;
	}
	if (strcmp(value_of(app, key), value) == 0)
		return;
	if (strcmp(key, "zone_region") == 0) {
		snprintf(app->zone_region, sizeof app->zone_region, "%s", value);
		wmos_set(&app->cfg, "timezone", strcmp(value, "UTC") == 0 ? "UTC" : "");
		return;
	}
	wmos_set(&app->cfg, key, value);
	if (strcmp(key, "hostname") == 0) {
		char name[WMOS_VALUE];
		size_t k;

		/* capitals are the same name */
		snprintf(name, sizeof name, "%s", value);
		for (k = 0; name[k]; k++)
			if (name[k] >= 'A' && name[k] <= 'Z')
				name[k] = (char)(name[k] - 'A' + 'a');
		wmos_set(&app->cfg, key, name);
	}
	if (strcmp(key, "ui_language") == 0)
		wmos_apply_language(app, value);
	if (strcmp(key, "boot_disk") == 0 && strcmp(value, "same"))
		wmos_set(&app->cfg, "bootloader", "grub");
}

static void load_options(WMOSRow *row)
{
	char buf[512], *item, *save;

	if (row->field->fill) {
		row->field->fill(row->app, &row->options);
		return;
	}
	if (!row->field->options)
		return;
	snprintf(buf, sizeof buf, "%s", row->field->options);
	for (item = buf; item; item = save) {
		char *label;

		save = strchr(item, '|');
		if (save)
			*save++ = '\0';
		label = strchr(item, ':');
		if (!label)
			continue;
		*label++ = '\0';
		wmos_options_add(&row->options, item, tr(label));
	}
}

static int selected_option(WMOSRow *row)
{
	const char *v = value_of(row->app, row->field->key);
	int i;

	for (i = 0; i < row->options.count; i++)
		if (strcmp(row->options.items[i].value, v) == 0)
			return i;
	return -1;
}

/* --- actions --- */
static void chosen(WMOSRow *row, int i)
{
	char value[WMOS_VALUE];

	if (i < 0 || i >= row->options.count)
		return;
	snprintf(value, sizeof value, "%s", row->options.items[i].value);
	if (strcmp(value_of(row->app, row->field->key), value) == 0)
		return;
	wmos_collect_page(row->app);
	change(row->app, row->field->key, value);
	/* other rows may appear; a list of plain values keeps its place */
	if (row->field->kind != FieldList || strcmp(row->field->key, "ui_language") == 0)
		wmos_rebuild_later(row->app);
}

static void popup_chosen(WMWidget *w, void *data)
{
	chosen(data, WMGetPopUpButtonSelectedItem((WMPopUpButton *)w));
}

static void list_chosen(void *observer, WMNotification *n)
{
	WMOSRow *row = observer;

	(void)n;
	chosen(row, WMGetListSelectedItemRow((WMList *)row->widget));
}

static void switched(WMWidget *w, void *data)
{
	WMOSRow *row = data;

	wmos_collect_page(row->app);
	change(row->app, row->field->key, WMGetButtonSelected((WMButton *)w) ? "true" : "false");
	wmos_rebuild_later(row->app);
}

static void show_secrets(WMWidget *w, void *data)
{
	WMOSApp *app = data;

	wmos_collect_page(app);
	app->show_secrets = WMGetButtonSelected((WMButton *)w) != 0;
	wmos_rebuild_later(app);
}

void wmos_collect_page(WMOSApp *app)
{
	int i;

	for (i = 0; i < app->row_count; i++) {
		WMOSRow *row = &app->rows[i];

		if (row->widget && (row->field->kind == FieldText || row->field->kind == FieldSecret)) {
			char *t = WMGetTextFieldText((WMTextField *)row->widget);

			change(app, row->field->key, t ? t : "");
			wfree(t);
		}
	}
}

void wmos_forget_page(WMOSApp *app)
{
	int i;

	if (app->built && app->built->close)
		app->built->close(app);
	app->built = NULL;
	for (i = 0; i < app->row_count; i++) {
		WMRemoveNotificationObserver(&app->rows[i]);
		wmos_options_free(&app->rows[i].options);
	}
	memset(app->rows, 0, sizeof app->rows);
	app->row_count = 0;
}

/* --- rows --- */
static void add_labelled(WMBox *box, const char *label, WMBox *line, WMWidget *w, Bool expand, WMFont *font)
{
	WMLabel *l = WMCreateLabel(line);

	WMSetLabelText(l, label);
	WMSetLabelTextAlignment(l, WARight);
	WMSetWidgetPreferredSize(l, (unsigned)WMLettersWidth(font, LABEL_LETTERS), 0);
	WMAddBoxWidget(line, l, False, False);
	WMAddBoxWidget(line, w, expand, expand);
	WMAddBoxWidget(box, line, False, True);
}

static void add_row(WMOSApp *app, WMBox *box, const WMOSField *f)
{
	WMOSRow *row = &app->rows[app->row_count];
	WMFont *font = WMDefaultSystemFont(app->scr);
	WMBox *line;
	int i, sel;

	row->app = app;
	row->field = f;
	load_options(row);
	sel = selected_option(row);
	switch (f->kind) {
	case FieldChoice: {
		WMPopUpButton *p;

		line = WMCreateRowBox(box);
		p = WMCreatePopUpButton(line);
		for (i = 0; i < row->options.count; i++)
			WMAddPopUpButtonItem(p, row->options.items[i].label);
		/* what is kept is always one of what can be chosen */
		if (sel < 0 && row->options.count) {
			sel = 0;
			change(app, f->key, row->options.items[0].value);
		}
		if (sel >= 0)
			WMSetPopUpButtonSelectedItem(p, sel);
		WMSetPopUpButtonAction(p, popup_chosen, row);
		row->widget = p;
		add_labelled(box, tr(f->label), line, p, False, font);
		break;
	}
	case FieldSwitch: {
		WMButton *b;

		line = WMCreateRowBox(box);
		b = WMCreateButton(line, WBTSwitch);
		WMSetButtonText(b, tr(f->label));
		WMSetButtonSelected(b, wmos_on(&app->cfg, f->key));
		WMSetButtonAction(b, switched, row);
		WMSetViewAcceptsFocus(WMWidgetView(b), True);
		row->widget = b;
		add_labelled(box, "", line, b, True, font);
		break;
	}
	case FieldText:
	case FieldSecret: {
		WMTextField *t;

		line = WMCreateRowBox(box);
		t = WMCreateTextField(line);
		WMSetTextFieldText(t, value_of(app, f->key));
		if (f->kind == FieldSecret)
			WMSetTextFieldSecure(t, !app->show_secrets);
		row->widget = t;
		add_labelled(box, tr(f->label), line, t, True, font);
		break;
	}
	case FieldList: {
		WMList *l;
		WMLabel *name = WMCreateLabel(box);

		WMSetLabelText(name, tr(f->label));
		WMSetLabelFont(name, app->bold_font);
		WMAddBoxWidget(box, name, False, True);
		l = WMCreateList(box);
		WMSetListOverlayScroller(l, True);
		for (i = 0; i < row->options.count; i++)
			WMInsertListItem(l, i, row->options.items[i].label);
		if (!row->options.count)
			WMInsertListItem(l, 0, tr("empty_list"));
		if (sel < 0 && row->options.count) {
			sel = 0;
			change(app, f->key, row->options.items[0].value);
		}
		row->widget = l;
		WMAddBoxWidget(box, l, True, True);
		if (sel >= 0) {
			WMSelectListItem(l, sel);
			WMSetListPosition(l, sel > 3 ? sel - 3 : 0);
		}
		WMAddNotificationObserver(list_chosen, row, WMListSelectionDidChangeNotification, l);
		break;
	}
	case FieldNote: {
		WMLabel *l = WMCreateLabel(box);

		WMSetLabelWraps(l, True);
		WMSetLabelText(l, row->options.count ? row->options.items[0].label : tr(f->key));
		WMSetLabelTextColor(l, WMSecondaryTextColor(app->scr));
		WMAddBoxWidget(box, l, False, True);
		break;
	}
	}
	app->row_count++;
}

void wmos_build_page(WMOSApp *app, WMBox *box)
{
	const WMOSPage *page = &wmos_pages[app->page];
	int i, secrets = 0, list = 0;

	if (page->build) {
		app->built = page;
		page->build(app, box);
		return;
	}
	for (i = 0; i < page->count; i++) {
		const WMOSField *f = &page->fields[i];

		if (f->shown && !f->shown(app))
			continue;
		add_row(app, box, f);
		secrets |= f->kind == FieldSecret;
		list |= f->kind == FieldList;
	}
	if (secrets) {
		WMBox *line = WMCreateRowBox(box);
		WMButton *b = WMCreateButton(line, WBTSwitch);

		WMSetButtonText(b, tr("show_passwords"));
		WMSetButtonSelected(b, app->show_secrets);
		WMSetButtonAction(b, show_secrets, app);
		WMSetViewAcceptsFocus(WMWidgetView(b), True);
		add_labelled(box, "", line, b, True, WMDefaultSystemFont(app->scr));
	}
	if (!list)
		WMAddBoxSpace(box, 0, True);
}

/* everything chosen, as it reads on the pages */
void wmos_summary(WMOSApp *app, WMBox *box)
{
	WMList *l = WMCreateList(box);
	WMOSRow row;
	int p, i, o, n = 0;

	WMSetListOverlayScroller(l, True);
	for (p = 0; p < wmos_page_count; p++) {
		if (wmos_pages[p].summary) {
			char line[768];

			wmos_pages[p].summary(app, line, sizeof line);
			WMInsertListItem(l, n++, line);
		}
		for (i = 0; i < wmos_pages[p].count; i++) {
			const WMOSField *f = &wmos_pages[p].fields[i];
			char text[768];
			const char *v = NULL;

			if ((f->shown && !f->shown(app)) || f->kind == FieldNote || strstr(f->key, "confirm") ||
			    strcmp(f->key, "zone_region") == 0)
				continue;
			memset(&row, 0, sizeof row);
			row.app = app;
			row.field = f;
			if (f->kind == FieldSecret) {
				v = "••••••••";
			} else if (f->kind == FieldSwitch) {
				v = tr(wmos_on(&app->cfg, f->key) ? "enabled" : "disabled");
			} else {
				load_options(&row);
				o = selected_option(&row);
				v = o >= 0 ? row.options.items[o].label : value_of(app, f->key);
			}
			snprintf(text, sizeof text, "%s:  %s", tr(f->label), v);
			WMInsertListItem(l, n++, text);
			wmos_options_free(&row.options);
		}
	}
	WMAddBoxWidget(box, l, True, True);
}

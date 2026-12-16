/* The page of the storage, as GParted's window: the tools and the device above, a bar of the
 * partitions, their table, the one chosen, and what is pending; below, what the disks of the
 * system are given: TRIM, compression, encryption.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "disks.h"
#include "i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define tr wmos_i18n_tr
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define BAR_HEIGHT 54
#define ROW 24
#define MAX_SEGMENTS (DISK_PARTS * 2 + 1)
#define STEPS 1000

static const char *const uses[][2] = {
	{ "", "pt_use_none" }, { "/", "pt_use_root" }, { "/home", "pt_use_home" }, { "/boot", "/boot" },
	{ "efi", "pt_use_efi" }, { "swap", "swap" }, { "/data", "/data" },
};
static const char *const formats[] = { "ext4", "btrfs", "xfs", "f2fs", "vfat", "ntfs", "swap" };

static struct {
	WMOSApp *app;
	int disk, chosen;	/* the segment */
	DiskPart seg[MAX_SEGMENTS];
	int index[MAX_SEGMENTS], count;
	WMWidget *bar;
	WMList *table;
	WMButton *create, *remove, *undo, *reset, *wipe;
	WMPopUpButton *device, *use, *format, *preset, *home;
	/* the disk the system was put on by a preset, and how; where /home goes */
	int auto_disk, auto_beside, home_disk, home_whole;
	int home_values[3 + 2 * DISKS_MAX][2], home_count;	/* layout (0 none, 50, 70, -1 a disk), disk or whole */
	WMSlider *slider;
	WMTextField *size;
	WMLabel *name, *range, *pending;
	WMButton *trim, *compress, *encrypt, *show_secrets;
	WMTextField *luks, *luks_again;
	WMLabel *luks_label, *luks_again_label;
	int format_values[COUNT(formats) + 1], format_count;
	long long low, high;
	int filling;
	const char *why;	/* the key of what is said of the last thing asked */
	struct { const char *fs; WMColor *color; } colors[12];
	WMColor *used_color, *white, *black;
} pg;

static void show(void);
static void show_options(void);
static void show_presets(void);

/* --- colors, GParted's --- */
static WMColor *rgb(unsigned v)
{
	return WMCreateRGBColor(pg.app->scr, (unsigned short)((v >> 16 & 255) * 257), (unsigned short)((v >> 8 & 255) * 257),
				(unsigned short)((v & 255) * 257), False);
}

static WMColor *color_of(const DiskPart *p)
{
	static const struct { const char *fs; unsigned rgb; } table[] = {
		{ "free", 0xA9A9A9 }, { "ext4", 0x4B6983 }, { "ext3", 0x7590AE }, { "ext2", 0x9DB8D2 }, { "btrfs", 0xE68648 },
		{ "ntfs", 0x42E5AC }, { "vfat", 0x46A046 }, { "xfs", 0xEED680 }, { "f2fs", 0xDF421E }, { "swap", 0xC1665A },
		{ "extended", 0x7DFCFE }, { "", 0x000000 },
	};
	const char *fs = p->free ? "free" : p->extended ? "extended" : *p->format ? p->format : p->fs;
	int i;

	for (i = 0; i < COUNT(table); i++) {
		if (!pg.colors[i].color)
			pg.colors[i].color = rgb(table[i].rgb);
		if (strcmp(table[i].fs, fs) == 0)
			return pg.colors[i].color;
	}
	return pg.colors[COUNT(table) - 1].color;
}

/* --- names --- */
static void name_of(const DiskPart *p, char *buf, size_t size)
{
	if (p->free)
		snprintf(buf, size, "%s", tr("pt_free"));
	else if (!p->number)
		snprintf(buf, size, "%s %d", tr("pt_new"), p->id);
	else
		snprintf(buf, size, "%s", p->path);
}

static const char *use_text(const DiskPart *p)
{
	int i;

	if (strcmp(p->type, "bios") == 0)
		return "BIOS boot";
	for (i = 1; i < COUNT(uses); i++)
		if (strcmp(p->use, "efi") == 0)
			return "EFI";
		else if (strcmp(uses[i][0], p->use) == 0)
			return *p->use == '/' ? p->use : tr(uses[i][1]);
	return p->use;
}

static const char *fs_text(const DiskPart *p)
{
	const char *fs = *p->format ? p->format : p->fs;

	return p->free ? "" : p->extended ? tr("pt_extended") : strcmp(fs, "vfat") == 0 ? "fat32" : *fs ? fs : "?";
}

/* --- the bar --- */

/* each one as wide as its size, none too narrow to be seen and clicked */
static void spread(int width, int *x, int *w)
{
	long long total = 0;
	int i, n = 0, room, at = 0;

	for (i = 0; i < pg.count; i++)
		if (!pg.seg[i].logical) {
			total += pg.seg[i].size;
			n++;
		}
	room = width - n * 14;
	for (i = 0; i < pg.count; i++) {
		x[i] = at;
		w[i] = 0;
		if (pg.seg[i].logical || !total)
			continue;
		w[i] = 14 + (int)((double)(room > 0 ? room : 0) * (double)pg.seg[i].size / (double)total);
		at += w[i];
	}
}

static void paint_bar(WMView *view, WMPainter *p, void *data)
{
	WMSize size = WMGetViewSize(view);
	WMFont *font = WMDefaultSystemFont(pg.app->scr);
	int x[MAX_SEGMENTS], w[MAX_SEGMENTS], i, h = (int)size.height, fh = (int)WMFontHeight(font);
	/* the soft look: the bar and its parts rounded; the classic look's square */
	int r = WMInterfaceCornerRadius(pg.app->scr, WICSmall), rc = WMInterfaceCornerRadius(pg.app->scr, WICCard);

	(void)data;
	if (!pg.white) {
		pg.white = rgb(0xFFFFFF);
		pg.black = rgb(0x101010);
		pg.used_color = rgb(0xF8F8BA);
	}
	if (rc > 0) {
		WMPaintFillRect(p, WMGrayColor(pg.app->scr), 0, 0, size.width, size.height);
		WMPaintRoundRect(p, WMSeparatorColor(pg.app->scr), 0, 0, size.width, size.height, rc);
	} else
		WMPaintFillRect(p, WMSeparatorColor(pg.app->scr), 0, 0, size.width, size.height);
	spread((int)size.width - 4, x, w);
	for (i = 0; i < pg.count; i++) {
		const DiskPart *s = &pg.seg[i];
		char name[64], text[32];
		int k, left = x[i] + 3, width = w[i] - 2;

		if (w[i] < 3)
			continue;
		/* the frame in the color of its file system, what is used inside */
		if (r > 0)
			WMPaintRoundRect(p, color_of(s), left, 3, width, h - 6, r);
		else
			WMPaintFillRect(p, color_of(s), left, 3, (unsigned)width, (unsigned)(h - 6));
		if (!s->free) {
			int inner = width - 8, used = 0;

			if (s->used > 0 && !*s->format && s->size > 0)
				used = (int)((double)inner * (double)s->used / (double)s->size);
			if (used > inner)
				used = inner;
			if (inner > 0 && r > 0)
				WMPaintRoundRect(p, pg.white, left + 4, 7, inner, h - 14, r / 2.0);
			else if (inner > 0)
				WMPaintFillRect(p, pg.white, left + 4, 7, (unsigned)inner, (unsigned)(h - 14));
			if (used > 0 && r > 0)
				WMPaintRoundRect(p, pg.used_color, left + 4, 7, used, h - 14, r / 2.0);
			else if (used > 0)
				WMPaintFillRect(p, pg.used_color, left + 4, 7, (unsigned)used, (unsigned)(h - 14));
		}
		if (i == pg.chosen && r > 0)
			WMPaintRoundRectOutline(p, WMSelectedColor(pg.app->scr), left - 2, 1, width + 4, h - 2, r + 2, 2);
		else if (i == pg.chosen)
			for (k = 0; k < 2; k++)
				WMPaintRect(p, WMSelectedColor(pg.app->scr), left - 2 + k, 1 + k, (unsigned)(width + 4 - 2 * k),
					    (unsigned)(h - 2 - 2 * k));
		name_of(s, name, sizeof name);
		if (*s->use)
			snprintf(name, sizeof name, "%s", use_text(s));
		disk_size_text(s->size, text, sizeof text);
		k = WMWidthOfString(font, name, (int)strlen(name));
		if (k < width - 10)
			WMPaintString(p, font, pg.black, left + (width - k) / 2, h / 2 - fh, name, (int)strlen(name));
		k = WMWidthOfString(font, text, (int)strlen(text));
		if (k < width - 10)
			WMPaintString(p, font, pg.black, left + (width - k) / 2, h / 2, text, (int)strlen(text));
	}
}

/* --- the table --- */
static const int columns[] = { 0, 30, 42, 56, 74, 87, 100 };	/* in hundredths of the width */

static void cell(WMPainter *p, WMFont *f, WMColor *c, WMRect *r, int column, const char *text, int right)
{
	int w = (int)r->size.width, x = r->pos.x + w * columns[column] / 100 + 4;
	int room = w * (columns[column + 1] - columns[column]) / 100 - 8, n = (int)strlen(text), k;

	while (n > 0 && WMWidthOfString(f, text, n) > room)
		do
			n--;
		while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80);
	k = WMWidthOfString(f, text, n);
	WMPaintString(p, f, c, right ? x + room - k : x, r->pos.y + ((int)r->size.height - (int)WMFontHeight(f)) / 2, text, n);
}

static void draw_row(WMList *l, int i, WMPainter *p, char *unused, int state, WMRect *r)
{
	const DiskPart *s = &pg.seg[i];
	WMFont *font = WMDefaultSystemFont(pg.app->scr), *bold = pg.app->bold_font;
	WMColor *c = state & WLDSSelected ? WMSelectedTextColor(pg.app->scr) : WMTextColor(pg.app->scr);
	WMRect fs = *r;
	char text[160];
	int x;

	(void)l;
	(void)unused;
	if (i >= pg.count)
		return;
	name_of(s, text, sizeof text);
	if (s->logical) {
		char inner[170];

		snprintf(inner, sizeof inner, "   %s", text);
		cell(p, font, c, r, 0, inner, 0);
	} else {
		cell(p, !s->free && (!s->number || s->size != s->old_size || *s->format) ? bold : font, c, r, 0, text, 0);
	}
	x = r->pos.x + (int)r->size.width * columns[1] / 100;
	WMPaintFillRect(p, color_of(s), x + 2, r->pos.y + 5, ROW - 10, ROW - 10);
	fs.pos.x += ROW - 8;
	cell(p, font, c, &fs, 1, fs_text(s), 0);
	cell(p, bold, c, r, 2, s->free ? "" : use_text(s), 0);
	snprintf(text, sizeof text, "%s%s%s", s->os, *s->os && *s->label ? " - " : "", s->label);
	cell(p, font, c, r, 3, s->mounted ? tr("pt_in_use") : s->free ? "" : text, 0);
	disk_size_text(s->size, text, sizeof text);
	cell(p, font, c, r, 4, text, 1);
	text[0] = '\0';
	if (!s->free && !*s->format && s->used >= 0)
		disk_size_text(s->used, text, sizeof text);
	cell(p, font, c, r, 5, text, 1);
}

static void paint_header(WMView *view, WMPainter *p, void *data)
{
	static const char *const names[] = { "pt_partition", "pt_fs", "pt_mount", "pt_contents", "pt_size_head", "pt_used" };
	WMRect r = { { 0, 0 }, WMGetViewSize(view) };
	int i;

	(void)data;
	for (i = 0; i < COUNT(names); i++)
		cell(p, pg.app->bold_font, WMSecondaryTextColor(pg.app->scr), &r, i, tr(names[i]), i > 3);
}

/* the pending ones in words, on one line */
static void describe(const char *list, char *out, size_t size)
{
	size_t n = 0;

	out[0] = '\0';
	while (*list && n < size) {
		int len = (int)strcspn(list, "\n");
		const char *word = tr(*list == '!' ? "pt_op_table" : *list == '-' ? "pt_op_delete" : *list == '+' ? "pt_op_create" :
				      *list == '~' ? "pt_op_resize" : "pt_op_format");

		n += (size_t)snprintf(out + n, size - n, "%s%s%.*s", n ? "; " : "", word, len - 1, list + 1);
		list += len + (list[len] == '\n');
	}
}

/* --- the partition chosen --- */
static const DiskPart *chosen(void)
{
	return pg.chosen >= 0 && pg.chosen < pg.count ? &pg.seg[pg.chosen] : NULL;
}

static int part_index(void) { return chosen() ? pg.index[pg.chosen] : -1; }

static void show_size(long long size)
{
	char text[32];

	snprintf(text, sizeof text, "%lld", size / DISK_MIB);
	WMSetTextFieldText(pg.size, text);
	if (pg.high > pg.low)
		WMSetSliderValue(pg.slider, (int)((double)(size - pg.low) * STEPS / (double)(pg.high - pg.low)));
}

static void show_chosen(void)
{
	const DiskPart *p = chosen();
	char text[256], low[32], high[32];
	int i, sel = 0, can = p && !p->free && !p->mounted && !p->extended && strcmp(p->type, "bios");

	pg.filling = 1;
	text[0] = '\0';
	if (p)
		name_of(p, text, sizeof text);
	WMSetLabelText(pg.name, text);
	while (WMGetPopUpButtonNumberOfItems(pg.use) > 0)
		WMRemovePopUpButtonItem(pg.use, 0);
	for (i = 0; i < COUNT(uses); i++) {
		WMAddPopUpButtonItem(pg.use, tr(uses[i][1]));
		if (p && strcmp(p->use, uses[i][0]) == 0)
			sel = i;
	}
	WMSetPopUpButtonSelectedItem(pg.use, sel);
	WMSetPopUpButtonEnabled(pg.use, can);
	while (WMGetPopUpButtonNumberOfItems(pg.format) > 0)
		WMRemovePopUpButtonItem(pg.format, 0);
	pg.format_count = sel = 0;
	if (p && p->number) {
		WMAddPopUpButtonItem(pg.format, tr("pt_keep"));
		pg.format_values[pg.format_count++] = -1;
	}
	for (i = 0; can && i < COUNT(formats); i++) {
		snprintf(text, sizeof text, "%s %s", tr("pt_format"), strcmp(formats[i], "vfat") ? formats[i] : "fat32");
		WMAddPopUpButtonItem(pg.format, text);
		if (strcmp(p->format, formats[i]) == 0)
			sel = pg.format_count;
		pg.format_values[pg.format_count++] = i;
	}
	if (pg.format_count)
		WMSetPopUpButtonSelectedItem(pg.format, sel);
	WMSetPopUpButtonEnabled(pg.format, can);
	pg.low = pg.high = 0;
	text[0] = '\0';
	if (p && !p->free && disk_can_resize(p)) {
		pg.low = p->min;
		pg.high = disk_room(pg.disk, part_index());
		disk_size_text(pg.low, low, sizeof low);
		disk_size_text(pg.high, high, sizeof high);
		snprintf(text, sizeof text, "%s %s   %s %s", tr("pt_min"), low, tr("pt_max"), high);
	} else if (p && p->mounted) {
		snprintf(text, sizeof text, "%s", tr("pt_mounted"));
	} else if (p && !p->free && strcmp(p->fs, "ntfs") == 0 && !*p->format && p->number) {
		snprintf(text, sizeof text, "%s", tr("pt_ntfs_fixed"));
	} else if (p && !p->free) {
		snprintf(text, sizeof text, "%s", tr("pt_fixed"));
	} else if (p) {
		snprintf(text, sizeof text, "%s", tr("pt_free_hint"));
	}
	WMSetLabelText(pg.range, pg.why ? tr(pg.why) : text);
	WMSetTextFieldEditable(pg.size, pg.high > pg.low);
	WMSetSliderValue(pg.slider, 0);
	show_size(p ? p->size : 0);
	pg.filling = 0;
}

/* --- everything --- */
static void show(void)
{
	const Disk *d;
	const DiskPart *p;
	char text[512], size[32];
	int i, pending;

	if (pg.disk >= disks_count())
		pg.disk = 0;
	d = disks_get(pg.disk);
	while (WMGetPopUpButtonNumberOfItems(pg.device) > 0)
		WMRemovePopUpButtonItem(pg.device, 0);
	for (i = 0; i < disks_count(); i++) {
		const Disk *o = disks_get(i);

		disk_size_text(o->size, size, sizeof size);
		snprintf(text, sizeof text, "%s  (%s)  %s", o->path, size, o->model);
		WMAddPopUpButtonItem(pg.device, text);
	}
	if (d)
		WMSetPopUpButtonSelectedItem(pg.device, pg.disk);
	pg.count = disk_segments(pg.disk, pg.seg, pg.index, MAX_SEGMENTS);
	if (pg.chosen >= pg.count)
		pg.chosen = pg.count - 1;
	if (pg.chosen < 0 && pg.count)
		pg.chosen = 0;
	WMClearList(pg.table);
	for (i = 0; i < pg.count; i++)
		WMInsertListItem(pg.table, i, "");
	if (pg.chosen >= 0)
		WMSelectListItem(pg.table, pg.chosen);
	WMRedisplayWidget(pg.bar);
	if (!pg.why)
		pg.why = disks_state() == DisksLoading ? "pt_loading" : disks_state() == DisksFailed ? "need_disk" :
			d && strcmp(d->table, "none") == 0 ? "pt_no_table" : NULL;
	show_chosen();
	p = chosen();
	wmos_enable_button(pg.create, p && p->free && !p->logical);
	wmos_enable_button(pg.remove, p && !p->free && !p->mounted && !p->logical);
	wmos_enable_button(pg.undo, disks_can_undo());
	pending = disks_pending(text, sizeof text);
	wmos_enable_button(pg.reset, pending > 0);
	wmos_enable_button(pg.wipe, d != NULL);
	show_presets();
	snprintf(size, sizeof size, "%d", pending);
	{
		char line[900], words[800];

		describe(text, words, sizeof words);
		snprintf(line, sizeof line, "%s %s%s%s", size, tr("pt_pending"), pending ? ":  " : "", words);
		WMSetLabelText(pg.pending, line);
	}
	show_options();
}

static void done(const char *why)
{
	pg.why = why;
	show();
}

static void loaded(void *data)
{
	(void)data;
	pg.why = NULL;
	show();
}

/* --- actions --- */
static void row_chosen(WMWidget *w, void *data)
{
	int row = WMGetListSelectedItemRow((WMList *)w);

	(void)data;
	if (row < 0 || row >= pg.count || row == pg.chosen)
		return;
	pg.chosen = row;
	pg.why = NULL;
	show();
}

static void bar_pressed(WMEvent *event, void *data)
{
	int x[MAX_SEGMENTS], w[MAX_SEGMENTS], i;

	(void)data;
	spread((int)WMWidgetWidth(pg.bar) - 4, x, w);
	for (i = 0; i < pg.count; i++)
		if (w[i] && event->x - 2 >= x[i] && event->x - 2 < x[i] + w[i]) {
			pg.chosen = i;
			pg.why = NULL;
			show();
			return;
		}
}

static void device_chosen(WMWidget *w, void *data)
{
	(void)data;
	pg.disk = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w);
	pg.chosen = -1;
	pg.why = NULL;
	show();
}

/* the first thing that is missing is what a new partition is for */
static const char *next_use(void)
{
	return disks_root() < 0 ? "/" : "";
}

static void do_create(WMWidget *w, void *data)
{
	const DiskPart *p = chosen();
	const char *why;
	int part = -1, i;

	(void)w;
	(void)data;
	if (!p || !p->free)
		return;
	why = disk_create(pg.disk, p->start, p->size, next_use(), wmos_get(&pg.app->cfg, "filesystem"), &part);
	done(why);
	for (i = 0; !why && i < pg.count; i++)
		if (pg.index[i] == part) {
			pg.chosen = i;
			show();
		}
}

static void do_remove(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	done(disk_delete(pg.disk, part_index()));
}

static void do_undo(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	disks_undo();
	done(NULL);
}

static void do_reset(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	disks_reset();
	done(NULL);
}

static void do_wipe(WMWidget *w, void *data)
{
	(void)w;
	(void)data;
	pg.chosen = -1;
	done(disk_new_table(pg.disk));
}

/* --- what is done at once: the system in a disk, /home with it or apart --- */

/* the disk the system is in, or would be put in */
static int system_disk(void)
{
	return disks_root() >= 0 ? disks_root() : pg.disk;
}

static void show_presets(void)
{
	const char *home = wmos_get(&pg.app->cfg, "home_layout");
	char text[200], size[32];
	int i, sel = 0, sys = system_disk();

	if (!pg.preset)
		return;
	while (WMGetPopUpButtonNumberOfItems(pg.preset) > 0)
		WMRemovePopUpButtonItem(pg.preset, 0);
	WMAddPopUpButtonItem(pg.preset, tr("pt_preset_manual"));
	WMAddPopUpButtonItem(pg.preset, tr("pt_whole"));
	WMAddPopUpButtonItem(pg.preset, tr("pt_beside"));
	WMSetPopUpButtonItemEnabled(pg.preset, 2, pg.count > 0);
	/* what was done to the disk shown: the system, or /home, put in it at once */
	if (pg.auto_disk == pg.disk && disks_root() == pg.auto_disk)
		WMSetPopUpButtonSelectedItem(pg.preset, 1 + pg.auto_beside);
	else if (strcmp(home, "other") == 0 && pg.home_disk == pg.disk && disks_with_use("/home"))
		WMSetPopUpButtonSelectedItem(pg.preset, 1 + !pg.home_whole);
	else
		WMSetPopUpButtonSelectedItem(pg.preset, 0);
	WMSetPopUpButtonEnabled(pg.preset, disks_get(pg.disk) != NULL);

	while (WMGetPopUpButtonNumberOfItems(pg.home) > 0)
		WMRemovePopUpButtonItem(pg.home, 0);
	pg.home_count = 0;
#define HOME(layout, disk, label) do { pg.home_values[pg.home_count][0] = (layout); \
	pg.home_values[pg.home_count][1] = (disk); pg.home_count++; WMAddPopUpButtonItem(pg.home, (label)); } while (0)
	HOME(0, 0, tr("home_none"));
	HOME(50, 0, tr("home_50"));
	HOME(70, 0, tr("home_70"));
	if (strcmp(home, "50") == 0 || strcmp(home, "70") == 0)
		sel = home[0] == '5' ? 1 : 2;
	for (i = 0; i < disks_count(); i++) {
		const Disk *d = disks_get(i);

		if (i == sys)
			continue;
		disk_size_text(d->size, size, sizeof size);
		snprintf(text, sizeof text, "%s %s (%s)", tr("home_whole_disk"), d->path, size);
		if (strcmp(home, "other") == 0 && pg.home_disk == i && pg.home_whole)
			sel = pg.home_count;
		HOME(-1, i * 2 + 1, text);
		snprintf(text, sizeof text, "%s %s", tr("home_free_disk"), d->path);
		if (strcmp(home, "other") == 0 && pg.home_disk == i && !pg.home_whole)
			sel = pg.home_count;
		HOME(-1, i * 2, text);
	}
#undef HOME
	WMSetPopUpButtonSelectedItem(pg.home, sel);
	WMSetPopUpButtonEnabled(pg.home, disks_get(pg.disk) != NULL);
}

/* the system in disk, beside what it has or in all of it; /home as chosen */
static void apply(int disk, int beside)
{
	const char *why;
	int i;

	why = disk_auto_home(disk, &pg.app->cfg, wmos_has_uefi(), beside, pg.home_disk, pg.home_whole);
	if (!why && disks_root() == disk) {
		pg.auto_disk = disk;
		pg.auto_beside = beside;
	} else if (!why) {
		/* the system was in another disk: this one became its /home */
		wmos_set(&pg.app->cfg, "home_layout", "other");
		pg.home_disk = disk;
		pg.home_whole = !beside;
	}
	done(why);
	for (i = 0; !why && i < pg.count; i++)
		if (strcmp(pg.seg[i].use, "/") == 0 || strcmp(pg.seg[i].use, "/home") == 0) {
			pg.chosen = i;
			show();
			break;
		}
}

static void preset_chosen(WMWidget *w, void *data)
{
	int i = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w);

	(void)data;
	if (i == 1 || i == 2)
		apply(pg.disk, i == 2);
	else
		show();
}

static void home_chosen(WMWidget *w, void *data)
{
	int i = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w), layout, was = -1;
	char value[8];

	(void)data;
	if (i < 0 || i >= pg.home_count)
		return;
	layout = pg.home_values[i][0];
	if (strcmp(wmos_get(&pg.app->cfg, "home_layout"), "other") == 0)
		was = pg.home_disk;
	snprintf(value, sizeof value, "%d", layout);
	wmos_set(&pg.app->cfg, "home_layout", layout < 0 ? "other" : layout ? value : "none");
	pg.home_disk = layout < 0 ? pg.home_values[i][1] / 2 : -1;
	pg.home_whole = layout < 0 && pg.home_values[i][1] % 2;
	/* the /home put in another disk before is taken away from it */
	if (was >= 0 && was != pg.home_disk && was != disks_root())
		disk_restore(was);
	/* the system put by a preset: made again so; else /home in the disk chosen now */
	if (pg.auto_disk >= 0 && disks_root() == pg.auto_disk)
		apply(pg.auto_disk, pg.auto_beside);
	else if (layout < 0)
		done(disk_home(pg.home_disk, &pg.app->cfg, pg.home_whole));
	else
		show();
}

static void use_chosen(WMWidget *w, void *data)
{
	int i = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w);

	(void)data;
	if (!pg.filling && i >= 0)
		done(disk_set_use(pg.disk, part_index(), uses[i][0]));
}

static void format_chosen(WMWidget *w, void *data)
{
	int i = WMGetPopUpButtonSelectedItem((WMPopUpButton *)w);

	(void)data;
	if (!pg.filling && i >= 0 && i < pg.format_count)
		done(disk_set_format(pg.disk, part_index(), pg.format_values[i] < 0 ? "" : formats[pg.format_values[i]]));
}

static void slid(WMWidget *w, void *data)
{
	long long size;

	(void)data;
	if (pg.filling || pg.high <= pg.low)
		return;
	size = pg.low + (long long)((double)(pg.high - pg.low) * WMGetSliderValue((WMSlider *)w) / STEPS);
	done(disk_resize(pg.disk, part_index(), WMGetSliderValue((WMSlider *)w) == STEPS ? pg.high : size));
}

/* Return in the size takes it, not goes on */
int wmos_disk_field(WMTextField *t)
{
	char *text;
	long long v;

	if (t && (t == pg.luks || t == pg.luks_again))
		return 0;	/* as the fields of the other pages: it goes on */
	if (!t || t != pg.size)
		return 0;
	text = WMGetTextFieldText(t);
	v = text ? atoll(text) : 0;
	if (text)
		wfree(text);
	if (v > 0 && v < 1LL << 33)
		done(disk_resize(pg.disk, part_index(), v * DISK_MIB));
	else
		done(NULL);
	return 1;
}

/* --- what the disks of the system are given --- */

/* the system goes on an SSD (or, none chosen yet, the disk shown is one) */
static int on_ssd(void)
{
	const Disk *d = disks_get(disks_root() >= 0 ? disks_root() : pg.disk);

	return d && d->ssd;
}

static int is_btrfs(const char *use)
{
	const DiskPart *p = disks_with_use(use);

	return p && strcmp(*p->format ? p->format : p->fs, "btrfs") == 0;
}

static int on_btrfs(void) { return is_btrfs("/") || is_btrfs("/home"); }

/* a switch that does not apply is off and cannot be changed */
static void show_switch(WMButton *b, int applies, const char *key)
{
	WMSetButtonEnabled(b, applies);
	WMSetViewAcceptsFocus(WMWidgetView(b), applies);
	WMSetButtonSelected(b, applies && wmos_on(&pg.app->cfg, key));
}

static void show_options(void)
{
	int encrypt = wmos_on(&pg.app->cfg, "encrypt");

	if (!pg.trim)
		return;
	show_switch(pg.trim, on_ssd(), "trim");
	show_switch(pg.compress, on_btrfs(), "btrfs_compress");
	WMSetButtonSelected(pg.encrypt, encrypt);
	WMSetTextFieldEditable(pg.luks, encrypt);
	WMSetTextFieldEditable(pg.luks_again, encrypt);
	WMSetViewAcceptsFocus(WMWidgetView(pg.luks), encrypt);
	WMSetViewAcceptsFocus(WMWidgetView(pg.luks_again), encrypt);
	WMSetLabelTextColor(pg.luks_label, encrypt ? WMTextColor(pg.app->scr) : WMSecondaryTextColor(pg.app->scr));
	WMSetLabelTextColor(pg.luks_again_label, encrypt ? WMTextColor(pg.app->scr) : WMSecondaryTextColor(pg.app->scr));
	wmos_enable_button(pg.show_secrets, encrypt);
	WMSetButtonSelected(pg.show_secrets, pg.app->show_secrets);
}

static void switched(WMWidget *w, void *data)
{
	wmos_set(&pg.app->cfg, data, WMGetButtonSelected((WMButton *)w) ? "true" : "false");
	show();
}

static void secrets_shown(WMWidget *w, void *data)
{
	(void)data;
	pg.app->show_secrets = WMGetButtonSelected((WMButton *)w) != 0;
	WMSetTextFieldSecure(pg.luks, !pg.app->show_secrets);
	WMSetTextFieldSecure(pg.luks_again, !pg.app->show_secrets);
}

/* the passwords typed, kept */
static void collect(WMOSApp *app)
{
	char *t;

	if (!pg.luks)
		return;
	t = WMGetTextFieldText(pg.luks);
	wmos_set(&app->cfg, "luks_password", t ? t : "");
	wfree(t);
	t = WMGetTextFieldText(pg.luks_again);
	snprintf(app->luks_confirm, sizeof app->luks_confirm, "%s", t ? t : "");
	wfree(t);
}

WMWidget *wmos_disk_widget(const char *key)
{
	if (strcmp(key, "device") == 0)
		return (WMWidget *)pg.device;
	if (strcmp(key, "preset") == 0)
		return (WMWidget *)pg.preset;
	if (strcmp(key, "home") == 0)
		return (WMWidget *)pg.home;
	if (strcmp(key, "use") == 0)
		return (WMWidget *)pg.use;
	return strcmp(key, "trim") == 0 ? (WMWidget *)pg.trim : strcmp(key, "btrfs_compress") == 0 ? (WMWidget *)pg.compress :
		strcmp(key, "encrypt") == 0 ? (WMWidget *)pg.encrypt : strcmp(key, "luks_password") == 0 ? (WMWidget *)pg.luks :
		strcmp(key, "luks_confirm") == 0 ? (WMWidget *)pg.luks_again : NULL;
}

/* --- the page --- */
static WMButton *button(WMBox *line, const char *text, WMAction *action, void *data)
{
	WMButton *b = WMCreateButton(line, WBTMomentaryPush);

	WMSetButtonText(b, tr(text));
	WMSetButtonAction(b, action, data);
	WMAddBoxWidget(line, b, False, False);
	return b;
}

static WMLabel *label(WMBox *box, WMFont *font, int wraps)
{
	WMLabel *l = WMCreateLabel(box);

	if (font)
		WMSetLabelFont(l, font);
	WMSetLabelWraps(l, wraps != 0);
	WMAddBoxWidget(box, l, False, True);
	return l;
}

static WMLabel *caption(WMBox *line, const char *text)
{
	WMLabel *l = WMCreateLabel(line);

	WMSetLabelText(l, tr(text));
	WMAddBoxWidget(line, l, False, False);
	return l;
}

static WMButton *toggle(WMBox *line, const char *text, WMAction *action, void *data)
{
	WMButton *b = WMCreateButton(line, WBTSwitch);

	WMSetButtonText(b, tr(text));
	WMSetButtonAction(b, action, data);
	WMSetViewAcceptsFocus(WMWidgetView(b), True);
	WMAddBoxWidget(line, b, False, False);
	return b;
}

static WMTextField *secret(WMBox *line, const char *value)
{
	WMTextField *t = WMCreateTextField(line);

	WMSetTextFieldText(t, value);
	WMSetTextFieldSecure(t, !pg.app->show_secrets);
	WMAddBoxWidget(line, t, True, True);
	return t;
}

void wmos_disk_build(WMOSApp *app, WMBox *box)
{
	WMBox *line;

	if (!pg.app) {
		pg.auto_disk = pg.home_disk = -1;
		/* "other" chose the disk with the most free space: now it is chosen here */
		if (wmos_is(&app->cfg, "home_layout", "other"))
			wmos_set(&app->cfg, "home_layout", "none");
	}
	pg.app = app;
	line = WMCreateRowBox(box);
	caption(line, "disk_device");
	pg.device = WMCreatePopUpButton(line);
	WMSetPopUpButtonAction(pg.device, device_chosen, NULL);
	WMSetWidgetPreferredSize(pg.device, 120, 0);
	WMAddBoxWidget(line, pg.device, True, True);
	WMAddBoxWidget(box, line, False, True);

	line = WMCreateRowBox(box);
	caption(line, "pt_preset");
	pg.preset = WMCreatePopUpButton(line);
	WMSetPopUpButtonAction(pg.preset, preset_chosen, NULL);
	WMSetWidgetPreferredSize(pg.preset, 120, 0);
	WMAddBoxWidget(line, pg.preset, True, True);
	caption(line, "home_layout");
	pg.home = WMCreatePopUpButton(line);
	WMSetPopUpButtonAction(pg.home, home_chosen, NULL);
	WMSetWidgetPreferredSize(pg.home, 120, 0);
	WMAddBoxWidget(line, pg.home, True, True);
	WMAddBoxWidget(box, line, False, True);

	line = WMCreateRowBox(box);
	pg.create = button(line, "pt_create", do_create, NULL);
	pg.remove = button(line, "pt_delete", do_remove, NULL);
	pg.wipe = button(line, "pt_wipe", do_wipe, NULL);
	pg.undo = button(line, "pt_undo", do_undo, NULL);
	pg.reset = button(line, "pt_reset", do_reset, NULL);
	WMAddBoxWidget(box, line, False, True);

	pg.bar = WMCreateDrawingArea(box);
	WMSetWidgetPreferredSize(pg.bar, 200, BAR_HEIGHT);
	WMSetViewPaintProc(WMWidgetView(pg.bar), paint_bar, NULL);
	WMCreateEventHandler(WMWidgetView(pg.bar), ButtonPressMask, bar_pressed, NULL);
	WMAddBoxWidget(box, pg.bar, False, True);

	{
		WMWidget *header = WMCreateDrawingArea(box);

		WMSetWidgetPreferredSize(header, 200, 18);
		WMSetViewPaintProc(WMWidgetView(header), paint_header, NULL);
		WMAddBoxWidget(box, header, False, True);
	}
	pg.table = WMCreateList(box);
	WMSetListUserDrawProc(pg.table, draw_row);
	WMSetListUserDrawItemHeight(pg.table, ROW);
	WMSetListAction(pg.table, row_chosen, NULL);
	WMSetWidgetPreferredSize(pg.table, 300, 3 * ROW + 8);
	WMAddBoxWidget(box, pg.table, True, True);

	line = WMCreateRowBox(box);
	pg.name = WMCreateLabel(line);
	WMSetLabelFont(pg.name, app->bold_font);
	WMSetWidgetPreferredSize(pg.name, 110, 0);
	WMAddBoxWidget(line, pg.name, False, False);
	caption(line, "pt_use");
	pg.use = WMCreatePopUpButton(line);
	WMSetPopUpButtonAction(pg.use, use_chosen, NULL);
	WMSetWidgetPreferredSize(pg.use, 170, 0);
	WMAddBoxWidget(line, pg.use, True, True);
	pg.format = WMCreatePopUpButton(line);
	WMSetPopUpButtonAction(pg.format, format_chosen, NULL);
	WMSetWidgetPreferredSize(pg.format, 190, 0);
	WMAddBoxWidget(line, pg.format, True, True);
	WMAddBoxWidget(box, line, False, True);

	line = WMCreateRowBox(box);
	caption(line, "pt_size");
	pg.size = WMCreateTextField(line);
	WMSetWidgetPreferredSize(pg.size, 90, 0);
	WMAddBoxWidget(line, pg.size, False, False);
	pg.slider = WMCreateSlider(line);
	WMSetSliderMinValue(pg.slider, 0);
	WMSetSliderMaxValue(pg.slider, STEPS);
	WMSetSliderContinuous(pg.slider, False);
	WMSetSliderAction(pg.slider, slid, NULL);
	WMSetWidgetPreferredSize(pg.slider, 120, 16);
	WMAddBoxWidget(line, pg.slider, True, True);
	WMAddBoxWidget(box, line, False, True);
	line = WMCreateRowBox(box);
	pg.trim = toggle(line, "trim", switched, "trim");
	pg.compress = toggle(line, "btrfs_compress", switched, "btrfs_compress");
	pg.encrypt = toggle(line, "encrypt_disk", switched, "encrypt");
	WMAddBoxWidget(box, line, False, True);
	line = WMCreateRowBox(box);
	pg.luks_label = caption(line, "luks_password");
	pg.luks = secret(line, wmos_get(&app->cfg, "luks_password"));
	pg.luks_again_label = caption(line, "confirm");
	pg.luks_again = secret(line, app->luks_confirm);
	pg.show_secrets = toggle(line, "show_passwords", secrets_shown, NULL);
	WMAddBoxWidget(box, line, False, True);
	pg.range = label(box, NULL, 1);
	WMSetLabelTextColor(pg.range, WMSecondaryTextColor(app->scr));
	pg.pending = label(box, NULL, 1);
	WMSetWidgetPreferredSize(pg.range, 0, 2 * WMFontHeight(WMDefaultSystemFont(app->scr)));
	WMSetWidgetPreferredSize(pg.pending, 0, 2 * WMFontHeight(WMDefaultSystemFont(app->scr)));

	disks_start(loaded, NULL);
	show();
}

static void keep_plan(WMOSApp *app)
{
	char plan[WMOS_VALUE];
	const Disk *d = disks_get(disks_root());

	const DiskPart *root = disks_with_use("/");

	disks_plan(plan, sizeof plan);
	wmos_set(&app->cfg, "partition_plan", d ? plan : "");
	wmos_set(&app->cfg, "disk_device", d ? d->path : "");
	/* what does not apply is not done: TRIM on a disk that spins */
	if (root && *root->format)
		wmos_set(&app->cfg, "filesystem", root->format);
	if (d && !d->ssd)
		wmos_set(&app->cfg, "trim", "false");
}

void wmos_disk_close(WMOSApp *app)
{
	collect(app);
	keep_plan(app);
	disks_stop();
	pg.size = NULL;
	pg.luks = pg.luks_again = NULL;
	pg.trim = NULL;
	pg.preset = pg.home = NULL;
}

const char *wmos_disk_check(WMOSApp *app)
{
	const char *why = disks_check(&app->cfg, wmos_has_uefi());

	collect(app);
	keep_plan(app);
	if (!why && !*wmos_get(&app->cfg, "partition_plan"))
		why = "pt_full";
	if (!why && wmos_on(&app->cfg, "encrypt")) {
		if (strlen(wmos_get(&app->cfg, "luks_password")) < 4)
			why = "short_password";
		else if (strcmp(wmos_get(&app->cfg, "luks_password"), app->luks_confirm))
			why = "password_mismatch";
	}
	return why ? tr(why) : NULL;
}

void wmos_disk_summary(WMOSApp *app, char *buf, size_t size)
{
	char list[640], words[700];
	size_t n;

	disks_pending(list, sizeof list);
	describe(list, words, sizeof words);
	n = (size_t)snprintf(buf, size, "%s:  %s", tr("storage"), words);
	if (n < size && wmos_on(&app->cfg, "trim"))
		n += (size_t)snprintf(buf + n, size - n, ";  %s", tr("trim"));
	if (n < size && wmos_on(&app->cfg, "btrfs_compress") && on_btrfs())
		n += (size_t)snprintf(buf + n, size - n, ";  %s", tr("btrfs_compress"));
	if (n < size && wmos_on(&app->cfg, "encrypt"))
		snprintf(buf + n, size - n, ";  %s", tr("encrypt_disk"));
}

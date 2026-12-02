/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "disks.h"
#include "job.h"
#include "sysdata.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROOT_MIN (12 * DISK_GIB)
#define COPY(to, from) snprintf(to, sizeof to, "%s", from)

typedef struct {
	Disk d[DISKS_MAX];
	int count, next_id;
} State;

static State now, first;
static State *undo[DISK_UNDO];
static int undo_count, grouping;
static DisksState state;
static Job job;
static void (*changed)(void *data);
static void *changed_data;

static long long up(long long v) { return (v + DISK_MIB - 1) / DISK_MIB * DISK_MIB; }
static long long down(long long v) { return v / DISK_MIB * DISK_MIB; }

void disk_size_text(long long b, char *buf, size_t size)
{
	if (b >= 1024 * DISK_GIB)
		snprintf(buf, size, "%.2f TiB", (double)b / (1024.0 * DISK_GIB));
	else if (b >= DISK_GIB)
		snprintf(buf, size, "%.2f GiB", (double)b / DISK_GIB);
	else
		snprintf(buf, size, "%.0f MiB", (double)b / DISK_MIB);
}

/* --- reading --- */
void disks_parse(char *text)
{
	char *line, *next, *f[13];
	int i;

	memset(&now, 0, sizeof now);
	now.next_id = 1;
	for (line = text; line && *line; line = next) {
		next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		for (i = 0; i < 13; i++) {
			f[i] = line ? line : "";
			line = line ? strchr(line, '\t') : NULL;
			if (line)
				*line++ = '\0';
		}
		if (strcmp(f[0], "disk") == 0 && now.count < DISKS_MAX) {
			Disk *d = &now.d[now.count++];

			COPY(d->path, f[1]);
			d->size = atoll(f[2]);
			COPY(d->table, f[3]);
			d->first = atoll(f[4]);
			d->end = atoll(f[5]);
			COPY(d->model, f[6]);
			COPY(d->bus, f[7]);
			COPY(d->print, f[8]);
			d->ssd = strcmp(f[9], "0") == 0;
		} else if (strcmp(f[0], "part") == 0 && now.count) {
			Disk *d = &now.d[now.count - 1];
			DiskPart *p;
			int k;

			if (d->count == DISK_PARTS || strcmp(f[2], d->path))
				continue;
			/* kept in the order they are in the disk */
			for (k = d->count; k > 0 && d->parts[k - 1].start > atoll(f[4]); k--)
				d->parts[k] = d->parts[k - 1];
			d->count++;
			p = &d->parts[k];
			memset(p, 0, sizeof *p);
			COPY(p->path, f[1]);
			p->number = atoi(f[3]);
			p->start = atoll(f[4]);
			p->size = p->old_size = atoll(f[5]);
			COPY(p->fs, f[6]);
			COPY(p->label, f[7]);
			p->used = atoll(f[8]);
			p->min = atoll(f[9]);
			COPY(p->os, f[10]);
			p->extended = strcmp(f[11], "extended") == 0;
			p->logical = strcmp(f[11], "logical") == 0;
			p->mounted = strcmp(f[12], "mounted") == 0;
		}
	}
	first = now;
	while (undo_count)
		free(undo[--undo_count]);
	state = now.count ? DisksReady : DisksFailed;
}

static void scanned(int status, char *out)
{
	(void)status;
	disks_parse(out);
	if (changed)
		changed(changed_data);
}

void disks_start(void (*fn)(void *), void *data)
{
	const char *argv[] = { "bash", wmos_script("wmos-disks.sh"), "scan", NULL };

	changed = fn;
	changed_data = data;
	if (state == DisksReady || state == DisksLoading)
		return;
	state = job_run(&job, argv, 0, scanned) == 0 ? DisksLoading : DisksFailed;
}

void disks_stop(void) { changed = NULL; }

void disks_forget(void)
{
	job_cancel(&job);
	while (undo_count)
		free(undo[--undo_count]);
	memset(&now, 0, sizeof now);
	memset(&first, 0, sizeof first);
	state = DisksNothing;
}
DisksState disks_state(void) { return state; }
int disks_count(void) { return now.count; }
const Disk *disks_get(int i) { return i >= 0 && i < now.count ? &now.d[i] : NULL; }

/* --- what is where --- */
static void add_free(const Disk *d, long long from, long long to, int logical, DiskPart *out, int *index, int max, int *n)
{
	from = up(from < d->first ? d->first : from);
	to = down(to);
	if (to - from < DISK_MIB || *n >= max)
		return;
	memset(&out[*n], 0, sizeof *out);
	out[*n].free = 1;
	out[*n].logical = logical;
	out[*n].start = from;
	out[*n].size = to - from;
	index[(*n)++] = -1;
}

int disk_segments(int disk, DiskPart *out, int *index, int max)
{
	const Disk *d = disks_get(disk);
	long long at;
	int i, n = 0;

	if (!d)
		return 0;
	if (strcmp(d->table, "none") == 0)
		return 0;
	at = d->first;
	for (i = 0; i < d->count && n < max; i++) {
		const DiskPart *p = &d->parts[i];

		/* the logical ones are inside the extended one */
		if (!p->logical) {
			if (p->start > at)
				add_free(d, at, p->start, 0, out, index, max, &n);
			if (p->start + p->size > at)
				at = p->start + p->size;
		}
		if (n < max) {
			out[n] = *p;
			index[n++] = i;
		}
	}
	add_free(d, at, d->end, 0, out, index, max, &n);
	return n;
}

int disk_can_resize(const DiskPart *p)
{
	if (p->free || p->mounted || p->extended)
		return 0;
	if (!p->number)
		return 1;
	if (*p->format)
		return 0;	/* as it is in the disk: a new file system fills it */
	if (p->min < p->old_size)
		return 1;
	return (strncmp(p->fs, "ext", 3) == 0 || strcmp(p->fs, "xfs") == 0) && p->used >= 0;
}

long long disk_room(int disk, int part)
{
	const Disk *d = disks_get(disk);
	const DiskPart *p;
	long long to;
	int i;

	if (!d || part < 0 || part >= d->count)
		return 0;
	p = &d->parts[part];
	to = d->end;
	for (i = 0; i < d->count; i++) {
		const DiskPart *o = &d->parts[i];

		if (i == part)
			continue;
		if (p->logical && o->extended && to > o->start + o->size)
			to = o->start + o->size;
		/* before a logical one there is a sector that describes it */
		if (o->start > p->start && o->start - (o->logical ? DISK_MIB : 0) < to && (p->logical || !o->logical))
			to = o->start - (p->logical && o->logical ? DISK_MIB : 0);
	}
	to = down(to - p->start);
	return to > p->size ? to : p->size;
}

/* --- changes --- */
static void keep(void)
{
	State *s;

	if (grouping > 1)
		return;
	if (grouping)
		grouping = 2;
	s = malloc(sizeof *s);
	if (!s)
		return;
	*s = now;
	if (undo_count == DISK_UNDO) {
		free(undo[0]);
		memmove(undo, undo + 1, sizeof undo[0] * (DISK_UNDO - 1));
		undo_count--;
	}
	undo[undo_count++] = s;
}

void disks_begin(void) { grouping = 1; }
void disks_end(void) { grouping = 0; }
int disks_can_undo(void) { return undo_count > 0; }

void disks_undo(void)
{
	if (!undo_count)
		return;
	now = *undo[--undo_count];
	free(undo[undo_count]);
}

void disks_reset(void)
{
	if (memcmp(&now, &first, sizeof now) == 0)
		return;
	keep();
	now = first;
}

static void take_out(Disk *d, int i)
{
	memmove(&d->parts[i], &d->parts[i + 1], sizeof d->parts[0] * (size_t)(d->count - i - 1));
	d->count--;
}

static DiskPart *part_of(int disk, int part)
{
	return disk >= 0 && disk < now.count && part >= 0 && part < now.d[disk].count ? &now.d[disk].parts[part] : NULL;
}

const char *disk_delete(int disk, int part)
{
	DiskPart *p = part_of(disk, part);
	Disk *d;
	int i, extended;

	if (!p)
		return "pt_choose";
	d = &now.d[disk];
	if (p->mounted)
		return "pt_mounted";
	if (p->logical)
		return "pt_logical";	/* it would renumber the others */
	for (i = 0; p->extended && i < d->count; i++)
		if (d->parts[i].logical && d->parts[i].mounted)
			return "pt_mounted";
	keep();
	extended = p->extended;
	if (p->number && !d->new_table)
		d->removed[d->removed_count++] = p->number;
	take_out(d, part);
	for (i = d->count - 1; extended && i >= 0; i--)
		if (d->parts[i].logical)
			take_out(d, i);
	return NULL;
}

static const char *type_for(const char *use)
{
	return strcmp(use, "efi") == 0 ? "efi" : strcmp(use, "bios") == 0 ? "bios" : strcmp(use, "swap") == 0 ? "swap" :
		strcmp(use, "/home") == 0 ? "home" : "linux";
}

static const char *fs_for(const char *use, const char *fs)
{
	return strcmp(use, "efi") == 0 ? "vfat" : strcmp(use, "swap") == 0 ? "swap" : strcmp(use, "bios") == 0 ? "" :
		strcmp(use, "/boot") == 0 ? "ext4" : *fs ? fs : "ext4";
}

static void free_use(const char *use)
{
	int i, k;

	if (*use == '/' || strcmp(use, "efi") == 0)
		for (i = 0; i < now.count; i++)
			for (k = 0; k < now.d[i].count; k++)
				if (strcmp(now.d[i].parts[k].use, use) == 0)
					now.d[i].parts[k].use[0] = '\0';
}

const char *disk_create(int disk, long long start, long long size, const char *use, const char *fs, int *part)
{
	Disk *d;
	DiskPart p;
	int i, primaries = 0;

	if (disk < 0 || disk >= now.count)
		return "pt_choose";
	d = &now.d[disk];
	start = up(start);
	size = down(size);
	if (strcmp(d->table, "none") == 0)
		return "pt_no_table";
	if (size < DISK_MIB || start < d->first || start + size > d->end)
		return "pt_no_room";
	if (d->count == DISK_PARTS)
		return "pt_full";
	for (i = 0; i < d->count; i++) {
		const DiskPart *o = &d->parts[i];

		if (!o->logical && start < o->start + o->size && o->start < start + size)
			return "pt_no_room";
		primaries += !o->logical;
	}
	if (strcmp(d->table, "dos") == 0 && primaries >= 4)
		return "pt_four";
	keep();
	free_use(use);
	memset(&p, 0, sizeof p);
	p.id = now.next_id++;
	p.start = start;
	p.size = size;
	p.used = -1;
	p.min = DISK_MIB;
	COPY(p.use, use);
	COPY(p.format, fs_for(use, fs));
	COPY(p.type, type_for(use));
	for (i = d->count; i > 0 && d->parts[i - 1].start > start; i--)
		d->parts[i] = d->parts[i - 1];
	d->parts[i] = p;
	d->count++;
	if (part)
		*part = i;
	return NULL;
}

const char *disk_resize(int disk, int part, long long size)
{
	DiskPart *p = part_of(disk, part);
	long long room;

	if (!p)
		return "pt_choose";
	if (p->mounted)
		return "pt_mounted";
	if (!disk_can_resize(p))
		return "pt_fixed";
	room = disk_room(disk, part);
	/* the size it has may not be a whole number of MiB: that one is kept as it is */
	if (size != p->old_size || !p->number)
		size = down(size);
	if (size > room)
		size = room;
	if (size < p->min)
		size = p->min;
	if (size > room || size == p->size)
		return NULL;
	keep();
	p->size = size;
	return NULL;
}

const char *disk_set_use(int disk, int part, const char *use)
{
	DiskPart *p = part_of(disk, part);
	char was[32];

	if (!p)
		return "pt_choose";
	if (p->mounted)
		return "pt_mounted";
	if (p->extended)
		return "pt_fixed";
	if (strcmp(p->use, use) == 0)
		return NULL;
	if (strcmp(use, "efi") == 0 && p->number && strcmp(p->fs, "vfat"))
		return "pt_not_efi";
	keep();
	COPY(was, use);
	free_use(was);
	COPY(p->use, was);
	if (!p->number) {
		COPY(p->type, type_for(was));
		COPY(p->format, fs_for(was, strcmp(p->format, "swap") && strcmp(p->format, "vfat") ? p->format : ""));
	} else if (strcmp(was, "efi") == 0) {
		p->format[0] = '\0';	/* other systems start from it */
	} else if (strcmp(was, "/") == 0 && (!*p->format || strcmp(p->format, "swap") == 0)) {
		COPY(p->format, "ext4");
	} else if (strcmp(was, "swap") == 0) {
		COPY(p->format, strcmp(p->fs, "swap") ? "swap" : "");
	} else if (!*was || strcmp(p->format, "swap") == 0) {
		p->format[0] = '\0';
	}
	return NULL;
}

const char *disk_set_format(int disk, int part, const char *fs)
{
	DiskPart *p = part_of(disk, part);

	if (!p)
		return "pt_choose";
	if (p->mounted)
		return "pt_mounted";
	if (p->extended || (!*fs && !p->number))
		return "pt_fixed";
	if (strcmp(p->format, fs) == 0)
		return NULL;
	if (!*fs && strcmp(p->use, "/") == 0)
		return "pt_root_format";
	if (*p->use && strcmp(p->type, "bios") == 0)
		return "pt_fixed";
	keep();
	COPY(p->format, fs);
	return NULL;
}

const char *disk_restore(int disk)
{
	if (disk < 0 || disk >= now.count)
		return "pt_choose";
	keep();
	now.d[disk] = first.d[disk];
	return NULL;
}

const char *disk_new_table(int disk)
{
	Disk *d;
	int i;

	if (disk < 0 || disk >= now.count)
		return "pt_choose";
	d = &now.d[disk];
	for (i = 0; i < first.d[disk].count; i++)
		if (first.d[disk].parts[i].mounted)
			return "pt_mounted";
	keep();
	d->count = d->removed_count = 0;
	d->new_table = 1;
	COPY(d->table, "gpt");
	d->first = DISK_MIB;
	d->end = down(d->size - 34 * 512);
	return NULL;
}

static const char *largest_free(int disk, long long *start, long long *size)
{
	DiskPart s[DISK_PARTS * 2 + 1];
	int index[DISK_PARTS * 2 + 1], n = disk_segments(disk, s, index, DISK_PARTS * 2 + 1), i;

	*size = 0;
	for (i = 0; i < n; i++)
		if (s[i].free && !s[i].logical && s[i].size > *size) {
			*start = s[i].start;
			*size = s[i].size;
		}
	return *size ? NULL : "pt_no_room";
}

/* /home in disk as it was read: all of it, or its largest free space */
static const char *make_home(int disk, const char *fs, int whole)
{
	long long start = 0, size = 0;
	const char *why;

	now.d[disk] = first.d[disk];
	why = whole ? disk_new_table(disk) : NULL;
	if (!why && (largest_free(disk, &start, &size) || size < 4 * DISK_GIB))
		why = whole ? "pt_no_space" : "pt_no_other";
	return why ? why : disk_create(disk, start, size, "/home", fs, NULL);
}

const char *disk_home(int disk, const WMOSConfig *cfg, int whole)
{
	State before = now;
	const char *why;

	if (disk < 0 || disk >= now.count)
		return "pt_choose";
	disks_begin();
	keep();
	why = make_home(disk, wmos_get(cfg, "filesystem"), whole);
	disks_end();
	if (why) {
		disks_undo();
		now = before;
	}
	return why;
}

const char *disk_auto(int disk, const WMOSConfig *cfg, int uefi, int beside)
{
	return disk_auto_home(disk, cfg, uefi, beside, -1, 0);
}

const char *disk_auto_home(int disk, const WMOSConfig *cfg, int uefi, int beside, int home_disk, int home_whole)
{
	const char *why = NULL, *fs = wmos_get(cfg, "filesystem"), *home = wmos_get(cfg, "home_layout");
	long long start = 0, room = 0, boot = atoll(wmos_get(cfg, "boot_size")) * DISK_MIB, best = 0;
	int i, k, efi = -1, bios = 0, encrypt = wmos_on(cfg, "encrypt"), percent = atoi(home), other = -1;
	long long other_start = 0, other_size = 0;
	State before = now;
	Disk *d;

	if (disk < 0 || disk >= now.count)
		return "pt_choose";
	if (boot < 256 * DISK_MIB)
		boot = 1024 * DISK_MIB;
	disks_begin();
	keep();
	/* from this disk as it is: what was made in the others is kept */
	now.d[disk] = first.d[disk];
	d = &now.d[disk];
	/* the system is in another disk already: this one is for the personal files */
	if (disks_root() >= 0) {
		why = make_home(disk, fs, !beside);
		disks_end();
		if (why) {
			disks_undo();
			now = before;
		}
		return why;
	}
	if (beside) {
		int widest = -1;

		if (strcmp(d->table, "none") == 0)
			why = "pt_no_system";
		largest_free(disk, &start, &room);
		for (i = 0; i < d->count; i++) {
			long long gain = d->parts[i].size - d->parts[i].min;

			if (disk_can_resize(&d->parts[i]) && !d->parts[i].logical && gain > best) {
				best = gain;
				widest = i;
			}
		}
		/* what is free when it is enough; else half of what the largest one can give */
		if (!why && room < ROOT_MIN + boot) {
			if (widest >= 0 && best / 2 >= ROOT_MIN + boot)
				why = disk_resize(disk, widest, up(d->parts[widest].size - best / 2));
			else if (widest >= 0 && best >= ROOT_MIN + boot)
				why = disk_resize(disk, widest, up(d->parts[widest].size - ROOT_MIN - boot - DISK_MIB));
			else
				why = "pt_no_space";
		}
		for (i = 0; i < d->count; i++) {
			if (strcmp(d->parts[i].fs, "vfat") == 0 &&
			    (strcmp(d->parts[i].os, "EFI") == 0 || strcmp(d->parts[i].os, "Windows EFI") == 0))
				efi = i;
			bios |= strcmp(d->parts[i].os, "BIOS boot") == 0;
		}
	} else {
		why = disk_new_table(disk);
	}
	if (!why)
		why = largest_free(disk, &start, &room);
	if (!why && room < ROOT_MIN)
		why = "pt_no_space";
	if (!why && uefi && efi >= 0 && !d->parts[efi].mounted)
		why = disk_set_use(disk, efi, "efi");
	else if (!why && uefi) {
		why = disk_create(disk, start, boot, "efi", "", NULL);
		start += boot;
		room -= boot;
	} else if (!why && !bios && strcmp(d->table, "gpt") == 0) {
		why = disk_create(disk, start, DISK_MIB, "bios", "", NULL);
		start += DISK_MIB;
		room -= DISK_MIB;
	}
	/* a boot loader reads no encrypted partition; a new EFI one holds the kernels */
	if (!why && encrypt && (!uefi || efi >= 0)) {
		why = disk_create(disk, start, boot, "/boot", "ext4", NULL);
		start += boot;
		room -= boot;
	}
	if (!why && strcmp(home, "other") == 0 && home_disk >= 0) {
		/* the disk chosen for it: all of it, or its free space */
		why = home_disk == disk || home_disk >= now.count ? "pt_no_other" : make_home(home_disk, fs, home_whole);
	} else if (!why && strcmp(home, "other") == 0) {
		/* the free space each other disk has as it is (a /home made before is made again) */
		for (k = 0; k < now.count; k++) {
			Disk kept = now.d[k];
			long long s, z;

			if (k == disk)
				continue;
			now.d[k] = first.d[k];
			if (!largest_free(k, &s, &z) && z > other_size) {
				other = k;
				other_start = s;
				other_size = z;
			}
			now.d[k] = kept;
		}
		if (other < 0 || other_size < 4 * DISK_GIB) {
			why = "pt_no_other";
		} else {
			now.d[other] = first.d[other];
			why = disk_create(other, other_start, other_size, "/home", fs, NULL);
		}
	} else if (!why && percent > 0) {
		long long part = down(room / 100 * percent);

		if (room - part < ROOT_MIN)
			why = "pt_no_space";
		else
			why = disk_create(disk, start + room - part, part, "/home", fs, NULL);
		room -= part;
	}
	if (!why)
		why = disk_create(disk, start, room, "/", fs, NULL);
	disks_end();
	if (why) {
		disks_undo();
		now = before;
	}
	return why;
}

/* --- the plan --- */
int disks_root(void)
{
	int i, k;

	for (i = 0; i < now.count; i++)
		for (k = 0; k < now.d[i].count; k++)
			if (strcmp(now.d[i].parts[k].use, "/") == 0)
				return i;
	return -1;
}

const DiskPart *disks_with_use(const char *use)
{
	int i, k;

	for (i = 0; i < now.count; i++)
		for (k = 0; k < now.d[i].count; k++)
			if (strcmp(now.d[i].parts[k].use, use) == 0)
				return &now.d[i].parts[k];
	return NULL;
}

static int touched(const Disk *d)
{
	int k, yes = d->new_table || d->removed_count;

	for (k = 0; k < d->count; k++)
		yes |= !d->parts[k].number || d->parts[k].size != d->parts[k].old_size || *d->parts[k].use || *d->parts[k].format;
	return yes;
}

int disks_pending(char *buf, size_t size)
{
	size_t n = 0;
	int i, k, count = 0;

	if (size)
		buf[0] = '\0';
#define SAY(...) do { count++; if (n < size) n += (size_t)snprintf(buf + n, size - n, __VA_ARGS__); } while (0)
	for (i = 0; i < now.count; i++) {
		const Disk *d = &now.d[i];

		if (d->new_table)
			SAY("! %s\n", d->path);
		for (k = 0; k < d->removed_count; k++)
			SAY("- %s (%d)\n", d->path, d->removed[k]);
		for (k = 0; k < d->count; k++) {
			const DiskPart *p = &d->parts[k];
			char t[32], o[32];

			disk_size_text(p->size, t, sizeof t);
			disk_size_text(p->old_size, o, sizeof o);
			if (!p->number)
				SAY("+ %s  %s  %s  %s\n", d->path, t, p->format, p->use);
			else if (p->size != p->old_size)
				SAY("~ %s  %s -> %s\n", p->path, o, t);
			if (p->number && *p->format)
				SAY("* %s  %s  %s\n", p->path, p->format, p->use);
		}
	}
	return count;
#undef SAY
}

const char *disks_check(const WMOSConfig *cfg, int uefi)
{
	const DiskPart *root = disks_with_use("/"), *efi = disks_with_use("efi");
	const Disk *d;
	int i, bios = 0;

	if (state != DisksReady)
		return "pt_loading";
	if (!root)
		return "pt_need_root";
	if (root->size < 8 * DISK_GIB)
		return "pt_small_root";
	if (strcmp(root->format, "ext4") && strcmp(root->format, "btrfs") && strcmp(root->format, "xfs") && strcmp(root->format, "f2fs"))
		return "pt_root_format";
	if (disks_with_use("/home") && disks_with_use("/home")->number && !*disks_with_use("/home")->format &&
	    strcmp(disks_with_use("/home")->fs, "ext4") && strcmp(disks_with_use("/home")->fs, "btrfs") &&
	    strcmp(disks_with_use("/home")->fs, "xfs") && strcmp(disks_with_use("/home")->fs, "f2fs"))
		return "pt_home_fs";
	if (uefi) {
		if (!efi)
			return "pt_need_efi";
		if (strcmp(wmos_get(cfg, "bootloader"), "systemd-boot") == 0 && (efi->number || disks_with_use("/boot")))
			return "pt_systemd_boot";
	} else {
		d = disks_get(disks_root());
		for (i = 0; i < d->count; i++)
			bios |= strcmp(d->parts[i].type, "bios") == 0 || strcmp(d->parts[i].os, "BIOS boot") == 0;
		if (strcmp(d->table, "gpt") == 0 && !bios && wmos_is(cfg, "boot_disk", "same"))
			return "pt_need_bios";
	}
	if (wmos_on(cfg, "encrypt") && !disks_with_use("/boot") && !(uefi && efi && !efi->number))
		return "pt_need_boot";
	return NULL;
}

void disks_plan(char *buf, size_t size)
{
	size_t n = 0;
	int i, k;

	buf[0] = '\0';
#define ADD(...) do { if (n < size) n += (size_t)snprintf(buf + n, size - n, __VA_ARGS__); } while (0)
	for (i = 0; i < now.count; i++) {
		const Disk *d = &now.d[i];

		if (!touched(d))
			continue;
		ADD("disk %s %s;", d->path, d->print);
		if (d->new_table)
			ADD("table %s %s;", d->path, d->table);
		for (k = 0; k < d->removed_count; k++)
			ADD("delete %s %d;", d->path, d->removed[k]);
		for (k = 0; k < d->count; k++) {
			const DiskPart *p = &d->parts[k];

			if (!p->number)
				ADD("create %s %d %lld %lld %s;", d->path, p->id, p->start, p->size, p->type);
			else if (p->size != p->old_size)
				ADD("resize %s %d %s %lld;", d->path, p->number, p->fs, p->size);
		}
	}
	for (i = 0; i < now.count; i++)
		for (k = 0; k < now.d[i].count; k++) {
			const DiskPart *p = &now.d[i].parts[k];
			const char *use = strcmp(p->use, "efi") == 0 ? "/efi" : *p->use ? p->use : "none";

			if (strcmp(p->type, "bios") == 0 || (!*p->use && !*p->format))
				continue;
			if (p->number)
				ADD("use %s %s %s;", p->path, use, *p->format ? p->format : "keep");
			else if (*p->format)
				ADD("use @%d %s %s;", p->id, use, p->format);
		}
	if (n >= size)
		buf[0] = '\0';
#undef ADD
}

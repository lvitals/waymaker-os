/* The model of the disks: what it lets be done, and the plan it makes.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "../installer/src/disks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static WMOSConfig cfg;
static char plan[4096];

static void check(int ok, const char *what)
{
	if (!ok)
		printf("FAIL: %s\n", what);
	failures += !ok;
}

static void says(const char *got, const char *want, const char *what)
{
	if (strcmp(got ? got : "", want))
		printf("FAIL: %s: %s instead of %s\n", what, got ? got : "ok", want);
	failures += strcmp(got ? got : "", want) != 0;
}

static void has(const char *text, const char *what)
{
	disks_plan(plan, sizeof plan);
	if (!strstr(plan, text))
		printf("FAIL: %s: no [%s] in %s\n", what, text, plan);
	failures += !strstr(plan, text);
}

static void load(void)
{
	static char text[8192];
	FILE *fp = fopen("../tests/data/disks.tsv", "r");
	size_t n = fp ? fread(text, 1, sizeof text - 1, fp) : 0;

	if (fp)
		fclose(fp);
	text[n] = '\0';
	disks_parse(text);
}

/* nothing over anything else, nothing outside, nothing smaller than it can be */
static void sane(const char *what)
{
	int i, k, o;

	for (i = 0; i < disks_count(); i++) {
		const Disk *d = disks_get(i);

		for (k = 0; k < d->count; k++) {
			const DiskPart *p = &d->parts[k];

			check(p->size > 0 && p->start >= DISK_MIB, what);
			if (!p->number || p->size > p->old_size)
				check(p->start + p->size <= d->end, what);
			if (p->number && p->size < p->old_size)
				check(p->size >= p->min, what);
			for (o = k + 1; o < d->count; o++)
				if (p->logical == d->parts[o].logical)
					check(p->start + p->size <= d->parts[o].start, what);
		}
	}
}

static int find(int disk, const char *use)
{
	int k;

	for (k = 0; k < disks_get(disk)->count; k++)
		if (strcmp(disks_get(disk)->parts[k].use, use) == 0)
			return k;
	return -1;
}

int main(void)
{
	DiskPart seg[100];
	int index[100], n, k, part, before;
	unsigned seed;

	wmos_config_init(&cfg);
	load();
	check(disks_count() == 4 && disks_get(0)->count == 4 && disks_get(3)->count == 4, "read");
	says(disks_check(&cfg, 1), "pt_need_root", "nothing chosen");
	disks_plan(plan, sizeof plan);
	check(!*plan && disks_pending(NULL, 0) == 0, "nothing is done by itself");

	/* beside Windows, by UEFI: it is shrunk, its EFI partition kept */
	says(disk_auto(0, &cfg, 1, 1), "", "beside");
	sane("beside");
	has("resize /dev/sda 3 ntfs ", "beside");
	has("use /dev/sda1 /efi keep;", "beside");
	has("/ ext4;", "beside");
	disks_plan(plan, sizeof plan);
	check(!strstr(plan, "delete") && !strstr(plan, "table") && !strstr(plan, "sdb"), "beside deletes nothing");
	says(disks_check(&cfg, 1), "", "beside is enough");
	check(disks_get(0)->parts[2].size >= 118111600640LL, "Windows keeps what it needs");
	disks_undo();
	check(disks_pending(NULL, 0) == 0 && !disks_can_undo(), "undone at once");

	/* the whole disk, BIOS and UEFI, /home apart, encrypted */
	says(disk_auto(2, &cfg, 1, 0), "", "whole");
	sane("whole");
	has("table /dev/sdc gpt;create /dev/sdc ", "whole");
	says(disks_check(&cfg, 1), "", "whole");
	disks_reset();
	wmos_set(&cfg, "home_layout", "50");
	wmos_set(&cfg, "encrypt", "true");
	says(disk_auto(2, &cfg, 0, 0), "", "whole, BIOS");
	sane("whole, BIOS");
	has(" bios;", "whole, BIOS");
	has("/home ext4;", "whole, BIOS");
	has("/boot ext4;", "whole, BIOS");
	says(disks_check(&cfg, 0), "", "whole, BIOS");
	disks_reset();
	/* /home on another disk, on its free space only */
	wmos_set(&cfg, "encrypt", "false");
	wmos_set(&cfg, "home_layout", "other");
	says(disk_auto(0, &cfg, 1, 1), "", "home apart");
	sane("home apart");
	has("create /dev/sdb ", "home apart");
	disks_plan(plan, sizeof plan);
	check(!strstr(plan, "table") && !strstr(plan, "delete"), "home apart deletes nothing");
	wmos_set(&cfg, "home_layout", "none");
	disks_reset();

	/* two disks: the system in all of one; the other, all of it, for /home: the first one is kept */
	says(disk_auto(2, &cfg, 1, 0), "", "whole, the system");
	says(disk_auto(3, &cfg, 1, 0), "", "whole, the other disk");
	sane("two disks");
	has("table /dev/sdc gpt;", "the first disk is kept");
	has("table /dev/sdd gpt;", "the second disk");
	check(disks_root() == 2 && find(3, "/home") >= 0 && find(2, "/home") < 0, "the system in one, /home in the other");
	says(disks_check(&cfg, 1), "", "two disks");
	disks_undo();
	check(disks_root() == 2 && find(3, "/home") < 0, "undone: the first disk as it was made");
	/* /home in a disk chosen for it: all of it, then the system made again keeps it there */
	disks_reset();
	says(disk_auto(2, &cfg, 1, 0), "", "the system");
	says(disk_home(3, &cfg, 1), "", "/home in all of another disk");
	check(disks_root() == 2 && find(3, "/home") >= 0, "the system in one, /home in the one chosen");
	wmos_set(&cfg, "home_layout", "other");
	says(disk_auto_home(2, &cfg, 1, 0, 3, 1), "", "the system again, /home kept apart");
	sane("/home in a disk chosen");
	check(disks_root() == 2 && find(3, "/home") >= 0 && find(2, "/home") < 0, "still in the disk chosen");
	says(disk_auto_home(2, &cfg, 1, 0, 2, 1), "pt_no_other", "/home not in the system's own disk");
	says(disk_home(1, &cfg, 1), "pt_mounted", "/home does not erase a disk in use");
	says(disk_restore(3), "", "the other disk as it was");
	check(find(3, "/home") < 0 && disks_root() == 2, "its /home gone, the system kept");
	wmos_set(&cfg, "home_layout", "none");
	disks_reset();
	says(disk_auto(2, &cfg, 1, 0), "", "the system once more");

	/* made again by hand, beside the system in the other disk */
	says(disk_new_table(3), "", "the second disk wiped");
	check(disks_root() == 2, "wiping another disk keeps the system");
	disks_reset();

	/* what cannot be done */
	says(disk_auto(3, &cfg, 0, 1), "", "free space of an MBR disk");
	sane("MBR");
	disks_reset();
	says(disk_auto(2, &cfg, 1, 1), "pt_no_system", "beside nothing");
	check(disks_pending(NULL, 0) == 0, "a failure changes nothing");
	says(disk_auto(1, &cfg, 1, 0), "pt_mounted", "a disk in use is not erased");
	says(disk_new_table(1), "pt_mounted", "a disk in use has no new table");
	says(disk_delete(1, 1), "pt_mounted", "what is in use is not deleted");
	says(disk_resize(1, 1, DISK_GIB), "pt_mounted", "nor resized");
	says(disk_set_use(1, 1, "/"), "pt_mounted", "nor used");
	says(disk_resize(0, 1, DISK_MIB), "pt_fixed", "the reserved one stays");
	says(disk_resize(3, 0, DISK_GIB), "pt_fixed", "a hibernated Windows stays");
	says(disk_delete(3, 2), "pt_logical", "logical");
	says(disk_set_use(0, 2, "efi"), "pt_not_efi", "NTFS is no EFI");
	says(disk_set_format(0, 2, ""), "", "kept as it is");
	says(disk_resize(0, 2, 1), "", "too small");
	check(disks_get(0)->parts[2].size == 118111600640LL, "held at the least");
	says(disk_resize(0, 2, 900 * DISK_GIB), "", "too large");
	check(disks_get(0)->parts[2].size <= 511302434816LL, "held at the next one");
	disks_reset();
	check(disk_room(3, 2) <= 64428703744LL - 53690236928LL, "a logical one stops at the next");
	check(disk_room(3, 3) <= 53688139776LL + 32212254720LL - 64428703744LL, "and at the end of the extended one");

	/* by hand: shrink, make, /home of another disk kept, undo */
	disks_reset();
	says(disk_resize(0, 2, 200 * DISK_GIB), "", "shrink");
	n = disk_segments(0, seg, index, 100);
	for (k = 0; k < n && !seg[k].free; k++)
		;
	says(disk_create(0, seg[k].start, seg[k].size, "/", "btrfs", &part), "", "new");
	says(disk_set_use(1, 0, "/home"), "", "/home kept");
	says(disk_set_use(0, 0, "efi"), "", "EFI kept");
	sane("by hand");
	has("use /dev/sdb1 /home keep;", "by hand");
	has("/ btrfs;", "by hand");
	says(disks_check(&cfg, 1), "", "by hand");
	says(disk_set_format(0, find(0, "/"), ""), "pt_fixed", "a new one is formatted");
	wmos_set(&cfg, "bootloader", "systemd-boot");
	says(disks_check(&cfg, 1), "pt_systemd_boot", "systemd-boot");
	wmos_set(&cfg, "bootloader", "grub");
	wmos_set(&cfg, "encrypt", "true");
	says(disks_check(&cfg, 1), "pt_need_boot", "encrypted");
	wmos_set(&cfg, "encrypt", "false");
	says(disk_set_use(1, 0, "/"), "", "only one /");
	check(find(0, "/") < 0 && strcmp(disks_get(1)->parts[0].format, "ext4") == 0, "only one /, formatted");
	says(disk_set_format(1, 0, ""), "pt_root_format", "/ is formatted");
	disks_undo();
	check(find(0, "/") >= 0, "undo");
	before = disks_pending(NULL, 0);
	says(disk_delete(0, 4), "", "delete");
	has("delete /dev/sda 4;", "delete");
	disks_undo();
	check(disks_pending(NULL, 0) == before, "undo of delete");
	says(disk_delete(3, 1), "", "the extended one takes the logical ones");
	check(disks_get(3)->count == 1, "the extended one takes the logical ones");

	/* anything in any order never breaks a rule */
	for (seed = 1; seed <= 3000; seed++) {
		srand(seed);
		load();
		for (k = 0; k < 60; k++) {
			int d = rand() % 4, p = rand() % 6;
			static const char *const u[] = { "", "/", "/home", "/boot", "efi", "swap", "/data" };
			static const char *const f[] = { "", "ext4", "btrfs", "vfat", "swap", "ntfs" };

			switch (rand() % 9) {
			case 0: disk_delete(d, p); break;
			case 1: case 2:
				n = disk_segments(d, seg, index, 100);
				if (n) {
					int s = rand() % n;

					disk_create(d, seg[s].start, seg[s].size / (1 + rand() % 3), u[rand() % 7], "ext4", NULL);
				}
				break;
			case 3: case 4: disk_resize(d, p, (long long)(rand() % 600) * DISK_GIB + rand()); break;
			case 5: disk_set_use(d, p, u[rand() % 7]); break;
			case 6: disk_set_format(d, p, f[rand() % 6]); break;
			case 7: if (rand() % 4 == 0) disk_auto(d, &cfg, rand() % 2, rand() % 2); break;
			case 8: disks_undo(); break;
			}
			sane("anything");
			check(disks_get(1)->parts[0].start == DISK_MIB || disks_get(1)->count, "anything");
			for (p = 0; p < disks_get(1)->count && !disks_get(1)->parts[p].mounted; p++)
				;
			check(p < disks_get(1)->count && disks_get(1)->parts[p].size == 53687091200LL &&
			      !*disks_get(1)->parts[p].use && !*disks_get(1)->parts[p].format, "what is in use is never touched");
		}
		disks_plan(plan, sizeof plan);
		if (failures) {
			printf("seed %u\n", seed);
			break;
		}
	}
	disks_forget();
	check(disks_count() == 0 && !disks_can_undo() && disks_state() == DisksNothing, "forgotten");
	says(disks_check(&cfg, 1), "pt_loading", "what was forgotten is not installed on");
	return failures != 0;
}

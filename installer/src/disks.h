/* The disks as they are and as they will be: nothing is written here, a plan is made. No widgets.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_DISKS_H
#define WMOS_DISKS_H

#include "config.h"

#include <stddef.h>

enum { DISKS_MAX = 16, DISK_PARTS = 40, DISK_UNDO = 40 };
#define DISK_MIB 1048576LL
#define DISK_GIB (1024 * DISK_MIB)

typedef struct {
	int number;	/* 0: a new one, or free space */
	int id;	/* of a new one */
	int free;	/* not allocated: only in what disk_segments gives */
	int mounted, logical, extended;
	long long start, size, old_size, used, min;	/* bytes; used -1: not known */
	char path[64], fs[16], label[64], os[64];
	char use[32];	/* mount point, "swap", "" none */
	char format[16];	/* "" as it is */
	char type[8];	/* linux efi bios swap home */
} DiskPart;

typedef struct {
	char path[64], table[8], model[64], bus[16], print[24];
	long long size, first, end;
	int new_table;
	int ssd;	/* it does not spin: TRIM is for it */
	int removed[DISK_PARTS], removed_count;	/* numbers to delete */
	DiskPart parts[DISK_PARTS];
	int count;
} Disk;

typedef enum { DisksNothing, DisksLoading, DisksReady, DisksFailed } DisksState;

/* reads them in the background, once; changed is called when they are there */
void disks_start(void (*changed)(void *data), void *data);
void disks_stop(void);
/* they were written to: what is known of them is worth nothing */
void disks_forget(void);
DisksState disks_state(void);
void disks_parse(char *text);
int disks_count(void);
const Disk *disks_get(int disk);
/* what is in a disk, in order, with the free space: indexes of parts, -1 and a free part in out */
int disk_segments(int disk, DiskPart *out, int *index, int max);
/* the most a partition can take, from its start */
long long disk_room(int disk, int part);
int disk_can_resize(const DiskPart *p);

/* changes: NULL, or the key of a text that says why not. Each one can be undone. */
const char *disk_delete(int disk, int part);
const char *disk_create(int disk, long long start, long long size, const char *use, const char *fs, int *part);
const char *disk_resize(int disk, int part, long long size);
const char *disk_set_use(int disk, int part, const char *use);
const char *disk_set_format(int disk, int part, const char *fs);
const char *disk_new_table(int disk);
/* /home in that disk: all of it, or its free space */
const char *disk_home(int disk, const WMOSConfig *cfg, int whole);
/* the disk as it was read: what was asked of it is forgotten */
const char *disk_restore(int disk);
/* all of the disk, or beside what it has (a partition is shrunk when there is no free space) */
const char *disk_auto(int disk, const WMOSConfig *cfg, int uefi, int beside);
/* the same, with home_layout "other": /home on home_disk (-1: the one with the most free space),
 * on all of it (home_whole) or on its free space */
const char *disk_auto_home(int disk, const WMOSConfig *cfg, int uefi, int beside, int home_disk, int home_whole);
/* changes that count as one, as dragging does */
void disks_begin(void);
void disks_end(void);
int disks_can_undo(void);
void disks_undo(void);
void disks_reset(void);

/* how many things will be done, and what they are (one a line) */
int disks_pending(char *buf, size_t size);
/* NULL when it can be installed so */
const char *disks_check(const WMOSConfig *cfg, int uefi);
void disks_plan(char *buf, size_t size);
/* the disk of "/", -1 none */
int disks_root(void);
/* the partition for that use ("/", "/home"...), NULL none */
const DiskPart *disks_with_use(const char *use);
void disk_size_text(long long bytes, char *buf, size_t size);

#endif

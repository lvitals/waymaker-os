/* What can be installed besides the system, and what was chosen. No widgets here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_SOFTWARE_H
#define WMOS_SOFTWARE_H

#include "config.h"

typedef enum { SoftwareApp, SoftwarePackage, SoftwareGroup } SoftwareKind;

typedef struct {
	SoftwareKind kind;
	const char *package, *name, *summary, *icon, *categories;
	int added;
} SoftwareItem;

typedef enum { SoftwareNothing, SoftwareLoading, SoftwareReady, SoftwareFailed } SoftwareState;

typedef struct {
	SoftwareState state;
	SoftwareItem *items;
	int count;
	int added[256];	/* in the order they were added */
	int added_count;
	/* of everything that comes with them; -1: not known (yet) */
	int total;
	double bytes;
	int counting;
	char problem[256];	/* why they cannot be installed */
} Software;

const Software *software(void);
/* reads the list unless it is there already in that language; changed is called at each step */
void software_start(const WMOSConfig *cfg, void (*changed)(void *data), void *data);
void software_stop(void);
/* fills found with the items that fit, the best first; returns how many fit in all */
int software_search(const char *text, const char *categories, int *found, int max, int *count);
/* kept in the configuration ("packages"); 0 when there is no room for it */
int software_add(WMOSConfig *cfg, int item);
void software_remove(WMOSConfig *cfg, int item);

#endif

/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "faces.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Waymaker's own, those WPrefs offers (its package has them); the second one: its sources, fetched
 * by the build, for the tests */
static const char *const dirs[] = { "/usr/share/WPrefs/faces", "vendor/waymaker/apps/WPrefs/faces", NULL };

static int by_value(const void *a, const void *b)
{
	return strcmp(((const WMOSOption *)a)->value, ((const WMOSOption *)b)->value);
}

void faces_list(WMOSOptions *o)
{
	int i;

	for (i = 0; dirs[i] && !o->count; i++) {
		DIR *d = opendir(dirs[i]);
		struct dirent *e;

		while (d && (e = readdir(d)) != NULL) {
			size_t n = strlen(e->d_name);
			char name[64];

			if (n < 5 || n >= sizeof name || strcmp(e->d_name + n - 4, ".svg"))
				continue;
			snprintf(name, sizeof name, "%.*s", (int)(n - 4), e->d_name);
			wmos_options_add(o, name, name);
		}
		if (d)
			closedir(d);
	}
	if (o->count)
		qsort(o->items, (size_t)o->count, sizeof o->items[0], by_value);
}

RImage *face_image(const char *name, int size)
{
	char path[256];
	RImage *image = NULL;
	int i;

	/* a name, not a path */
	if (!*name || strspn(name, "abcdefghijklmnopqrstuvwxyz") != strlen(name))
		return NULL;
	for (i = 0; dirs[i] && !image; i++) {
		snprintf(path, sizeof path, "%s/%s.svg", dirs[i], name);
		image = RLoadSVG(path, size, size);
	}
	return image;
}

int face_save(const char *name, const char *file)
{
	RImage *image = face_image(name, FACE_SIZE);
	int ok = image && RSaveImage(image, file, "PNG");

	if (image)
		RReleaseImage(image);
	return ok;
}

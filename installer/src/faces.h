/* The pictures of people: Waymaker's, as WPrefs › Users offers them.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_FACES_H
#define WMOS_FACES_H

#include "sysdata.h"

#include <WINGs/WINGs.h>

enum { FACE_SIZE = 96 };	/* as login screens keep them */

/* their names, sorted */
void faces_list(WMOSOptions *o);
/* drawn at a size; NULL when there is no such picture */
RImage *face_image(const char *name, int size);
/* a PNG of one; 0 when it cannot be made */
int face_save(const char *name, const char *file);

#endif

/* The graphics cards of the computer and the packages they need. No widgets here.
 * WMOS_PCI_DIR, WMOS_PCI_IDS and WMOS_ARCH replace what is read from the computer (tests).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_GFX_H
#define WMOS_GFX_H

#include <stddef.h>

enum { GFX_CARDS = 8 };

typedef struct {
	char vendor[8], device[8];	/* hex, as in pci.ids: "8086", "5916" */
	char driver[32];	/* of the kernel; "-" none */
	char name[64];	/* "Intel HD Graphics 620" */
} GfxCard;

typedef struct {
	char value[16];	/* auto all intel amd nouveau nvidia vm */
	char cards[256];	/* auto: the names of the cards, " + " between */
} GfxOption;

/* the display controllers there are; returns how many */
int gfx_detect(GfxCard *cards, int max);
/* the choices that work with those cards; returns how many */
int gfx_options(const GfxCard *cards, int n, GfxOption *out, int max);
/* the packages of a choice, one space between, each once: 0; -1 and why in problem when it cannot be */
int gfx_packages(const GfxCard *cards, int n, const char *choice, const char *kernel, char *out, size_t size,
		 const char **problem);
/* the packages are for Arch Linux 32 */
int gfx_i686(void);

#endif

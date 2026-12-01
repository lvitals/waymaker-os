/* The name of the computer: what is valid, and one to begin with. No widgets here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_HOSTNAME_H
#define WMOS_HOSTNAME_H

#include <stddef.h>

/* letters, digits and '-' inside, 63 at most (RFC 1123), in lower case */
int hostname_valid(const char *name);
/* "ideapad-<serial number>" from what the firmware tells in dir (hostname_dmi):
 * the model without it, "waymaker" when the firmware knows neither */
void hostname_suggest(const char *dir, char *buf, size_t size);

extern const char hostname_dmi[];

#endif

/* Can the repositories of the packages be reached? The first mirrors of the list are asked for
 * their core database. WMOS_MIRRORLIST_FILE replaces /etc/pacman.d/mirrorlist (tests).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_ONLINE_H
#define WMOS_ONLINE_H

enum { ONLINE_TRIES = 4, ONLINE_URL = 512 };

/* the database of core in the first mirrors; returns how many */
int online_urls(char urls[][ONLINE_URL], int max);
/* curl, asking for url: argv has room for ONLINE_ARGS */
enum { ONLINE_ARGS = 11 };
void online_argv(const char *url, const char **argv);
/* 1 when one of them answers; waits for it */
int online_check(void);

#endif

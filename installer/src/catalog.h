/* What can be installed, as the page of the programs lists it: the packages pacman has, named
 * and drawn by the AppStream catalog where it knows them. No widgets here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_CATALOG_H
#define WMOS_CATALOG_H

/*
 * search: what "pacman -Ss" printed; groups: what "pacman -Sg" printed (both are changed);
 * catalog: the AppStream directory (xml/ *.xml.gz, icons/); language: "pt_BR".
 * Returns "kind<TAB>package<TAB>name<TAB>summary<TAB>icon<TAB>categories" lines, to be freed;
 * kind: app (a program with a name and an icon), package, group. NULL: nothing was found.
 */
char *catalog_list(char *search, char *groups, const char *catalog, const char *language);

#endif

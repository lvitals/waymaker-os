/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "i18n.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WMOS_LOCALE_DIR
#define WMOS_LOCALE_DIR "locales"
#endif

#define MAX_KEYS 512
#define KEY_LEN  96
#define VAL_LEN  256

static char g_lang[32] = "en";
static char g_keys[MAX_KEYS][KEY_LEN];
static char g_vals[MAX_KEYS][VAL_LEN];
static int  g_count;

static void clear_catalog(void)
{
	g_count = 0;
	memset(g_keys, 0, sizeof g_keys);
	memset(g_vals, 0, sizeof g_vals);
}

static int load_file(const char *path)
{
	FILE *fp;
	char line[512];
	int i;

	fp = fopen(path, "r");
	if (!fp)
		return -1;

	while (fgets(line, sizeof line, fp)) {
		char *eq, *nl;
		if (line[0] == '#' || line[0] == '\n' || line[0] == '\0')
			continue;
		eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = '\0';
		eq++;
		nl = strchr(eq, '\n');
		if (nl)
			*nl = '\0';
		for (i = 0; i < g_count && strcmp(g_keys[i], line) != 0; i++)
			;
		if (i == MAX_KEYS)
			break;
		snprintf(g_keys[i], KEY_LEN, "%.*s", KEY_LEN - 1, line);
		snprintf(g_vals[i], VAL_LEN, "%.*s", VAL_LEN - 1, eq);
		if (i == g_count)
			g_count++;
	}
	fclose(fp);
	return 0;
}

int wmos_i18n_set_language(const char *lang)
{
	char path[512];
	const char *dirs[] = {
		WMOS_LOCALE_DIR,
		"/usr/share/waymaker-os/locales",
		"installer/locales",
		"locales",
		NULL
	};
	int i;

	if (!lang || !lang[0])
		lang = "en";
	snprintf(g_lang, sizeof g_lang, "%s", lang);

	/* English under it: what a catalog does not translate yet */
	clear_catalog();
	for (i = 0; dirs[i]; i++) {
		snprintf(path, sizeof path, "%s/en.txt", dirs[i]);
		if (load_file(path) != 0)
			continue;
		if (strcmp(lang, "en") == 0)
			return 0;
		snprintf(path, sizeof path, "%s/%s.txt", dirs[i], lang);
		return load_file(path);
	}
	return -1;
}

const char *wmos_i18n_tr(const char *key)
{
	int i;
	for (i = 0; i < g_count; i++) {
		if (strcmp(g_keys[i], key) == 0)
			return g_vals[i];
	}
	return key;
}

void wmos_i18n_list_languages(void)
{
	const char *dirs[] = {
		WMOS_LOCALE_DIR,
		"/usr/share/waymaker-os/locales",
		"installer/locales",
		"locales",
		NULL
	};
	int i;

	for (i = 0; dirs[i]; i++) {
		DIR *d = opendir(dirs[i]);
		struct dirent *ent;
		if (!d)
			continue;
		while ((ent = readdir(d)) != NULL) {
			size_t n = strlen(ent->d_name);
			if (n > 4 && strcmp(ent->d_name + n - 4, ".txt") == 0) {
				char lang[64];
				snprintf(lang, sizeof lang, "%.*s", (int)(n - 4), ent->d_name);
				puts(lang);
			}
		}
		closedir(d);
		return;
	}
}

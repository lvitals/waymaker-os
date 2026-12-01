/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "software.h"
#include "job.h"
#include "sysdata.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static Software sw;
static Job loading, resolving;
static char *text;	/* what the items point into */
static char language[32];
static int multilib, again;
static const WMOSConfig *config;
static void (*changed)(void *data);
static void *changed_data;

const Software *software(void) { return &sw; }

static void tell(void)
{
	if (changed)
		changed(changed_data);
}

/* --- the total, with what they depend on --- */
static void resolve(void);

static void resolved(int status, char *out)
{
	sw.counting = 0;
	sw.problem[0] = '\0';
	sw.total = -1;
	if (status != 0) {
		out[strcspn(out, "\n")] = '\0';
		snprintf(sw.problem, sizeof sw.problem, "%s", *out ? out : "pacman");
	} else if (sscanf(out, "%d %lf", &sw.total, &sw.bytes) != 2) {
		sw.total = -1;
	}
	if (again)
		resolve();	/* something was added meanwhile */
	tell();
}

static void resolve(void)
{
	const char *argv[COUNT(sw.added) + 4];
	int i, n = 0;

	again = 0;
	if (resolving.pid) {
		again = 1;
		return;
	}
	sw.problem[0] = '\0';
	if (!sw.added_count) {
		sw.total = 0;
		sw.bytes = 0;
		return;
	}
	argv[n++] = "bash";
	argv[n++] = wmos_script("wmos-packages.sh");
	argv[n++] = "resolve";
	for (i = 0; i < sw.added_count; i++)
		argv[n++] = sw.items[sw.added[i]].package;
	argv[n] = NULL;
	sw.counting = job_run(&resolving, argv, 1, resolved) == 0;
}

/* --- the list --- */
static int by_name(const void *a, const void *b)
{
	const SoftwareItem *x = a, *y = b;
	const char *p = x->name, *q = y->name;

	if (x->kind != y->kind)
		return (int)x->kind - (int)y->kind;
	while (*p && tolower((unsigned char)*p) == tolower((unsigned char)*q))
		p++, q++;
	return tolower((unsigned char)*p) - tolower((unsigned char)*q);
}

static void parse(char *out)
{
	char *line, *next, *f[6];
	int room = 0, i;

	for (line = out; line && *line; line = next) {
		SoftwareItem *item;

		next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		for (i = 0; i < 6; i++) {
			f[i] = line ? line : "";
			line = line ? strchr(line, '\t') : NULL;
			if (line)
				*line++ = '\0';
		}
		if (!*f[1] || strpbrk(f[1], " '\"\\/"))
			continue;
		if (sw.count == room) {
			SoftwareItem *bigger = realloc(sw.items, sizeof *bigger * (size_t)(room = room ? room * 2 : 4096));

			if (!bigger)
				return;
			sw.items = bigger;
		}
		item = &sw.items[sw.count++];
		item->kind = *f[0] == 'a' ? SoftwareApp : *f[0] == 'g' ? SoftwareGroup : SoftwarePackage;
		item->package = f[1];
		item->name = *f[2] ? f[2] : f[1];
		item->summary = f[3];
		item->icon = f[4];
		item->categories = f[5];
		item->added = 0;
	}
	qsort(sw.items, (size_t)sw.count, sizeof sw.items[0], by_name);
}

/* what the configuration has, as items of the list */
static void restore(void)
{
	char list[WMOS_VALUE], *word, *save = NULL;
	int i;

	sw.added_count = 0;
	snprintf(list, sizeof list, "%s", wmos_get(config, "packages"));
	for (word = strtok_r(list, " ", &save); word; word = strtok_r(NULL, " ", &save))
		for (i = 0; i < sw.count; i++)
			if (strcmp(sw.items[i].package, word) == 0 && sw.added_count < COUNT(sw.added)) {
				sw.items[i].added = 1;
				sw.added[sw.added_count++] = i;
				break;
			}
}

static void listed(int status, char *out)
{
	size_t n = strlen(out) + 1;

	text = status == 0 ? malloc(n) : NULL;
	if (text) {
		memcpy(text, out, n);
		parse(text);
	}
	sw.state = sw.count ? SoftwareReady : SoftwareFailed;
	if (sw.count) {
		restore();
		resolve();
	}
	tell();
}

static void synced(int status, char *out)
{
	const char *argv[] = { "bash", wmos_script("wmos-packages.sh"), "list", language, NULL };

	if (status != 0) {
		out[strcspn(out, "\n")] = '\0';
		snprintf(sw.problem, sizeof sw.problem, "%s", out);
	}
	if (status != 0 || job_run(&loading, argv, 0, listed) != 0) {
		sw.state = SoftwareFailed;
		tell();
	}
}

void software_start(const WMOSConfig *cfg, void (*fn)(void *), void *data)
{
	const char *argv[] = { "bash", wmos_script("wmos-packages.sh"), "sync", NULL, NULL };
	int want = wmos_on(cfg, "multilib");

	config = cfg;
	changed = fn;
	changed_data = data;
	if (sw.state == SoftwareReady && want == multilib && strcmp(language, wmos_get(cfg, "ui_language")) == 0)
		return;
	job_cancel(&loading);
	job_cancel(&resolving);
	free(sw.items);
	free(text);
	text = NULL;
	memset(&sw, 0, sizeof sw);
	sw.state = SoftwareLoading;
	multilib = want;
	snprintf(language, sizeof language, "%s", wmos_get(cfg, "ui_language"));
	if (multilib)
		argv[3] = "multilib";
	if (job_run(&loading, argv, 1, synced) != 0)
		sw.state = SoftwareFailed;
}

void software_stop(void)
{
	changed = NULL;
	if (sw.state == SoftwareLoading) {
		job_cancel(&loading);
		sw.state = SoftwareNothing;
	}
}

/* --- the search --- */

/* letters of either case; NULL when it is not there */
static const char *find(const char *in, const char *what, size_t n)
{
	for (; *in; in++) {
		size_t i = 0;

		while (i < n && in[i] && tolower((unsigned char)in[i]) == tolower((unsigned char)what[i]))
			i++;
		if (i == n)
			return in;
	}
	return NULL;
}

/* how well a word fits an item: 0 not at all */
static int fits(const SoftwareItem *item, const char *word, size_t n)
{
	const char *at = find(item->name, word, n);
	int best = 0;

	if (at)
		best = at == item->name ? (item->name[n] ? 60 : 100) : at[-1] == ' ' ? 50 : 30;
	at = find(item->package, word, n);
	if (at) {
		int v = at == item->package ? (item->package[n] ? 55 : 95) : at[-1] == '-' ? 40 : 25;

		best = v > best ? v : best;
	}
	if (!best && find(item->summary, word, n))
		best = 10;
	if (!best && n > 3 && find(item->categories, word, n))
		best = 5;
	return best;
}

typedef struct {
	int item, score;
} Hit;

static int by_score(const void *a, const void *b)
{
	const Hit *x = a, *y = b;

	return x->score != y->score ? y->score - x->score : x->item - y->item;
}

int software_search(const char *what, const char *categories, int *found, int max, int *count)
{
	Hit *hits = malloc(sizeof *hits * (size_t)(sw.count + 1));
	int i, n = 0, words = 0;
	const char *p;

	*count = 0;
	if (!hits)
		return 0;
	for (p = what; *p; p++)
		words += !isspace((unsigned char)*p) && (p == what || isspace((unsigned char)p[-1]));
	for (i = 0; i < sw.count; i++) {
		const SoftwareItem *item = &sw.items[i];
		int score = 1, ok = 1;

		/* the packages without a name of their own come only when they are looked for */
		if (!words && item->kind != SoftwareApp)
			continue;
		if (categories && *categories) {
			char list[128], *c, *save = NULL;

			ok = 0;
			snprintf(list, sizeof list, "%s", categories);
			for (c = strtok_r(list, " ", &save); c && !ok; c = strtok_r(NULL, " ", &save)) {
				char with[64];

				snprintf(with, sizeof with, " %s ", c);
				ok = strstr(item->categories, with) != NULL;
			}
		}
		for (p = what; ok && *p;) {
			size_t len;
			int v;

			p += strspn(p, " \t");
			len = strcspn(p, " \t");
			if (!len)
				break;
			v = fits(item, p, len);
			ok = v > 0;
			score += v;
			p += len;
		}
		if (!ok)
			continue;
		hits[n].item = i;
		/* a program before the package of a library of the same name */
		hits[n++].score = score + (words && item->kind == SoftwareApp ? 20 : 0);
	}
	if (words)
		qsort(hits, (size_t)n, sizeof *hits, by_score);
	for (i = 0; i < n && i < max; i++)
		found[i] = hits[i].item;
	*count = i;
	free(hits);
	return n;
}

/* --- what was chosen --- */
static int keep(WMOSConfig *cfg)
{
	char list[WMOS_VALUE] = "";
	size_t n = 0;
	int i;

	for (i = 0; i < sw.added_count; i++) {
		n += (size_t)snprintf(list + n, sizeof list - n, "%s%s", i ? " " : "", sw.items[sw.added[i]].package);
		if (n >= sizeof list)
			return 0;
	}
	wmos_set(cfg, "packages", list);
	return 1;
}

int software_add(WMOSConfig *cfg, int item)
{
	if (item < 0 || item >= sw.count || sw.items[item].added)
		return 1;
	if (sw.added_count == COUNT(sw.added))
		return 0;
	sw.added[sw.added_count++] = item;
	if (!keep(cfg)) {
		sw.added_count--;
		return 0;
	}
	sw.items[item].added = 1;
	resolve();
	return 1;
}

void software_remove(WMOSConfig *cfg, int item)
{
	int i;

	for (i = 0; i < sw.added_count; i++) {
		if (sw.added[i] != item)
			continue;
		sw.added_count--;
		memmove(&sw.added[i], &sw.added[i + 1], sizeof sw.added[0] * (size_t)(sw.added_count - i));
		sw.items[item].added = 0;
		keep(cfg);
		resolve();
		return;
	}
}

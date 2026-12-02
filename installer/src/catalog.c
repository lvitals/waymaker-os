/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "catalog.h"

#include <dirent.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define CHUNK 65536

/* --- text that grows --- */
typedef struct {
	char *s;
	size_t len, size;
} Text;

static void put(Text *t, const char *fmt, ...)
{
	va_list ap;
	int n;

	for (;;) {
		va_start(ap, fmt);
		n = vsnprintf(t->s ? t->s + t->len : NULL, t->s ? t->size - t->len : 0, fmt, ap);
		va_end(ap);
		if (n < 0)
			return;
		if (t->s && t->len + (size_t)n < t->size) {
			t->len += (size_t)n;
			return;
		}
		{
			size_t size = (t->size + (size_t)n + 1) * 2;
			char *bigger = realloc(t->s, size);

			if (!bigger)
				return;
			t->s = bigger;
			t->size = size;
		}
	}
}

/* --- the packages pacman has --- */
typedef struct {
	char *name, *summary;
	/* what the catalog says of it */
	char *app_name, *app_summary, *icon, *categories;
} Package;

static Package *packages;
static int package_count;

static int by_name(const void *a, const void *b)
{
	return strcmp(((const Package *)a)->name, ((const Package *)b)->name);
}

static Package *package(const char *name)
{
	Package key;

	key.name = (char *)name;
	return package_count ? bsearch(&key, packages, (size_t)package_count, sizeof *packages, by_name) : NULL;
}

/* "extra/firefox 1.0-1 (group) [installed]" and its description, indented, on the next line */
static void read_search(char *out)
{
	char *line, *next, *name = NULL;
	int room = 0, i, k;

	for (line = out; line && *line; line = next) {
		next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		if (*line != ' ') {
			char *slash = strchr(line, '/');

			name = slash ? slash + 1 : NULL;
			if (name)
				name[strcspn(name, " ")] = '\0';
			continue;
		}
		if (!name || !*name)
			continue;
		if (package_count == room) {
			Package *bigger = realloc(packages, sizeof *bigger * (size_t)(room = room ? room * 2 : 4096));

			if (!bigger)
				return;
			packages = bigger;
		}
		line += strspn(line, " ");
		for (i = 0; line[i]; i++)
			if (line[i] == '\t')
				line[i] = ' ';
		memset(&packages[package_count], 0, sizeof *packages);
		packages[package_count].name = name;
		packages[package_count++].summary = line;
		name = NULL;
	}
	/* a package of two repositories is one */
	qsort(packages, (size_t)package_count, sizeof *packages, by_name);
	for (i = k = 0; i < package_count; i++)
		if (!k || strcmp(packages[k - 1].name, packages[i].name))
			packages[k++] = packages[i];
	package_count = k;
}

/* --- the catalog: tags, read as a person reads them --- */
typedef struct {
	const char *name, *attrs, *text;
	size_t name_len, attrs_len, text_len;
	int closing, empty;
} Tag;

/* the next tag from *p, and the text after it; 0 at the end */
static int next_tag(const char **p, const char *end, Tag *t)
{
	const char *s = *p, *close;

	for (;;) {
		s = memchr(s, '<', (size_t)(end - s));
		if (!s)
			return 0;
		if (end - s >= 4 && strncmp(s, "<!--", 4) == 0) {	/* a comment */
			for (s += 4; s + 3 <= end && strncmp(s, "-->", 3); s++)
				;
			continue;
		}
		if (s + 1 < end && (s[1] == '?' || s[1] == '!')) {	/* <?xml ...?>, <!DOCTYPE> */
			s++;
			continue;
		}
		break;
	}
	close = memchr(s, '>', (size_t)(end - s));
	if (!close)
		return 0;
	memset(t, 0, sizeof *t);
	t->closing = s[1] == '/';
	t->name = s + 1 + t->closing;
	for (t->name_len = 0; t->name + t->name_len < close && !strchr(" \t\r\n/", t->name[t->name_len]); t->name_len++)
		;
	t->attrs = t->name + t->name_len;
	t->attrs_len = (size_t)(close - t->attrs);
	t->empty = close[-1] == '/';
	t->text = close + 1;
	{
		const char *lt = memchr(t->text, '<', (size_t)(end - t->text));

		t->text_len = (size_t)((lt ? lt : end) - t->text);
	}
	*p = close + 1;
	return 1;
}

static int is(const Tag *t, const char *name)
{
	return t->name_len == strlen(name) && strncmp(t->name, name, t->name_len) == 0;
}

/* an attribute's value, "" without it */
static void attr(const Tag *t, const char *name, char *out, size_t size)
{
	const char *p = t->attrs, *end = t->attrs + t->attrs_len;
	size_t n = strlen(name);

	out[0] = '\0';
	for (; p + n + 2 <= end; p++) {
		const char *v = p + n + 1, *q;

		if (strncmp(p, name, n) || p[n] != '=' || (p > t->attrs && !strchr(" \t\r\n", p[-1])) ||
		    (*v != '"' && *v != '\''))
			continue;
		q = memchr(v + 1, *v, (size_t)(end - v - 1));
		if (q)
			snprintf(out, size, "%.*s", (int)(q - v - 1), v + 1);
		return;
	}
}

/* the text of a tag, its entities and spaces as they read */
static char *text_of(const Tag *t)
{
	static const struct { const char *entity, *text; } entities[] = {
		{ "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&amp;", "&" },
	};
	char *out = malloc(t->text_len + 1);
	size_t i, n = 0, k;

	if (!out)
		return NULL;
	for (i = 0; i < t->text_len;) {
		for (k = 0; k < sizeof entities / sizeof entities[0]; k++) {
			size_t len = strlen(entities[k].entity);

			if (i + len <= t->text_len && strncmp(t->text + i, entities[k].entity, len) == 0) {
				out[n++] = entities[k].text[0];
				i += len;
				break;
			}
		}
		if (k < sizeof entities / sizeof entities[0])
			continue;
		if (strchr(" \t\r\n", t->text[i])) {
			if (n && out[n - 1] != ' ')
				out[n++] = ' ';
		} else {
			out[n++] = t->text[i];
		}
		i++;
	}
	while (n && out[n - 1] == ' ')
		n--;
	out[n] = '\0';
	return out;
}

/* the language asked for, or the one it is a kind of ("pt" for "pt_BR"), or English */
static int rank(const Tag *t, const char *language)
{
	char lang[32], *dash;
	size_t short_len = strcspn(language, "_");

	attr(t, "xml:lang", lang, sizeof lang);
	if (!*lang)
		return 1;
	while ((dash = strchr(lang, '-')) != NULL)
		*dash = '_';
	return strcmp(lang, language) == 0 ? 3 :
		strlen(lang) == short_len && strncmp(lang, language, short_len) == 0 ? 2 : 0;
}

/* what one component says */
typedef struct {
	int depth, app, name_rank, summary_rank, in_categories;
	char *name, *summary, *pkg, *icon;
	Text categories;
} Component;

static void forget(Component *c)
{
	free(c->name);
	free(c->summary);
	free(c->pkg);
	free(c->icon);
	free(c->categories.s);
	memset(c, 0, sizeof *c);
}

static void keep(char **to, char *value)
{
	free(*to);
	*to = value;
}

/* a program a person can start, of a package pacman has: the shortest name of it is kept */
static void component_ended(Component *c)
{
	Package *p = c->pkg ? package(c->pkg) : NULL;

	if (c->app && p && c->name && *c->name && (!p->app_name || strlen(c->name) < strlen(p->app_name))) {
		keep(&p->app_name, c->name);
		keep(&p->app_summary, c->summary);
		keep(&p->icon, c->icon);
		keep(&p->categories, c->categories.s);
		c->name = c->summary = c->icon = c->categories.s = NULL;
	}
	forget(c);
}

typedef struct {
	const char *catalog, *language;
	char origin[128];
	int in_component;
	Component c;
} Reading;

static void read_tags(Reading *r, const char *p, const char *end)
{
	Component *c = &r->c;
	char value[128];
	Tag t;

	while (next_tag(&p, end, &t)) {
		if (!r->in_component) {
			if (!t.closing && is(&t, "components"))
				attr(&t, "origin", r->origin, sizeof r->origin);
			if (!t.closing && !t.empty && is(&t, "component")) {
				memset(c, 0, sizeof *c);
				attr(&t, "type", value, sizeof value);
				c->app = strcmp(value, "desktop-application") == 0 || strcmp(value, "console-application") == 0;
				r->in_component = 1;
			}
			continue;
		}
		if (t.closing) {
			if (c->depth == 0 && is(&t, "component")) {
				component_ended(c);
				r->in_component = 0;
			} else if (c->depth > 0) {
				c->depth--;
				if (c->depth == 0)
					c->in_categories = 0;
			}
			continue;
		}
		/* what the component itself says, not the names of its developer or its releases */
		if (c->depth == 0 && (is(&t, "name") || is(&t, "summary"))) {
			int k = rank(&t, r->language), *best = is(&t, "name") ? &c->name_rank : &c->summary_rank;

			if (k > *best) {
				*best = k;
				keep(is(&t, "name") ? &c->name : &c->summary, text_of(&t));
			}
		} else if (c->depth == 0 && is(&t, "pkgname")) {
			keep(&c->pkg, text_of(&t));
		} else if (c->depth == 0 && is(&t, "icon") && !c->icon) {
			char type[16], width[8];

			attr(&t, "type", type, sizeof type);
			attr(&t, "width", width, sizeof width);
			if (strcmp(type, "cached") == 0 && strcmp(width, "64") == 0) {
				char *file = text_of(&t);
				Text path = { NULL, 0, 0 };

				put(&path, "%s/icons/%s/64x64/%s", r->catalog, r->origin, file ? file : "");
				free(file);
				c->icon = path.s;
			}
		} else if (c->depth == 0 && is(&t, "categories")) {
			c->in_categories = 1;
		} else if (c->depth == 1 && c->in_categories && is(&t, "category")) {
			char *category = text_of(&t);

			put(&c->categories, " %s", category ? category : "");
			free(category);
		}
		if (!t.empty)
			c->depth++;
	}
}

/* a catalog file, a piece at a time: what is read ends after a whole component */
static void read_catalog(Reading *r, const char *path)
{
	gzFile gz = gzopen(path, "rb");
	char *buf = malloc(2 * CHUNK + 1);
	size_t size = 2 * CHUNK, len = 0;
	int n = 1;

	r->in_component = 0;
	r->origin[0] = '\0';
	while (gz && buf && n > 0) {
		char *cut = NULL, *p;

		if (size - len < CHUNK) {
			char *bigger = realloc(buf, size * 2 + 1);

			if (!bigger)
				break;
			buf = bigger;
			size *= 2;
		}
		n = gzread(gz, buf + len, CHUNK);
		if (n > 0)
			len += (size_t)n;
		buf[len] = '\0';
		for (p = buf; (p = strstr(p, "</component>")) != NULL; p += 12)
			cut = p + 12;
		if (n <= 0)
			cut = buf + len;	/* the end: everything */
		if (!cut)
			continue;
		read_tags(r, buf, cut);
		memmove(buf, cut, len - (size_t)(cut - buf));
		len -= (size_t)(cut - buf);
	}
	if (r->in_component)
		forget(&r->c);
	free(buf);
	if (gz)
		gzclose(gz);
}

static int ends_with(const char *s, const char *end)
{
	size_t a = strlen(s), b = strlen(end);

	return a >= b && strcmp(s + a - b, end) == 0;
}

static int by_word(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

char *catalog_list(char *search, char *groups, const char *catalog, const char *language)
{
	Reading r;
	Text out = { NULL, 0, 0 };
	char dir[PATH_MAX], **names = NULL, *line, *next;
	struct dirent **files;
	int count, i, room = 0, n = 0;

	packages = NULL;
	package_count = 0;
	read_search(search);
	if (!package_count) {
		free(packages);
		return NULL;
	}
	memset(&r, 0, sizeof r);
	r.catalog = catalog;
	r.language = language;
	snprintf(dir, sizeof dir, "%s/xml", catalog);
	count = scandir(dir, &files, NULL, alphasort);
	for (i = 0; i < count; i++) {
		char path[PATH_MAX + 256];

		if (ends_with(files[i]->d_name, ".xml.gz")) {
			snprintf(path, sizeof path, "%s/%s", dir, files[i]->d_name);
			read_catalog(&r, path);
		}
		free(files[i]);
	}
	if (count >= 0)
		free(files);

	for (i = 0; i < package_count; i++) {
		Package *p = &packages[i];

		if (!p->app_name)
			continue;
		put(&out, "app\t%s\t%s\t%s\t%s\t%s \n", p->name, p->app_name, p->app_summary ? p->app_summary : "",
		    p->icon ? p->icon : "", p->categories ? p->categories : "");
	}
	for (i = 0; i < package_count; i++)
		if (!packages[i].app_name)
			put(&out, "package\t%s\t%s\t%s\t\t\n", packages[i].name, packages[i].name, packages[i].summary);
	/* "group package", a line a package: each group once */
	for (line = groups; line && *line; line = next) {
		next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		line[strcspn(line, " \t")] = '\0';
		if (!*line)
			continue;
		if (n == room) {
			char **bigger = realloc(names, sizeof *bigger * (size_t)(room = room ? room * 2 : 256));

			if (!bigger)
				break;
			names = bigger;
		}
		names[n++] = line;
	}
	if (n)
		qsort(names, (size_t)n, sizeof *names, by_word);
	for (i = 0; i < n; i++)
		if (!i || strcmp(names[i - 1], names[i]))
			put(&out, "group\t%s\t%s\t\t\t\n", names[i], names[i]);
	free(names);

	for (i = 0; i < package_count; i++) {
		free(packages[i].app_name);
		free(packages[i].app_summary);
		free(packages[i].icon);
		free(packages[i].categories);
	}
	free(packages);
	packages = NULL;
	package_count = 0;
	return out.s;
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "sysdata.h"
#include "gfx.h"

#include <limits.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *copy(const char *s)
{
	char *d = malloc(strlen(s) + 1);

	if (!d)
		abort();
	return strcpy(d, s);
}

void wmos_options_add(WMOSOptions *o, const char *value, const char *label)
{
	if (o->count == o->size) {
		o->size = o->size ? o->size * 2 : 16;
		o->items = realloc(o->items, (size_t)o->size * sizeof *o->items);
		if (!o->items)
			abort();
	}
	o->items[o->count].value = copy(value);
	o->items[o->count++].label = copy(label);
}

void wmos_options_free(WMOSOptions *o)
{
	int i;

	for (i = 0; i < o->count; i++) {
		free(o->items[i].value);
		free(o->items[i].label);
	}
	free(o->items);
	memset(o, 0, sizeof *o);
}

/* one option a line of a command's output: "value" or "value<TAB>label" */
static void from_command(WMOSOptions *o, const char *cmd)
{
	char line[512], *tab;
	FILE *fp = popen(cmd, "r");

	if (!fp)
		return;
	while (fgets(line, sizeof line, fp)) {
		line[strcspn(line, "\n")] = '\0';
		if (!line[0])
			continue;
		tab = strchr(line, '\t');
		if (tab)
			*tab++ = '\0';
		wmos_options_add(o, line, tab ? tab : line);
	}
	pclose(fp);
}

void wmos_list_locales(WMOSOptions *o)
{
	from_command(o, "cat /usr/share/i18n/SUPPORTED /etc/locale.gen 2>/dev/null | "
			"sed 's/^#//' | awk '$2 == \"UTF-8\" && $1 ~ /^[a-z]+_[A-Z]+/ { print $1 }' | sort -u");
	if (!o->count)
		wmos_options_add(o, "en_US.UTF-8", "en_US.UTF-8");
}

void wmos_list_zone_regions(WMOSOptions *o)
{
	wmos_options_add(o, "UTC", "UTC");
	from_command(o, "awk '!/^#/ { split($3, a, \"/\"); print a[1] }' "
			"/usr/share/zoneinfo/zone1970.tab /usr/share/zoneinfo/zone.tab 2>/dev/null | sort -u");
}

void wmos_list_zone_cities(WMOSOptions *o, const char *region)
{
	char cmd[512];

	/* the region comes from the list above; anything else is not a name of a zone */
	if (strspn(region, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") != strlen(region))
		return;
	snprintf(cmd, sizeof cmd,
		 "awk '!/^#/ && index($3, \"%s/\") == 1 { l = substr($3, %d); gsub(\"_\", \" \", l); "
		 "print $3 \"\\t\" l }' /usr/share/zoneinfo/zone1970.tab /usr/share/zoneinfo/zone.tab 2>/dev/null | sort -u",
		 region, (int)strlen(region) + 2);
	from_command(o, cmd);
}

/* not the medium the live system runs from, nor what cannot be written */
void wmos_list_disks(WMOSOptions *o)
{
	const char *fake = getenv("WMOS_FAKE_DISKS");	/* previews and tests */

	if (fake) {
		char cmd[320];

		snprintf(cmd, sizeof cmd, "cat '%s'", fake);
		from_command(o, cmd);
		return;
	}
	from_command(o,
		"live=$(findmnt -no SOURCE /run/archiso/bootmnt 2>/dev/null); "
		"livedisk=$(lsblk -no PKNAME \"$live\" 2>/dev/null | head -n1); "
		"lsblk -dnpbo PATH,TYPE,RO,SIZE | while read -r p t ro size; do "
		"[ \"$t\" = disk ] && [ \"$ro\" = 0 ] && [ \"$size\" -gt 4000000000 ] || continue; "
		"case $p in /dev/zram*|/dev/fd*|/dev/loop*) continue;; esac; "
		"[ \"$p\" = \"$live\" ] || [ \"$p\" = \"/dev/$livedisk\" ] && continue; "
		"printf '%s\\t%s    %s    %s %s\\n' \"$p\" \"$p\" "
		"\"$(lsblk -dno SIZE $p | tr -d ' ')\" \"$(lsblk -dno MODEL $p | sed 's/ *$//')\" "
		"\"$(lsblk -dno TRAN $p | tr -d ' ')\"; done");
}

/* where a script of the installer is; "" when it is not there */
const char *wmos_script(const char *name)
{
	static const char *const dirs[] = {
		"/usr/share/waymaker-os/scripts", "installer/scripts", "scripts", NULL
	};
	static char path[256];
	int i;

	for (i = 0; dirs[i]; i++) {
		snprintf(path, sizeof path, "%s/%s", dirs[i], name);
		if (access(path, R_OK) == 0)
			return path;
	}
	return "";
}

const char *wmos_probe(void)
{
	static char path[PATH_MAX + 16];
	char self[PATH_MAX];
	ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
	char *slash;

	if (n > 0) {
		self[n] = '\0';
		slash = strrchr(self, '/');
		if (slash) {
			*slash = '\0';
			snprintf(path, sizeof path, "%s/wmos-probe", self);
			if (access(path, X_OK) == 0)
				return path;
		}
	}
	return "wmos-probe";
}

void wmos_list_gfx(WMOSOptions *o)
{
	GfxCard cards[GFX_CARDS];
	GfxOption options[8];
	int n = gfx_detect(cards, GFX_CARDS), count = gfx_options(cards, n, options, 8), i;

	for (i = 0; i < count; i++)
		wmos_options_add(o, options[i].value, options[i].cards);
	if (!o->count)
		wmos_options_add(o, "auto", "");
}

void wmos_gfx_packages(const char *choice, const char *kernel, char *buf, size_t size)
{
	GfxCard cards[GFX_CARDS];
	int n = gfx_detect(cards, GFX_CARDS);
	const char *problem;
	char list[512], *p;

	buf[0] = '\0';
	if (gfx_packages(cards, n, choice, kernel, list, sizeof list, &problem))
		return;
	/* "mesa, vulkan-intel" */
	for (p = list; *p && strlen(buf) + 3 < size; p++) {
		size_t len = strlen(buf);

		if (*p == ' ')
			snprintf(buf + len, size - len, ", ");
		else
			buf[len] = *p, buf[len + 1] = '\0';
	}
}

int wmos_has_uefi(void)
{
	return access("/sys/firmware/efi", F_OK) == 0;
}

int wmos_is_32bit(void)
{
	return sizeof(void *) == 4;
}

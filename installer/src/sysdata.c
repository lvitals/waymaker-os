/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "sysdata.h"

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

void wmos_list_gfx(WMOSOptions *o)
{
	char cmd[320];

	if (*wmos_script("wmos-gfx.sh")) {
		snprintf(cmd, sizeof cmd, "bash '%s' options 2>/dev/null", wmos_script("wmos-gfx.sh"));
		from_command(o, cmd);
	}
	if (!o->count)
		wmos_options_add(o, "auto", "");
}

void wmos_gfx_packages(const char *choice, const char *kernel, char *buf, size_t size)
{
	static const char letters[] = "abcdefghijklmnopqrstuvwxyz-";
	WMOSOptions o;
	char cmd[512];
	size_t n = 0;
	int i;

	buf[0] = '\0';
	if (!*wmos_script("wmos-gfx.sh") || strspn(choice, letters) != strlen(choice) || strspn(kernel, letters) != strlen(kernel))
		return;
	memset(&o, 0, sizeof o);
	snprintf(cmd, sizeof cmd, "bash '%s' packages %s %s 2>/dev/null", wmos_script("wmos-gfx.sh"), choice, kernel);
	from_command(&o, cmd);
	for (i = 0; i < o.count && n < size; i++)
		n += (size_t)snprintf(buf + n, size - n, "%s%s", i ? ", " : "", o.items[i].value);
	wmos_options_free(&o);
}

int wmos_has_uefi(void)
{
	return access("/sys/firmware/efi", F_OK) == 0;
}

int wmos_is_32bit(void)
{
	return sizeof(void *) == 4;
}

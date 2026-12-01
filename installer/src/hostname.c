/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "hostname.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define MAX_NAME 63
#define MAX_SERIAL 24

const char hostname_dmi[] = "/sys/class/dmi/id";

int hostname_valid(const char *name)
{
	size_t n = strlen(name);

	return n > 0 && n <= MAX_NAME && strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789-") == n &&
		name[0] != '-' && name[n - 1] != '-';
}

static int plain(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* a value of the firmware in lower case; "" when it says nothing */
static void read_value(const char *dir, const char *name, char *buf, size_t size)
{
	static const char *const nothing[] = {
		"o.e.m", "oem", "default", "system product", "system version", "system serial", "not specified",
		"not applicable", "not available", "unknown", "undefined", "invalid", "type1family", "sku",
		"chassis serial", "serial number",
	};
	char path[320];
	FILE *fp;
	int i;

	buf[0] = '\0';
	snprintf(path, sizeof path, "%s/%s", dir, name);
	fp = fopen(path, "r");
	if (!fp)
		return;
	if (!fgets(buf, (int)size, fp))
		buf[0] = '\0';
	fclose(fp);
	for (i = 0; buf[i]; i++)
		buf[i] = (char)tolower((unsigned char)buf[i]);
	buf[strcspn(buf, "\n")] = '\0';
	for (i = 0; i < COUNT(nothing); i++)
		if (strstr(buf, nothing[i]))
			buf[0] = '\0';
}

/* the first word made of letters that is not the maker's name: "ideapad", "thinkpad", "pavilion" */
static int model_word(const char *dir, const char *value, char *word, size_t size)
{
	char text[128], maker[128], *w, *save = NULL;

	read_value(dir, "sys_vendor", maker, sizeof maker);
	read_value(dir, value, text, sizeof text);
	for (w = strtok_r(text, " \t_/,()+", &save); w; w = strtok_r(NULL, " \t_/,()+", &save)) {
		size_t n = strlen(w);

		if (n < 3 || n >= size || n > 24 || strspn(w, "abcdefghijklmnopqrstuvwxyz") != n || strstr(maker, w) ||
		    strcmp(w, "none") == 0 || strcmp(w, "the") == 0)
			continue;
		snprintf(word, size, "%s", w);
		return 1;
	}
	return 0;
}

/* letters and digits only; not one made up ("0000000", "123456789", "None") */
static void serial_number(const char *dir, char *out, size_t size)
{
	static const char *const files[] = { "product_serial", "chassis_serial", "board_serial" };
	char text[128];
	size_t n;
	int i, k, differ;

	for (i = 0; i < COUNT(files); i++) {
		read_value(dir, files[i], text, sizeof text);
		for (k = 0, n = 0; text[k] && n + 1 < size; k++)
			if (plain(text[k]))
				out[n++] = text[k];
		out[n] = '\0';
		for (k = 1, differ = 0; k < (int)n; k++)
			differ |= out[k] != out[0];
		if (n >= 4 && n <= MAX_SERIAL && differ && strcmp(out, "none") && !strstr("01234567890123456789", out))
			return;
	}
	out[0] = '\0';
}

/* "lenovo ideapad 320-15ikb": what comes after the word, "320-15ikb" */
static void model_number(const char *dir, const char *word, char *out, size_t size)
{
	static const char *const files[] = { "product_version", "product_name" };
	char text[128], *at;
	size_t n = 0;
	int i;

	out[0] = '\0';
	for (i = 0; i < COUNT(files) && !n; i++) {
		read_value(dir, files[i], text, sizeof text);
		at = strstr(text, word);
		if (!at)
			continue;
		for (at += strlen(word); *at && n + 1 < size; at++) {
			if (plain(*at))
				out[n++] = *at;
			else if (n && out[n - 1] != '-')
				out[n++] = '-';
		}
		while (n && out[n - 1] == '-')
			n--;
		out[n] = '\0';
	}
}

static int is_virtual(const char *dir)
{
	static const char *const makers[] = { "qemu", "innotek", "vmware", "xen", "bochs", "parallels" };
	char maker[128], product[128];
	int i;

	read_value(dir, "sys_vendor", maker, sizeof maker);
	read_value(dir, "product_name", product, sizeof product);
	for (i = 0; i < COUNT(makers); i++)
		if (strstr(maker, makers[i]))
			return 1;
	return strstr(product, "virtual machine") != NULL || strstr(product, "virtualbox") != NULL;
}

void hostname_suggest(const char *dir, char *buf, size_t size)
{
	static const char *const values[] = { "product_family", "product_version", "product_name" };
	char word[32] = "", rest[MAX_SERIAL + 2] = "", chassis[16], name[MAX_NAME + 1];
	int i;

	if (!is_virtual(dir)) {
		for (i = 0; i < COUNT(values) && !*word; i++)
			model_word(dir, values[i], word, sizeof word);
		serial_number(dir, rest, sizeof rest);
		if (!*word && *rest) {
			/* no model: what kind of computer it is (SMBIOS) */
			read_value(dir, "chassis_type", chassis, sizeof chassis);
			i = atoi(chassis);
			snprintf(word, sizeof word, "%s",
				 (i >= 8 && i <= 11) || i == 14 || (i >= 30 && i <= 32) ? "notebook" : "desktop");
		}
		if (*word && !*rest)
			model_number(dir, word, rest, sizeof rest);
	}
	snprintf(name, sizeof name, "%s%s%s", word, *word && *rest ? "-" : "", rest);
	snprintf(buf, size, "%s", hostname_valid(name) ? name : "waymaker");
}

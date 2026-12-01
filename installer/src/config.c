/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "config.h"
#include "json.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const defaults[][2] = {
	{ "ui_language", "en" }, { "locale", "en_US.UTF-8" }, { "keymap", "us" },
	{ "xkb_layout", "us" }, { "xkb_variant", "" }, { "xkb_model", "" }, { "xkb_options", "" },
	{ "console_font", "default8x16" }, { "timezone", "UTC" }, { "rtc", "utc" }, { "ntp", "true" },
	{ "mirror_region", "auto" }, { "parallel_downloads", "5" }, { "multilib", "false" },
	{ "disk_device", "" }, { "disk_mode", "plan" }, { "partition_plan", "" }, { "boot_disk", "same" },
	{ "filesystem", "ext4" }, { "btrfs_compress", "true" }, { "boot_size", "1024" },
	{ "home_layout", "none" }, { "encrypt", "false" }, { "luks_password", "" }, { "trim", "true" },
	{ "swap_zram", "true" }, { "zram_algorithm", "zstd" }, { "zram_size", "half" },
	{ "swap_disk", "0" }, { "bootloader", "grub" }, { "boot_removable", "true" }, { "boot_timeout", "3" },
	{ "kernel", "linux-lts" }, { "kernel_params", "" },
	{ "gfx_driver", "auto" }, { "microcode", "auto" }, { "firmware", "full" }, { "bluetooth", "auto" },
	{ "audio", "pipewire" }, { "printing", "false" }, { "power", "true" }, { "firewall", "none" },
	{ "network_mode", "networkmanager" }, { "fonts", "basic" },
	{ "hostname", "" },
	{ "root_mode", "locked" }, { "root_password", "" }, { "autologin", "" },
	{ "packages", "" }, { "desktop", "waymaker" }
};

static WMOSEntry *find(const WMOSConfig *cfg, const char *key)
{
	int i;

	for (i = 0; i < cfg->count; i++)
		if (strcmp(cfg->entries[i].key, key) == 0)
			return (WMOSEntry *)&cfg->entries[i];
	return NULL;
}

void wmos_config_init(WMOSConfig *cfg)
{
	size_t i;

	memset(cfg, 0, sizeof *cfg);
	users_init(&cfg->users);
	for (i = 0; i < sizeof defaults / sizeof defaults[0]; i++) {
		cfg->entries[cfg->count].key = defaults[i][0];
		snprintf(cfg->entries[cfg->count++].value, WMOS_VALUE, "%s", defaults[i][1]);
	}
}

const char *wmos_get(const WMOSConfig *cfg, const char *key)
{
	WMOSEntry *e = find(cfg, key);

	return e ? e->value : "";
}

void wmos_set(WMOSConfig *cfg, const char *key, const char *value)
{
	WMOSEntry *e = find(cfg, key);

	size_t n;

	if (!e)
		return;
	n = value ? strlen(value) : 0;
	if (n >= WMOS_VALUE)
		n = WMOS_VALUE - 1;
	/* the value may be the one it has */
	memmove(e->value, value ? value : "", n);
	e->value[n] = '\0';
}

int wmos_is(const WMOSConfig *cfg, const char *key, const char *value)
{
	return strcmp(wmos_get(cfg, key), value) == 0;
}

int wmos_on(const WMOSConfig *cfg, const char *key)
{
	return wmos_is(cfg, key, "true");
}

static void write_string(FILE *fp, const char *s)
{
	fputc('"', fp);
	for (; *s; s++) {
		if (*s == '"' || *s == '\\')
			fputc('\\', fp);
		if ((unsigned char)*s < 0x20)
			fprintf(fp, "\\u%04x", (unsigned char)*s);
		else
			fputc(*s, fp);
	}
	fputc('"', fp);
}

static void write_users(FILE *fp, const WMOSUsers *users)
{
	int i;

	fputs("  \"users\": [", fp);
	for (i = 0; i < users->count; i++) {
		const WMOSUser *u = &users->user[i];

		fputs(i ? ",\n    { \"login\": " : "\n    { \"login\": ", fp);
		write_string(fp, u->login);
		fputs(", \"name\": ", fp);
		write_string(fp, u->name);
		fputs(", \"face\": ", fp);
		write_string(fp, u->face);
		fprintf(fp, ", \"admin\": %s, \"password_at_first_login\": %s, \"password\": ", u->admin ? "true" : "false",
			u->later ? "true" : "false");
		write_string(fp, u->later ? "" : u->password);
		fputs(" }", fp);
	}
	fputs("\n  ]\n", fp);
}

int wmos_config_write(const WMOSConfig *cfg, int fd)
{
	FILE *fp = fdopen(fd, "w");
	int i, bad;

	if (!fp) {
		close(fd);
		return -1;
	}
	fputs("{\n", fp);
	for (i = 0; i < cfg->count; i++) {
		const char *v = cfg->entries[i].value;
		int literal = strcmp(v, "true") == 0 || strcmp(v, "false") == 0;

		fprintf(fp, "  \"%s\": ", cfg->entries[i].key);
		/* a password may be the word "true": secrets are always strings */
		if (literal && !strstr(cfg->entries[i].key, "password"))
			fputs(v, fp);
		else
			write_string(fp, v);
		fputs(",\n", fp);
	}
	write_users(fp, &cfg->users);
	fputs("}\n", fp);
	bad = ferror(fp);
	return fclose(fp) != 0 || bad ? -1 : 0;
}

int wmos_config_save_json(const WMOSConfig *cfg, const char *path)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);	/* it holds passwords */

	return fd < 0 ? -1 : wmos_config_write(cfg, fd);
}

static void read_users(WMOSUsers *users, const JsonValue *list)
{
	const JsonValue *v;

	users->count = 0;
	for (v = list->child; v; v = v->next) {
		int i = users_add(users);
		WMOSUser *u;

		if (i < 0)
			return;
		u = &users->user[i];
		snprintf(u->login, sizeof u->login, "%s", json_text(v, "login"));
		snprintf(u->name, sizeof u->name, "%s", json_text(v, "name"));
		snprintf(u->face, sizeof u->face, "%s", json_text(v, "face"));
		snprintf(u->password, sizeof u->password, "%s", json_text(v, "password"));
		memcpy(u->again, u->password, sizeof u->again);
		u->admin = strcmp(json_text(v, "admin"), "true") == 0;
		u->later = strcmp(json_text(v, "password_at_first_login"), "true") == 0;
		u->own_login = 1;
	}
	if (!users->count)
		users_init(users);
}

int wmos_config_load_json(WMOSConfig *cfg, const char *path)
{
	static char text[262144];
	FILE *fp = fopen(path, "r");
	const JsonValue *users, *entry;
	JsonValue *root;
	size_t n;
	int i;

	if (!fp)
		return -1;
	n = fread(text, 1, sizeof text - 1, fp);
	fclose(fp);
	text[n] = '\0';
	root = json_parse(text);
	memset(text, 0, n);
	if (!root || root->kind != JsonObject) {
		json_free(root);
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < cfg->count; i++)
		if ((entry = json_get(root, cfg->entries[i].key)) != NULL)
			wmos_set(cfg, cfg->entries[i].key, json_text(root, cfg->entries[i].key));
	users = json_get(root, "users");
	if (users && users->kind == JsonArray)
		read_users(&cfg->users, users);
	json_free(root);
	return 0;
}

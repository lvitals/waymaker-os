/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "config.h"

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
	{ "hostname", "" }, { "username", "user" }, { "user_password", "" },
	{ "root_mode", "locked" }, { "root_password", "" }, { "user_is_admin", "true" }, { "autologin", "false" },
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

	if (e && value != e->value)
		snprintf(e->value, WMOS_VALUE, "%s", value ? value : "");
}

int wmos_is(const WMOSConfig *cfg, const char *key, const char *value)
{
	return strcmp(wmos_get(cfg, key), value) == 0;
}

int wmos_on(const WMOSConfig *cfg, const char *key)
{
	return wmos_is(cfg, key, "true");
}

int wmos_config_write(const WMOSConfig *cfg, int fd)
{
	FILE *fp = fdopen(fd, "w");
	const char *s;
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
		if (literal && !strstr(cfg->entries[i].key, "password")) {
			fputs(v, fp);
		} else {
			fputc('"', fp);
			for (s = v; *s; s++) {
				if (*s == '"' || *s == '\\')
					fputc('\\', fp);
				if ((unsigned char)*s < 0x20)
					fprintf(fp, "\\u%04x", (unsigned char)*s);
				else
					fputc(*s, fp);
			}
			fputc('"', fp);
		}
		fputs(i + 1 < cfg->count ? ",\n" : "\n", fp);
	}
	fputs("}\n", fp);
	bad = ferror(fp);
	return fclose(fp) != 0 || bad ? -1 : 0;
}

int wmos_config_save_json(const WMOSConfig *cfg, const char *path)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);	/* it holds passwords */

	return fd < 0 ? -1 : wmos_config_write(cfg, fd);
}

int wmos_config_load_json(WMOSConfig *cfg, const char *path)
{
	static char buf[262144];
	char pattern[96];
	FILE *fp = fopen(path, "r");
	size_t n;
	int i;

	if (!fp)
		return -1;
	n = fread(buf, 1, sizeof buf - 1, fp);
	fclose(fp);
	buf[n] = '\0';
	for (i = 0; i < cfg->count; i++) {
		char value[WMOS_VALUE];
		size_t len = 0;
		const char *p;

		snprintf(pattern, sizeof pattern, "\"%s\":", cfg->entries[i].key);
		p = strstr(buf, pattern);
		if (!p)
			continue;
		p += strlen(pattern);
		p += strspn(p, " \t");
		if (*p == '"') {
			for (p++; *p && *p != '"' && len + 1 < sizeof value; p++) {
				if (*p == '\\' && p[1])
					p++;
				value[len++] = *p;
			}
		} else {
			while (*p && !strchr(",}\n ", *p) && len + 1 < sizeof value)
				value[len++] = *p++;
		}
		value[len] = '\0';
		wmos_set(cfg, cfg->entries[i].key, value);
	}
	return 0;
}

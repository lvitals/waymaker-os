/* The pure parts of the network and of the keyboard.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../installer/src/hostname.h"
#include "../installer/src/net.h"
#include "../installer/src/xkb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;

static void check(int ok, const char *what)
{
	if (!ok)
		printf("FAIL: %s\n", what);
	failures += !ok;
}

static void escaped(const char *in, int list, const char *want)
{
	char out[64];

	net_keyfile_escape(out, sizeof out, in, list);
	check(strcmp(out, want) == 0, in);
}

static void keymap(const char *layout, const char *variant, const char *want)
{
	char out[64];

	xkb_console_keymap(layout, variant, out, sizeof out);
	if (strcmp(out, want))
		printf("%s %s: %s instead of %s\n", layout, variant, out, want);
	failures += strcmp(out, want) != 0;
}

/* a computer whose firmware says this; "" when it says nothing */
static void named(const char *want, const char *vendor, const char *family, const char *version, const char *product,
		  const char *serial, const char *chassis)
{
	const char *const files[] = { "sys_vendor", "product_family", "product_version", "product_name", "product_serial",
				      "chassis_type" };
	const char *const values[] = { vendor, family, version, product, serial, chassis };
	char dir[] = "/tmp/wmosdmiXXXXXX", path[128], got[64];
	int i;

	if (!mkdtemp(dir)) {
		failures++;
		return;
	}
	for (i = 0; i < 6; i++) {
		FILE *fp;

		snprintf(path, sizeof path, "%s/%s", dir, files[i]);
		fp = fopen(path, "w");
		fprintf(fp, "%s\n", values[i]);
		fclose(fp);
	}
	hostname_suggest(dir, got, sizeof got);
	for (i = 0; i < 6; i++) {
		snprintf(path, sizeof path, "%s/%s", dir, files[i]);
		unlink(path);
	}
	rmdir(dir);
	if (strcmp(got, want) || !hostname_valid(got)) {
		printf("FAIL: %s instead of %s\n", got, want);
		failures++;
	}
}

static void hostnames(void)
{
	char got[64];

	named("ideapad-pf0abc12", "LENOVO", "IDEAPAD", "Lenovo ideapad 320-15IKB", "80YH", "PF0ABC12", "10");
	named("ideapad-320-15ikb", "LENOVO", "IDEAPAD", "Lenovo ideapad 320-15IKB", "80YH", "", "10");
	named("thinkpad-pc0x1y2z", "LENOVO", "ThinkPad T480", "ThinkPad T480", "20L5", "PC-0X1Y2Z", "10");
	named("inspiron-5cg1234", "Dell Inc.", "Inspiron", "", "Inspiron 15 3567", "5CG1234", "9");
	named("pavilion-5cd9012abc", "HP", "103C_5335KV HP Pavilion", "Type1ProductConfigId", "HP Pavilion Laptop 15", "5CD9012ABC", "10");
	named("inspiron-15-3567", "Dell Inc.", "Inspiron", "", "Inspiron 15 3567", "0000000", "9");
	named("desktop-mb1234xyz", "To Be Filled By O.E.M.", "To Be Filled By O.E.M.", "Default string", "System Product Name", "MB1234XYZ", "3");
	named("notebook-ab12cd", "x", "Default string", "Not Applicable", "123", "AB12CD", "10");
	named("waymaker", "To Be Filled By O.E.M.", "Default string", "Default string", "System Product Name", "To be filled by O.E.M.", "3");
	named("waymaker", "x", "", "", "", "123456789", "3");
	named("waymaker", "QEMU", "", "pc-q35-9.1", "Standard PC (Q35 + ICH9, 2009)", "", "1");
	named("waymaker", "innotek GmbH", "Virtual Machine", "1.2", "VirtualBox", "0", "1");
	named("ideapad-320-reboot", "LENOVO", "IDEAPAD", "Ideapad 320;$(reboot)\"'", "80YH", "None", "10");
	hostname_suggest("/nonexistent", got, sizeof got);
	check(strcmp(got, "waymaker") == 0, "no firmware");
	check(hostname_valid("a") && hostname_valid("pc-1"), "valid names");
	check(!hostname_valid("") && !hostname_valid("-a") && !hostname_valid("a-") && !hostname_valid("a b") &&
	      !hostname_valid("a.b") && !hostname_valid("\xc3\xa7") &&
	      !hostname_valid("0123456789012345678901234567890123456789012345678901234567890123"), "invalid names");
}

int main(void)
{
	char line[] = "*:My\\:Net\\\\x:82:WPA2";
	char *f[4];
	WMOSConfig cfg;
	XkbChoice c[XKB_MAX_LAYOUTS] = { { "us", "intl" }, { "br", "" } }, r[XKB_MAX_LAYOUTS];

	check(net_split(line, f, 4) == 4 && strcmp(f[1], "My:Net\\x") == 0 && strcmp(f[3], "WPA2") == 0, "split");
	escaped("a\\b", 0, "a\\\\b");
	escaped(" a b ", 0, "\\sa b\\s");
	escaped("a;b", 1, "a\\\\;b");
	escaped("a;b", 0, "a;b");
	escaped("a\n[x]", 0, "a[x]");	/* no line of its own in the file */
	keymap("br", "", "br-abnt2");
	keymap("us", "", "us");
	keymap("us", "intl", "us-acentos");
	keymap("de", "", "de");
	keymap("jp", "", "jp106");
	keymap("xx", "", "us");
	wmos_config_init(&cfg);
	xkb_set(&cfg, c, 2);
	check(wmos_is(&cfg, "xkb_layout", "us,br") && wmos_is(&cfg, "xkb_variant", "intl,"), "kept");
	check(wmos_is(&cfg, "keymap", "us-acentos"), "the console follows the first one");
	check(xkb_get(&cfg, r) == 2 && strcmp(r[1].layout, "br") == 0 && !*r[1].variant, "read again");
	hostnames();
	return failures != 0;
}

/* Waymaker OS graphical installer entry point.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#include "config.h"
#include "faces.h"
#include "i18n.h"

#include <WINGs/WBackend.h>
#include <WINGs/WINGs.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *argv0)
{
	fprintf(stderr,
		"Usage: %s [options]\n"
		"  --lang <code>           UI language (default: en)\n"
		"  --dump-config <path>    Write default config JSON and exit\n"
		"  --load-config <path>    Load config JSON before showing UI\n"
		"  --list-langs            List available UI languages\n"
		"  --snapshot <page> <png> Render a page to an image and exit\n"
		"  --face <name> <png>     Write a picture of the users as an image and exit\n"
		"  --headless              Use headless backend (CI / snapshots)\n"
		"  -h, --help              Show help\n",
		argv0);
}

int main(int argc, char **argv)
{
	WMOSApp app;
	const char *lang = NULL;
	const char *dump = NULL;
	const char *load = NULL;
	const char *snapshot = NULL, *page = "language";
	int list_langs = 0;
	int headless = 0;
	int i;

	memset(&app, 0, sizeof app);
	WMInitializeApplication("WMOSInstaller", &argc, argv);

	for (i = 1; i < argc; i++) {
		if ((strcmp(argv[i], "--lang") == 0 || strcmp(argv[i], "-l") == 0) && i + 1 < argc) {
			lang = argv[++i];
		} else if (strcmp(argv[i], "--dump-config") == 0 && i + 1 < argc) {
			dump = argv[++i];
		} else if (strcmp(argv[i], "--load-config") == 0 && i + 1 < argc) {
			load = argv[++i];
		} else if (strcmp(argv[i], "--snapshot") == 0 && i + 2 < argc) {
			page = argv[++i];
			snapshot = argv[++i];
			headless = 1;
		} else if (strcmp(argv[i], "--face") == 0 && i + 2 < argc) {
			return face_save(argv[i + 1], argv[i + 2]) ? 0 : 1;
		} else if (strcmp(argv[i], "--list-langs") == 0) {
			list_langs = 1;
		} else if (strcmp(argv[i], "--headless") == 0) {
			headless = 1;
		} else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			usage(argv[0]);
			return 0;
		} else {
			fprintf(stderr, "Unknown option: %s\n", argv[i]);
			usage(argv[0]);
			return 1;
		}
	}

	wmos_config_init(&app.cfg);
	wmos_i18n_set_language(lang ? lang : "en");

	if (list_langs) {
		wmos_i18n_list_languages();
		return 0;
	}

	if (load) {
		if (wmos_config_load_json(&app.cfg, load) != 0) {
			perror(load);
			return 1;
		}
	}

	if (lang)
	{
		wmos_set(&app.cfg, "ui_language", lang);
		if (!load)
			wmos_apply_language(&app, lang);
	}
	wmos_i18n_set_language(wmos_get(&app.cfg, "ui_language"));

	if (dump) {
		if (wmos_config_save_json(&app.cfg, dump) != 0) {
			perror(dump);
			return 1;
		}
		printf("Wrote %s\n", dump);
		return 0;
	}

	if (headless)
		app.scr = WMCreateScreen(WMCreateHeadlessBackend(1024, 768));
	else
		app.scr = WMOpenScreen(NULL);

	if (!app.scr) {
		fprintf(stderr, "Failed to open screen / Wayland display\n");
		return 1;
	}

	return snapshot ? wmos_app_snapshot(&app, page, snapshot) : wmos_app_run(&app);
}

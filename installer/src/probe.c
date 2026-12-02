/* wmos-probe: what the computer has, for wmos-install and for the installer's work in the background.
 *   gfx detect                   "vendor<TAB>device<TAB>kernel driver<TAB>name", a line a card
 *   gfx options                  "value<TAB>names of the cards": the choices that work here
 *   gfx packages <choice> [kernel]   a package a line
 *   online                       succeeds when the repositories of the packages can be reached
 *   programs <language>          "kind<TAB>package<TAB>name<TAB>summary<TAB>icon<TAB>categories"
 *                                from the database of wmos-packages sync (WMOS_PACKAGES_DB) and
 *                                the AppStream catalog (WMOS_CATALOG)
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "catalog.h"
#include "gfx.h"
#include "online.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int usage(void)
{
	fprintf(stderr, "usage: wmos-probe gfx detect|options|packages <choice> [kernel] | online | programs <language>\n");
	return 2;
}

static int gfx(int argc, char **argv)
{
	GfxCard cards[GFX_CARDS];
	int n = gfx_detect(cards, GFX_CARDS), i;

	if (argc >= 1 && strcmp(argv[0], "detect") == 0) {
		for (i = 0; i < n; i++)
			printf("%s\t%s\t%s\t%s\n", cards[i].vendor, cards[i].device, cards[i].driver, cards[i].name);
		return 0;
	}
	if (argc >= 1 && strcmp(argv[0], "options") == 0) {
		GfxOption options[8];
		int count = gfx_options(cards, n, options, 8);

		for (i = 0; i < count; i++)
			printf("%s\t%s\n", options[i].value, options[i].cards);
		return 0;
	}
	if (argc >= 2 && strcmp(argv[0], "packages") == 0) {
		char list[512], *word, *save = NULL;
		const char *problem;

		if (gfx_packages(cards, n, argv[1], argc >= 3 ? argv[2] : "linux-lts", list, sizeof list, &problem)) {
			fprintf(stderr, "%s\n", problem);
			return 1;
		}
		for (word = strtok_r(list, " ", &save); word; word = strtok_r(NULL, " ", &save))
			printf("%s\n", word);
		return 0;
	}
	return usage();
}

/* what a program prints, all of it; its status */
static int capture(const char *const *argv, char **out)
{
	char *buf = NULL;
	size_t len = 0, size = 0;
	int fds[2], status = -1;
	pid_t pid;

	*out = NULL;
	if (pipe(fds) != 0)
		return -1;
	pid = fork();
	if (pid == 0) {
		int null = open("/dev/null", O_RDWR);

		dup2(null, 0);
		dup2(fds[1], 1);
		dup2(null, 2);
		close(fds[0]);
		close(fds[1]);
		execvp(argv[0], (char *const *)argv);
		_exit(127);
	}
	close(fds[1]);
	for (;;) {
		ssize_t n;

		if (size - len < 65536) {
			char *bigger = realloc(buf, size = size * 2 + 65536);

			if (!bigger)
				break;
			buf = bigger;
		}
		n = read(fds[0], buf + len, size - len - 1);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		len += (size_t)n;
	}
	close(fds[0]);
	while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
	if (buf)
		buf[len] = '\0';
	*out = buf;
	return pid > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static const char *env(const char *name, const char *otherwise)
{
	const char *v = getenv(name);

	return v && *v ? v : otherwise;
}

/* a database of its own (wmos-packages sync): the live system's packages are not changed */
static int programs(const char *language)
{
	const char *db = env("WMOS_PACKAGES_DB", "/run/wmos-packages");
	char conf[PATH_MAX], *search, *groups, *list;
	const char *argv[] = { "pacman", "--config", conf, "--dbpath", db, "--logfile", "/dev/null", "-Ss", NULL };

	snprintf(conf, sizeof conf, "%s/pacman.conf", db);
	setenv("LC_ALL", "C.UTF-8", 1);
	if (capture(argv, &search) != 0 || !search) {
		free(search);
		fprintf(stderr, "pacman has no list of packages\n");
		return 1;
	}
	argv[7] = "-Sg";
	capture(argv, &groups);
	list = catalog_list(search, groups, env("WMOS_CATALOG", "/usr/share/swcatalog"), language);
	if (list)
		fputs(list, stdout);
	free(list);
	free(search);
	free(groups);
	return list ? 0 : 1;
}

int main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "gfx") == 0)
		return gfx(argc - 2, argv + 2);
	if (argc == 2 && strcmp(argv[1], "online") == 0)
		return online_check() ? 0 : 1;
	if (argc == 3 && strcmp(argv[1], "programs") == 0)
		return programs(argv[2]);
	return usage();
}

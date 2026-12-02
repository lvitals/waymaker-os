/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "online.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

/* the architecture of the mirrors' paths: this computer's */
static const char *arch(void)
{
	struct utsname u;

	return uname(&u) == 0 && strcmp(u.machine, "x86_64") == 0 ? "x86_64" : "i686";
}

/* "$name" in url, replaced */
static void replace(char *url, size_t size, const char *name, const char *value)
{
	char *at, rest[ONLINE_URL];

	while ((at = strstr(url, name)) != NULL) {
		snprintf(rest, sizeof rest, "%s", at + strlen(name));
		snprintf(at, size - (size_t)(at - url), "%s%s", value, rest);
	}
}

int online_urls(char urls[][ONLINE_URL], int max)
{
	const char *list = getenv("WMOS_MIRRORLIST_FILE");
	FILE *fp = fopen(list && *list ? list : "/etc/pacman.d/mirrorlist", "r");
	char line[1024];
	int n = 0;

	if (!fp)
		return 0;
	/* "Server = https://mirror/$repo/os/$arch" */
	while (n < max && fgets(line, sizeof line, fp)) {
		char *p = line;
		size_t len;

		if (strncmp(p, "Server", 6))
			continue;
		p += 6 + strspn(p + 6, " \t");
		if (*p != '=')
			continue;
		p += 1 + strspn(p + 1, " \t");
		len = strcspn(p, " \t\r\n");
		if (!len || len + 16 >= ONLINE_URL)
			continue;
		snprintf(urls[n], ONLINE_URL, "%.*s", (int)len, p);
		replace(urls[n], ONLINE_URL, "$repo", "core");
		replace(urls[n], ONLINE_URL, "$arch", arch());
		len = strlen(urls[n]);
		snprintf(urls[n] + len, ONLINE_URL - len, "/core.db");
		n++;
	}
	fclose(fp);
	return n;
}

void online_argv(const char *url, const char **argv)
{
	static const char *const curl[] = { "curl", "-fsIL", "-o", "/dev/null", "--connect-timeout", "4", "-m", "8" };
	int i;

	for (i = 0; i < 8; i++)
		argv[i] = curl[i];
	argv[i++] = url;
	argv[i] = NULL;
}

int online_check(void)
{
	char urls[ONLINE_TRIES][ONLINE_URL];
	int n = online_urls(urls, ONLINE_TRIES), i;

	for (i = 0; i < n; i++) {
		const char *argv[ONLINE_ARGS];
		int status = -1;
		pid_t pid;

		online_argv(urls[i], argv);
		pid = fork();
		if (pid == 0) {
			int null = open("/dev/null", O_RDWR);

			dup2(null, 0);
			dup2(null, 1);
			dup2(null, 2);
			execvp(argv[0], (char *const *)argv);
			_exit(127);
		}
		while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR)
			;
		if (pid > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0)
			return 1;
	}
	return 0;
}

/* Runs wmos-install and follows its progress.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "app.h"
#include "i18n.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define tr wmos_i18n_tr

static void set_percent(WMOSApp *app, int percent)
{
	char text[16];

	if (percent < app->percent)
		percent = app->percent;	/* never back */
	app->percent = percent > 100 ? 100 : percent;
	snprintf(text, sizeof text, "%d%%", app->percent);
	if (app->bar) {
		WMSetProgressIndicatorValue(app->bar, app->percent);
		WMSetLabelText(app->percent_label, text);
	}
}

static void show_elapsed(void *data)
{
	WMOSApp *app = data;
	long s = app->started ? (long)time(NULL) - app->started : 0;
	char text[96];

	snprintf(text, sizeof text, "%s: %02ld:%02ld", tr("elapsed"), s / 60, s % 60);
	if (app->elapsed_label)
		WMSetLabelText(app->elapsed_label, text);
}

void wmos_install_page(WMOSApp *app, WMBox *box)
{
	WMBox *line = WMCreateRowBox(box);

	app->stage_label = WMCreateLabel(line);
	WMSetLabelFont(app->stage_label, app->bold_font);
	WMSetLabelText(app->stage_label, tr(app->finished && !app->failed ? "stage_done" : "stage_start"));
	WMAddBoxWidget(line, app->stage_label, True, True);
	app->percent_label = WMCreateLabel(line);
	WMSetLabelFont(app->percent_label, app->title_font);
	WMSetLabelTextAlignment(app->percent_label, WARight);
	WMSetWidgetPreferredSize(app->percent_label, (unsigned)WMWidthOfString(app->title_font, "100% ", 5), 0);
	WMAddBoxWidget(line, app->percent_label, False, False);
	WMAddBoxWidget(box, line, False, True);

	app->bar = WMCreateProgressIndicator(box);
	WMSetProgressIndicatorMinValue(app->bar, 0);
	WMSetProgressIndicatorMaxValue(app->bar, 100);
	WMSetWidgetPreferredSize(app->bar, 0, 26);
	WMAddBoxWidget(box, app->bar, False, True);

	app->elapsed_label = WMCreateLabel(box);
	WMSetLabelTextColor(app->elapsed_label, WMSecondaryTextColor(app->scr));
	WMAddBoxWidget(box, app->elapsed_label, False, True);

	app->log = WMCreateText(box);
	WMSetTextHasVerticalScroller(app->log, True);
	WMSetTextEditable(app->log, False);
	WMSetTextDefaultFont(app->log, WMMonospaceFontOfSize(app->scr, 11));
	WMAddBoxWidget(box, app->log, True, True);

	set_percent(app, app->percent);
	show_elapsed(app);
}

/* "@@PROGRESS percent stage": the bar; anything else: the log */
void wmos_install_output(WMOSApp *app, const char *line)
{
	char stage[64], text[1100];
	int percent;

	if (sscanf(line, "@@PROGRESS %d %63s", &percent, stage) == 2) {
		set_percent(app, percent);
		if (app->stage_label)
			WMSetLabelText(app->stage_label, tr(stage));
		return;
	}
	if (app->log) {
		snprintf(text, sizeof text, "%s\n", line);
		WMAppendTextStream(app->log, text);
		WMScrollText(app->log, 100000);
	}
}

static void ended(WMOSApp *app)
{
	int status = 0;

	WMDeleteInputHandler(app->pipe_handler);
	close(app->pipe_fd);
	if (app->clock)
		WMDeleteTimerHandler(app->clock);
	app->clock = NULL;
	while (waitpid(app->child, &status, 0) < 0 && errno == EINTR)
		;
	app->finished = 1;
	app->failed = !(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	if (!app->failed)
		set_percent(app, 100);
	/* the page stays, with its log: only what surrounds it changes */
	WMSetLabelText(app->title, tr(app->failed ? "install_failed_title" : "install_done_title"));
	WMSetLabelText(app->hint, tr(app->failed ? "install_failed_body" : "install_done_body"));
	WMSetLabelText(app->stage_label, tr(app->failed ? "install_failed_title" : "stage_done"));
	wmos_enable_button(app->quit, True);
	wmos_enable_button(app->back, app->failed);
	wmos_enable_button(app->next, !app->failed);
	if (!app->failed)
		WMSetButtonText(app->quit, tr("close"));
	WMSetFocusToWidget(app->failed ? app->back : app->next);
	WMRelayoutWindow(app->win);
}

static void readable(int fd, int mask, void *data)
{
	WMOSApp *app = data;
	char buf[2048];
	ssize_t n = read(fd, buf, sizeof buf), i;

	(void)mask;
	if (n < 0 && (errno == EINTR || errno == EAGAIN))
		return;
	for (i = 0; i < n; i++) {
		if (buf[i] != '\n' && buf[i] != '\r' && app->line_len + 1 < sizeof app->line) {
			app->line[app->line_len++] = buf[i];
			continue;
		}
		app->line[app->line_len] = '\0';
		if (app->line_len)
			wmos_install_output(app, app->line);
		app->line_len = 0;
	}
	if (n <= 0)
		ended(app);
}

int wmos_backend_start(WMOSApp *app)
{
	static const char *const candidates[] = {
		"/usr/bin/wmos-install", "installer/scripts/wmos-install.sh", "scripts/wmos-install.sh", NULL
	};
	char path[] = "/tmp/wmos-config-XXXXXX";
	const char *script = getenv("WMOS_INSTALL_SCRIPT");
	int fds[2], fd, i;

	for (i = 0; !script && candidates[i]; i++)
		if (access(candidates[i], X_OK) == 0)
			script = candidates[i];
	if (!script)
		return -1;
	fd = mkstemp(path);	/* 0600: it holds passwords; wmos-install removes it */
	if (fd < 0)
		return -1;
	if (wmos_config_write(&app->cfg, fd) != 0 || pipe(fds) != 0) {
		unlink(path);
		return -1;
	}
	app->child = fork();
	if (app->child == 0) {
		int null = open("/dev/null", O_RDONLY);

		dup2(null, 0);
		dup2(fds[1], 1);
		dup2(fds[1], 2);
		close(fds[0]);
		close(fds[1]);
		execl(script, script, "--config", path, "--remove-config", (char *)NULL);
		_exit(127);
	}
	close(fds[1]);
	if (app->child < 0) {
		close(fds[0]);
		unlink(path);
		return -1;
	}
	fcntl(fds[0], F_SETFD, FD_CLOEXEC);
	app->pipe_fd = fds[0];
	app->percent = 0;
	app->line_len = 0;
	app->started = (long)time(NULL);
	set_percent(app, 0);
	app->pipe_handler = WMAddInputHandler(fds[0], WIReadMask, readable, app);
	app->clock = WMAddPersistentTimerHandler(1000, show_elapsed, app);
	return 0;
}

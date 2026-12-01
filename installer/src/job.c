/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "job.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define JOB_MAX (64u << 20)

static int job_end(Job *job)
{
	int status = 0;

	WMDeleteInputHandler(job->input);
	close(job->fd);
	while (waitpid(job->pid, &status, 0) < 0 && errno == EINTR)
		;
	job->pid = 0;
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void job_readable(int fd, int mask, void *data)
{
	Job *job = data;
	char buf[65536], *out;
	ssize_t n = read(fd, buf, sizeof buf);
	int status;

	(void)mask;
	if (n < 0 && (errno == EINTR || errno == EAGAIN))
		return;
	if (n > 0) {
		if (job->len + (size_t)n + 1 > job->size && job->size < JOB_MAX) {
			size_t size = (job->len + (size_t)n + 1) * 2;
			char *bigger = realloc(job->out, size);

			if (bigger) {
				job->out = bigger;
				job->size = size;
			}
		}
		if (job->len + (size_t)n + 1 <= job->size) {
			memcpy(job->out + job->len, buf, (size_t)n);
			job->len += (size_t)n;
		}
		return;
	}
	status = job_end(job);
	/* the next program of the same job may start in ended: it has an output of its own */
	out = job->out;
	if (out)
		out[job->len] = '\0';
	job->out = NULL;
	job->len = job->size = 0;
	if (job->ended) {
		char empty[1] = "";

		job->ended(status, out ? out : empty);
	}
	free(out);
}

int job_run(Job *job, const char *const *argv, int want_errors, void (*ended)(int, char *))
{
	int fds[2];

	if (job->pid || pipe(fds) != 0)
		return -1;
	job->pid = fork();
	if (job->pid == 0) {
		int null = open("/dev/null", O_RDWR);

		setpgid(0, 0);	/* a script is stopped with what it started */
		dup2(null, 0);
		dup2(fds[1], 1);
		dup2(want_errors ? fds[1] : null, 2);
		close(fds[0]);
		close(fds[1]);
		setenv("LC_ALL", "C.UTF-8", 1);
		execvp(argv[0], (char *const *)argv);
		_exit(127);
	}
	close(fds[1]);
	if (job->pid < 0) {
		job->pid = 0;
		close(fds[0]);
		return -1;
	}
	setpgid(job->pid, job->pid);
	fcntl(fds[0], F_SETFD, FD_CLOEXEC);
	job->fd = fds[0];
	job->len = 0;
	job->ended = ended;
	job->input = WMAddInputHandler(fds[0], WIReadMask, job_readable, job);
	return 0;
}

void job_cancel(Job *job)
{
	if (!job->pid)
		return;
	kill(-job->pid, SIGTERM);
	job_end(job);
	free(job->out);
	job->out = NULL;
	job->len = job->size = 0;
}

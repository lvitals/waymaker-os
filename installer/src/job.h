/* A program in the background: nothing waits for it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_JOB_H
#define WMOS_JOB_H

#include <WINGs/WUtil.h>

#include <stddef.h>
#include <sys/types.h>

typedef struct {
	pid_t pid;	/* 0: none is running */
	int fd;
	WMHandlerID input;
	char *out;
	size_t len, size;
	void (*ended)(int status, char *out);	/* out is the job's, and may be changed */
} Job;

/* no shell: the arguments are what they are; -1 when it is busy or cannot start */
int job_run(Job *job, const char *const *argv, int want_errors, void (*ended)(int status, char *out));
void job_cancel(Job *job);

#endif

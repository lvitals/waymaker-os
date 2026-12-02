/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "net.h"
#include "job.h"
#include "online.h"
#include "sysdata.h"

#include <WINGs/WUtil.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define REFRESH_MS 4000
#define CONNECTIONS "/etc/NetworkManager/system-connections"
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static Job reading, acting;

/* --- what nmcli says --- */

/* nmcli -t: fields split by ':', a ':' or '\' of a field after a '\' */
int net_split(char *line, char **fields, int max)
{
	char *in = line, *out = line;
	int n = 0;

	if (max < 1)
		return 0;
	fields[n++] = out;
	for (; *in; in++) {
		if (*in == '\\' && in[1]) {
			*out++ = *++in;
		} else if (*in == ':' && n < max) {
			*out++ = '\0';
			fields[n++] = out;
		} else {
			*out++ = *in;
		}
	}
	*out = '\0';
	return n;
}

static char *next_line(char **text)
{
	char *line = *text, *end;

	if (!line || !*line)
		return NULL;
	end = strchr(line, '\n');
	if (end)
		*end++ = '\0';
	*text = end;
	return line;
}

#define COPY(to, from) snprintf(to, sizeof to, "%s", from)

static NetState now, next;
static NetChanged *changed;
static void *changed_data;
static WMHandlerID timer;
static int step;

static void run_step(void);

static int parse_general(int status, char *out)
{
	char *f[2], *line = next_line(&out);

	next.running = status == 0 && line && net_split(line, f, 2) == 2 && strcmp(f[0], "running") == 0;
	next.radio = next.running && strcmp(f[1], "enabled") == 0;
	return next.running;
}

static int parse_devices(int status, char *out)
{
	char *line, *f[4];

	(void)status;
	while ((line = next_line(&out)) && next.device_count < NET_DEVICES) {
		NetDevice *d = &next.devices[next.device_count];

		if (net_split(line, f, 4) < 4 || (strcmp(f[1], "wifi") && strcmp(f[1], "ethernet")))
			continue;
		COPY(d->name, f[0]);
		COPY(d->type, f[1]);
		COPY(d->state, f[2]);
		COPY(d->connection, f[3]);
		next.device_count++;
	}
	return 1;
}

static int by_signal(const void *a, const void *b)
{
	const NetNetwork *x = a, *y = b;

	if (x->in_use != y->in_use)
		return y->in_use - x->in_use;
	if (x->signal != y->signal)
		return y->signal - x->signal;
	return strcmp(x->ssid, y->ssid);
}

/* one entry a network: the strongest of its access points */
static int parse_networks(int status, char *out)
{
	char *line, *f[4];
	int i;

	(void)status;
	while ((line = next_line(&out))) {
		NetNetwork *n = NULL;

		if (net_split(line, f, 4) < 4 || !*f[1])
			continue;
		for (i = 0; i < next.network_count; i++)
			if (strcmp(next.networks[i].ssid, f[1]) == 0)
				n = &next.networks[i];
		if (!n) {
			if (next.network_count == NET_NETWORKS)
				continue;
			n = &next.networks[next.network_count++];
			COPY(n->ssid, f[1]);
			COPY(n->security, f[3]);
		}
		if (atoi(f[2]) > n->signal)
			n->signal = atoi(f[2]);
		n->in_use |= *f[0] == '*';
	}
	qsort(next.networks, (size_t)next.network_count, sizeof next.networks[0], by_signal);
	return 1;
}

static int parse_saved(int status, char *out)
{
	char *line, *f[3];
	int i;

	(void)status;
	while ((line = next_line(&out))) {
		if (net_split(line, f, 3) < 3 || strcmp(f[2], "802-11-wireless"))
			continue;
		for (i = 0; i < next.network_count; i++)
			if (strcmp(next.networks[i].ssid, f[0]) == 0) {
				next.networks[i].saved = 1;
				COPY(next.networks[i].uuid, f[1]);
			}
	}
	return 1;
}

static int parse_addresses(int status, char *out)
{
	char *line, *f[2];

	(void)status;
	while ((line = next_line(&out))) {
		if (net_split(line, f, 2) < 2)
			continue;
		if (strncmp(f[0], "IP4.ADDRESS", 11) == 0 && !*next.address)
			COPY(next.address, f[1]);
		else if (strcmp(f[0], "IP4.GATEWAY") == 0)
			COPY(next.gateway, f[1]);
		else if (strncmp(f[0], "IP4.DNS", 7) == 0 && strlen(next.dns) + strlen(f[1]) + 3 < sizeof next.dns) {
			if (*next.dns)
				strcat(next.dns, ", ");
			strcat(next.dns, f[1]);
		}
	}
	return 1;
}

static int parse_online(int status, char *out)
{
	(void)out;
	next.online = status == 0;
	return 1;
}

static const char *const read_general[] = { "nmcli", "-t", "-f", "RUNNING,WIFI", "general", NULL };
static const char *const read_devices[] = { "nmcli", "-t", "-f", "DEVICE,TYPE,STATE,CONNECTION", "device", NULL };
static const char *const read_networks[] = {
	"nmcli", "-t", "-f", "IN-USE,SSID,SIGNAL,SECURITY", "device", "wifi", "list", "--rescan", "no", NULL
};
static const char *const read_saved[] = { "nmcli", "-t", "-f", "NAME,UUID,TYPE", "connection", "show", NULL };
static const char *read_addresses[] = {
	"nmcli", "-t", "-f", "IP4.ADDRESS,IP4.GATEWAY,IP4.DNS", "device", "show", NULL, NULL
};
/* curl, on the first mirrors one after the other, until one answers */
static const char *read_online[ONLINE_ARGS];
static char mirrors[ONLINE_TRIES][ONLINE_URL];
static int mirror_count, mirror;

static const struct {
	const char *const *argv;
	int (*parse)(int status, char *out);	/* 0: the next ones of NetworkManager make no sense */
} steps[] = {
	{ read_general, parse_general }, { read_devices, parse_devices }, { read_networks, parse_networks },
	{ read_saved, parse_saved }, { read_addresses, parse_addresses }, { read_online, parse_online },
};

static const NetDevice *find(const NetState *s, const char *type, int only_connected)
{
	int i;

	for (i = 0; i < s->device_count; i++)
		if ((!type || strcmp(s->devices[i].type, type) == 0) &&
		    (!only_connected || net_connected(&s->devices[i])))
			return &s->devices[i];
	return NULL;
}

static void step_ended(int status, char *out)
{
	/* that mirror did not answer: the next one is asked */
	if (steps[step].argv == read_online && status != 0 && ++mirror < mirror_count) {
		run_step();
		return;
	}
	if (!steps[step].parse(status, out))
		step = COUNT(steps) - 2;
	step++;
	run_step();
}

static void run_step(void)
{
	for (; step < COUNT(steps); step++) {
		if (steps[step].argv == read_addresses) {
			const NetDevice *d = find(&next, NULL, 1);

			if (!d)
				continue;
			read_addresses[6] = d->name;
		}
		if (steps[step].argv == read_online && mirror == 0) {
			/* shown already: without a connection the answer takes a while */
			now = next;
			if (changed)
				changed(changed_data);
			mirror_count = online_urls(mirrors, ONLINE_TRIES);
			if ((next.running && !find(&next, NULL, 1)) || !mirror_count) {
				next.online = 0;
				continue;
			}
		}
		if (steps[step].argv == read_online)
			online_argv(mirrors[mirror], read_online);
		if (job_run(&reading, steps[step].argv, 0, step_ended) == 0)
			return;
	}
	now = next;
	if (changed)
		changed(changed_data);
}

static void read_now(void)
{
	if (reading.pid)
		return;
	memset(&next, 0, sizeof next);
	next.online = now.online;
	step = mirror = 0;
	run_step();
}

static void tick(void *data)
{
	(void)data;
	if (!acting.pid)
		read_now();
}

void net_start(NetChanged *fn, void *data)
{
	static int known;

	if (!known) {
		now.online = -1;
		known = 1;
	}
	changed = fn;
	changed_data = data;
	if (!timer)
		timer = WMAddPersistentTimerHandler(REFRESH_MS, tick, NULL);
	read_now();
}

/* an action goes on (a connection coming up); nobody is told */
void net_stop(void)
{
	if (timer)
		WMDeleteTimerHandler(timer);
	timer = NULL;
	changed = NULL;
	job_cancel(&reading);
}

const NetState *net_state(void) { return &now; }
int net_busy(void) { return acting.pid != 0; }
const NetDevice *net_device(const char *type) { return find(&now, type, 0); }

int net_connected(const NetDevice *d)
{
	/* "connecting (...)" is not */
	return strcmp(d->state, "connected") == 0 || strncmp(d->state, "connected (", 11) == 0;
}

/* --- what is asked of NetworkManager --- */
static struct {
	NetDone *done;
	void *data;
	char path[160], uuid[40];	/* of the connection being made */
	int stage;
} act;

static void finish(int status, char *out)
{
	const char *problem = "";

	if (status != 0) {
		char *line = next_line(&out);

		problem = line && *line ? line : "nmcli";
		if (strncmp(problem, "Error: ", 7) == 0)
			problem += 7;
	}
	if (act.done && changed)	/* the page is still there */
		act.done(problem, act.data);
	read_now();
}

static void ask(const char *const *argv, NetDone *done, void *data)
{
	if (acting.pid)
		return;
	act.done = done;
	act.data = data;
	job_cancel(&reading);
	if (job_run(&acting, argv, 1, finish) != 0)
		finish(-1, NULL);
}

void net_radio(int on, NetDone *done, void *data)
{
	const char *argv[] = { "nmcli", "radio", "wifi", on ? "on" : "off", NULL };

	ask(argv, done, data);
}

void net_rescan(NetDone *done, void *data)
{
	const char *argv[] = { "nmcli", "device", "wifi", "rescan", NULL };

	ask(argv, done, data);
}

void net_connect_device(const char *device, NetDone *done, void *data)
{
	const char *argv[] = { "nmcli", "-w", "45", "device", "connect", device, NULL };

	ask(argv, done, data);
}

void net_disconnect_device(const char *device, NetDone *done, void *data)
{
	const char *argv[] = { "nmcli", "device", "disconnect", device, NULL };

	ask(argv, done, data);
}

void net_forget(const char *uuid, NetDone *done, void *data)
{
	const char *argv[] = { "nmcli", "connection", "delete", "uuid", uuid, NULL };

	ask(argv, done, data);
}

/* a value of a NetworkManager keyfile, as nmcli --offline writes it; list: an SSID, where ';' separates bytes */
void net_keyfile_escape(char *out, size_t size, const char *value, int list)
{
	size_t n = 0;
	const char *p;

	for (p = value; *p && n + 4 < size; p++) {
		if (list && *p == ';')
			out[n++] = '\\', out[n++] = '\\', out[n++] = ';';
		else if (*p == '\\')
			out[n++] = '\\', out[n++] = *p;
		else if (*p == ' ' && (p == value || !p[1]))
			out[n++] = '\\', out[n++] = 's';
		else if (*p != '\n' && *p != '\r')
			out[n++] = *p;
	}
	out[n] = '\0';
}

static int make_uuid(char *uuid, size_t size)
{
	FILE *fp = fopen("/proc/sys/kernel/random/uuid", "r");
	int ok = fp && fgets(uuid, (int)size, fp);

	if (fp)
		fclose(fp);
	if (ok)
		uuid[strcspn(uuid, "\n")] = '\0';
	return ok ? 0 : -1;
}

static void join_ended(int status, char *out)
{
	/* a wrong password is not kept: the next one is asked afresh */
	if (status != 0 && act.stage == 1) {
		static char message[512];
		const char *argv[] = { "nmcli", "connection", "delete", "uuid", act.uuid, NULL };
		char *line = next_line(&out);

		snprintf(message, sizeof message, "%s", line ? line : "nmcli");
		act.stage = 2;
		if (job_run(&acting, argv, 0, join_ended) == 0) {
			acting.ended = NULL;
			if (act.done && changed)
				act.done(strncmp(message, "Error: ", 7) ? message : message + 7, act.data);
			return;
		}
	}
	if (status == 0 && act.stage == 0) {
		const char *argv[] = { "nmcli", "-w", "45", "connection", "up", "uuid", act.uuid, NULL };

		act.stage = 1;
		if (job_run(&acting, argv, 1, join_ended) == 0)
			return;
	}
	finish(status, out);
}

/*
 * The connection is a file only root can read, as NetworkManager keeps
 * them: a password never is an argument other programs can see.
 */
void net_join(const char *ssid, const char *security, const char *password, int hidden, NetDone *done, void *data)
{
	char id[300], name[400], secret[300], text[1600];
	const char *argv[] = { "nmcli", "connection", "load", act.path, NULL };
	int i, fd, n;
	size_t len;

	if (acting.pid)
		return;
	act.done = done;
	act.data = data;
	act.stage = 0;
	for (i = 0; i < now.network_count; i++)
		if (strcmp(now.networks[i].ssid, ssid) == 0 && now.networks[i].saved && !(password && *password)) {
			const char *up[] = { "nmcli", "-w", "45", "connection", "up", "uuid", now.networks[i].uuid, NULL };

			ask(up, done, data);
			return;
		}
	if (make_uuid(act.uuid, sizeof act.uuid) != 0) {
		finish(-1, NULL);
		return;
	}
	snprintf(act.path, sizeof act.path, "%s/%s.nmconnection", CONNECTIONS, act.uuid);
	net_keyfile_escape(id, sizeof id, ssid, 0);
	net_keyfile_escape(name, sizeof name, ssid, 1);
	net_keyfile_escape(secret, sizeof secret, password ? password : "", 0);
	n = snprintf(text, sizeof text, "[connection]\nid=%s\nuuid=%s\ntype=wifi\n\n[wifi]\nmode=infrastructure\nssid=%s\n%s",
		     id, act.uuid, name, hidden ? "hidden=true\n" : "");
	if (*secret && strstr(security, "WEP"))
		n += snprintf(text + n, sizeof text - (size_t)n, "\n[wifi-security]\nkey-mgmt=none\nwep-key0=%s\n", secret);
	else if (*secret)
		n += snprintf(text + n, sizeof text - (size_t)n, "\n[wifi-security]\nkey-mgmt=%s\npsk=%s\n",
			      strstr(security, "WPA3") && !strstr(security, "WPA2") ? "sae" : "wpa-psk", secret);
	n += snprintf(text + n, sizeof text - (size_t)n, "\n[ipv4]\nmethod=auto\n\n[ipv6]\nmethod=auto\n");
	len = (size_t)n;
	fd = open(act.path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0 || write(fd, text, len) != (ssize_t)len) {
		char problem[256];

		snprintf(problem, sizeof problem, "%s: %s", act.path, strerror(errno));
		if (fd >= 0)
			close(fd);
		memset(text, 0, sizeof text);
		memset(secret, 0, sizeof secret);
		finish(1, problem);
		return;
	}
	close(fd);
	memset(text, 0, sizeof text);
	memset(secret, 0, sizeof secret);
	job_cancel(&reading);
	if (job_run(&acting, argv, 1, join_ended) != 0)
		finish(-1, NULL);
}

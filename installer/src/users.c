/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "users.h"

#include <stdio.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define SHORTEST_PASSWORD 4

void users_init(WMOSUsers *u)
{
	memset(u, 0, sizeof *u);
	u->count = 1;
	u->user[0].admin = 1;
}

int users_add(WMOSUsers *u)
{
	if (u->count == USERS_MAX)
		return -1;
	memset(&u->user[u->count], 0, sizeof u->user[0]);
	return u->count++;
}

int users_remove(WMOSUsers *u, int i)
{
	if (i < 0 || i >= u->count || u->count < 2)
		return 0;
	u->count--;
	memmove(&u->user[i], &u->user[i + 1], sizeof u->user[0] * (size_t)(u->count - i));
	/* nothing of a password stays behind */
	memset(&u->user[u->count], 0, sizeof u->user[0]);
	return 1;
}

int users_find(const WMOSUsers *u, const char *login)
{
	int i;

	for (i = 0; i < u->count; i++)
		if (*login && strcmp(u->user[i].login, login) == 0)
			return i;
	return -1;
}

/* the accounts of the system, and names that would pass for one */
static int is_taken(const char *login)
{
	static const char *const names[] = {
		"root", "bin", "daemon", "mail", "ftp", "http", "nobody", "dbus", "wdm", "seat", "git", "avahi", "colord",
		"polkitd", "rtkit", "uuidd", "tss", "alpm", "cups", "dnsmasq", "geoclue", "nm-openvpn", "systemd", "admin",
		"wheel", "users", "audio", "video", "input", "storage", "network", "power", "games", "sys", "adm", "tty",
		"disk", "lp", "kvm", "render", "sgx", "utmp", "log", "proc", "ident", "lock", "uucp", "optical", "scanner",
	};
	int i;

	for (i = 0; i < COUNT(names); i++)
		if (strcmp(names[i], login) == 0)
			return 1;
	return strncmp(login, "systemd-", 8) == 0;
}

int user_login_valid(const char *login)
{
	size_t n = strlen(login);

	return n > 0 && n < USER_LOGIN && login[0] >= 'a' && login[0] <= 'z' &&
		strspn(login, "abcdefghijklmnopqrstuvwxyz0123456789_-") == n && !is_taken(login);
}

/* it goes to a field of /etc/passwd, where ':' and ',' have a meaning */
int user_name_valid(const char *name)
{
	const unsigned char *p;

	for (p = (const unsigned char *)name; *p; p++)
		if (*p < 0x20 || *p == 0x7F || *p == ':' || *p == ',' || *p == '=')
			return 0;
	return strlen(name) < USER_NAME;
}

/* the letter under an accent, of the Latin ones (U+00C0 to U+017F); 0: none */
static char plain_letter(unsigned c)
{
	static const char latin1[] = "aaaaaaaceeeeiiiidnooooo*ouuuuypsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
	static const char extended[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrr"
				       "ssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

	if (c >= 0xC0 && c <= 0xFF)
		return latin1[c - 0xC0];
	if (c >= 0x100 && c < 0x100 + sizeof extended - 1)
		return extended[c - 0x100];
	return 0;
}

/* the first word, in letters a login can have */
static void login_of(const char *name, char *buf, size_t size)
{
	const unsigned char *p = (const unsigned char *)name;
	size_t n = 0;

	while (*p == ' ')
		p++;
	while (*p && *p != ' ' && n + 1 < size) {
		char c = 0;

		if (*p < 0x80) {
			c = (char)(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
			p++;
		} else if (*p >= 0xC3 && *p <= 0xC5 && (p[1] & 0xC0) == 0x80) {
			c = plain_letter(((unsigned)*p & 31) << 6 | (p[1] & 63));
			p += 2;
		} else {
			p++;
		}
		if ((c >= 'a' && c <= 'z') || (n && c >= '0' && c <= '9'))
			buf[n++] = c;
	}
	buf[n] = '\0';
}

void users_suggest_login(const WMOSUsers *u, int i, const char *name, char *buf, size_t size)
{
	char base[USER_LOGIN - 3];
	int k, other;

	login_of(name, base, sizeof base);
	snprintf(buf, size, "%s", base);
	for (k = 2; *base && k < 100; k++) {
		other = users_find(u, buf);
		if ((other < 0 || other == i) && user_login_valid(buf))
			return;
		snprintf(buf, size, "%s%d", base, k);
	}
}

int users_have_admin(const WMOSUsers *u)
{
	int i, yes = 0;

	for (i = 0; i < u->count; i++)
		yes |= u->user[i].admin;
	return yes;
}

const char *users_check(const WMOSUsers *u, int *who)
{
	int i;

	for (i = 0; i < u->count; i++) {
		const WMOSUser *p = &u->user[i];

		*who = i;
		if (!user_name_valid(p->name))
			return "bad_fullname";
		if (!user_login_valid(p->login))
			return "bad_username";
		if (users_find(u, p->login) != i)
			return "us_same_login";
		if (p->later)
			continue;
		if (!*p->password)
			return "us_need_password";
		if (strlen(p->password) < SHORTEST_PASSWORD)
			return "short_password";
		if (strcmp(p->password, p->again))
			return "password_mismatch";
	}
	*who = -1;
	return NULL;
}

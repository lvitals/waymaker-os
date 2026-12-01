/* The people who will use the computer. No widgets here.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_USERS_H
#define WMOS_USERS_H

#include <stddef.h>

enum { USERS_MAX = 16, USER_NAME = 128, USER_LOGIN = 33, USER_PASSWORD = 256, USER_FACE = 32 };

typedef struct {
	char name[USER_NAME];	/* the full one */
	char login[USER_LOGIN];
	char face[USER_FACE];	/* of the pictures of the installer (faces.h); "": none */
	char password[USER_PASSWORD], again[USER_PASSWORD];
	int admin;
	int later;	/* the password is chosen at the first login */
	int own_login;	/* typed, not made from the name */
} WMOSUser;

typedef struct {
	WMOSUser user[USERS_MAX];
	int count;
} WMOSUsers;

/* one administrator, to be filled in */
void users_init(WMOSUsers *u);
/* the new one's index, -1 when there is no room */
int users_add(WMOSUsers *u);
/* the last one stays */
int users_remove(WMOSUsers *u, int i);
int users_find(const WMOSUsers *u, const char *login);

int user_login_valid(const char *login);
int user_name_valid(const char *name);
/* a login from a full name ("José da Silva": "jose"), another one when somebody has it */
void users_suggest_login(const WMOSUsers *u, int i, const char *name, char *buf, size_t size);
/* NULL when all is well; else the key of a text, and who it is about (-1: everybody) */
const char *users_check(const WMOSUsers *u, int *who);
int users_have_admin(const WMOSUsers *u);

#endif

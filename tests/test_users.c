/* The users, the JSON they are kept in, their pictures.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../installer/src/config.h"
#include "../installer/src/json.h"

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

static void says(const char *got, const char *want, const char *what)
{
	if (strcmp(got ? got : "", want))
		printf("FAIL: %s: %s instead of %s\n", what, got ? got : "ok", want);
	failures += strcmp(got ? got : "", want) != 0;
}

static void login(const char *name, const char *want)
{
	WMOSUsers u;
	char got[USER_LOGIN];

	users_init(&u);
	users_suggest_login(&u, 0, name, got, sizeof got);
	says(got, want, name);
}

static void json(void)
{
	static const char *const bad[] = {
		"", "{", "[", "\"", "{\"a\"}", "{\"a\":}", "{\"a\":1,}", "[1,]", "{a:1}", "nul", "\"\\x\"", "\"\\u12\"",
		"\"\\ud800\"", "\"\\u0000\"", "{} x", "\"a\nb\"", "{\"a\":1 \"b\":2}",
	};
	char deep[400], text[256];
	JsonValue *v;
	size_t i;
	unsigned seed;

	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		v = json_parse(bad[i]);
		check(v == NULL, bad[i]);
		json_free(v);
	}
	memset(deep, '[', sizeof deep - 1);
	deep[sizeof deep - 1] = '\0';
	check(json_parse(deep) == NULL, "too deep");
	v = json_parse(" { \"a\" : \"q\\\"\\\\\\/\\u00e7\\ud83d\\ude00\\n\", \"n\":-1.5e3, \"t\":true, \"z\":null, \"l\":[{},[],\"x\"] } ");
	check(v != NULL, "parsed");
	says(json_text(v, "a"), "q\"\\/\xc3\xa7\xf0\x9f\x98\x80\n", "a string");
	says(json_text(v, "n"), "-1.5e3", "a number");
	says(json_text(v, "t"), "true", "a boolean");
	says(json_text(v, "z"), "", "null");
	says(json_text(v, "none"), "", "missing");
	check(json_get(v, "l")->kind == JsonArray && json_get(v, "l")->child->next->next->next == NULL, "a list");
	json_free(v);
	/* anything: an answer, never a crash */
	for (seed = 1; seed <= 20000; seed++) {
		static const char letters[] = "{}[]\":,\\u0e1 truefalsn\xc3";
		size_t n;

		srand(seed);
		n = (size_t)(rand() % 60);
		for (i = 0; i < n; i++)
			text[i] = letters[rand() % (int)(sizeof letters - 1)];
		text[n] = '\0';
		json_free(json_parse(text));
	}
}

static void rules(void)
{
	WMOSUsers u;
	int who;
	WMOSUser *p;

	login("José da Silva", "jose");
	login("  Ana", "ana");
	login("Łukasz", "lukasz");
	login("Şule", "sule");
	login("Čapek", "capek");
	login("Ñandú", "nandu");
	login("Žofie", "zofie");
	login("Root", "root2");
	login("日本", "");
	login("42", "");
	login("R2 D2", "r2");
	login("Maximilianomaximilianomaximilianomax", "maximilianomaximilianomaximil");
	check(user_login_valid("a") && user_login_valid("maria-2_x"), "valid logins");
	check(!user_login_valid("") && !user_login_valid("Maria") && !user_login_valid("2x") && !user_login_valid("a b") &&
	      !user_login_valid("root") && !user_login_valid("wdm") && !user_login_valid("systemd-x") &&
	      !user_login_valid("a:b") && !user_login_valid("../x") &&
	      !user_login_valid("a12345678901234567890123456789012"), "invalid logins");
	check(user_name_valid("José \"Zé\" $(x)") && !user_name_valid("a:b") && !user_name_valid("a,b") &&
	      !user_name_valid("a=b") && !user_name_valid("a\nb"), "full names");

	users_init(&u);
	check(u.count == 1 && u.user[0].admin, "one administrator");
	says(users_check(&u, &who), "bad_username", "nothing filled in");
	p = &u.user[0];
	strcpy(p->login, "ana");
	says(users_check(&u, &who), "us_need_password", "no password");
	strcpy(p->password, "abc");
	says(users_check(&u, &who), "short_password", "a short one");
	strcpy(p->password, "abcd");
	says(users_check(&u, &who), "password_mismatch", "not repeated");
	strcpy(p->again, "abcd");
	says(users_check(&u, &who), "", "complete");
	check(users_add(&u) == 1 && !u.user[1].admin, "another, no administrator");
	strcpy(u.user[1].login, "ana");
	u.user[1].later = 1;
	says(users_check(&u, &who), "us_same_login", "the same login");
	check(who == 1, "it is about the second one");
	users_suggest_login(&u, 1, "Ana", u.user[1].login, sizeof u.user[1].login);
	says(u.user[1].login, "ana2", "another login is suggested");
	says(users_check(&u, &who), "", "a password chosen later");
	u.user[0].admin = 0;
	check(!users_have_admin(&u), "nobody administers");
	check(users_remove(&u, 0) && u.count == 1 && strcmp(u.user[0].login, "ana2") == 0, "removed");
	check(!*u.user[1].password, "no password stays behind");
	check(!users_remove(&u, 0), "the last one stays");
	while (users_add(&u) >= 0)
		;
	check(u.count == USERS_MAX, "full");
}

static void kept(void)
{
	static WMOSConfig a, b;
	char path[] = "/tmp/wmosusersXXXXXX";
	int fd = mkstemp(path);
	FILE *fp;

	close(fd);
	wmos_config_init(&a);
	strcpy(a.users.user[0].login, "ana");
	strcpy(a.users.user[0].name, "Ana \"A\" \\ Müller");
	strcpy(a.users.user[0].face, "fox");
	strcpy(a.users.user[0].password, "q\"\\'$(x) é:");
	users_add(&a.users);
	strcpy(a.users.user[1].login, "bia");
	strcpy(a.users.user[1].password, "must not be written");
	a.users.user[1].later = 1;
	wmos_set(&a, "root_password", "true");
	check(wmos_config_save_json(&a, path) == 0, "written");
	wmos_config_init(&b);
	check(wmos_config_load_json(&b, path) == 0, "read");
	check(b.users.count == 2 && strcmp(b.users.user[0].name, a.users.user[0].name) == 0 &&
	      strcmp(b.users.user[0].password, a.users.user[0].password) == 0 && b.users.user[0].admin &&
	      strcmp(b.users.user[0].face, "fox") == 0, "the same user");
	check(b.users.user[1].later && !b.users.user[1].admin && !*b.users.user[1].password, "the one without a password");
	check(wmos_is(&b, "root_password", "true"), "a password that is a word of JSON");
	fp = fopen(path, "w");
	fputs("{\"hostname\": \"x\", \"users\": []}", fp);
	fclose(fp);
	check(wmos_config_load_json(&b, path) == 0 && b.users.count == 1, "there is always one");
	fp = fopen(path, "w");
	fputs("{\"hostname\": ", fp);
	fclose(fp);
	check(wmos_config_load_json(&b, path) != 0, "what is no JSON is refused");
	unlink(path);
}

int main(void)
{
	json();
	rules();
	kept();
	return failures != 0;
}

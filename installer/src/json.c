/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "json.h"

#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 32

typedef struct {
	const char *p;
	int depth;
} Reader;

static JsonValue *value(Reader *r);

static void space(Reader *r) { r->p += strspn(r->p, " \t\r\n"); }

static int hex4(const char *p, unsigned *out)
{
	int i;

	for (*out = 0, i = 0; i < 4; i++) {
		char c = p[i];
		unsigned d = c >= '0' && c <= '9' ? (unsigned)(c - '0') : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10) :
			c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10) : 16;

		if (d == 16)
			return 0;
		*out = *out * 16 + d;
	}
	return 1;
}

static char *utf8(char *o, unsigned c)
{
	if (c < 0x80) {
		*o++ = (char)c;
	} else if (c < 0x800) {
		*o++ = (char)(0xC0 | c >> 6);
		*o++ = (char)(0x80 | (c & 63));
	} else if (c < 0x10000) {
		*o++ = (char)(0xE0 | c >> 12);
		*o++ = (char)(0x80 | (c >> 6 & 63));
		*o++ = (char)(0x80 | (c & 63));
	} else {
		*o++ = (char)(0xF0 | c >> 18);
		*o++ = (char)(0x80 | (c >> 12 & 63));
		*o++ = (char)(0x80 | (c >> 6 & 63));
		*o++ = (char)(0x80 | (c & 63));
	}
	return o;
}

/* never longer than it is written */
static char *string(Reader *r)
{
	static const char from[] = "\"\\/bfnrt", to[] = "\"\\/\b\f\n\r\t";
	const char *p = r->p;
	char *out, *o;
	int bad = 0;

	if (*p++ != '"')
		return NULL;
	o = out = malloc(strlen(p) + 1);
	while (out && !bad && *p && *p != '"') {
		const char *at;
		unsigned c, low;

		if ((unsigned char)*p < 0x20) {
			bad = 1;
			continue;
		}
		if (*p != '\\') {
			*o++ = *p++;
			continue;
		}
		p++;
		if (*p == 'u' && hex4(p + 1, &c)) {
			p += 5;
			if (c >= 0xD800 && c < 0xDC00 && p[0] == '\\' && p[1] == 'u' && hex4(p + 2, &low) &&
			    low >= 0xDC00 && low < 0xE000) {
				c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
				p += 6;
			}
			/* the end of a C string, half of a character */
			bad = c == 0 || (c >= 0xD800 && c < 0xE000);
			if (!bad)
				o = utf8(o, c);
		} else if (*p && (at = strchr(from, *p)) != NULL) {
			*o++ = to[at - from];
			p++;
		} else {
			bad = 1;
		}
	}
	if (!out || bad || *p != '"') {
		free(out);
		return NULL;
	}
	*o = '\0';
	r->p = p + 1;
	return out;
}

/* what is between the brackets of an array or an object */
static int members(Reader *r, JsonValue *v, char end)
{
	JsonValue **last = &v->child;

	r->p++;
	space(r);
	if (*r->p == end) {
		r->p++;
		return 1;
	}
	for (;;) {
		char *key = NULL;

		space(r);
		if (end == '}') {
			key = string(r);
			space(r);
			if (!key || *r->p != ':') {
				free(key);
				return 0;
			}
			r->p++;
		}
		*last = value(r);
		if (!*last) {
			free(key);
			return 0;
		}
		(*last)->key = key;
		last = &(*last)->next;
		space(r);
		if (*r->p == end) {
			r->p++;
			return 1;
		}
		if (*r->p++ != ',')
			return 0;
	}
}

static int word(Reader *r, JsonValue *v, JsonKind kind, size_t n)
{
	v->kind = kind;
	v->text = malloc(n + 1);
	if (!v->text)
		return 0;
	memcpy(v->text, r->p, n);
	v->text[n] = '\0';
	r->p += n;
	return 1;
}

static JsonValue *value(Reader *r)
{
	JsonValue *v = calloc(1, sizeof *v);
	int ok = 0;

	if (!v)
		return NULL;
	space(r);
	if (++r->depth > MAX_DEPTH) {
		ok = 0;
	} else if (*r->p == '{' || *r->p == '[') {
		v->kind = *r->p == '{' ? JsonObject : JsonArray;
		ok = members(r, v, *r->p == '{' ? '}' : ']');
	} else if (*r->p == '"') {
		v->kind = JsonString;
		v->text = string(r);
		ok = v->text != NULL;
	} else if (strncmp(r->p, "true", 4) == 0) {
		ok = word(r, v, JsonBool, 4);
	} else if (strncmp(r->p, "false", 5) == 0) {
		ok = word(r, v, JsonBool, 5);
	} else if (strncmp(r->p, "null", 4) == 0) {
		ok = word(r, v, JsonNull, 4);
	} else if (strspn(r->p, "-+.0123456789eE")) {
		ok = word(r, v, JsonNumber, strspn(r->p, "-+.0123456789eE"));
	}
	r->depth--;
	if (!ok) {
		json_free(v);
		return NULL;
	}
	return v;
}

JsonValue *json_parse(const char *text)
{
	Reader r = { text, 0 };
	JsonValue *v = value(&r);

	space(&r);
	if (v && *r.p) {
		json_free(v);
		v = NULL;
	}
	return v;
}

void json_free(JsonValue *v)
{
	while (v) {
		JsonValue *next = v->next;

		json_free(v->child);
		/* it may have been a password */
		if (v->text)
			memset(v->text, 0, strlen(v->text));
		free(v->text);
		free(v->key);
		free(v);
		v = next;
	}
}

const JsonValue *json_get(const JsonValue *object, const char *key)
{
	const JsonValue *v;

	for (v = object && object->kind == JsonObject ? object->child : NULL; v; v = v->next)
		if (strcmp(v->key, key) == 0)
			return v;
	return NULL;
}

const char *json_text(const JsonValue *object, const char *key)
{
	const JsonValue *v = json_get(object, key);

	return v && v->text && v->kind != JsonNull ? v->text : "";
}

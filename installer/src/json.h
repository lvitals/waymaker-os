/* A reader of JSON: one document, kept whole.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef WMOS_JSON_H
#define WMOS_JSON_H

typedef enum { JsonNull, JsonBool, JsonNumber, JsonString, JsonArray, JsonObject } JsonKind;

typedef struct JsonValue JsonValue;
struct JsonValue {
	JsonKind kind;
	char *key;	/* in an object */
	char *text;	/* a string; a number or a boolean as it is written */
	JsonValue *child, *next;	/* of an array or an object */
};

/* NULL when it is not JSON */
JsonValue *json_parse(const char *text);
void json_free(JsonValue *v);
const JsonValue *json_get(const JsonValue *object, const char *key);
/* the text of a member; "" when it is not there */
const char *json_text(const JsonValue *object, const char *key);

#endif

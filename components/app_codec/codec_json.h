// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Minimal pull scanner over a JSON buffer (private to app_codec). It walks the
 * text once without building a tree, so a 200 KB aircraft list needs no extra
 * memory. Any syntax error or the end of input sets `err`; every function then
 * returns false, which ends the caller's loops. */

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *p, *end;
    bool err;
} js_t;

typedef enum { JS_NONE, JS_OBJECT, JS_ARRAY, JS_STRING, JS_NUMBER, JS_TRUE, JS_FALSE, JS_NULL } js_type_t;

void js_init(js_t *j, const char *text, size_t len);
/** Type of the next value (without consuming it). */
js_type_t js_peek(js_t *j);
/** Consume '{' or '['. */
bool js_enter(js_t *j, char open);
/** Next member of the current object: writes the key (truncated to cap) and
 *  stops before the value. False at '}' (consumed) or on error. */
bool js_next_key(js_t *j, char *key, size_t cap);
/** Next element of the current array; false at ']' (consumed) or on error. */
bool js_next_item(js_t *j);
/** Read a string value (basic escapes decoded, other \u as '?'), truncated to cap. */
bool js_string(js_t *j, char *out, size_t cap);
/** Read a number value. */
bool js_number(js_t *j, double *out);
/** Skip any value, nested ones included. */
bool js_skip(js_t *j);
/** Number, or the fallback when the value is of another type (skipped). */
double js_number_or(js_t *j, double fallback, bool *is_number);

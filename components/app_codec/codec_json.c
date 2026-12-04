// SPDX-License-Identifier: Apache-2.0
#include "codec_json.h"

#include <stdlib.h>
#include <string.h>

#define NUMBER_MAX 32   /* longest number literal accepted */

void js_init(js_t *j, const char *text, size_t len)
{
    j->p = text;
    j->end = text + len;
    j->err = !text;
}

static void ws(js_t *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) {
        ++j->p;
    }
    if (j->p >= j->end) {
        j->err = true;
    }
}

js_type_t js_peek(js_t *j)
{
    if (j->err) {
        return JS_NONE;
    }
    ws(j);
    if (j->err) {
        return JS_NONE;
    }
    switch (*j->p) {
    case '{': return JS_OBJECT;
    case '[': return JS_ARRAY;
    case '"': return JS_STRING;
    case 't': return JS_TRUE;
    case 'f': return JS_FALSE;
    case 'n': return JS_NULL;
    default:
        return (*j->p == '-' || (*j->p >= '0' && *j->p <= '9')) ? JS_NUMBER : JS_NONE;
    }
}

bool js_enter(js_t *j, char open)
{
    if (js_peek(j) == JS_NONE || *j->p != open) {
        j->err = true;
        return false;
    }
    ++j->p;
    return true;
}

/* Shared by objects and arrays: at the closing bracket return false, else
 * step over one separating comma. */
static bool next_member(js_t *j, char close)
{
    ws(j);
    if (j->err) {
        return false;
    }
    if (*j->p == close) {
        ++j->p;
        return false;
    }
    if (*j->p == ',') {
        ++j->p;
        ws(j);
    }
    return !j->err;
}

bool js_next_key(js_t *j, char *key, size_t cap)
{
    if (j->err || !next_member(j, '}') || !js_string(j, key, cap)) {
        return false;
    }
    ws(j);
    if (j->err || *j->p != ':') {
        j->err = true;
        return false;
    }
    ++j->p;
    return true;
}

bool js_next_item(js_t *j)
{
    return !j->err && next_member(j, ']');
}

bool js_string(js_t *j, char *out, size_t cap)
{
    if (js_peek(j) != JS_STRING) {
        j->err = true;
        return false;
    }
    ++j->p;
    size_t n = 0;
    while (j->p < j->end && *j->p != '"') {
        char c = *j->p++;
        if (c == '\\') {
            if (j->p >= j->end) {
                break;
            }
            const char e = *j->p++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': {
                if (j->end - j->p < 4) {
                    j->p = j->end;
                    break;
                }
                char hex[5] = {j->p[0], j->p[1], j->p[2], j->p[3], 0};
                const long cp = strtol(hex, NULL, 16);
                j->p += 4;
                c = (cp >= 0x20 && cp < 0x7f) ? (char)cp : '?';
                break;
            }
            default: c = e; break;   /* \" \\ \/ */
            }
        }
        if (out && n + 1 < cap) {
            out[n++] = c;
        }
    }
    if (out && cap) {
        out[n] = '\0';
    }
    if (j->p >= j->end) {
        j->err = true;      /* unterminated */
        return false;
    }
    ++j->p;                 /* closing quote */
    return true;
}

bool js_number(js_t *j, double *out)
{
    if (js_peek(j) != JS_NUMBER) {
        j->err = true;
        return false;
    }
    char tmp[NUMBER_MAX];
    size_t n = 0;
    while (j->p < j->end && n + 1 < sizeof(tmp) &&
           (strchr("+-.eE", *j->p) || (*j->p >= '0' && *j->p <= '9'))) {
        tmp[n++] = *j->p++;
    }
    tmp[n] = '\0';
    if (j->p >= j->end) {
        j->err = true;      /* a number cannot end the document we read */
        return false;
    }
    char *stop;
    *out = strtod(tmp, &stop);
    if (stop == tmp) {
        j->err = true;
        return false;
    }
    return true;
}

static bool literal(js_t *j, const char *word)
{
    const size_t n = strlen(word);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, word, n) != 0) {
        j->err = true;
        return false;
    }
    j->p += n;
    return true;
}

bool js_skip(js_t *j)
{
    switch (js_peek(j)) {
    case JS_STRING:
        return js_string(j, NULL, 0);
    case JS_NUMBER: {
        double v;
        return js_number(j, &v);
    }
    case JS_TRUE: return literal(j, "true");
    case JS_FALSE: return literal(j, "false");
    case JS_NULL: return literal(j, "null");
    case JS_OBJECT:
    case JS_ARRAY: {
        /* Iterative: count brackets outside strings. */
        unsigned depth = 0;
        while (j->p < j->end) {
            const char c = *j->p;
            if (c == '"') {
                if (!js_string(j, NULL, 0)) {
                    return false;
                }
                continue;
            }
            ++j->p;
            if (c == '{' || c == '[') {
                ++depth;
            } else if ((c == '}' || c == ']') && --depth == 0) {
                return true;
            }
        }
        j->err = true;
        return false;
    }
    default:
        j->err = true;
        return false;
    }
}

double js_number_or(js_t *j, double fallback, bool *is_number)
{
    double v = fallback;
    const bool num = js_peek(j) == JS_NUMBER;
    if (num) {
        (void)js_number(j, &v);
    } else {
        (void)js_skip(j);
    }
    if (is_number) {
        *is_number = num && !j->err;
    }
    return j->err ? fallback : v;
}

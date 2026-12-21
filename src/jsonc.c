/* Umbriel window-minimap module for Waybar — JSONC comment stripping, typed getters. */
#include "jsonc.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

char *jsonc_strip_comments(const char *src) {
    if (src == NULL)
        return NULL;

    const size_t len = strlen(src);
    char *out = malloc(len + 1);
    if (out == NULL)
        return NULL;

    bool in_string = false;
    bool in_line = false;
    bool in_block = false;
    size_t w = 0;

    /*
     * One pass, three mutually exclusive states. Comment markers themselves are
     * dropped; the newline that ends a line comment is kept so the stripped text
     * still reports the same line numbers as the file the user edited.
     */
    for (size_t r = 0; r < len; r++) {
        const char c = src[r];

        if (in_line) {
            if (c == '\n') {
                in_line = false;
                out[w++] = c;
            }
            continue;
        }

        if (in_block) {
            /* An unterminated block comment simply runs to the end of input. */
            if (c == '*' && r + 1 < len && src[r + 1] == '/') {
                in_block = false;
                r++;
            }
            continue;
        }

        if (in_string) {
            out[w++] = c;
            if (c == '\\' && r + 1 < len) {
                /* The escaped character is data whatever it is, including ". */
                out[w++] = src[++r];
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }

        if (c == '"') {
            in_string = true;
            out[w++] = c;
        } else if (c == '/' && r + 1 < len && src[r + 1] == '/') {
            in_line = true;
            r++;
        } else if (c == '/' && r + 1 < len && src[r + 1] == '*') {
            in_block = true;
            r++;
        } else {
            out[w++] = c;
        }
    }

    out[w] = '\0';
    return out;
}

/*
 * True when the double can be cast to int. Casting one that does not fit is
 * undefined behavior (C11 6.3.2.3p2), and a config file reaches it directly:
 * cJSON parses {"width":1e18} as a finite double and {"x":-1e400} as -inf. Both
 * comparisons are false for NaN, so a NaN number is out of range too.
 */
static bool in_int_range(double value) {
    return value >= INT_MIN && value <= INT_MAX;
}

const char *jsonc_str(const cJSON *obj, const char *key, const char *fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsString(item) || item->valuestring == NULL)
        return fallback;
    return item->valuestring;
}

bool jsonc_bool(const cJSON *obj, const char *key, bool fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsBool(item))
        return fallback;
    return cJSON_IsTrue(item) != 0;
}

int jsonc_int(const cJSON *obj, const char *key, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(item))
        return fallback;
    if (!in_int_range(item->valuedouble))
        return fallback;
    return (int)item->valuedouble;
}

/* One required coordinate of a box; false when the key is absent, is not a
 * number, or is a number that does not fit int. */
static bool read_coord(const cJSON *box, const char *key, int *out) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(box, key);
    if (!cJSON_IsNumber(item))
        return false;
    if (!in_int_range(item->valuedouble))
        return false;
    *out = (int)item->valuedouble;
    return true;
}

bool jsonc_parse_box(const cJSON *obj, const char *key, int *x, int *y, int *w, int *h) {
    const cJSON *box = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsObject(box))
        return false;

    /*
     * Four locals first: callers reuse their ints across windows, so a rejected
     * box must leave them exactly as found rather than half-written.
     */
    int bx = 0, by = 0, bw = 0, bh = 0;
    if (!read_coord(box, "x", &bx) || !read_coord(box, "y", &by) || !read_coord(box, "width", &bw) ||
        !read_coord(box, "height", &bh))
        return false;

    *x = bx;
    *y = by;
    *w = bw;
    *h = bh;
    return true;
}

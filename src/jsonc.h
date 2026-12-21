/* Umbriel window-minimap module for Waybar — JSONC comment stripping, typed getters. */
#ifndef WNW_JSONC_H
#define WNW_JSONC_H

#include <stdbool.h>

#include <cJSON.h>

/*
 * Returns a malloc'd copy of src with every line comment (slash slash to end of
 * line) and every block comment (slash star through star slash) removed, or
 * NULL on allocation failure. Both forms are inert inside a quoted string and
 * backslash escapes inside a string are respected, so an app-id holding
 * "https://x/y" survives intact. An unterminated block comment runs to the end
 * of input. The result is not validated as JSON; cJSON_Parse is the judge of
 * that.
 */
char *jsonc_strip_comments(const char *src);

/*
 * The three getters below never fail: an absent key, an explicit null, or a
 * value of the wrong type all return fallback. jsonc_int truncates, which is
 * what every pixel and timeout value in this config wants, and treats a number
 * that does not fit int (inf and NaN included) as the wrong type.
 */
const char *jsonc_str(const cJSON *obj, const char *key, const char *fallback);
bool jsonc_bool(const cJSON *obj, const char *key, bool fallback);
int jsonc_int(const cJSON *obj, const char *key, int fallback);

/*
 * Reads obj[key] as an object holding x, y, width, height. Returns false when
 * the key is absent, is not an object, or is missing any one of the four
 * numbers or has one that does not fit int; on false the four out params are
 * untouched. All four outputs are required by the caller.
 */
bool jsonc_parse_box(const cJSON *obj, const char *key, int *x, int *y, int *w, int *h);

#endif /* WNW_JSONC_H */

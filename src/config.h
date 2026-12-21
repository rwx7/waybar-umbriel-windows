/* Umbriel window-minimap module for Waybar — config defaults, per-key parse, ERE rules. */
#ifndef WNW_CONFIG_H
#define WNW_CONFIG_H

#include <regex.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum { WNW_MODE_GRAPHICAL, WNW_MODE_TEXT } WnwMode;

typedef enum { WNW_FLOAT_ALWAYS, WNW_FLOAT_AUTO, WNW_FLOAT_NEVER } WnwShowFloating;

typedef enum { WNW_FLOAT_POS_LEFT, WNW_FLOAT_POS_RIGHT } WnwFloatingPosition;

/* The five symbol strings, under their documented JSON names. */
typedef struct {
    char *unfocused, *focused, *unfocused_floating, *focused_floating, *empty;
} WnwSymbols;

/*
 * One window rule. app_id and title are compiled POSIX ERE, NULL when the rule
 * leaves that field out or gives it an empty string, which means "matches
 * anything" to the caller. cls and icon are compared literally. cont keeps the
 * rule from ending the match walk.
 */
typedef struct {
    regex_t *app_id, *title;
    char *cls, *icon;
    bool cont;
} WnwWindowRule;

/*
 * The module config. Every string is owned by the struct and strdup'd, so a
 * repeated apply replaces a value instead of pointing at a freed buffer; the
 * strings do not outlive the config, and wnw_config_free is the only release.
 */
typedef struct {
    /*
     * One of the WnwMode, WnwShowFloating or WnwFloatingPosition constants each.
     * Stored as int rather than as the enum type because config.c writes every
     * scalar key the same way, through a byte offset into this struct, and the
     * compatible type of an enum is implementation-defined -- int on every compiler
     * this builds with, but not something to write through.
     */
    int mode;
    int show_floating;
    int floating_position;
    int minimum_size, spacing, icon_min_size, column_borders, floating_borders;
    /* "max-height": the most height in pixels the graphical minimap is scaled into. 0 means
     * no cap, so the strip keeps the bar's height. A cap only ever reduces that height -- the
     * module cannot make the bar taller -- and it is applied after the bar height is latched,
     * so it cannot feed the allocation the latch exists to break a loop through. */
    int max_height;
    /* "hide-when-all-visible": take the module off screen when every window the bar
     * would draw already lies wholly inside the output, which is the case where the
     * strip repeats the screen instead of reporting what is scrolled off. The config
     * only says whether the rule is wanted; whether anything is actually outside the
     * output is geometry, and src/select.c is what answers it. Written as a bool
     * through the byte offset like every other scalar key. */
    bool hide_when_all_visible;
    /* The layout names this module draws, owned by the struct; "layouts". A workspace
     * whose layout is not one of these draws nothing. */
    char **layouts;
    size_t n_layouts;
    char *on_tile_click, *on_tile_middle_click, *on_tile_right_click;
    WnwSymbols symbols;
    WnwWindowRule *rules;
    size_t n_rules;
} WnwConfig;

/* Fills c with the defaults, which are heap strings so free has one rule. */
void wnw_config_init(WnwConfig *c);

/*
 * Applies one wbcffi_config_entry. "config" and "options" carry the whole
 * options object as JSON text and are applied member by member through the
 * same path the single-key calls use; "module_path" and "actions" are accepted
 * and ignored; any other key is an error wherever it appears, the object included
 * -- a key nobody reads is a typo worth hearing about. A member whose value is
 * null is skipped, because null and absent mean the same thing here. On false,
 * *err (when err is not NULL) holds the reason as a message from wnw_set_error,
 * which the caller releases with g_free. A refused single-key entry changes
 * nothing. The whole-object entry applies members in document order and stops
 * at the first refusal, so members before it stay applied: a refused entry means
 * the module does not load at all, so a half-applied config is never drawn. A
 * NULL c or key is a programming error: it reports failure and writes nothing to
 * *err.
 */
bool wnw_config_apply(WnwConfig *c, const char *key, const char *value, char **err);

/* Releases everything c owns and leaves it safe to free again. */
void wnw_config_free(WnwConfig *c);

/*
 * Whether c draws a workspace in this layout. A NULL layout is not in the list:
 * a workspace whose layout this module cannot name is not a workspace it draws.
 */
bool wnw_config_has_layout(const WnwConfig *c, const char *layout);

/*
 * Whether a rule names this window. A rule matches when every pattern it names
 * matches, and a rule that names no pattern matches everything -- an unset
 * pattern means "not restricted" rather than "matches nothing". A pattern that IS
 * set does not match a window with no value for that field: a rule about titles
 * does not apply to a window with no title. Patterns are unanchored, so "Term"
 * matches "Terminal".
 */
bool wnw_rule_matches(const WnwWindowRule *rule, const char *app_id, const char *title);

#endif /* WNW_CONFIG_H */

/* Umbriel window-minimap module for Waybar — config defaults, parsing, ERE rules. */
#include <stdlib.h>
#include <string.h>

#include <glib.h> /* the refused messages are wnw_set_error's, so g_free releases them */

#include "config.h"
#include "runner.h"

/* Applies one entry and fails the test with the module's own message if it is refused. */
static void apply_ok(WnwConfig *c, const char *key, const char *value) {
    char *err = NULL;
    if (!wnw_config_apply(c, key, value, &err))
        TEST_FAIL_MESSAGE(err != NULL ? err : "apply refused with no message");
    TEST_ASSERT_NULL(err);
}

/* Applies one entry, expects refusal, and byte-compares the message. */
static void apply_err(WnwConfig *c, const char *key, const char *value, const char *want) {
    char *err = NULL;
    TEST_ASSERT_FALSE(wnw_config_apply(c, key, value, &err));
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_EQUAL_STRING(want, err);
    g_free(err);
}

/* The pinned regex messages carry the reason before the pattern, so a person
 * with six rules can tell which one broke. */
static void assert_prefixed(const char *actual, const char *prefix) {
    TEST_ASSERT_NOT_NULL(actual);
    TEST_ASSERT_EQUAL_STRING_LEN(prefix, actual, strlen(prefix));
}

static void test_defaults(void) {
    WnwConfig c;
    wnw_config_init(&c);

    TEST_ASSERT_EQUAL_INT(WNW_MODE_GRAPHICAL, c.mode);
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_AUTO, c.show_floating);
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_POS_RIGHT, c.floating_position);
    TEST_ASSERT_EQUAL_INT(1, c.minimum_size);
    TEST_ASSERT_EQUAL_INT(1, c.spacing);
    TEST_ASSERT_EQUAL_INT(0, c.icon_min_size);
    TEST_ASSERT_EQUAL_INT(0, c.column_borders);
    TEST_ASSERT_EQUAL_INT(0, c.floating_borders);
    TEST_ASSERT_EQUAL_INT(0, c.max_height);

    /* The two action defaults are Umbriel verbs. */
    TEST_ASSERT_EQUAL_STRING("window-focus", c.on_tile_click);
    TEST_ASSERT_EQUAL_STRING("window-close", c.on_tile_middle_click);
    TEST_ASSERT_EQUAL_STRING("", c.on_tile_right_click);

    TEST_ASSERT_EQUAL_STRING("⋅", c.symbols.unfocused);
    TEST_ASSERT_EQUAL_STRING("⊙", c.symbols.focused);
    TEST_ASSERT_EQUAL_STRING("∗", c.symbols.unfocused_floating);
    TEST_ASSERT_EQUAL_STRING("⊛", c.symbols.focused_floating);
    TEST_ASSERT_EQUAL_STRING("", c.symbols.empty);

    TEST_ASSERT_NULL(c.rules);
    TEST_ASSERT_EQUAL_size_t(0, c.n_rules);

    wnw_config_free(&c);
    /* Free is idempotent: a deinit path that runs twice must not double free. */
    wnw_config_free(&c);
}

static void test_mode_enum_accepts_both_and_rejects_others(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "mode", "text");
    TEST_ASSERT_EQUAL_INT(WNW_MODE_TEXT, c.mode);

    apply_ok(&c, "mode", "graphical");
    TEST_ASSERT_EQUAL_INT(WNW_MODE_GRAPHICAL, c.mode);

    /* The message names the offending value, so a bar full of defaults can say
     * which word broke. */
    apply_err(&c, "mode", "Graphical", "unknown mode Graphical (expected text or graphical)");
    TEST_ASSERT_EQUAL_INT(WNW_MODE_GRAPHICAL, c.mode);

    apply_err(&c, "mode", "graph", "unknown mode graph (expected text or graphical)");
    TEST_ASSERT_EQUAL_INT(WNW_MODE_GRAPHICAL, c.mode);

    wnw_config_free(&c);
}

static void test_show_floating_and_floating_position_enums(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "show-floating", "always");
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_ALWAYS, c.show_floating);
    apply_ok(&c, "show-floating", "auto");
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_AUTO, c.show_floating);
    apply_ok(&c, "show-floating", "never");
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_NEVER, c.show_floating);
    apply_err(&c, "show-floating", "sometimes",
              "unknown show-floating value sometimes (expected always, auto, or never)");
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_NEVER, c.show_floating);

    apply_ok(&c, "floating-position", "left");
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_POS_LEFT, c.floating_position);
    apply_ok(&c, "floating-position", "right");
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_POS_RIGHT, c.floating_position);
    apply_err(&c, "floating-position", "center",
              "unknown floating-position value center (expected left or right)");
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_POS_RIGHT, c.floating_position);

    wnw_config_free(&c);
}

static void test_hide_when_all_visible_defaults_off(void) {
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_FALSE(c.hide_when_all_visible);
    wnw_config_free(&c);
}

static void test_hide_when_all_visible_accepts_true_and_false(void) {
    WnwConfig c;
    wnw_config_init(&c);
    apply_ok(&c, "hide-when-all-visible", "true");
    TEST_ASSERT_TRUE(c.hide_when_all_visible);
    apply_ok(&c, "hide-when-all-visible", "false");
    TEST_ASSERT_FALSE(c.hide_when_all_visible);
    wnw_config_free(&c);
}

/* Same rule as the option above: the two JSON spellings or a refusal that leaves the
   value alone. */
static void test_hide_when_all_visible_refuses_other_words(void) {
    WnwConfig c;
    wnw_config_init(&c);
    apply_err(&c, "hide-when-all-visible", "yes",
              "invalid hide-when-all-visible value yes (expected true or false)");
    TEST_ASSERT_FALSE(c.hide_when_all_visible);
    apply_ok(&c, "hide-when-all-visible", "true");
    apply_err(&c, "hide-when-all-visible", "1",
              "invalid hide-when-all-visible value 1 (expected true or false)");
    TEST_ASSERT_TRUE(c.hide_when_all_visible);
    wnw_config_free(&c);
}

static void test_layouts_defaults_to_scrolling(void) {
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(1, (int)c.n_layouts);
    TEST_ASSERT_EQUAL_STRING("scrolling", c.layouts[0]);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "scrolling"));
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, "dwindle"));
    /* The unknown case: no layout named, and a word the compositor invented. */
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, NULL));
    wnw_config_free(&c);
}

static void test_layouts_applies_a_list(void) {
    WnwConfig c;
    wnw_config_init(&c);
    apply_ok(&c, "layouts", "[\"scrolling\", \"master\"]");
    TEST_ASSERT_EQUAL_INT(2, (int)c.n_layouts);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "master"));
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, "stacking"));
    /* Replace, never append: a second entry refines the config. */
    apply_ok(&c, "layouts", "[\"stacking\"]");
    TEST_ASSERT_EQUAL_INT(1, (int)c.n_layouts);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "stacking"));
    wnw_config_free(&c);
}

/* An empty allowlist is an allowlist that draws nothing, not "all of them". */
static void test_layouts_empty_list_draws_nothing(void) {
    WnwConfig c;
    wnw_config_init(&c);
    apply_ok(&c, "layouts", "[]");
    TEST_ASSERT_EQUAL_INT(0, (int)c.n_layouts);
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, "scrolling"));
    wnw_config_free(&c);
}

static void test_layouts_refuses_bad_values(void) {
    WnwConfig c;
    wnw_config_init(&c);
    apply_err(&c, "layouts", "\"scrolling\"", "error unmarshaling config: layouts must be a JSON array");
    apply_err(&c, "layouts", "[3]", "error unmarshaling config: layouts must be an array of strings");
    apply_err(&c, "layouts", "[\"scrolling\", \"columns\"]",
              "error unmarshaling config: unknown layout columns "
              "(expected scrolling, dwindle, master, or stacking)");
    /* The refusal leaves the default alone, not half-applied. */
    TEST_ASSERT_EQUAL_INT(1, (int)c.n_layouts);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "scrolling"));
    wnw_config_free(&c);
}

static void test_symbols_keys_are_the_documented_json_names(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "symbols",
             "{\"unfocused\":\"a\",\"focused\":\"b\",\"unfocused-floating\":\"c\","
             "\"focused-floating\":\"d\",\"empty\":\"e\"}");
    TEST_ASSERT_EQUAL_STRING("a", c.symbols.unfocused);
    TEST_ASSERT_EQUAL_STRING("b", c.symbols.focused);
    TEST_ASSERT_EQUAL_STRING("c", c.symbols.unfocused_floating);
    TEST_ASSERT_EQUAL_STRING("d", c.symbols.focused_floating);
    TEST_ASSERT_EQUAL_STRING("e", c.symbols.empty);

    /* A member the config does not name keeps the value it already had. */
    apply_ok(&c, "symbols", "{\"focused\":\"z\"}");
    TEST_ASSERT_EQUAL_STRING("z", c.symbols.focused);
    TEST_ASSERT_EQUAL_STRING("a", c.symbols.unfocused);
    TEST_ASSERT_EQUAL_STRING("e", c.symbols.empty);

    wnw_config_free(&c);
}

/*
 * The rules' patterns are POSIX ERE: a bracket class and a plain repetition
 * operator are the syntax a person's config already uses. An invalid pattern is
 * refused with the reason and the pattern, so the failing rule is identifiable,
 * and a rule that omits a pattern stores NULL for it.
 */
static void test_rule_regex_is_posix_ere(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "rules", "[{\"app-id\":\"foo[[:digit:]]+\"},{\"title\":\"foo+\"}]");
    TEST_ASSERT_EQUAL_size_t(2, c.n_rules);
    TEST_ASSERT_NOT_NULL(c.rules[0].app_id);
    TEST_ASSERT_NULL(c.rules[0].title);
    TEST_ASSERT_NULL(c.rules[1].app_id);
    TEST_ASSERT_NOT_NULL(c.rules[1].title);
    TEST_ASSERT_EQUAL_INT(0, regexec(c.rules[0].app_id, "foo42", 0, NULL, 0));
    TEST_ASSERT_EQUAL_INT(REG_NOMATCH, regexec(c.rules[0].app_id, "food", 0, NULL, 0));
    TEST_ASSERT_EQUAL_INT(0, regexec(c.rules[1].title, "foooo", 0, NULL, 0));

    char *err = NULL;
    TEST_ASSERT_FALSE(wnw_config_apply(&c, "rules", "[{\"title\":\"foo(\"}]", &err));
    assert_prefixed(err, "invalid title regex: ");
    TEST_ASSERT_NOT_NULL(strstr(err, "Unmatched"));
    TEST_ASSERT_NOT_NULL(strstr(err, "foo("));
    g_free(err);
    err = NULL;

    TEST_ASSERT_FALSE(wnw_config_apply(&c, "rules", "[{\"app-id\":\"(\"}]", &err));
    assert_prefixed(err, "invalid app-id regex: ");
    TEST_ASSERT_NOT_NULL(strstr(err, "("));
    g_free(err);

    /* A rule with neither pattern compiles, leaving both regexes NULL. */
    apply_ok(&c, "rules", "[{\"class\":\"alacritty\",\"icon\":\"firefox\"}]");
    TEST_ASSERT_EQUAL_size_t(1, c.n_rules);
    TEST_ASSERT_NULL(c.rules[0].app_id);
    TEST_ASSERT_NULL(c.rules[0].title);
    TEST_ASSERT_EQUAL_STRING("alacritty", c.rules[0].cls);
    TEST_ASSERT_EQUAL_STRING("firefox", c.rules[0].icon);
    TEST_ASSERT_FALSE(c.rules[0].cont);

    /* An empty pattern is the same as no pattern, not a regex matching nothing. */
    apply_ok(&c, "rules", "[{\"app-id\":\"\",\"title\":\"\"}]");
    TEST_ASSERT_EQUAL_size_t(1, c.n_rules);
    TEST_ASSERT_NULL(c.rules[0].app_id);
    TEST_ASSERT_NULL(c.rules[0].title);

    wnw_config_free(&c);
}

/*
 * Which window a rule names -- the decision the drawing code makes per tile. It
 * lives here rather than in module.c so that the nil semantics are tested: a rule
 * that names no pattern matches every window, and a rule that names one does not
 * match a window that has no value for that field. Getting this backwards either
 * paints every tile with one window's class or silently drops the rule.
 */
static void test_a_rule_names_the_windows_it_matches(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "rules",
             "[{\"app-id\":\"firefox\"},{\"title\":\"Term\"},"
             "{\"app-id\":\"org.gnome.Terminal\",\"title\":\"bash\",\"class\":\"term\"},"
             "{\"class\":\"anything\"}]");
    TEST_ASSERT_EQUAL_size_t(4, c.n_rules);

    /* One pattern: the other field is unrestricted. */
    TEST_ASSERT_TRUE(wnw_rule_matches(&c.rules[0], "firefox", NULL));
    TEST_ASSERT_TRUE(wnw_rule_matches(&c.rules[0], "firefox", "anything at all"));
    TEST_ASSERT_FALSE(wnw_rule_matches(&c.rules[0], "brave", "anything at all"));
    /* A window with no app_id is not a firefox window. */
    TEST_ASSERT_FALSE(wnw_rule_matches(&c.rules[0], NULL, "anything at all"));

    /* Patterns are unanchored, so a prefix names the window the way a person expects. */
    TEST_ASSERT_TRUE(wnw_rule_matches(&c.rules[1], "whatever", "Terminal"));
    TEST_ASSERT_FALSE(wnw_rule_matches(&c.rules[1], "whatever", "emacs"));

    /* Both patterns have to hold. */
    TEST_ASSERT_TRUE(wnw_rule_matches(&c.rules[2], "org.gnome.Terminal", "bash — /."));
    TEST_ASSERT_FALSE(wnw_rule_matches(&c.rules[2], "org.gnome.Terminal", "htop"));
    TEST_ASSERT_FALSE(wnw_rule_matches(&c.rules[2], "firefox", "bash"));

    /* No pattern at all is "every window", which is how a rule that only sets a
     * class is useful. */
    TEST_ASSERT_TRUE(wnw_rule_matches(&c.rules[3], NULL, NULL));
    TEST_ASSERT_TRUE(wnw_rule_matches(&c.rules[3], "anything", "anything"));

    TEST_ASSERT_FALSE(wnw_rule_matches(NULL, "anything", "anything"));

    wnw_config_free(&c);
}

static void test_rule_parses_app_id_title_class_icon_continue(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "rules",
             "[{\"app-id\":\"Alacritty\",\"title\":\"^Term$\",\"class\":\"org.alacritty\","
             "\"icon\":\"utilities-terminal\",\"continue\":true},"
             "{\"app-id\":\"firefox\"}]");
    TEST_ASSERT_EQUAL_size_t(2, c.n_rules);

    TEST_ASSERT_NOT_NULL(c.rules[0].app_id);
    TEST_ASSERT_NOT_NULL(c.rules[0].title);
    TEST_ASSERT_EQUAL_STRING("org.alacritty", c.rules[0].cls);
    TEST_ASSERT_EQUAL_STRING("utilities-terminal", c.rules[0].icon);
    TEST_ASSERT_TRUE(c.rules[0].cont);
    TEST_ASSERT_EQUAL_INT(0, regexec(c.rules[0].title, "Term", 0, NULL, 0));
    TEST_ASSERT_EQUAL_INT(REG_NOMATCH, regexec(c.rules[0].title, "a Term", 0, NULL, 0));

    TEST_ASSERT_NOT_NULL(c.rules[1].app_id);
    TEST_ASSERT_NULL(c.rules[1].title);
    TEST_ASSERT_NULL(c.rules[1].cls);
    TEST_ASSERT_NULL(c.rules[1].icon);
    TEST_ASSERT_FALSE(c.rules[1].cont);

    wnw_config_free(&c);
}

/* A later rule that fails to compile must not destroy the rules already in use. */
static void test_rule_kept_when_a_later_rule_fails(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "rules", "[{\"app-id\":\"keepme\"}]");
    TEST_ASSERT_EQUAL_size_t(1, c.n_rules);

    char *err = NULL;
    TEST_ASSERT_FALSE(wnw_config_apply(&c, "rules", "[{\"app-id\":\"ok\"},{\"title\":\"[\"}]", &err));
    TEST_ASSERT_NOT_NULL(err);
    g_free(err);

    TEST_ASSERT_EQUAL_size_t(1, c.n_rules);
    TEST_ASSERT_NOT_NULL(c.rules[0].app_id);
    TEST_ASSERT_EQUAL_INT(0, regexec(c.rules[0].app_id, "keepme", 0, NULL, 0));

    wnw_config_free(&c);
}

static void test_int_keys_reject_non_numbers(void) {
    WnwConfig c;
    wnw_config_init(&c);

    /* Each refusal leaves the previous value in place. */
    apply_err(&c, "minimum-size", "abc", "invalid minimum-size value abc (expected an integer)");
    TEST_ASSERT_EQUAL_INT(1, c.minimum_size);
    apply_err(&c, "spacing", "12x", "invalid spacing value 12x (expected an integer)");
    TEST_ASSERT_EQUAL_INT(1, c.spacing);
    apply_err(&c, "icon-minimum-size", "", "invalid icon-minimum-size value  (expected an integer)");
    TEST_ASSERT_EQUAL_INT(0, c.icon_min_size);
    apply_err(&c, "column-borders", "99999999999",
              "invalid column-borders value 99999999999 (expected an integer)");
    TEST_ASSERT_EQUAL_INT(0, c.column_borders);

    apply_ok(&c, "column-borders", "2");
    TEST_ASSERT_EQUAL_INT(2, c.column_borders);
    apply_ok(&c, "floating-borders", "-3");
    TEST_ASSERT_EQUAL_INT(-3, c.floating_borders);

    wnw_config_free(&c);
}

/*
 * The four floors the module applies before drawing anything, since a negative
 * minimum-size or spacing reaches sizing arithmetic later on. Only these four are
 * clamped; column-borders keeps a negative value as given.
 */
static void test_int_floors(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "minimum-size", "0");
    TEST_ASSERT_EQUAL_INT(1, c.minimum_size);
    apply_ok(&c, "minimum-size", "-5");
    TEST_ASSERT_EQUAL_INT(1, c.minimum_size);
    apply_ok(&c, "minimum-size", "1");
    TEST_ASSERT_EQUAL_INT(1, c.minimum_size);

    apply_ok(&c, "spacing", "-1");
    TEST_ASSERT_EQUAL_INT(0, c.spacing);
    apply_ok(&c, "spacing", "0");
    TEST_ASSERT_EQUAL_INT(0, c.spacing);

    apply_ok(&c, "icon-minimum-size", "-1");
    TEST_ASSERT_EQUAL_INT(0, c.icon_min_size);

    /* A negative cap means "no cap" here, not "draw nothing". */
    apply_ok(&c, "max-height", "-1");
    TEST_ASSERT_EQUAL_INT(0, c.max_height);
    apply_ok(&c, "max-height", "20");
    TEST_ASSERT_EQUAL_INT(20, c.max_height);

    wnw_config_free(&c);
}

/*
 * Waybar sends the whole options object as one entry, pretty-printed by
 * jsoncpp, so the parse must take real newlines and indentation. The floors
 * apply here too, and both spellings of the key go through one path.
 */
static void test_options_object_is_applied_whole(void) {
    static const char PRETTY[] = "{\n"
                                 "    \"mode\" : \"text\",\n"
                                 "    \"spacing\" : 4,\n"
                                 "    \"show-floating\" : \"always\",\n"
                                 "    \"floating-position\" : \"left\",\n"
                                 "    \"minimum-size\" : 0,\n"
                                 "    \"symbols\" : {\n"
                                 "        \"unfocused\" : \"-\",\n"
                                 "        \"focused\" : \"*\"\n"
                                 "    },\n"
                                 "    \"rules\" : [ {\n"
                                 "        \"app-id\" : \"Alacritty\",\n"
                                 "        \"continue\" : true\n"
                                 "    } ]\n"
                                 "}\n";

    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "options", PRETTY);
    TEST_ASSERT_EQUAL_INT(WNW_MODE_TEXT, c.mode);
    TEST_ASSERT_EQUAL_INT(4, c.spacing);
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_ALWAYS, c.show_floating);
    TEST_ASSERT_EQUAL_INT(WNW_FLOAT_POS_LEFT, c.floating_position);
    TEST_ASSERT_EQUAL_INT(1, c.minimum_size);
    TEST_ASSERT_EQUAL_STRING("-", c.symbols.unfocused);
    TEST_ASSERT_EQUAL_STRING("*", c.symbols.focused);
    TEST_ASSERT_EQUAL_STRING("⊛", c.symbols.focused_floating);
    TEST_ASSERT_EQUAL_size_t(1, c.n_rules);
    TEST_ASSERT_NOT_NULL(c.rules[0].app_id);
    TEST_ASSERT_TRUE(c.rules[0].cont);

    apply_ok(&c, "config", "{\"spacing\":7}");
    TEST_ASSERT_EQUAL_INT(7, c.spacing);
    /* Members the object leaves out are untouched, so a second entry refines. */
    TEST_ASSERT_EQUAL_INT(WNW_MODE_TEXT, c.mode);

    wnw_config_free(&c);
}

static void test_waybar_keys_are_ignored_and_unknown_ones_refused(void) {
    WnwConfig c;
    wnw_config_init(&c);

    /* Waybar hands over these two and the module has no use for them. */
    apply_ok(&c, "module_path", "/home/ccc/.config/waybar/waybar-umbriel-windows.so");
    apply_ok(&c, "actions", "{\"on-scroll-up\":\"layout-scroll-left\"}");

    apply_err(&c, "type", "cffi/umbriel-windows", "unknown config key: type");

    /*
     * A key this module does not read is refused wherever it arrives, inside the
     * options object included: a name nobody acts on is a typo worth hearing
     * about, and the refusal names it. Members before it are already written,
     * because the object stops at the first refusal.
     */
    apply_err(&c, "options", "{\"mode\":\"text\",\"bogus\":1,\"spacing\":9}", "unknown config key: bogus");
    TEST_ASSERT_EQUAL_INT(WNW_MODE_TEXT, c.mode);
    TEST_ASSERT_EQUAL_INT(1, c.spacing);

    /* A bad value for a known key is refused the same way. */
    apply_err(&c, "options", "{\"spacing\":9,\"mode\":\"nope\"}",
              "unknown mode nope (expected text or graphical)");
    TEST_ASSERT_EQUAL_INT(9, c.spacing);
    TEST_ASSERT_EQUAL_INT(WNW_MODE_TEXT, c.mode);

    wnw_config_free(&c);
}

static void test_malformed_json_leaves_config_untouched(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "spacing", "5");

    char *err = NULL;
    TEST_ASSERT_FALSE(wnw_config_apply(&c, "options", "{\"spacing\":", &err));
    assert_prefixed(err, "error unmarshaling config: ");
    g_free(err);
    err = NULL;

    TEST_ASSERT_FALSE(wnw_config_apply(&c, "symbols", "{\"focused\":}", &err));
    assert_prefixed(err, "error unmarshaling config: ");
    g_free(err);
    err = NULL;

    /* A scalar where the object was expected is malformed too, not empty. */
    TEST_ASSERT_FALSE(wnw_config_apply(&c, "options", "5", &err));
    assert_prefixed(err, "error unmarshaling config: ");
    g_free(err);

    TEST_ASSERT_EQUAL_INT(5, c.spacing);
    TEST_ASSERT_EQUAL_STRING("⊙", c.symbols.focused);
    TEST_ASSERT_EQUAL_size_t(0, c.n_rules);

    wnw_config_free(&c);
}

/*
 * Waybar can hand the same key more than once and the module is reloaded
 * without restarting the bar, so every accepted string must replace the one it
 * supersedes rather than alias it.
 */
static void test_repeated_apply_replaces_every_string(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "on-tile-click", "window-close");
    apply_ok(&c, "on-tile-click", "window-focus");
    TEST_ASSERT_EQUAL_STRING("window-focus", c.on_tile_click);

    apply_ok(&c, "on-tile-right-click", "window-close");
    TEST_ASSERT_EQUAL_STRING("window-close", c.on_tile_right_click);
    apply_ok(&c, "on-tile-right-click", "");
    TEST_ASSERT_EQUAL_STRING("", c.on_tile_right_click);

    apply_ok(&c, "symbols", "{\"focused\":\"one\"}");
    apply_ok(&c, "symbols", "{\"focused\":\"two\",\"empty\":\"~\"}");
    TEST_ASSERT_EQUAL_STRING("two", c.symbols.focused);
    TEST_ASSERT_EQUAL_STRING("~", c.symbols.empty);

    apply_ok(&c, "rules", "[{\"app-id\":\"first\",\"class\":\"one\"}]");
    apply_ok(&c, "rules", "[{\"app-id\":\"second\",\"class\":\"two\"}]");
    TEST_ASSERT_EQUAL_size_t(1, c.n_rules);
    TEST_ASSERT_EQUAL_STRING("two", c.rules[0].cls);
    TEST_ASSERT_EQUAL_INT(0, regexec(c.rules[0].app_id, "second", 0, NULL, 0));
    TEST_ASSERT_EQUAL_INT(REG_NOMATCH, regexec(c.rules[0].app_id, "first", 0, NULL, 0));

    wnw_config_free(&c);
}

/*
 * A JSON null for a recognized key is a no-op: null and absent mean the same
 * thing here. An explicit null must not stop the module from loading, and it
 * must not blank what the default or an earlier member already wrote.
 */
static void test_null_members_inside_options_are_no_ops(void) {
    WnwConfig c;
    wnw_config_init(&c);

    apply_ok(&c, "options", "{\"symbols\":null,\"spacing\":null,\"minimum-size\":null,\"mode\":null}");
    TEST_ASSERT_EQUAL_INT(1, c.spacing);
    TEST_ASSERT_EQUAL_INT(1, c.minimum_size);
    TEST_ASSERT_EQUAL_INT(WNW_MODE_GRAPHICAL, c.mode);
    TEST_ASSERT_EQUAL_STRING("⊙", c.symbols.focused);

    /* Null supersedes nothing: a value an earlier member wrote survives. */
    apply_ok(&c, "spacing", "6");
    apply_ok(&c, "symbols", "{\"focused\":\"kept\"}");
    apply_ok(&c, "options", "{\"spacing\":null,\"symbols\":null}");
    TEST_ASSERT_EQUAL_INT(6, c.spacing);
    TEST_ASSERT_EQUAL_STRING("kept", c.symbols.focused);

    wnw_config_free(&c);
}

void test_config_suite(void) {
    RUN_TEST(test_defaults);
    RUN_TEST(test_mode_enum_accepts_both_and_rejects_others);
    RUN_TEST(test_show_floating_and_floating_position_enums);
    RUN_TEST(test_hide_when_all_visible_defaults_off);
    RUN_TEST(test_hide_when_all_visible_accepts_true_and_false);
    RUN_TEST(test_hide_when_all_visible_refuses_other_words);
    RUN_TEST(test_layouts_defaults_to_scrolling);
    RUN_TEST(test_layouts_applies_a_list);
    RUN_TEST(test_layouts_empty_list_draws_nothing);
    RUN_TEST(test_layouts_refuses_bad_values);
    RUN_TEST(test_symbols_keys_are_the_documented_json_names);
    RUN_TEST(test_rule_regex_is_posix_ere);
    RUN_TEST(test_a_rule_names_the_windows_it_matches);
    RUN_TEST(test_rule_parses_app_id_title_class_icon_continue);
    RUN_TEST(test_rule_kept_when_a_later_rule_fails);
    RUN_TEST(test_int_keys_reject_non_numbers);
    RUN_TEST(test_int_floors);
    RUN_TEST(test_options_object_is_applied_whole);
    RUN_TEST(test_waybar_keys_are_ignored_and_unknown_ones_refused);
    RUN_TEST(test_null_members_inside_options_are_no_ops);
    RUN_TEST(test_malformed_json_leaves_config_untouched);
    RUN_TEST(test_repeated_apply_replaces_every_string);
}

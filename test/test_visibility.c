/* Umbriel window-minimap module for Waybar — whether a workspace is drawn at all. */
#include <stddef.h>

#include "config.h"
#include "runner.h"
#include "visibility.h"

static void test_check_draws_a_multi_window_scrolling_workspace(void) {
    WnwConfig c;
    wnw_config_init(&c);
    /* `true` is "something is off screen": the value that leaves every call in this file
     * that predates hide-when-all-visible asserting exactly what it asserted before. */
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 2, true));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 9, true));
    wnw_config_free(&c);
}

/* One window still draws. Nothing hides a lone window on its own any more -- the
   strip goes only when everything on the output already fits. */
static void test_check_one_window_draws(void) {
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 1, true));
    wnw_config_free(&c);
}

/* Graphical mode reserves a workspace-width canvas even with no tiles in it, which is
   bar width spent on nothing. The count is the reason, not an option. */
static void test_check_no_windows_draws_nothing_in_graphical(void) {
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "mode", "graphical", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_WINDOWS, wnw_visibility_check(&c, "scrolling", 0, true));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 1, true));
    wnw_config_free(&c);
}

/* Text mode is the exception, and keeps it: "empty" is its answer to a workspace with
   no windows, and an operator who set "empty": "○" would lose it. */
static void test_check_no_windows_still_draws_in_text_mode(void) {
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "mode", "text", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 0, true));
    wnw_config_free(&c);
}

static void test_check_layout_not_in_list(void) {
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "dwindle", 4, true));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "stacking", 0, true));
    wnw_config_apply(&c, "layouts", "[\"dwindle\", \"scrolling\"]", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "dwindle", 4, true));
    wnw_config_free(&c);
}

/* A layout word this module has never heard of is not in the allowlist, so an
   older bar on a newer compositor draws nothing rather than a wrong strip. */
static void test_check_unknown_layout(void) {
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "columns", 3, true));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, NULL, 3, true));
    wnw_config_free(&c);
}

/* Off by default: a workspace that fits the output still draws. */
static void test_check_all_visible_draws_unless_asked(void) {
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 4, false));
    wnw_config_free(&c);
}

/* On, and every window fits: the strip has nothing to say, so it goes off the bar. */
static void test_check_all_visible_hides_when_asked(void) {
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_ALL_VISIBLE, wnw_visibility_check(&c, "scrolling", 4, false));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 4, true));
    wnw_config_free(&c);
}

/* It holds in text mode too: an operator who asked for
 * the strip to go when nothing is off screen does not mean "except in text mode". */
static void test_check_all_visible_applies_in_text_mode(void) {
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "mode", "text", NULL);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_ALL_VISIBLE, wnw_visibility_check(&c, "scrolling", 3, false));
    wnw_config_free(&c);
}

/* The guard is the window count, not just the geometry: an empty workspace has nothing
 * off screen, and hiding it would take text mode's "empty" symbol away, which the README
 * promises against for every other visibility option. */
static void test_check_all_visible_keeps_the_empty_symbol(void) {
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "mode", "text", NULL);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 0, false));
    wnw_config_free(&c);
}

/* The more specific reason keeps the log line, because it explains more than "the
 * workspace happens to fit". */
static void test_check_all_visible_loses_the_layout_tie(void) {
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "dwindle", 4, false));
    wnw_config_free(&c);
}

void test_visibility_suite(void) {
    RUN_TEST(test_check_draws_a_multi_window_scrolling_workspace);
    RUN_TEST(test_check_one_window_draws);
    RUN_TEST(test_check_no_windows_draws_nothing_in_graphical);
    RUN_TEST(test_check_no_windows_still_draws_in_text_mode);
    RUN_TEST(test_check_layout_not_in_list);
    RUN_TEST(test_check_unknown_layout);
    RUN_TEST(test_check_all_visible_draws_unless_asked);
    RUN_TEST(test_check_all_visible_hides_when_asked);
    RUN_TEST(test_check_all_visible_applies_in_text_mode);
    RUN_TEST(test_check_all_visible_keeps_the_empty_symbol);
    RUN_TEST(test_check_all_visible_loses_the_layout_tie);
}

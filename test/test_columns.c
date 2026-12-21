/* Umbriel window-minimap module for Waybar — positional columns. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "columns.h"
#include "feed.h"
#include "fixtures.h"
#include "runner.h"
#include "select.h"
#include "state.h"
#include "umbriel_ipc.h"

/* Columns read only x, y and fullscreen, and never own a window, so the synthetic
 * cases build plain structs and free them themselves. */
static WnwWindow *mk(const char *id, int x, int y, bool fullscreen) {
    WnwWindow *w = calloc(1, sizeof(*w));

    w->id = strdup(id);
    w->x = x;
    w->y = y;
    w->fullscreen = fullscreen;
    return w;
}

static void free_wins(WnwWindow **wins, size_t n) {
    for (size_t i = 0; i < n; i++) {
        free(wins[i]->id);
        free(wins[i]);
    }
}

/* The live capture, through the real selector: x 37, then two tiles sharing the
 * x 1287 column, which must come out top tile first. */
static void test_equal_x_groups_one_column(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };
    wnw_test_feed(ipc, FIXTURE_OUTPUTS);
    wnw_test_feed(ipc, FIXTURE_WORKSPACES);
    wnw_test_feed(ipc, FIXTURE_WINDOWS_ACTIVE_WORKSPACE);
    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));

    size_t n = 0;
    WnwColumn *cols = wnw_columns_group(&sel.tiled, &n);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)n);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)cols[0].n);
    TEST_ASSERT_EQUAL_INT(37, cols[0].tiles[0]->x);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)cols[1].n);
    TEST_ASSERT_EQUAL_INT(1287, cols[1].tiles[0]->x);
    TEST_ASSERT_EQUAL_INT(32, cols[1].tiles[0]->y);
    TEST_ASSERT_EQUAL_INT(812, cols[1].tiles[1]->y);

    wnw_columns_free(cols, n);
    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_columns_ordered_left_to_right(void) {
    WnwWindow *w[] = { mk("a", 0, 0, false), mk("c", 0, 100, false), mk("b", 10, 0, false),
                       mk("d", 20, 0, false) };
    /* Sorted by x then y, which is the precondition: handing it a(0) b(10) c(0)
     * instead yields four columns, because grouping trusts the order select gives. */
    WnwWindowList list = { w, 4 };
    size_t n = 0;

    WnwColumn *cols = wnw_columns_group(&list, &n);
    TEST_ASSERT_NOT_NULL(cols);
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)n);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)cols[0].n);
    TEST_ASSERT_EQUAL_STRING("a", cols[0].tiles[0]->id);
    TEST_ASSERT_EQUAL_STRING("c", cols[0].tiles[1]->id);
    TEST_ASSERT_EQUAL_STRING("b", cols[1].tiles[0]->id);
    TEST_ASSERT_EQUAL_STRING("d", cols[2].tiles[0]->id);

    wnw_columns_free(cols, n);
    free_wins(w, 4);
}

/* A fullscreen window reports the output box, so its x equals the leftmost
 * column's x; keying on x alone would merge it into that column and draw a
 * whole-output tile at one column's width. */
static void test_fullscreen_gets_its_own_column(void) {
    WnwWindow *w[] = { mk("fs", 0, 0, true), mk("a", 0, 0, false), mk("b", 0, 100, false) };
    WnwWindowList list = { w, 3 };
    size_t n = 0;

    WnwColumn *cols = wnw_columns_group(&list, &n);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)n);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)cols[0].n);
    TEST_ASSERT_EQUAL_STRING("fs", cols[0].tiles[0]->id);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)cols[1].n);
    TEST_ASSERT_EQUAL_STRING("a", cols[1].tiles[0]->id);
    TEST_ASSERT_EQUAL_STRING("b", cols[1].tiles[1]->id);

    wnw_columns_free(cols, n);
    free_wins(w, 3);
}

/* The mirror of the rule: the tile after a fullscreen window shares its x, and
 * joining it there would give the fullscreen column a second tile. */
static void test_windows_after_a_fullscreen_tile_do_not_join_it(void) {
    WnwWindow *w[] = { mk("a", 0, 0, false), mk("fs", 0, 0, true), mk("b", 0, 100, false) };
    WnwWindowList list = { w, 3 };
    size_t n = 0;

    WnwColumn *cols = wnw_columns_group(&list, &n);
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)n);
    TEST_ASSERT_EQUAL_STRING("a", cols[0].tiles[0]->id);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)cols[0].n);
    TEST_ASSERT_EQUAL_STRING("fs", cols[1].tiles[0]->id);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)cols[1].n);
    TEST_ASSERT_EQUAL_STRING("b", cols[2].tiles[0]->id);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)cols[2].n);

    wnw_columns_free(cols, n);
    free_wins(w, 3);
}

/* Everything else merges on x, including a window that fills its tile: only
 * fullscreen is special, because only fullscreen reports the output box. */
static void test_maximized_merges_by_x(void) {
    WnwWindow *w[] = { mk("a", 500, 0, false), mk("b", 500, 200, false) };
    WnwWindowList list = { w, 2 };
    size_t n = 9;

    WnwColumn *cols = wnw_columns_group(&list, &n);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)n);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)cols[0].n);

    wnw_columns_free(cols, n);
    free_wins(w, 2);
}

static void test_empty_and_null_input_yield_zero_columns(void) {
    WnwWindowList empty = { NULL, 0 };
    size_t n = 9;

    TEST_ASSERT_NULL(wnw_columns_group(&empty, &n));
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)n);

    n = 9;
    TEST_ASSERT_NULL(wnw_columns_group(NULL, &n));
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)n);

    n = 9;
    TEST_ASSERT_NULL(wnw_columns_group(&empty, NULL));
    TEST_ASSERT_NULL(wnw_columns_group(NULL, NULL));

    wnw_columns_free(NULL, 0);
}

/* The draw groups on every snapshot, so any array this returns is allocated and
 * released dozens of times a second. LeakSanitizer is the proof of the release. */
static void test_grouping_reallocates_without_leaking(void) {
    for (int round = 0; round < 8; round++) {
        WnwWindow *w[] = { mk("a", 0, 0, false), mk("b", 10, 0, false) };
        WnwWindowList list = { w, 2 };
        size_t n = 0;

        WnwColumn *cols = wnw_columns_group(&list, &n);
        TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)n);
        wnw_columns_free(cols, n);
        free_wins(w, 2);
    }
}

void test_columns_suite(void) {
    RUN_TEST(test_equal_x_groups_one_column);
    RUN_TEST(test_columns_ordered_left_to_right);
    RUN_TEST(test_fullscreen_gets_its_own_column);
    RUN_TEST(test_windows_after_a_fullscreen_tile_do_not_join_it);
    RUN_TEST(test_maximized_merges_by_x);
    RUN_TEST(test_empty_and_null_input_yield_zero_columns);
    RUN_TEST(test_grouping_reallocates_without_leaking);
}

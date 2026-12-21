/* Umbriel window-minimap module for Waybar — per-monitor selection and the anchor.
 *
 * State is filled by feeding real IPC lines through the decoder rather than by
 * hand-building structs, so a selection test fails if the decode path breaks too.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "capture.h"
#include "feed.h"
#include "fixtures.h"
#include "runner.h"
#include "select.h"
#include "state.h"
#include "umbriel_ipc.h"

static bool has_id(const WnwWindowList *list, const char *id) {
    for (size_t i = 0; i < list->n; i++) {
        if (strcmp(list->items[i]->id, id) == 0) {
            return true;
        }
    }
    return false;
}

/* The live capture: usable_area is 0,20 while the leftmost window sits at 37,32.
 * The strip is anchored on the workspace's own left edge -- the leftmost window --
 * so the whole workspace is on the bar and scrolling cannot push any of it off. The
 * vertical anchor stays the output's, because scrolling moved x and never y in the
 * snapshots measured here. */
static void test_live_strip_anchors_on_the_workspace_left_edge(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_feed(ipc, FIXTURE_OUTPUTS);
    wnw_test_feed(ipc, FIXTURE_WORKSPACES);
    wnw_test_feed(ipc, FIXTURE_WINDOWS_ACTIVE_WORKSPACE);

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_INT(37, sel.origin_x);
    TEST_ASSERT_EQUAL_INT(20, sel.origin_y);
    /* The scale that turns a workspace into a bar divides the bar's height into this
     * one; the width is the smallest strip worth drawing. */
    TEST_ASSERT_EQUAL_INT(2560, sel.area_w);
    TEST_ASSERT_EQUAL_INT(1420, sel.area_h);
    /* Leftmost window at 37, the farthest right ends at 1287 + 1235. */
    TEST_ASSERT_EQUAL_INT(1287 + 1235 - 37, sel.extent_w);

    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)sel.tiled.n);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.floating.n);
    /* x then y: the two windows in the x=1287 column come out top tile first. */
    TEST_ASSERT_EQUAL_INT(37, sel.tiled.items[0]->x);
    TEST_ASSERT_EQUAL_INT(1287, sel.tiled.items[1]->x);
    TEST_ASSERT_EQUAL_INT(32, sel.tiled.items[1]->y);
    TEST_ASSERT_EQUAL_INT(1287, sel.tiled.items[2]->x);
    TEST_ASSERT_EQUAL_INT(812, sel.tiled.items[2]->y);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/*
 * The bug this whole test file exists to stop: Umbriel reports a window's x relative
 * to the viewport, so scrolling the workspace moves every x by the same amount. An
 * anchor taken from the output's usable_area makes the strip shrink as you scroll
 * right -- the columns that leave the viewport go negative, clamp to the near edge
 * and shrink to nothing -- so a four-column workspace shows three columns, then two.
 * Anchored on the workspace's own left edge the offsets are scroll-invariant, which
 * is the only way this reads as a minimap.
 */
static void test_scrolling_the_workspace_does_not_move_the_strip(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection before = { 0 }, after = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc,
                     "[{\"id\":\"a\",\"workspace\":\"HDMI-A-1:1\",\"x\":1000,\"y\":20,\"w\":1236,\"h\":700},"
                     "{\"id\":\"b\",\"workspace\":\"HDMI-A-1:1\",\"x\":2300,\"y\":20,\"w\":1236,\"h\":700}]");
    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &before));
    /* Copied out now, before the next snapshot: the WnwWindow pointers a selection
     * hands out belong to the state, and the replace below frees the ones this
     * selection is holding. Reading them afterwards is the use-after-free this file's
     * own header warns about -- and ASan, not the plain test run, is what caught it. */
    int before_offsets[2] = { before.tiled.items[0]->x - before.origin_x,
                              before.tiled.items[1]->x - before.origin_x };
    int before_extent = before.extent_w;

    /* The same two windows, viewport slid 2200 px to the right: the leftmost is now
     * well off screen, which is exactly what focusing the last column does. */
    wnw_test_windows(ipc,
                     "[{\"id\":\"a\",\"workspace\":\"HDMI-A-1:1\",\"x\":-1200,\"y\":20,\"w\":1236,\"h\":700},"
                     "{\"id\":\"b\",\"workspace\":\"HDMI-A-1:1\",\"x\":100,\"y\":20,\"w\":1236,\"h\":700}]");
    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &after));

    TEST_ASSERT_EQUAL_INT(0, before_offsets[0]);
    TEST_ASSERT_EQUAL_INT(1300, before_offsets[1]);
    TEST_ASSERT_EQUAL_INT(0, after.tiled.items[0]->x - after.origin_x);
    TEST_ASSERT_EQUAL_INT(1300, after.tiled.items[1]->x - after.origin_x);
    TEST_ASSERT_EQUAL_INT(before_extent, after.extent_w);
    /* And the far column is on the bar, not off its end. */
    TEST_ASSERT_EQUAL_INT(1300 + 1236, after.extent_w);

    wnw_selection_clear(&before);
    wnw_selection_clear(&after);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* A second monitor 2560 over: the anchor is the workspace's left edge, so a column
 * 3440 from it is drawn 3440 along a strip wide enough for it, not dropped off the
 * end of a screen-width bar. */
static void test_the_whole_workspace_fits_the_bar_however_far_it_stretches(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"DP-2\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":2560,\"y\":0,\"width\":2560,\"height\":1440}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"DP-2:1\",\"output\":\"DP-2\",\"active\":true}]");
    wnw_test_windows(ipc, "[{\"id\":\"b\",\"workspace\":\"DP-2:1\",\"x\":6000,\"y\":0,\"w\":800,\"h\":600},"
                          "{\"id\":\"a\",\"workspace\":\"DP-2:1\",\"x\":2560,\"y\":0,\"w\":800,\"h\":600}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "DP-2", &sel));
    TEST_ASSERT_EQUAL_INT(2560, sel.origin_x);
    TEST_ASSERT_EQUAL_INT(0, sel.origin_y);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)sel.tiled.n);
    /* Sorted even though the feed order was not. */
    TEST_ASSERT_EQUAL_STRING("a", sel.tiled.items[0]->id);
    TEST_ASSERT_EQUAL_STRING("b", sel.tiled.items[1]->id);
    TEST_ASSERT_EQUAL_INT(0, sel.tiled.items[0]->x - sel.origin_x);
    TEST_ASSERT_EQUAL_INT(3440, sel.tiled.items[1]->x - sel.origin_x);
    TEST_ASSERT_EQUAL_INT(3440 + 800, sel.extent_w);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The active window is what a click targets, not where the strip starts: an
 * anchor taken from it would slide the whole strip whenever focus moves. */
static void test_the_active_window_is_not_the_anchor(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc,
                     "[{\"id\":\"left\",\"workspace\":\"HDMI-A-1:1\",\"x\":0,\"y\":20},"
                     "{\"id\":\"far\",\"workspace\":\"HDMI-A-1:1\",\"x\":6000,\"y\":20,\"active\":true}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_INT(0, sel.origin_x);
    TEST_ASSERT_EQUAL_INT(20, sel.origin_y);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)sel.tiled.n);
    TEST_ASSERT_EQUAL_STRING("left", sel.tiled.items[0]->id);
    TEST_ASSERT_EQUAL_STRING("far", sel.tiled.items[1]->id);
    TEST_ASSERT_FALSE(sel.tiled.items[0]->active);
    TEST_ASSERT_TRUE(sel.tiled.items[1]->active);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_floating_and_pinned_split_out_of_the_tiled_set(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":1920,\"height\":1080}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"w1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[{\"id\":\"plain\",\"workspace\":\"w1\",\"x\":0,\"y\":0},"
                          "{\"id\":\"float\",\"workspace\":\"w1\",\"x\":10,\"y\":0,\"floating\":true},"
                          "{\"id\":\"pin\",\"workspace\":\"w1\",\"x\":20,\"y\":0,\"pinned\":true},"
                          "{\"id\":\"both\",\"workspace\":\"w1\",\"x\":30,\"y\":0,\"floating\":true,"
                          "\"pinned\":true}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)sel.tiled.n);
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)sel.floating.n);
    TEST_ASSERT_TRUE(has_id(&sel.tiled, "plain"));
    TEST_ASSERT_TRUE(has_id(&sel.floating, "float"));
    TEST_ASSERT_TRUE(has_id(&sel.floating, "pin"));
    TEST_ASSERT_TRUE(has_id(&sel.floating, "both"));
    TEST_ASSERT_FALSE(has_id(&sel.tiled, "pin"));

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Minimized, a hidden tab, a scratchpad window, and a window on no workspace are
 * all invisible somewhere, and none of them belongs in this bar. */
static void test_excludes_minimized_hidden_tabs_scratchpad_and_orphan_workspace(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":1920,\"height\":1080}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"w1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[{\"id\":\"good\",\"workspace\":\"w1\",\"x\":0,\"y\":0},"
                          "{\"id\":\"mini\",\"workspace\":\"w1\",\"x\":10,\"y\":0,\"minimized\":true},"
                          "{\"id\":\"tab\",\"workspace\":\"w1\",\"x\":20,\"y\":0,\"tab_hidden\":true},"
                          "{\"id\":\"pad\",\"workspace\":\"w1\",\"x\":30,\"y\":0,\"scratchpad\":\"1\"},"
                          "{\"id\":\"orphan\",\"workspace\":\"\",\"x\":40,\"y\":0},"
                          "{\"id\":\"other\",\"workspace\":\"w2\",\"x\":50,\"y\":0}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)sel.tiled.n);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.floating.n);
    TEST_ASSERT_TRUE(has_id(&sel.tiled, "good"));
    TEST_ASSERT_FALSE(has_id(&sel.tiled, "mini"));
    TEST_ASSERT_FALSE(has_id(&sel.tiled, "tab"));
    TEST_ASSERT_FALSE(has_id(&sel.tiled, "pad"));
    TEST_ASSERT_FALSE(has_id(&sel.tiled, "orphan"));
    TEST_ASSERT_FALSE(has_id(&sel.tiled, "other"));

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The one message an operator has to be able to act on: the bar is not drawing,
 * and the log has to say which name it wanted and which names exist -- including
 * the disabled one, or "disabled" is indistinguishable from a typo. */
static void test_unknown_monitor_name_reports_known_names(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":1920,\"height\":1080}},"
                          "{\"name\":\"DP-2\",\"enabled\":false,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":0,\"height\":0}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"w1\",\"output\":\"HDMI-A-1\",\"active\":true}]");

    /* The result is stored rather than asserted inside CAPTURE: a failed Unity
     * assertion leaves the test by longjmp, which would skip the stderr restore and
     * leave every later test writing into a temp file. */
    bool refused = true;
    CAPTURE(refused = wnw_select_monitor(s, "DP-9", &sel));
    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_FALSE(refused);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "DP-9"), captured_out);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "HDMI-A-1"), captured_out);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "DP-2"), captured_out);
    /* The exact tail, not just the names: the list is sorted so the same mistake
     * logs the same line every time, and joined with one separator, so a change
     * to either shows up here rather than in someone's log diff. */
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "the compositor has: DP-2, HDMI-A-1"), captured_out);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.tiled.n);
    TEST_ASSERT_NULL(sel.tiled.items);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Every bar starts here: the first draw can be queued before the compositor has
 * named a single output. That must not read as a broken config, so it says nothing
 * at a level a release build prints -- the test binary has no -DDEBUG, so an empty
 * capture is what "silent" looks like from here. */
static void test_no_outputs_yet_is_silent_not_an_error(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };
    bool refused = true;

    wnw_test_windows(ipc, "[{\"id\":\"w1\",\"workspace\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\","
                          "\"x\":0,\"y\":0,\"w\":100,\"h\":100}]");

    CAPTURE(refused = wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_FALSE(refused);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_out, "a bar waiting for its first snapshot complained");

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_disabled_output_fails_the_selection(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":1920,\"height\":1080}},"
                          "{\"name\":\"DP-2\",\"enabled\":false,"
                          "\"usable_area\":{\"x\":1920,\"y\":0,\"width\":0,\"height\":0}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"w1\",\"output\":\"HDMI-A-1\",\"active\":true}]");

    bool refused = true;
    CAPTURE(refused = wnw_select_monitor(s, "DP-2", &sel));
    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_FALSE(refused);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "DP-2"), captured_out);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "disabled"), captured_out);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* A workspace with nothing on it is a normal desktop state, not an error: the bar
 * draws nothing and logs nothing. */
static void test_empty_workspace_is_ok_with_empty_lists(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":1920,\"height\":1060}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"w1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[]");

    bool accepted = false;
    CAPTURE(accepted = wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_TRUE(accepted);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_out, "an empty workspace logged something");
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.tiled.n);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.floating.n);
    TEST_ASSERT_EQUAL_INT(0, sel.origin_x);
    TEST_ASSERT_EQUAL_INT(20, sel.origin_y);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Every bar instance selects for its own monitor only: the focused window on the
 * other output must not appear here, and the tiles that do appear keep their own
 * active flag rather than inheriting a per-monitor one. */
static void test_active_window_on_another_monitor_marks_nothing_here(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":1920,\"height\":1080}},"
                          "{\"name\":\"DP-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":1920,\"y\":0,\"width\":1920,\"height\":1080}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"hdmi\",\"output\":\"HDMI-A-1\",\"active\":true},"
                             "{\"id\":\"dp\",\"output\":\"DP-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[{\"id\":\"here-idle\",\"workspace\":\"hdmi\",\"x\":0,\"y\":0},"
                          "{\"id\":\"here-active\",\"workspace\":\"hdmi\",\"x\":10,\"y\":0,\"active\":true},"
                          "{\"id\":\"there-active\",\"workspace\":\"dp\",\"x\":1920,\"y\":0,"
                          "\"active\":true}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)sel.tiled.n);
    TEST_ASSERT_FALSE(has_id(&sel.tiled, "there-active"));
    TEST_ASSERT_TRUE(has_id(&sel.tiled, "here-idle"));
    TEST_ASSERT_TRUE(has_id(&sel.tiled, "here-active"));
    TEST_ASSERT_FALSE(sel.tiled.items[0]->active);
    TEST_ASSERT_TRUE(sel.tiled.items[1]->active);

    /* The other bar instance gets its own window and its own anchor. */
    WnwSelection other = { 0 };
    TEST_ASSERT_TRUE(wnw_select_monitor(s, "DP-1", &other));
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)other.tiled.n);
    TEST_ASSERT_EQUAL_STRING("there-active", other.tiled.items[0]->id);
    TEST_ASSERT_EQUAL_INT(1920, other.origin_x);

    wnw_selection_clear(&sel);
    wnw_selection_clear(&other);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The draw runs on every snapshot, so the selection is rewritten dozens of times
 * a second: the arrays must be released and rebuilt, not accumulated. LeakSanitizer
 * is what proves the release half. */
static void test_selecting_twice_rebuilds_the_lists(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":1920,\"height\":1080}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"w1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[{\"id\":\"a\",\"workspace\":\"w1\",\"x\":0,\"y\":0}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)sel.tiled.n);

    wnw_test_windows(ipc, "[{\"id\":\"a\",\"workspace\":\"w1\",\"x\":0,\"y\":0},"
                          "{\"id\":\"b\",\"workspace\":\"w1\",\"x\":10,\"y\":0},"
                          "{\"id\":\"c\",\"workspace\":\"w1\",\"x\":20,\"y\":0}]");
    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)sel.tiled.n);

    /* And a selection that now fails leaves nothing half-filled behind. */
    TEST_ASSERT_FALSE(wnw_select_monitor(s, "nope", &sel));
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.tiled.n);
    TEST_ASSERT_NULL(sel.tiled.items);

    /* Clearing twice, and selecting after a clear, are both fine. */
    wnw_selection_clear(&sel);
    wnw_selection_clear(&sel);
    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)sel.tiled.n);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_null_arguments_are_refused(void) {
    WnwState *s = wnw_state_new();
    WnwSelection sel = { 0 };

    TEST_ASSERT_FALSE(wnw_select_monitor(NULL, "HDMI-A-1", &sel));
    TEST_ASSERT_FALSE(wnw_select_monitor(s, NULL, &sel));
    TEST_ASSERT_FALSE(wnw_select_monitor(s, "", &sel));
    TEST_ASSERT_FALSE(wnw_select_monitor(s, "HDMI-A-1", NULL));
    wnw_selection_clear(NULL);
    wnw_selection_clear(&sel);

    wnw_state_free(s);
}

/* The count the visibility gate decides on is the count that would be drawn.
   Floating and pinned windows are drawn, so they count; a minimized window is
   not drawn, so it must not. */
static void test_selection_window_count_is_what_would_be_drawn(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_feed(ipc, FIXTURE_OUTPUTS);
    wnw_test_feed(ipc, FIXTURE_WORKSPACES);
    wnw_test_windows(ipc,
                     "[{\"id\":\"a\",\"workspace\":\"HDMI-A-1:1\",\"x\":100,\"y\":20,\"w\":600,\"h\":700},"
                     "{\"id\":\"b\",\"workspace\":\"HDMI-A-1:1\",\"x\":800,\"y\":20,\"w\":600,\"h\":700,"
                     "\"floating\":true},"
                     "{\"id\":\"c\",\"workspace\":\"HDMI-A-1:1\",\"x\":1500,\"y\":20,\"w\":600,\"h\":700,"
                     "\"minimized\":true}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)wnw_selection_window_count(&sel));

    wnw_selection_clear(&sel);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)wnw_selection_window_count(&sel));

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The real live capture: three windows, every one of them inside the output, so the
   answer is false and the option would take the strip off the bar. */
static void test_offscreen_is_false_when_the_live_capture_fits(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_feed(ipc, FIXTURE_OUTPUTS);
    wnw_test_feed(ipc, FIXTURE_WORKSPACES);
    wnw_test_feed(ipc, FIXTURE_WINDOWS_ACTIVE_WORKSPACE);

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_FALSE(wnw_selection_has_offscreen_window(&sel));
    /* The same snapshot the anchor test above reads: usable_area 0,20 2560x1420. The
     * origin is what the comparison needs that the drawing anchor does not give it --
     * the anchor is the leftmost window, which is inside by definition. */
    TEST_ASSERT_EQUAL_INT(0, sel.area_x);
    TEST_ASSERT_EQUAL_INT(20, sel.area_y);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* One pixel past each edge is off screen. The bottom case decides the comparison for
   the whole feature: a full-height tile in the owner's session ends 12 px inside the
   usable area, so a flush window has to read as inside, and a >= here would pin the
   strip on for every workspace on that output. */
static void test_offscreen_is_true_one_pixel_past_each_edge(void) {
    /* One window per snapshot, each alone on the workspace: an edge has to answer on its
     * own, with no neighbour to lean on. usable_area is 0,20 2560x1420, so the far edges
     * are x 2560 and y 1440. */
    static const char *const past_each_edge[] = {
        "[{\"id\":\"right\",\"workspace\":\"HDMI-A-1:1\",\"x\":2561,\"y\":100,\"w\":100,\"h\":100}]",
        "[{\"id\":\"left\",\"workspace\":\"HDMI-A-1:1\",\"x\":-1,\"y\":100,\"w\":100,\"h\":100}]",
        "[{\"id\":\"bottom\",\"workspace\":\"HDMI-A-1:1\",\"x\":100,\"y\":1441,\"w\":100,\"h\":10}]",
        "[{\"id\":\"top\",\"workspace\":\"HDMI-A-1:1\",\"x\":100,\"y\":19,\"w\":100,\"h\":10}]",
    };
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\",\"active\":true}]");

    for (size_t i = 0; i < sizeof past_each_edge / sizeof past_each_edge[0]; i++) {
        WnwSelection sel = { 0 };

        wnw_test_windows(ipc, past_each_edge[i]);
        TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
        TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_selection_window_count(&sel));
        TEST_ASSERT_TRUE(wnw_selection_has_offscreen_window(&sel));
        wnw_selection_clear(&sel);
    }

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Exactly on the edge is inside, which is what makes the comparison strict on both
   ends: the far edge is the first pixel that is NOT on the output. */
static void test_offscreen_is_false_exactly_on_the_edge(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    /* Right edge 2560 and bottom edge 1440: both equal to the area's own far edge. */
    wnw_test_windows(ipc, "[{\"id\":\"flush\",\"workspace\":\"HDMI-A-1:1\",\"x\":2460,\"y\":1340,"
                          "\"w\":100,\"h\":100}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_FALSE(wnw_selection_has_offscreen_window(&sel));

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* A floating window past the left edge counts even with the tiled set nowhere near it.
   extent_w is anchored on the leftmost *tiled* window and measures rightwards from
   there, so it cannot see this one -- which is the whole reason this function walks the
   windows instead of reading the extent. */
static void test_offscreen_sees_a_floating_window_past_the_left_edge(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[{\"id\":\"tile\",\"workspace\":\"HDMI-A-1:1\",\"x\":300,\"y\":100,"
                          "\"w\":600,\"h\":600},"
                          "{\"id\":\"float\",\"workspace\":\"HDMI-A-1:1\",\"x\":-50,\"y\":100,"
                          "\"w\":400,\"h\":400,\"floating\":true}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_TRUE(wnw_selection_has_offscreen_window(&sel));
    /* The strip still anchors where it always did: a dialog off the left must not slide
     * every tile over, whatever the off-screen answer says. */
    TEST_ASSERT_EQUAL_INT(300, sel.origin_x);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* A fullscreen window reports the whole output box (umbriel
   src/workspace/workspace.cpp:1749-1774), which is taller than the usable area by the
   bar's height, so it reads as outside and the strip stays up. Agreed in the spec -- the
   error is towards showing the minimap -- and pinned here so a later change cannot flip
   it by accident. */
static void test_offscreen_counts_a_fullscreen_window_as_outside(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[{\"id\":\"fs\",\"workspace\":\"HDMI-A-1:1\",\"x\":0,\"y\":0,\"w\":2560,"
                          "\"h\":1440,\"fullscreen\":true}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_TRUE(wnw_selection_has_offscreen_window(&sel));

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Nothing to draw, nothing off screen -- and a box the compositor never sized is not a
   reason to call a window outside either. The first case is what keeps text mode's
   "empty" symbol alive: an empty workspace has no window past any edge, so the only way
   it could be judged off screen is a function that answers true when it has nothing to
   say. */
static void test_offscreen_is_false_for_an_empty_or_unsized_selection(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"HDMI-A-1:1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
    wnw_test_windows(ipc, "[]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.tiled.n);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sel.floating.n);
    TEST_ASSERT_FALSE(wnw_selection_has_offscreen_window(&sel));

    wnw_selection_clear(&sel);
    TEST_ASSERT_FALSE(wnw_selection_has_offscreen_window(&sel));
    TEST_ASSERT_FALSE(wnw_selection_has_offscreen_window(NULL));

    /* An output that has not been sized yet: every number is zero, so nothing can be
     * inside it, and "nothing is inside" must not be reported as "something is outside". */
    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":0,\"width\":0,\"height\":0}}]");
    wnw_test_windows(ipc, "[{\"id\":\"a\",\"workspace\":\"HDMI-A-1:1\",\"x\":0,\"y\":0,\"w\":100,"
                          "\"h\":100}]");
    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_selection_window_count(&sel));
    TEST_ASSERT_FALSE(wnw_selection_has_offscreen_window(&sel));

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

void test_select_suite(void) {
    RUN_TEST(test_live_strip_anchors_on_the_workspace_left_edge);
    RUN_TEST(test_scrolling_the_workspace_does_not_move_the_strip);
    RUN_TEST(test_the_whole_workspace_fits_the_bar_however_far_it_stretches);
    RUN_TEST(test_the_active_window_is_not_the_anchor);
    RUN_TEST(test_floating_and_pinned_split_out_of_the_tiled_set);
    RUN_TEST(test_excludes_minimized_hidden_tabs_scratchpad_and_orphan_workspace);
    RUN_TEST(test_unknown_monitor_name_reports_known_names);
    RUN_TEST(test_no_outputs_yet_is_silent_not_an_error);
    RUN_TEST(test_disabled_output_fails_the_selection);
    RUN_TEST(test_empty_workspace_is_ok_with_empty_lists);
    RUN_TEST(test_active_window_on_another_monitor_marks_nothing_here);
    RUN_TEST(test_selecting_twice_rebuilds_the_lists);
    RUN_TEST(test_null_arguments_are_refused);
    RUN_TEST(test_selection_window_count_is_what_would_be_drawn);
    RUN_TEST(test_offscreen_is_false_when_the_live_capture_fits);
    RUN_TEST(test_offscreen_is_true_one_pixel_past_each_edge);
    RUN_TEST(test_offscreen_is_false_exactly_on_the_edge);
    RUN_TEST(test_offscreen_sees_a_floating_window_past_the_left_edge);
    RUN_TEST(test_offscreen_counts_a_fullscreen_window_as_outside);
    RUN_TEST(test_offscreen_is_false_for_an_empty_or_unsized_selection);
}

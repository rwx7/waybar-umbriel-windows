/* Umbriel window-minimap module for Waybar — snapshot swapping and lifetimes. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "runner.h"
#include "state.h"

/* Test fixtures: the IPC layer hands state malloc'd structs with strdup'd
 * strings, so the tests build them the same way. has_id is left for state to
 * set, because that is state's job. The arrays are heap too -- a replace frees
 * the array it is handed, and an earlier version of these fixtures passed stack
 * arrays, which aborted inside free(). */
static WnwWindow *mkwin(const char *id, const char *app_id) {
    WnwWindow *w = calloc(1, sizeof(*w));
    w->id = strdup(id);
    w->app_id = strdup(app_id);
    return w;
}

static WnwWindow **mkwin_array(size_t n) {
    WnwWindow **items = malloc(n * sizeof(*items));
    TEST_ASSERT_NOT_NULL(items);
    return items;
}

static WnwWorkspace **mkws_array(size_t n) {
    WnwWorkspace **items = malloc(n * sizeof(*items));
    TEST_ASSERT_NOT_NULL(items);
    return items;
}

static WnwOutput **mkout_array(size_t n) {
    WnwOutput **items = malloc(n * sizeof(*items));
    TEST_ASSERT_NOT_NULL(items);
    return items;
}

static WnwWorkspace *mkws(const char *id, const char *output, bool active) {
    WnwWorkspace *ws = calloc(1, sizeof(*ws));
    ws->id = strdup(id);
    ws->output = strdup(output);
    ws->active = active;
    return ws;
}

static WnwOutput *mkout(const char *name, bool enabled, int x, int y, int width, int height) {
    WnwOutput *o = calloc(1, sizeof(*o));
    o->name = strdup(name);
    o->enabled = enabled;
    o->x = x;
    o->y = y;
    o->width = width;
    o->height = height;
    return o;
}

/* A replace swaps the whole snapshot: the windows it drops are gone, not merged
 * into the new set. */
static void test_replace_windows_is_wholesale(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    WnwWindow **three = mkwin_array(3);
    three[0] = mkwin("a", "org.a");
    three[1] = mkwin("b", "org.b");
    three[2] = mkwin("c", "org.c");
    WnwWindowArray arr_three = { three, 3 };
    wnw_state_replace_windows(s, &arr_three);
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)wnw_state_window_count(s));
    TEST_ASSERT_NOT_NULL(wnw_state_find_window(s, "b"));
    TEST_ASSERT_TRUE(wnw_state_find_window(s, "b")->has_id);

    WnwWindow **one = mkwin_array(1);
    one[0] = mkwin("d", "org.d");
    WnwWindowArray arr_one = { one, 1 };
    wnw_state_replace_windows(s, &arr_one);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));
    TEST_ASSERT_NOT_NULL(wnw_state_find_window(s, "d"));
    TEST_ASSERT_NULL(wnw_state_find_window(s, "a"));
    TEST_ASSERT_NULL(wnw_state_find_window(s, "b"));
    TEST_ASSERT_NULL(wnw_state_find_window(s, "c"));

    wnw_state_free(s);
}

/* Umbriel gives scratchpad and some floating windows no id. Two of them in one
 * snapshot must not overwrite each other. */
static void test_empty_id_windows_do_not_collide(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    WnwWindow **two = mkwin_array(2);
    two[0] = mkwin("", "org.one");
    two[1] = mkwin("", "org.two");
    /* The structs outlive the replace because state takes them; the array does
     * not, so the keys are read through these and never through the array. */
    WnwWindow *one = two[0];
    WnwWindow *other = two[1];
    WnwWindowArray arr_two = { two, 2 };
    wnw_state_replace_windows(s, &arr_two);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)wnw_state_window_count(s));

    const WnwWindow *first = wnw_state_find_window(s, one->id);
    const WnwWindow *second = wnw_state_find_window(s, other->id);
    TEST_ASSERT_NOT_NULL(first);
    TEST_ASSERT_NOT_NULL(second);
    TEST_ASSERT_EQUAL_STRING("org.one", first->app_id);
    TEST_ASSERT_EQUAL_STRING("org.two", second->app_id);
    TEST_ASSERT_FALSE(first->has_id);
    TEST_ASSERT_FALSE(second->has_id);
    /* The synthetic keys are the "#N" form the header documents, so they cannot
     * equal the empty id, each other, or a real window id. Which window gets which
     * number is insertion order, so both keys are read back, not assumed. */
    TEST_ASSERT_EQUAL_CHAR('#', one->id[0]);
    TEST_ASSERT_EQUAL_CHAR('#', other->id[0]);
    TEST_ASSERT_TRUE(strcmp(one->id, other->id) != 0);

    wnw_state_free(s);
}

/* The active workspace is per monitor: the active flag alone is not enough, and
 * a monitor with workspaces but none active has no answer. */
static void test_active_workspace_matches_output_and_active_flag(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    WnwWorkspace **three = mkws_array(3);
    three[0] = mkws("1", "HDMI-A-1", true);
    three[1] = mkws("2", "HDMI-A-1", false);
    three[2] = mkws("3", "DP-1", true);
    WnwWorkspaceArray arr_three = { three, 3 };
    wnw_state_replace_workspaces(s, &arr_three);

    const WnwWorkspace *hdmi = wnw_state_active_workspace(s, "HDMI-A-1");
    TEST_ASSERT_NOT_NULL(hdmi);
    TEST_ASSERT_EQUAL_STRING("1", hdmi->id);
    const WnwWorkspace *dp = wnw_state_active_workspace(s, "DP-1");
    TEST_ASSERT_NOT_NULL(dp);
    TEST_ASSERT_EQUAL_STRING("3", dp->id);
    TEST_ASSERT_NULL(wnw_state_active_workspace(s, "DP-2"));
    TEST_ASSERT_NULL(wnw_state_active_workspace(s, NULL));

    WnwWorkspace **idle = mkws_array(1);
    idle[0] = mkws("4", "HDMI-A-1", false);
    WnwWorkspaceArray arr_idle = { idle, 1 };
    wnw_state_replace_workspaces(s, &arr_idle);
    TEST_ASSERT_NULL(wnw_state_active_workspace(s, "HDMI-A-1"));

    wnw_state_free(s);
}

/* A disabled output has no geometry to draw into, so it must be absent rather
 * than a zero-sized box. */
static void test_output_lookup_requires_enabled(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    WnwOutput **two = mkout_array(2);
    two[0] = mkout("DP-1", true, 0, 20, 1920, 1000);
    two[1] = mkout("DP-2", false, 1920, 0, 1920, 1080);
    WnwOutputArray arr_two = { two, 2 };
    wnw_state_replace_outputs(s, &arr_two);

    const WnwOutput *on = wnw_state_output(s, "DP-1");
    TEST_ASSERT_NOT_NULL(on);
    TEST_ASSERT_EQUAL_INT(0, on->x);
    TEST_ASSERT_EQUAL_INT(20, on->y);
    TEST_ASSERT_EQUAL_INT(1920, on->width);
    TEST_ASSERT_EQUAL_INT(1000, on->height);
    TEST_ASSERT_NULL(wnw_state_output(s, "DP-2"));
    TEST_ASSERT_NULL(wnw_state_output(s, "nope"));

    wnw_state_free(s);
}

typedef struct {
    WnwState *s;
    const WnwWindow *captured;
    int fires;
    bool captured_intact;
    bool new_visible;
} Ctx;

static void lifetime_cb(void *user) {
    Ctx *c = user;

    c->fires++;
    c->captured_intact =
        c->captured != NULL && c->captured->app_id != NULL && strcmp(c->captured->app_id, "kept") == 0;
    c->new_visible = wnw_state_find_window(c->s, "new") != NULL;
}

/*
 * The lifetime rule: a callback runs after the new snapshot is in place and
 * before the old one is freed, so a pointer captured from the previous snapshot
 * is still readable inside the callback -- that is what lets the draw code keep
 * a window pointer across the swap.
 *
 * The other half ("after the replace returns, that pointer is not touched
 * again") is not observable from a test: nothing in state can be made to report
 * a pointer it never dereferences. It holds by construction because the free is
 * the last step of the swap, and the sanitizer run is what would catch a
 * violation of it.
 */
static void test_callbacks_fire_after_the_swap_and_before_the_old_snapshot_dies(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    Ctx ctx = { .s = s };

    /* The first snapshot goes in before registering, so the only fire the test
     * has to account for is the interesting swap. */
    WnwWindow **old = mkwin_array(1);
    old[0] = mkwin("old", "kept");
    WnwWindowArray arr_old = { old, 1 };
    wnw_state_replace_windows(s, &arr_old);

    wnw_state_on_update(s, 7, lifetime_cb, &ctx);
    ctx.captured = wnw_state_find_window(s, "old");
    TEST_ASSERT_NOT_NULL(ctx.captured);
    TEST_ASSERT_EQUAL_INT(0, ctx.fires);

    WnwWindow **fresh = mkwin_array(1);
    fresh[0] = mkwin("new", "fresh");
    WnwWindowArray arr_fresh = { fresh, 1 };
    wnw_state_replace_windows(s, &arr_fresh);

    TEST_ASSERT_EQUAL_INT(1, ctx.fires);
    TEST_ASSERT_TRUE_MESSAGE(ctx.captured_intact, "old snapshot was freed before the callback");
    TEST_ASSERT_TRUE_MESSAGE(ctx.new_visible, "callback ran before the new snapshot was visible");
    TEST_ASSERT_EQUAL_STRING("fresh", wnw_state_find_window(s, "new")->app_id);

    wnw_state_free(s);
}

/* ---- what the shared replace must preserve, per family ---- */

/* Two windows arrive with no ext-foreign identifier, which is how a window
 * before the compositor assigns one looks. Both have to survive under keys of
 * state's own making, because the draw shows every window it is told about and
 * a collision would silently drop one. has_id == false is what tells a consumer
 * the id is invented and must not go back over IPC. */
static void test_replace_windows_synthetic_keys_do_not_collide(void) {
    WnwState *s = wnw_state_new();
    WnwWindow **two = mkwin_array(2);
    WnwWindowArray arr = { two, 2 };

    two[0] = mkwin("", "org.a");
    two[1] = mkwin("", "org.b");
    wnw_state_replace_windows(s, &arr);

    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)wnw_state_window_count(s));
    const WnwWindow *a = wnw_state_find_window(s, "#1");
    const WnwWindow *b = wnw_state_find_window(s, "#2");
    TEST_ASSERT_NOT_NULL(a);
    TEST_ASSERT_NOT_NULL(b);
    TEST_ASSERT_FALSE(a->has_id);
    TEST_ASSERT_FALSE(b->has_id);

    wnw_state_free(s);
}

/* A key rewrite that cannot allocate must drop the element, not insert a NULL
 * key: g_hash_table_replace with a NULL key would take it, and every later
 * lookup or iteration would hash NULL. test/ has no seam that makes strdup fail
 * on purpose, so what is asserted here is the invariant that branch exists to
 * keep -- every id-less window ends up reachable under a synthetic key, and the
 * table never holds anything else. */
static void test_replace_windows_survives_a_failed_synthetic_key(void) {
    WnwState *s = wnw_state_new();
    WnwWindow **one = mkwin_array(1);
    WnwWindowArray arr_one = { one, 1 };

    one[0] = mkwin("", "org.a");
    wnw_state_replace_windows(s, &arr_one);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));

    WnwWindow **second = mkwin_array(1);
    WnwWindowArray arr_second = { second, 1 };
    second[0] = mkwin("", "org.b");
    wnw_state_replace_windows(s, &arr_second);

    /* The first snapshot is gone, and the only entry is the new one under the
     * next synthetic key rather than under a NULL or a reused "#1". */
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));
    TEST_ASSERT_NOT_NULL(wnw_state_find_window(s, "#2"));
    TEST_ASSERT_NULL(wnw_state_find_window(s, ""));

    wnw_state_free(s);
}

/* A workspace with no id cannot be keyed, so it is released here and now. It was
 * active on another output, so if it had reached the table the second lookup
 * would have found it. */
static void test_replace_workspaces_drops_entries_without_id(void) {
    WnwState *s = wnw_state_new();
    WnwWorkspace **two = mkws_array(2);

    two[0] = mkws("1", "DP-1", true);
    two[1] = calloc(1, sizeof(*two[1]));
    two[1]->output = strdup("DP-2");
    two[1]->active = true;
    WnwWorkspaceArray arr_ws = { two, 2 };
    wnw_state_replace_workspaces(s, &arr_ws);

    const WnwWorkspace *kept = wnw_state_active_workspace(s, "DP-1");
    TEST_ASSERT_NOT_NULL(kept);
    TEST_ASSERT_EQUAL_STRING("1", kept->id);
    TEST_ASSERT_NULL(wnw_state_active_workspace(s, "DP-2"));

    wnw_state_free(s);
}

static void count_outputs(WnwOutput *o, void *user) {
    (void)o;
    (*(size_t *)user)++;
}

/* Same for an output with no name: dropped, released, and not in the table. */
static void test_replace_outputs_drops_entries_without_name(void) {
    WnwState *s = wnw_state_new();
    WnwOutput **two = mkout_array(2);

    two[0] = mkout("DP-1", true, 0, 0, 1920, 1080);
    two[1] = calloc(1, sizeof(*two[1]));
    two[1]->enabled = true;
    WnwOutputArray arr = { two, 2 };
    wnw_state_replace_outputs(s, &arr);

    TEST_ASSERT_NOT_NULL(wnw_state_output(s, "DP-1"));
    size_t seen = 0;
    wnw_state_each_output(s, count_outputs, &seen);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)seen);

    wnw_state_free(s);
}

/* The lifetime rule again, for the two families that had never had it written
 * down: one shared replace_table now serves all three, so all three have to be
 * proven to install, fire, then free. */
typedef struct {
    WnwState *s;
    const WnwWorkspace *ws;
    const WnwOutput *out;
    int fires;
    bool captured_intact;
    bool new_visible;
} Lifetime;

static void ws_lifetime_cb(void *user) {
    Lifetime *c = user;
    const WnwWorkspace *now = wnw_state_active_workspace(c->s, "DP-1");

    c->fires++;
    c->captured_intact = c->ws != NULL && c->ws->id != NULL && strcmp(c->ws->id, "old") == 0;
    c->new_visible = now != NULL && now->id != NULL && strcmp(now->id, "new") == 0;
}

static void test_callbacks_fire_before_the_old_workspaces_dies(void) {
    WnwState *s = wnw_state_new();
    Lifetime ctx = { .s = s };

    WnwWorkspace **old = mkws_array(1);
    old[0] = mkws("old", "DP-1", true);
    WnwWorkspaceArray arr_old = { old, 1 };
    wnw_state_replace_workspaces(s, &arr_old);

    wnw_state_on_update(s, 7, ws_lifetime_cb, &ctx);
    ctx.ws = wnw_state_active_workspace(s, "DP-1");
    TEST_ASSERT_NOT_NULL(ctx.ws);
    TEST_ASSERT_EQUAL_INT(0, ctx.fires);

    WnwWorkspace **fresh = mkws_array(1);
    fresh[0] = mkws("new", "DP-1", true);
    WnwWorkspaceArray arr_fresh = { fresh, 1 };
    wnw_state_replace_workspaces(s, &arr_fresh);

    TEST_ASSERT_EQUAL_INT(1, ctx.fires);
    TEST_ASSERT_TRUE_MESSAGE(ctx.captured_intact, "old workspaces were freed before the callback");
    TEST_ASSERT_TRUE_MESSAGE(ctx.new_visible, "callback ran before the new workspaces were visible");

    wnw_state_free(s);
}

static void out_lifetime_cb(void *user) {
    Lifetime *c = user;
    const WnwOutput *now = wnw_state_output(c->s, "DP-1");

    c->fires++;
    c->captured_intact = c->out != NULL && c->out->height == 1080;
    c->new_visible = now != NULL && now->height == 600;
}

static void test_callbacks_fire_before_the_old_outputs_dies(void) {
    WnwState *s = wnw_state_new();
    Lifetime ctx = { .s = s };

    WnwOutput **old = mkout_array(1);
    old[0] = mkout("DP-1", true, 0, 0, 1920, 1080);
    WnwOutputArray arr_old = { old, 1 };
    wnw_state_replace_outputs(s, &arr_old);

    wnw_state_on_update(s, 7, out_lifetime_cb, &ctx);
    ctx.out = wnw_state_output(s, "DP-1");
    TEST_ASSERT_NOT_NULL(ctx.out);
    TEST_ASSERT_EQUAL_INT(0, ctx.fires);

    WnwOutput **fresh = mkout_array(1);
    fresh[0] = mkout("DP-1", true, 0, 0, 1920, 600);
    WnwOutputArray arr_fresh = { fresh, 1 };
    wnw_state_replace_outputs(s, &arr_fresh);

    TEST_ASSERT_EQUAL_INT(1, ctx.fires);
    TEST_ASSERT_TRUE_MESSAGE(ctx.captured_intact, "old outputs were freed before the callback");
    TEST_ASSERT_TRUE_MESSAGE(ctx.new_visible, "callback ran before the new outputs were visible");

    wnw_state_free(s);
}

/* A disabled output is not a missing one, and the selector has to say which of
 * the two the config asked for. wnw_state_output cannot answer that: it hides
 * disabled entries by design, so the question needs its own getter. */
static void test_output_exists_distinguishes_disabled_from_unknown(void) {
    WnwState *s = wnw_state_new();
    WnwOutput **two = mkout_array(2);

    two[0] = mkout("DP-1", true, 0, 0, 1920, 1080);
    two[1] = mkout("DP-2", false, 0, 0, 800, 600);
    WnwOutputArray arr = { two, 2 };
    wnw_state_replace_outputs(s, &arr);

    TEST_ASSERT_TRUE(wnw_state_output_exists(s, "DP-1"));
    TEST_ASSERT_TRUE(wnw_state_output_exists(s, "DP-2"));
    TEST_ASSERT_NULL(wnw_state_output(s, "DP-2"));
    TEST_ASSERT_FALSE(wnw_state_output_exists(s, "DP-9"));
    TEST_ASSERT_FALSE(wnw_state_output_exists(NULL, "DP-1"));
    TEST_ASSERT_FALSE(wnw_state_output_exists(s, NULL));

    /* And after a snapshot with nothing in it, nothing exists. */
    WnwOutputArray none = { NULL, 0 };
    wnw_state_replace_outputs(s, &none);
    TEST_ASSERT_FALSE(wnw_state_output_exists(s, "DP-1"));

    wnw_state_free(s);
}

static void counting_cb(void *user) {
    (*(int *)user)++;
}

static void test_remove_update_stops_the_callback(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    int fires = 0;
    wnw_state_on_update(s, 42, counting_cb, &fires);
    wnw_state_remove_update(s, 42);
    wnw_state_remove_update(s, 42);

    WnwWindow **one = mkwin_array(1);
    one[0] = mkwin("a", "org.a");
    WnwWindowArray arr_one = { one, 1 };
    wnw_state_replace_windows(s, &arr_one);
    TEST_ASSERT_EQUAL_INT(0, fires);

    wnw_state_free(s);
}

/* The draw code registers once and must redraw for any of the three snapshots,
 * so every replace fires the registry. */
static void test_every_replace_kind_fires_the_callback(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    int fires = 0;
    wnw_state_on_update(s, 1, counting_cb, &fires);

    WnwWindow **win = mkwin_array(1);
    WnwWorkspace **ws = mkws_array(1);
    WnwOutput **out = mkout_array(1);
    win[0] = mkwin("a", "org.a");
    ws[0] = mkws("1", "DP-1", true);
    out[0] = mkout("DP-1", true, 0, 0, 1920, 1080);
    WnwWindowArray arr_win = { win, 1 };
    wnw_state_replace_windows(s, &arr_win);
    WnwWorkspaceArray arr_ws = { ws, 1 };
    wnw_state_replace_workspaces(s, &arr_ws);
    WnwOutputArray arr_out = { out, 1 };
    wnw_state_replace_outputs(s, &arr_out);
    TEST_ASSERT_EQUAL_INT(3, fires);

    /* Re-registering a key replaces that callback instead of stacking a second
     * copy of it. */
    int other = 0;
    wnw_state_on_update(s, 1, counting_cb, &other);
    WnwWindowArray empty = { NULL, 0 };
    wnw_state_replace_windows(s, &empty);
    TEST_ASSERT_EQUAL_INT(3, fires);
    TEST_ASSERT_EQUAL_INT(1, other);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)wnw_state_window_count(s));

    wnw_state_free(s);
}

/* The header documents "duplicate keys: the last one wins and the earlier one is
 * freed". Umbriel should not repeat an id, but the hash does this by construction and
 * the count must not claim two windows exist when one was dropped -- under a
 * first-wins rule the app_id assertion below fails. */
static void test_duplicate_ids_keep_the_last_window(void) {
    WnwState *s = wnw_state_new();
    TEST_ASSERT_NOT_NULL(s);

    WnwWindow **dup = mkwin_array(2);
    dup[0] = mkwin("same", "first");
    dup[1] = mkwin("same", "second");
    WnwWindowArray arr_dup = { dup, 2 };
    wnw_state_replace_windows(s, &arr_dup);

    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));
    const WnwWindow *kept = wnw_state_find_window(s, "same");
    TEST_ASSERT_NOT_NULL(kept);
    TEST_ASSERT_EQUAL_STRING("second", kept->app_id);

    wnw_state_free(s);
}

/*
 * The selector has to look at every window and every output, which the keyed
 * getters cannot do: it has no ids to ask for, and the outputs getter hides the
 * disabled entries the error message has to name.
 */
typedef struct {
    size_t count;
    bool saw_a, saw_b, saw_disabled;
} Visit;

static void visit_window(WnwWindow *w, void *user) {
    Visit *v = user;

    v->count++;
    if (strcmp(w->id, "a") == 0) {
        v->saw_a = true;
    }
    if (strcmp(w->id, "b") == 0) {
        v->saw_b = true;
    }
}

static void visit_output(WnwOutput *o, void *user) {
    Visit *v = user;

    v->count++;
    if (!o->enabled) {
        v->saw_disabled = true;
    }
}

static void test_each_window_visits_every_window(void) {
    WnwState *s = wnw_state_new();
    Visit v = { 0 };

    WnwWindow **two = mkwin_array(2);
    two[0] = mkwin("a", "org.a");
    two[1] = mkwin("b", "org.b");
    WnwWindowArray arr_two = { two, 2 };
    wnw_state_replace_windows(s, &arr_two);

    wnw_state_each_window(s, visit_window, &v);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)v.count);
    TEST_ASSERT_TRUE(v.saw_a);
    TEST_ASSERT_TRUE(v.saw_b);

    /* Nothing visited, nothing broken, when the snapshot is empty. */
    Visit empty = { 0 };
    WnwWindowArray empty_win = { NULL, 0 };
    wnw_state_replace_windows(s, &empty_win);
    wnw_state_each_window(s, visit_window, &empty);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)empty.count);

    wnw_state_each_window(NULL, visit_window, &v);
    wnw_state_each_window(s, NULL, &v);
    wnw_state_free(s);
}

static void test_each_output_sees_disabled_outputs(void) {
    WnwState *s = wnw_state_new();
    Visit v = { 0 };

    WnwOutput **two = mkout_array(2);
    two[0] = mkout("DP-1", true, 0, 0, 1920, 1080);
    two[1] = mkout("DP-2", false, 1920, 0, 1920, 1080);
    WnwOutputArray arr_two = { two, 2 };
    wnw_state_replace_outputs(s, &arr_two);

    /* The lookup hides DP-2 because it is disabled; the error message the
     * selector builds has to name it anyway, or the operator cannot tell
     * "disabled" from "typo". */
    TEST_ASSERT_NULL(wnw_state_output(s, "DP-2"));
    wnw_state_each_output(s, visit_output, &v);
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)v.count);
    TEST_ASSERT_TRUE(v.saw_disabled);

    wnw_state_free(s);
}

void test_state_suite(void) {
    RUN_TEST(test_replace_windows_is_wholesale);
    RUN_TEST(test_empty_id_windows_do_not_collide);
    RUN_TEST(test_active_workspace_matches_output_and_active_flag);
    RUN_TEST(test_output_lookup_requires_enabled);
    RUN_TEST(test_callbacks_fire_after_the_swap_and_before_the_old_snapshot_dies);
    RUN_TEST(test_callbacks_fire_before_the_old_outputs_dies);
    RUN_TEST(test_output_exists_distinguishes_disabled_from_unknown);
    RUN_TEST(test_callbacks_fire_before_the_old_workspaces_dies);
    RUN_TEST(test_replace_outputs_drops_entries_without_name);
    RUN_TEST(test_replace_workspaces_drops_entries_without_id);
    RUN_TEST(test_replace_windows_survives_a_failed_synthetic_key);
    RUN_TEST(test_replace_windows_synthetic_keys_do_not_collide);
    RUN_TEST(test_remove_update_stops_the_callback);
    RUN_TEST(test_every_replace_kind_fires_the_callback);
    RUN_TEST(test_duplicate_ids_keep_the_last_window);
    RUN_TEST(test_each_window_visits_every_window);
    RUN_TEST(test_each_output_sees_disabled_outputs);
}

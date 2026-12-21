/* Umbriel window-minimap module for Waybar — the payload boundary.

 * payload.c owns both halves of a decoded snapshot: wnw_decode_* builds one and
 * wnw_payload_free_* destroys one. That pairing is the reason the file exists --
 * the field list and the release list for a type must not live apart -- and the
 * release half is what these tests pin, because nothing else exercises it as a
 * unit: state frees an element only when it is a duplicate or unusable, so a
 * field missing from the release hides behind the drop of a whole snapshot.
 *
 * Every struct here is built the way a decoder builds one (calloc'd element,
 * strdup'd string), so LeakSanitizer has something to complain about if the
 * release misses a field.
 */
#include <stdlib.h>
#include <string.h>

#include <cJSON.h>

#include "fixtures.h"
#include "payload.h"
#include "runner.h"
#include "state.h"

static WnwWindow *mkwin(const char *id) {
    WnwWindow *w = calloc(1, sizeof(*w));

    w->id = strdup(id);
    w->title = strdup("title of a window");
    w->app_id = strdup("firefox");
    w->workspace = strdup("HDMI-A-1:1");
    w->output = strdup("HDMI-A-1");
    w->scratchpad = strdup("");
    return w;
}

/* Every string the decoder filled is released. The == half of this test is the
 * caller's view; LeakSanitizer is the half that says the strings went too. */
static void test_free_window_releases_every_string(void) {
    WnwWindow *w = mkwin("aaaa");

    wnw_window_free(w);
}

/* A negative slot is a NULL element, and a window with no id is unusable and so
 * dropped on the spot -- both reach the release with something to survive. */
static void test_free_window_accepts_a_missing_element(void) {
    wnw_window_free(NULL);

    WnwWindow *bare = calloc(1, sizeof(*bare));
    wnw_window_free(bare);
}

static void test_free_workspace_and_output_release_their_strings(void) {
    WnwWorkspace *ws = calloc(1, sizeof(*ws));
    ws->id = strdup("HDMI-A-1:2");
    ws->name = strdup("2");
    ws->output = strdup("HDMI-A-1");
    wnw_workspace_free(ws);

    WnwOutput *o = calloc(1, sizeof(*o));
    o->name = strdup("DP-1");
    wnw_output_free(o);

    wnw_workspace_free(NULL);
    wnw_output_free(NULL);
}

/* The decoders are now callable from outside the IPC path, so a missing data
 * member has an answer that is not a crash: nothing decoded, nothing reported.
 * That is the same { NULL, 0 } an empty array decodes to. */
static void test_decode_survives_a_missing_data_member(void) {
    WnwWindowArray windows = wnw_decode_windows(NULL);
    WnwWorkspaceArray workspaces = wnw_decode_workspaces(NULL);
    WnwOutputArray outputs = wnw_decode_outputs(NULL);

    TEST_ASSERT_NULL(windows.items);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)windows.n);
    TEST_ASSERT_NULL(workspaces.items);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)workspaces.n);
    TEST_ASSERT_NULL(outputs.items);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)outputs.n);
}


static cJSON *parse_or_fail(const char *text) {
    cJSON *root = cJSON_Parse(text);

    TEST_ASSERT_NOT_NULL_MESSAGE(root, text);
    return root;
}

static cJSON *data_of(cJSON *root) {
    cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");

    TEST_ASSERT_NOT_NULL(data);
    return data;
}

/* Hand a decoded snapshot to state, which is what frees it. */
static void give_windows(WnwState *s, WnwWindowArray *items) {
    wnw_state_replace_windows(s, items);
}

/* ---- decode ---- */

static void test_decode_windows_reads_only_the_documented_fields(void) {
    WnwState *s = wnw_state_new();
    cJSON *root = parse_or_fail(FIXTURE_WINDOWS_ACTIVE_WORKSPACE);
    WnwWindowArray decoded = wnw_decode_windows(data_of(root));
    WnwWindow **w = decoded.items;
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_UINT64(3, decoded.n);

    /* The live capture's order, ids and geometry as they arrived. */
    TEST_ASSERT_EQUAL_STRING("4194ab3563680bca5d5bdca52c67d13f", w[0]->id);
    TEST_ASSERT_EQUAL_INT(1287, w[0]->x);
    TEST_ASSERT_EQUAL_INT(32, w[0]->y);
    TEST_ASSERT_EQUAL_INT(1235, w[0]->w);
    TEST_ASSERT_EQUAL_INT(766, w[0]->h);
    TEST_ASSERT_TRUE(w[0]->active);
    TEST_ASSERT_EQUAL_STRING("firefox", w[0]->app_id);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1:1", w[0]->workspace);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1", w[0]->output);
    TEST_ASSERT_EQUAL_STRING("", w[0]->scratchpad);

    TEST_ASSERT_EQUAL_STRING("d46b5649841220764667c7d3dead547d", w[1]->id);
    TEST_ASSERT_EQUAL_INT(37, w[1]->x);
    TEST_ASSERT_EQUAL_INT(1396, w[1]->h);
    TEST_ASSERT_FALSE(w[1]->active);

    TEST_ASSERT_EQUAL_STRING("6ded2e9e554bfd1646f612e47f2c0513", w[2]->id);
    TEST_ASSERT_EQUAL_INT(812, w[2]->y);
    TEST_ASSERT_EQUAL_INT(616, w[2]->h);
    TEST_ASSERT_FALSE(w[2]->active);

    give_windows(s, &decoded);
    cJSON_Delete(root);

    /* The live payload happens to agree on active and focused, which would let a
     * decoder reading the wrong key pass. Here they differ, and the spec says
     * focused is deliberately not read: it is workspace-local remembered focus.
     * The same line also pins every absent field's fallback. */
    cJSON *synthetic = parse_or_fail("{\"data\":[{\"id\":\"a\",\"focused\":true,\"pid\":7}]}");
    WnwWindowArray synth = wnw_decode_windows(data_of(synthetic));
    WnwWindow **one = synth.items;
    TEST_ASSERT_EQUAL_UINT64(1, synth.n);
    TEST_ASSERT_FALSE(one[0]->active);
    TEST_ASSERT_EQUAL_INT(0, one[0]->x);
    TEST_ASSERT_EQUAL_STRING("", one[0]->app_id);
    TEST_ASSERT_EQUAL_STRING("", one[0]->title);
    give_windows(s, &synth);
    cJSON_Delete(synthetic);

    /* An element that is not an object is skipped rather than fatal. */
    cJSON *mixed = parse_or_fail("{\"data\":[{\"id\":\"a\"},\"junk\",42]}");
    WnwWindowArray kept = wnw_decode_windows(data_of(mixed));
    TEST_ASSERT_EQUAL_UINT64(1, kept.n);
    give_windows(s, &kept);
    cJSON_Delete(mixed);

    wnw_state_free(s);
}
static void test_decode_workspaces_reads_the_documented_fields(void) {
    WnwState *s = wnw_state_new();
    cJSON *root = parse_or_fail(FIXTURE_WORKSPACES);
    WnwWorkspaceArray decoded = wnw_decode_workspaces(data_of(root));
    WnwWorkspace **ws = decoded.items;
    TEST_ASSERT_NOT_NULL(ws);
    TEST_ASSERT_EQUAL_UINT64(3, decoded.n);

    const WnwWorkspace *active = NULL;
    for (size_t i = 0; i < decoded.n; i++) {
        if (strcmp(ws[i]->id, "HDMI-A-1:1") == 0) {
            active = ws[i];
        }
    }
    TEST_ASSERT_NOT_NULL(active);
    TEST_ASSERT_EQUAL_STRING("2", active->name);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1", active->output);
    TEST_ASSERT_EQUAL_STRING("scrolling", active->layout);
    TEST_ASSERT_EQUAL_INT(2, active->index);
    TEST_ASSERT_TRUE(active->active);
    TEST_ASSERT_TRUE(active->focused);
    TEST_ASSERT_FALSE(active->urgent);

    wnw_state_replace_workspaces(s, &decoded);
    const WnwWorkspace *found = wnw_state_active_workspace(s, "HDMI-A-1");
    TEST_ASSERT_NOT_NULL(found);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1:1", found->id);
    cJSON_Delete(root);

    /* Again active and focused differ, and the draw keys off active. */
    cJSON *synthetic = parse_or_fail("{\"data\":[{\"id\":\"1\",\"active\":false,\"focused\":true}]}");
    WnwWorkspaceArray synth = wnw_decode_workspaces(data_of(synthetic));
    WnwWorkspace **one = synth.items;
    TEST_ASSERT_EQUAL_UINT64(1, synth.n);
    TEST_ASSERT_FALSE(one[0]->active);
    TEST_ASSERT_TRUE(one[0]->focused);
    TEST_ASSERT_EQUAL_INT(0, one[0]->index);
    TEST_ASSERT_EQUAL_STRING("", one[0]->name);
    wnw_state_replace_workspaces(s, &synth);
    cJSON_Delete(synthetic);

    wnw_state_free(s);
}

/* An entry that names no layout gets "", the way every other string field of a
 * workspace does -- and "" is not one of the four layout names, so the caller's
 * allowlist treats "not named" and "named, never heard of" alike. */
static void test_workspaces_layout_absent_is_empty(void) {
    WnwState *s = wnw_state_new();
    cJSON *synthetic = parse_or_fail("{\"data\":[{\"id\":\"1\",\"name\":\"1\"}]}");
    WnwWorkspaceArray decoded = wnw_decode_workspaces(data_of(synthetic));

    TEST_ASSERT_EQUAL_UINT64(1, decoded.n);
    TEST_ASSERT_NOT_NULL(decoded.items[0]->layout);
    TEST_ASSERT_EQUAL_STRING("", decoded.items[0]->layout);

    wnw_state_replace_workspaces(s, &decoded);
    cJSON_Delete(synthetic);
    wnw_state_free(s);
}
static void test_decode_outputs_reads_the_box(void) {
    WnwState *s = wnw_state_new();
    cJSON *root = parse_or_fail(FIXTURE_OUTPUTS);
    WnwOutputArray decoded = wnw_decode_outputs(data_of(root));
    WnwOutput **out = decoded.items;
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL_UINT64(1, decoded.n);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1", out[0]->name);
    TEST_ASSERT_TRUE(out[0]->enabled);
    TEST_ASSERT_EQUAL_INT(0, out[0]->x);
    TEST_ASSERT_EQUAL_INT(20, out[0]->y);
    TEST_ASSERT_EQUAL_INT(2560, out[0]->width);
    TEST_ASSERT_EQUAL_INT(1420, out[0]->height);

    wnw_state_replace_outputs(s, &decoded);
    const WnwOutput *found = wnw_state_output(s, "HDMI-A-1");
    TEST_ASSERT_NOT_NULL(found);
    TEST_ASSERT_EQUAL_INT(1420, found->height);
    cJSON_Delete(root);

    /* "modes is not walked" is only observable if a nonsense modes value still
     * decodes: a decoder that reached into it would fail here. */
    cJSON *junk_modes = parse_or_fail("{\"data\":[{\"name\":\"DP-9\",\"enabled\":true,\"modes\":\"garbage\","
                                      "\"usable_area\":{\"x\":1,\"y\":2,\"width\":3,\"height\":4}}]}");
    WnwOutputArray junk = wnw_decode_outputs(data_of(junk_modes));
    TEST_ASSERT_EQUAL_UINT64(1, junk.n);
    TEST_ASSERT_EQUAL_INT(3, junk.items[0]->width);
    wnw_state_replace_outputs(s, &junk);
    cJSON_Delete(junk_modes);

    /* A missing usable_area is not a zero-sized box. */
    cJSON *nobox = parse_or_fail("{\"data\":[{\"name\":\"DP-9\",\"enabled\":true}]}");
    WnwOutputArray edge = wnw_decode_outputs(data_of(nobox));
    TEST_ASSERT_EQUAL_UINT64(1, edge.n);
    TEST_ASSERT_EQUAL_INT(0, edge.items[0]->width);
    wnw_state_replace_outputs(s, &edge);
    cJSON_Delete(nobox);

    wnw_state_free(s);
}

/* A window with no ext-foreign identifier arrives with "id":"". The decoder must
 * hand that through untouched -- inventing an id here would hide the case from
 * the state layer, which is what keys it separately. */
static void test_decode_passes_an_empty_id_through(void) {
    WnwState *s = wnw_state_new();
    cJSON *root = parse_or_fail(FIXTURE_WINDOW_NO_ID);
    WnwWindowArray decoded = wnw_decode_windows(data_of(root));
    TEST_ASSERT_EQUAL_UINT64(1, decoded.n);
    TEST_ASSERT_EQUAL_STRING("", decoded.items[0]->id);

    give_windows(s, &decoded);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));
    const WnwWindow *kept = wnw_state_find_window(s, "#1");
    TEST_ASSERT_NOT_NULL(kept);
    TEST_ASSERT_FALSE(kept->has_id);
    TEST_ASSERT_EQUAL_STRING("firefox", kept->app_id);

    cJSON_Delete(root);
    wnw_state_free(s);
}

/* An empty array needs no buffer, so { NULL, 0 } is the whole answer. NULL
 * stops meaning "there was no data array" the moment the dispatcher checks the
 * array itself, which is what lets the empty case go unallocated. */
static void test_decode_empty_array_allocates_nothing_and_reports_zero(void) {
    cJSON *root = parse_or_fail("{\"data\":[]}");

    WnwWindowArray windows = wnw_decode_windows(data_of(root));
    TEST_ASSERT_NULL(windows.items);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)windows.n);

    WnwWorkspaceArray workspaces = wnw_decode_workspaces(data_of(root));
    TEST_ASSERT_NULL(workspaces.items);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)workspaces.n);

    WnwOutputArray outputs = wnw_decode_outputs(data_of(root));
    TEST_ASSERT_NULL(outputs.items);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)outputs.n);

    cJSON_Delete(root);
}


/* There is no array-level release in production -- state takes the array and
 * frees it -- so a test that decodes without handing the result over has to
 * empty it itself. */
static void free_windows(WnwWindowArray *a) {
    for (size_t i = 0; i < a->n; i++) {
        wnw_window_free(a->items[i]);
    }
    free(a->items);
}

static void free_workspaces(WnwWorkspaceArray *a) {
    for (size_t i = 0; i < a->n; i++) {
        wnw_workspace_free(a->items[i]);
    }
    free(a->items);
}

static void free_outputs(WnwOutputArray *a) {
    for (size_t i = 0; i < a->n; i++) {
        wnw_output_free(a->items[i]);
    }
    free(a->items);
}

/* A data array off the wire is whatever the compositor put in it. A scalar where
 * an object belongs is dropped rather than fatal, and the count says so: a
 * decoder that counted array slots instead of elements would report 5 here. */
static void test_decode_windows_skips_non_object_elements(void) {
    cJSON *root = parse_or_fail("{\"data\":[{\"id\":\"a\"},7,\"junk\",null,{\"id\":\"b\"}]}");
    WnwWindowArray a = wnw_decode_windows(data_of(root));

    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)a.n);
    TEST_ASSERT_EQUAL_STRING("a", a.items[0]->id);
    TEST_ASSERT_EQUAL_STRING("b", a.items[1]->id);
    free_windows(&a);
    cJSON_Delete(root);
}

static void test_decode_workspaces_skips_non_object_elements(void) {
    cJSON *root =
        parse_or_fail("{\"data\":[\"junk\",{\"id\":\"HDMI-A-1:1\"},null,7,{\"id\":\"HDMI-A-1:2\"}]}");
    WnwWorkspaceArray a = wnw_decode_workspaces(data_of(root));

    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)a.n);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1:1", a.items[0]->id);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1:2", a.items[1]->id);
    free_workspaces(&a);
    cJSON_Delete(root);
}

static void test_decode_outputs_skips_non_object_elements(void) {
    cJSON *root = parse_or_fail("{\"data\":[{\"name\":\"DP-1\"},[],\"junk\",{\"name\":\"DP-2\"}]}");
    WnwOutputArray a = wnw_decode_outputs(data_of(root));

    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)a.n);
    TEST_ASSERT_EQUAL_STRING("DP-1", a.items[0]->name);
    TEST_ASSERT_EQUAL_STRING("DP-2", a.items[1]->name);
    free_outputs(&a);
    cJSON_Delete(root);
}

void test_payload_suite(void) {

    RUN_TEST(test_decode_windows_reads_only_the_documented_fields);
    RUN_TEST(test_decode_workspaces_reads_the_documented_fields);
    RUN_TEST(test_workspaces_layout_absent_is_empty);
    RUN_TEST(test_decode_outputs_reads_the_box);
    RUN_TEST(test_decode_passes_an_empty_id_through);
    RUN_TEST(test_decode_empty_array_allocates_nothing_and_reports_zero);
    RUN_TEST(test_decode_windows_skips_non_object_elements);
    RUN_TEST(test_decode_workspaces_skips_non_object_elements);
    RUN_TEST(test_decode_outputs_skips_non_object_elements);
    RUN_TEST(test_free_window_releases_every_string);
    RUN_TEST(test_free_window_accepts_a_missing_element);
    RUN_TEST(test_free_workspace_and_output_release_their_strings);
    RUN_TEST(test_decode_survives_a_missing_data_member);
}

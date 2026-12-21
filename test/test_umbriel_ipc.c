/* Umbriel window-minimap module for Waybar — IPC path, framing, decode, actions.
 *
 * The payloads come from test/fixtures.h, captured off the running compositor,
 * so a decoder cannot pass by matching its own assumptions. Where the live
 * capture cannot separate two keys, a line is built by hand and says so.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <gio/gio.h>
#include <glib.h>

#include "capture.h"
#include "fixtures.h"
#include "payload.h"
#include "runner.h"
#include "state.h"
#include "umbriel_ipc.h"

/* The state's own update callback is how "the state changed" is observed: a
 * replace fires it, so counting fires counts replaces. */
static void counting_cb(void *user) {
    (*(int *)user)++;
}

static void seed_one_window(WnwState *s) {
    WnwWindow **one = malloc(sizeof(*one));
    WnwWindowArray arr = { one, 1 };

    one[0] = calloc(1, sizeof(**one));
    one[0]->id = strdup("seed");
    wnw_state_replace_windows(s, &arr);
}

/* ---- socket path ---- */

typedef struct {
    char *umbriel, *xdg, *display;
} Env;

static void env_save(Env *e) {
    e->umbriel = g_strdup(g_getenv("UMBRIEL_SOCKET"));
    e->xdg = g_strdup(g_getenv("XDG_RUNTIME_DIR"));
    e->display = g_strdup(g_getenv("WAYLAND_DISPLAY"));
}

static void env_restore(const Env *e) {
    if (e->umbriel != NULL) {
        g_setenv("UMBRIEL_SOCKET", e->umbriel, TRUE);
    } else {
        g_unsetenv("UMBRIEL_SOCKET");
    }
    if (e->xdg != NULL) {
        g_setenv("XDG_RUNTIME_DIR", e->xdg, TRUE);
    } else {
        g_unsetenv("XDG_RUNTIME_DIR");
    }
    if (e->display != NULL) {
        g_setenv("WAYLAND_DISPLAY", e->display, TRUE);
    } else {
        g_unsetenv("WAYLAND_DISPLAY");
    }
    g_free(e->umbriel);
    g_free(e->xdg);
    g_free(e->display);
}

static void test_socket_path_prefers_umbriel_socket(void) {
    Env env;
    env_save(&env);

    g_setenv("UMBRIEL_SOCKET", "/tmp/umbriel-custom.sock", TRUE);
    g_setenv("XDG_RUNTIME_DIR", "/run/user/1000", TRUE);
    g_setenv("WAYLAND_DISPLAY", "wayland-0", TRUE);

    char *err = NULL;
    char *path = wnw_ipc_socket_path(&err);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_NULL(err);
    TEST_ASSERT_EQUAL_STRING("/tmp/umbriel-custom.sock", path);

    free(path);
    env_restore(&env);
}

static void test_socket_path_falls_back_to_xdg_runtime_dir(void) {
    Env env;
    env_save(&env);

    g_unsetenv("UMBRIEL_SOCKET");
    g_setenv("XDG_RUNTIME_DIR", "/run/user/1000", TRUE);
    g_setenv("WAYLAND_DISPLAY", "wayland-0", TRUE);

    char *err = NULL;
    char *path = wnw_ipc_socket_path(&err);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_NULL(err);
    TEST_ASSERT_EQUAL_STRING("/run/user/1000/umbriel-wayland-0.sock", path);
    free(path);

    /* A session with no WAYLAND_DISPLAY still gets the name Umbriel uses by
     * default rather than "umbriel-.sock". */
    g_unsetenv("WAYLAND_DISPLAY");
    path = wnw_ipc_socket_path(&err);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_NULL(err);
    TEST_ASSERT_EQUAL_STRING("/run/user/1000/umbriel-wayland-0.sock", path);
    free(path);

    env_restore(&env);
}

static void test_socket_path_error_names_both_variables(void) {
    Env env;
    env_save(&env);

    g_unsetenv("UMBRIEL_SOCKET");
    g_unsetenv("XDG_RUNTIME_DIR");

    char *err = NULL;
    char *path = wnw_ipc_socket_path(&err);
    TEST_ASSERT_NULL(path);
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "UMBRIEL_SOCKET"), err);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "XDG_RUNTIME_DIR"), err);

    g_free(err);
    env_restore(&env);
}

/* ---- framing ---- */

static void test_feed_handles_partial_lines(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    int fires = 0;
    wnw_state_on_update(s, 1, counting_cb, &fires);

    const char first[] = "{\"event\":\"workspaces\",\"data\":[";
    const char rest[] = "]}\n";
    TEST_ASSERT_EQUAL_UINT64(sizeof(first) - 1, (uint64_t)(wnw_ipc_feed(ipc, first, sizeof(first) - 1)));
    TEST_ASSERT_EQUAL_INT(0, fires);

    TEST_ASSERT_EQUAL_UINT64(sizeof(rest) - 1, (uint64_t)(wnw_ipc_feed(ipc, rest, sizeof(rest) - 1)));
    TEST_ASSERT_EQUAL_INT(1, fires);

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_feed_keeps_a_trailing_partial(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    int fires = 0;
    wnw_state_on_update(s, 1, counting_cb, &fires);

    const char head[] = "{\"ev";
    TEST_ASSERT_EQUAL_UINT64(strlen(head), (uint64_t)(wnw_ipc_feed(ipc, head, strlen(head))));
    TEST_ASSERT_EQUAL_INT(0, fires);

    /* The only way the rest completes a line is if the head was kept, so this
     * proves "buffered" rather than "dropped". */
    const char tail[] = "ent\":\"workspaces\",\"data\":[]}\n";
    wnw_ipc_feed(ipc, tail, strlen(tail));
    TEST_ASSERT_EQUAL_INT(1, fires);

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* A compositor that streams junk with no newline must not grow a bar process
 * without limit; the buffer is dropped and a later line still works. */
static void test_feed_drops_an_oversized_line(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    int fires = 0;
    wnw_state_on_update(s, 1, counting_cb, &fires);

    const size_t huge = 2u * 1024u * 1024u;
    char *junk = calloc(1, huge);
    TEST_ASSERT_NOT_NULL(junk);
    memset(junk, 'x', huge - 1);
    TEST_ASSERT_EQUAL_UINT64(huge, (uint64_t)(wnw_ipc_feed(ipc, junk, huge)));
    TEST_ASSERT_EQUAL_INT(0, fires);
    free(junk);

    const char line[] = "{\"event\":\"workspaces\",\"data\":[]}\n";
    wnw_ipc_feed(ipc, line, strlen(line));
    TEST_ASSERT_EQUAL_INT(1, fires);

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* ---- decoders ---- */

/* Three complete lines in one buffer, which is what a single recv() returns when
 * the compositor sends a snapshot burst. Each has to be dispatched on its own: a
 * scanner that measures every line from the start of the buffer hands the second
 * one as "line1 + line2", and cJSON parses the first object and ignores the rest,
 * so the later snapshots vanish without an error line. A bar that never sees the
 * workspaces or windows family is a blank bar that logs nothing. */
static void test_feed_dispatches_every_complete_line_in_one_buffer(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    char *all = g_strconcat(FIXTURE_OUTPUTS, "\n", FIXTURE_WORKSPACES, "\n", FIXTURE_WINDOWS_ACTIVE_WORKSPACE,
                            "\n", NULL);

    TEST_ASSERT_EQUAL_UINT64((uint64_t)strlen(all), (uint64_t)wnw_ipc_feed(ipc, all, strlen(all)));

    TEST_ASSERT_NOT_NULL(wnw_state_output(s, "HDMI-A-1"));
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)wnw_state_window_count(s));
    const WnwWorkspace *ws = wnw_state_active_workspace(s, "HDMI-A-1");
    TEST_ASSERT_NOT_NULL_MESSAGE(ws, "the workspaces snapshot in the middle was lost");
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1:1", ws->id);

    g_free(all);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* A line split across two buffers, with a second line already queued behind the
 * split one: the queue has to survive both. */
static void test_feed_dispatches_a_reassembled_line_and_the_one_behind_it(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    const char *first = FIXTURE_OUTPUTS;
    const char *second = FIXTURE_WORKSPACES;
    size_t cut = strlen(first) / 2;

    TEST_ASSERT_EQUAL((int)cut, (int)wnw_ipc_feed(ipc, first, cut));
    TEST_ASSERT_NULL(wnw_state_output(s, "HDMI-A-1"));

    char *rest = g_strconcat(first + cut, "\n", second, "\n", NULL);
    TEST_ASSERT_EQUAL((int)strlen(rest), (int)wnw_ipc_feed(ipc, rest, strlen(rest)));

    TEST_ASSERT_NOT_NULL(wnw_state_output(s, "HDMI-A-1"));
    const WnwWorkspace *ws = wnw_state_active_workspace(s, "HDMI-A-1");
    TEST_ASSERT_NOT_NULL_MESSAGE(ws, "the line behind the reassembled one was lost");
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1:1", ws->id);

    g_free(rest);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}




/* ---- dispatch ---- */

static void test_handle_line_ignores_unknown_events_and_replies(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    int fires = 0;
    seed_one_window(s);
    wnw_state_on_update(s, 1, counting_cb, &fires);

    const char *ignored[] = { "{\"event\":\"submap\",\"data\":null}",
                              "{\"ok\":null}",
                              "{\"err\":\"nope\"}",
                              "{\"event\":\"theme\",\"data\":{}}",
                              "{}",
                              "" };
    for (size_t i = 0; i < sizeof(ignored) / sizeof(ignored[0]); i++) {
        char *err = NULL;
        TEST_ASSERT_TRUE_MESSAGE(wnw_ipc_handle_line(ipc, ignored[i], &err), ignored[i]);
        TEST_ASSERT_NULL_MESSAGE(err, ignored[i]);
    }
    TEST_ASSERT_EQUAL_INT(0, fires);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));

    /* Not JSON, and a snapshot family whose data is not an array: both report an
     * error, and neither may clear what the bar is drawing. */
    const char *broken[] = { "{\"event\":\"windows\",\"data\":[", "{\"event\":\"windows\",\"data\":{}}",
                             "{\"event\":", "not json at all" };
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) {
        char *err = NULL;
        TEST_ASSERT_FALSE_MESSAGE(wnw_ipc_handle_line(ipc, broken[i], &err), broken[i]);
        TEST_ASSERT_NOT_NULL_MESSAGE(err, broken[i]);
        g_free(err);
    }
    TEST_ASSERT_EQUAL_INT(0, fires);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));

    /* The non-array refusal is worded exactly this way, for every family, and it is
     * the dispatcher that says it from here on, so pin the text before that moves. */
    const char *families[] = { "windows", "workspaces", "outputs" };
    for (size_t i = 0; i < sizeof(families) / sizeof(families[0]); i++) {
        char *msg = NULL;
        char *line = g_strdup_printf("{\"event\":\"%s\",\"data\":{}}", families[i]);
        char *want = g_strdup_printf("umbriel: %s snapshot has no data array", families[i]);

        TEST_ASSERT_FALSE_MESSAGE(wnw_ipc_handle_line(ipc, line, &msg), line);
        TEST_ASSERT_NOT_NULL_MESSAGE(msg, line);
        TEST_ASSERT_EQUAL_STRING(want, msg);
        g_free(want);
        g_free(msg);
        g_free(line);
    }

    /* A good line still works after all of that. */
    char *err = NULL;
    TEST_ASSERT_TRUE(wnw_ipc_handle_line(ipc, "{\"event\":\"windows\",\"data\":[]}\n", &err));
    TEST_ASSERT_EQUAL_INT(1, fires);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)wnw_state_window_count(s));

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_handle_line_replaces_the_matching_family_only(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    seed_one_window(s);

    char *err = NULL;
    TEST_ASSERT_TRUE(wnw_ipc_handle_line(ipc, FIXTURE_OUTPUTS, &err));
    TEST_ASSERT_NOT_NULL(wnw_state_output(s, "HDMI-A-1"));
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));

    TEST_ASSERT_TRUE(wnw_ipc_handle_line(ipc, FIXTURE_WINDOWS_ACTIVE_WORKSPACE, &err));
    TEST_ASSERT_EQUAL_UINT64(3, (uint64_t)wnw_state_window_count(s));
    TEST_ASSERT_NOT_NULL(wnw_state_find_window(s, "4194ab3563680bca5d5bdca52c67d13f"));
    TEST_ASSERT_NOT_NULL(wnw_state_output(s, "HDMI-A-1"));

    TEST_ASSERT_TRUE(wnw_ipc_handle_line(ipc, FIXTURE_WORKSPACES, &err));
    const WnwWorkspace *active = wnw_state_active_workspace(s, "HDMI-A-1");
    TEST_ASSERT_NOT_NULL(active);
    TEST_ASSERT_EQUAL_STRING("HDMI-A-1:1", active->id);

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* An empty data array is a real snapshot that happens to hold nothing: it clears
 * the family, it is not the "no data array" refusal, and it says nothing on
 * stderr. Both halves matter -- the first because a bar with no windows still
 * has to lose its tiles, the second because an operator reading the log should
 * not be told their snapshot is malformed. */
static void test_handle_line_empty_data_array_clears_without_error(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    bool ok = false;

    seed_one_window(s);
    TEST_ASSERT_EQUAL_UINT64(1, (uint64_t)wnw_state_window_count(s));

    char *err = NULL;
    /* No assertion inside CAPTURE: a failed one leaves by longjmp and skips the
     * stderr restore. */
    CAPTURE(ok = wnw_ipc_handle_line(ipc, "{\"event\":\"windows\",\"data\":[]}", &err));
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_NULL(err);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)wnw_state_window_count(s));
    TEST_ASSERT_NULL_MESSAGE(strstr(captured_out, "no data array"), captured_out);

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}


/* Whether each family's table has anything in it, by its own observable. */
static bool windows_arrived(const WnwState *s) {
    return wnw_state_window_count(s) == 3;
}

static bool workspaces_arrived(const WnwState *s) {
    return wnw_state_active_workspace(s, "HDMI-A-1") != NULL;
}

static bool outputs_arrived(const WnwState *s) {
    return wnw_state_output(s, "HDMI-A-1") != NULL;
}

/* Every family the dispatcher knows has to be reachable by its own event name
 * and by nothing else. Each row is fed to a state of its own, so the other two
 * predicates say the line did not leak into a family it was not addressed to --
 * which is what a dispatch table with a typo in an event name would break, and
 * what a row deleted by accident breaks just as quietly. */
static void test_handle_line_event_table_matches_every_family(void) {
    const struct {
        const char *line;
        bool (*arrived)(const WnwState *);
    } families[] = {
        { FIXTURE_WINDOWS_ACTIVE_WORKSPACE, windows_arrived },
        { FIXTURE_WORKSPACES, workspaces_arrived },
        { FIXTURE_OUTPUTS, outputs_arrived },
    };
    const size_t n = sizeof(families) / sizeof(families[0]);

    for (size_t hit = 0; hit < n; hit++) {
        WnwState *s = wnw_state_new();
        WnwIpc *ipc = wnw_ipc_new(s);
        char *err = NULL;

        TEST_ASSERT_TRUE_MESSAGE(wnw_ipc_handle_line(ipc, families[hit].line, &err), families[hit].line);
        TEST_ASSERT_NULL_MESSAGE(err, families[hit].line);
        TEST_ASSERT_TRUE_MESSAGE(families[hit].arrived(s), families[hit].line);
        for (size_t other = 0; other < n; other++) {
            if (other != hit) {
                TEST_ASSERT_FALSE_MESSAGE(families[other].arrived(s), families[hit].line);
            }
        }

        /* A name no row claims is not an error and changes nothing: Umbriel
         * pushes events this bar does not draw. */
        err = NULL;
        TEST_ASSERT_TRUE(wnw_ipc_handle_line(ipc, "{\"event\":\"submap\",\"data\":[]}", &err));
        TEST_ASSERT_NULL(err);
        TEST_ASSERT_TRUE(families[hit].arrived(s));

        wnw_ipc_close(ipc);
        wnw_state_free(s);
    }
}

/* ---- actions ---- */

static void test_action_line_wire_format(void) {
    char *line = wnw_ipc_encode_action("window-focus", "d46b5649");
    TEST_ASSERT_NOT_NULL(line);
    TEST_ASSERT_EQUAL_STRING("{\"cmd\":\"action\",\"action\":\"window-focus\",\"window\":\"d46b5649\"}",
                             line);
    free(line);

    /* window-close with no id omits the key rather than sending "". */
    line = wnw_ipc_encode_action("window-close", NULL);
    TEST_ASSERT_NOT_NULL(line);
    TEST_ASSERT_EQUAL_STRING("{\"cmd\":\"action\",\"action\":\"window-close\"}", line);
    free(line);

    /* The action name comes from the config, so a quote in it must stay inside
     * its string instead of ending it. */
    line = wnw_ipc_encode_action("we\"ird", "1");
    TEST_ASSERT_NOT_NULL(line);
    TEST_ASSERT_NOT_NULL(strstr(line, "\\\""));
    cJSON *back = cJSON_Parse(line);
    TEST_ASSERT_NOT_NULL(back);
    TEST_ASSERT_EQUAL_STRING("we\"ird", cJSON_GetObjectItemCaseSensitive(back, "action")->valuestring);
    cJSON_Delete(back);
    free(line);
}

static void test_action_refuses_an_empty_id(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);

    char *err = NULL;
    TEST_ASSERT_FALSE(wnw_ipc_action(ipc, "window-focus", "", &err));
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "empty"), err);
    g_free(err);

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/*
 * The socket path, end to end: a real unix listener in the test, the real
 * wnw_ipc_open against it, and the bytes read back from the accepted side. This
 * is the only place the "writes nothing" promise and the line terminator are
 * observable, and headless-ly so -- Task 12's live check cannot be the first run.
 * On a failed assertion Unity leaves the test early, so a failing run leaves this
 * temp directory and its two sockets behind; that litter marks a failed run, it is
 * not a leak in the passing path.
 */
/* bind + listen on a temp unix socket, filling dir and path for the caller's
 * cleanup. Raw rather than GSocketService: GLib 2.90 removed
 * g_socket_service_add_listener and _accept_listener, so the convenient version
 * of these tests would not build. */
static GSocket *listen_unix(char *dir, char *path, size_t path_size) {
    GError *gerr = NULL;
    GSocketAddress *addr;
    GSocket *listener;

    if (mkdtemp(dir) == NULL) {
        TEST_FAIL_MESSAGE("could not make a temp directory for the socket");
        return NULL;
    }
    snprintf(path, path_size, "%s/s.sock", dir);

    listener = g_socket_new(G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, &gerr);
    TEST_ASSERT_NOT_NULL_MESSAGE(listener, gerr != NULL ? gerr->message : "g_socket_new failed");
    addr = g_unix_socket_address_new(path);
    if (!g_socket_bind(listener, addr, TRUE, &gerr)) {
        TEST_FAIL_MESSAGE(gerr != NULL ? gerr->message : "could not bind the temp socket");
        g_object_unref(addr);
        g_object_unref(listener);
        return NULL;
    }
    g_object_unref(addr);
    if (!g_socket_listen(listener, &gerr)) {
        TEST_FAIL_MESSAGE(gerr != NULL ? gerr->message : "could not listen on the temp socket");
        g_object_unref(listener);
        return NULL;
    }
    return listener;
}

static void test_open_subscribes_and_writes_actions(void) {
    char dir[] = "/tmp/wnw_ipc_test.XXXXXX";
    char path[256];
    GError *gerr = NULL;
    GSocket *client;
    GSocket *listener;
    WnwState *s = wnw_state_new();
    WnwIpc *ipc;
    char *err = NULL;
    gssize got;
    gchar buf[4096];

    listener = listen_unix(dir, path, sizeof(path));
    TEST_ASSERT_NOT_NULL(listener);

    ipc = wnw_ipc_open(path, s, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(ipc, err != NULL ? err : "wnw_ipc_open failed");

    client = g_socket_accept(listener, NULL, &gerr);
    TEST_ASSERT_NOT_NULL_MESSAGE(client, gerr != NULL ? gerr->message : "accept failed");
    g_socket_set_timeout(client, 2);

    /* The first thing on the wire is the subscribe line, terminated: Umbriel
     * parses one object per line, so a JSON object with no newline is not a
     * request, it is a stall until the connection times out. */
    got = g_socket_receive(client, buf, sizeof(buf) - 1, NULL, &gerr);
    TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, (int)got, "no subscribe line arrived");
    buf[got] = '\0';
    TEST_ASSERT_EQUAL_STRING("{\"cmd\":\"subscribe\",\"events\":[\"windows\",\"workspaces\","
                             "\"outputs\"]}\n",
                             buf);

    err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(wnw_ipc_action(ipc, "window-focus", "abc", &err),
                             err != NULL ? err : "action failed");
    got = g_socket_receive(client, buf, sizeof(buf) - 1, NULL, &gerr);
    TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, (int)got, "no action line arrived");
    buf[got] = '\0';
    TEST_ASSERT_EQUAL_STRING("{\"cmd\":\"action\",\"action\":\"window-focus\",\"window\":\"abc\"}\n", buf);

    /* The empty-id refusal, proven by silence: the accepted side times out
     * reading instead of receiving a line it should never have got. */
    err = NULL;
    TEST_ASSERT_FALSE(wnw_ipc_action(ipc, "window-focus", "", &err));
    TEST_ASSERT_NOT_NULL(err);
    g_free(err);
    g_socket_set_timeout(client, 1);
    gerr = NULL;
    got = g_socket_receive(client, buf, sizeof(buf) - 1, NULL, &gerr);
    TEST_ASSERT_TRUE_MESSAGE(got <= 0, "an action with an empty id was written to the socket");
    TEST_ASSERT_TRUE_MESSAGE(gerr != NULL && g_error_matches(gerr, G_IO_ERROR, G_IO_ERROR_TIMED_OUT),
                             "the socket answered something else");
    g_clear_error(&gerr);

    wnw_ipc_close(ipc);
    g_socket_close(client, NULL);
    g_object_unref(client);
    g_socket_close(listener, NULL);
    g_object_unref(listener);
    unlink(path);
    rmdir(dir);
    wnw_state_free(s);
}

/* Every way out of a write releases the line buffer it built, including the exit
 * taken before a byte is sent and the one taken after the compositor has gone.
 * LeakSanitizer is the real assertion; what is pinned here is that folding the
 * exits into one label changes no message. */
static void test_write_action_reports_every_failure_path(void) {
    char dir[] = "/tmp/wnw_ipc_test.XXXXXX";
    char path[256];
    GError *gerr = NULL;
    GSocket *client;
    GSocket *listener;
    WnwState *s = wnw_state_new();
    WnwIpc *ipc;
    char *err = NULL;
    bool failed = false;

    /* Nothing dialed yet. */
    ipc = wnw_ipc_new(s);
    TEST_ASSERT_FALSE(wnw_ipc_action(ipc, "window-focus", "abc", &err));
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_EQUAL_STRING("umbriel: not connected, so the action was not sent", err);
    g_clear_pointer(&err, g_free);
    wnw_ipc_close(ipc);

    /* Dialed, and then the peer closes while our side stays open. The first send
     * after that can still land in the kernel buffer, so this writes until the
     * socket notices, which is what the exit inside the send loop is for. */
    listener = listen_unix(dir, path, sizeof(path));
    TEST_ASSERT_NOT_NULL(listener);
    ipc = wnw_ipc_open(path, s, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(ipc, err != NULL ? err : "wnw_ipc_open failed");
    client = g_socket_accept(listener, NULL, &gerr);
    TEST_ASSERT_NOT_NULL_MESSAGE(client, gerr != NULL ? gerr->message : "accept failed");
    g_socket_close(client, NULL);

    for (int try_ = 0; try_ < 8 && !failed; try_++) {
        err = NULL;
        failed = !wnw_ipc_action(ipc, "window-focus", "abc", &err);
        if (failed) {
            TEST_ASSERT_NOT_NULL(err);
            TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "umbriel: write failed"), err);
            g_clear_pointer(&err, g_free);
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(failed, "the write never noticed the closed peer");

    wnw_ipc_close(ipc);
    g_object_unref(client);
    g_object_unref(listener);
    unlink(path);
    rmdir(dir);
    wnw_state_free(s);
}

/* Nothing else in this suite runs a main context, so the wiring that turns bytes
 * on a socket into state -- create_source, the callback, attach -- is otherwise
 * unproven. It was written against a mutation: watching a NULL socket instead of
 * the real one leaves every other test in the binary green. */
static void test_open_watches_the_socket_for_snapshot_lines(void) {
    char dir[] = "/tmp/wnw_ipc_test.XXXXXX";
    char path[256];
    GError *gerr = NULL;
    GSocket *client;
    GSocket *listener;
    WnwState *s = wnw_state_new();
    WnwIpc *ipc;
    char *err = NULL;

    listener = listen_unix(dir, path, sizeof(path));
    TEST_ASSERT_NOT_NULL(listener);
    ipc = wnw_ipc_open(path, s, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(ipc, err != NULL ? err : "wnw_ipc_open failed");
    client = g_socket_accept(listener, NULL, &gerr);
    TEST_ASSERT_NOT_NULL_MESSAGE(client, gerr != NULL ? gerr->message : "accept failed");

    static const char line[] = "{\"event\":\"windows\",\"data\":[{\"id\":\"w1\",\"app_id\":\"firefox\"}]}\n";
    TEST_ASSERT_EQUAL_INT((int)sizeof(line) - 1,
                          (int)g_socket_send(client, line, sizeof(line) - 1, NULL, &gerr));

    /* The watch sits on the default context, so that is the one to spin. Bounded
     * by a deadline rather than blocking: a watch that never fires has to fail
     * this test, not hang the suite. */
    gint64 deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
    while (wnw_state_window_count(s) == 0 && g_get_monotonic_time() < deadline) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
    TEST_ASSERT_EQUAL_UINT64_MESSAGE(1, (uint64_t)wnw_state_window_count(s),
                                     "a snapshot on the socket never reached the state");
    TEST_ASSERT_NOT_NULL(wnw_state_find_window(s, "w1"));

    wnw_ipc_close(ipc);
    g_object_unref(client);
    g_object_unref(listener);
    unlink(path);
    rmdir(dir);
    wnw_state_free(s);
}

/* Waybar and Umbriel start in whatever order the session manager likes. A client
 * for a socket that is not there yet is not a failure -- it dials until it gets
 * through -- and until it does, an action is refused with a reason. */
static void test_open_deferred_accepts_a_socket_that_is_not_there_yet(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_open_deferred("/tmp/wnw-definitely-not-there.sock", s);
    char *err = NULL;

    TEST_ASSERT_NOT_NULL(ipc);
    TEST_ASSERT_FALSE(wnw_ipc_action(ipc, "window-focus", "abc", &err));
    TEST_ASSERT_NOT_NULL(err);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(err, "not connected"), err);
    g_free(err);

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The dial has to really happen, not just be promised: the listener appears only
 * after the client exists, and the subscribe line still arrives. */
static void test_open_deferred_dials_once_the_socket_appears(void) {
    char dir[] = "/tmp/wnw_ipc_test.XXXXXX";
    char path[256];
    GError *gerr = NULL;
    GSocket *listener;
    GSocketAddress *addr;
    GSocket *client = NULL;
    WnwState *s = wnw_state_new();
    WnwIpc *ipc;
    gssize got;
    gchar buf[4096];

    if (mkdtemp(dir) == NULL) {
        TEST_FAIL_MESSAGE("could not make a temp directory for the socket");
        return;
    }
    snprintf(path, sizeof(path), "%s/s.sock", dir);

    ipc = wnw_ipc_open_deferred(path, s);
    TEST_ASSERT_NOT_NULL(ipc);

    listener = g_socket_new(G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, &gerr);
    TEST_ASSERT_NOT_NULL_MESSAGE(listener, gerr != NULL ? gerr->message : "g_socket_new failed");
    addr = g_unix_socket_address_new(path);
    if (!g_socket_bind(listener, addr, TRUE, &gerr)) {
        TEST_FAIL_MESSAGE(gerr != NULL ? gerr->message : "could not bind the temp socket");
        return;
    }
    g_object_unref(addr);
    if (!g_socket_listen(listener, &gerr)) {
        TEST_FAIL_MESSAGE(gerr != NULL ? gerr->message : "could not listen on the temp socket");
        return;
    }
    g_socket_set_blocking(listener, FALSE);

    /* The redial timer fires one second after the client was created, so pump the
     * main context and poll the listener until something arrives. */
    for (int i = 0; i < 250 && client == NULL; i++) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(10 * 1000);
        g_clear_error(&gerr);
        client = g_socket_accept(listener, NULL, &gerr);
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(client, "the deferred client never dialled");

    g_socket_set_timeout(client, 2);
    got = g_socket_receive(client, buf, sizeof(buf) - 1, NULL, &gerr);
    TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, (int)got, "no subscribe line arrived");
    buf[got] = '\0';
    TEST_ASSERT_EQUAL_STRING("{\"cmd\":\"subscribe\",\"events\":[\"windows\",\"workspaces\","
                             "\"outputs\"]}\n",
                             buf);

    wnw_ipc_close(ipc);
    g_socket_close(client, NULL);
    g_object_unref(client);
    g_socket_close(listener, NULL);
    g_object_unref(listener);
    unlink(path);
    rmdir(dir);
    wnw_state_free(s);
}

/* The other half of the login race: Umbriel is usually already up when a bar is
 * restarted, and a client that waits for a timer to make its first attempt makes
 * that common case pay the timer anyway -- the bar sits blank for a second before
 * the first snapshot can even exist. An already-listening socket is dialled now. */
static void test_open_deferred_dials_at_once_when_the_socket_is_there(void) {
    char dir[] = "/tmp/wnw_ipc_test.XXXXXX";
    char path[256];
    GError *gerr = NULL;
    GSocket *listener = listen_unix(dir, path, sizeof(path));
    GSocket *client = NULL;
    WnwState *s = wnw_state_new();
    WnwIpc *ipc;

    TEST_ASSERT_NOT_NULL(listener);
    /* listen_unix leaves the listener blocking, and an accept that waits for a
     * connection that never comes hangs the whole suite. */
    g_socket_set_blocking(listener, FALSE);
    ipc = wnw_ipc_open_deferred(path, s);
    TEST_ASSERT_NOT_NULL(ipc);

    /* Half a second of main context, well under the redial interval: this asks
     * whether the first attempt happened now rather than on the timer. */
    gint64 deadline = g_get_monotonic_time() + 500 * G_TIME_SPAN_MILLISECOND;
    while (client == NULL && g_get_monotonic_time() < deadline) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(2000);
        g_clear_error(&gerr);
        client = g_socket_accept(listener, NULL, &gerr);
    }
    TEST_ASSERT_NOT_NULL_MESSAGE(client, "the deferred client waited for the redial timer");

    wnw_ipc_close(ipc);
    if (client != NULL) {
        g_socket_close(client, NULL);
        g_object_unref(client);
    }
    g_socket_close(listener, NULL);
    g_object_unref(listener);
    unlink(path);
    rmdir(dir);
    wnw_state_free(s);
}

/* g_object_unref does not accept NULL -- that is g_clear_object -- so unrefing the
 * local a successful dial has already handed over writes a GLib CRITICAL to stderr on
 * every connect. Harmless-looking, until someone runs the bar under
 * G_DEBUG=fatal-criticals to debug something else and it aborts as it subscribes. */
static WnwIpc *dial_flushed(const char *path, WnwState *s) {
    WnwIpc *ipc = wnw_ipc_open(path, s, NULL);

    /* GLib's default handler writes with fputs and may leave the line in stderr's
     * buffer, which the capture below would then read as silence. */
    fflush(stderr);
    return ipc;
}

static void test_a_successful_dial_logs_no_glib_critical(void) {
    char dir[] = "/tmp/wnw_ipc_test.XXXXXX";
    char path[256];
    GSocket *listener = listen_unix(dir, path, sizeof(path));
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = NULL;

    TEST_ASSERT_NOT_NULL(listener);
    /* No assertion inside CAPTURE: a failed one leaves by longjmp and skips the
     * stderr restore. */
    CAPTURE(ipc = dial_flushed(path, s));
    TEST_ASSERT_NOT_NULL_MESSAGE(ipc, "the dial itself failed, so there was nothing to log");
    TEST_ASSERT_NULL_MESSAGE(strstr(captured_out, "g_object_unref"), captured_out);

    wnw_ipc_close(ipc);
    g_socket_close(listener, NULL);
    g_object_unref(listener);
    unlink(path);
    rmdir(dir);
    wnw_state_free(s);
}

/* A stale or absent socket file is an error the caller can show, not a hang and
 * not a silently dead bar. */
static void test_open_reports_a_socket_it_cannot_reach(void) {
    WnwState *s = wnw_state_new();
    char *err = NULL;

    const char *unreachable[] = { "/tmp/wnw-no-such-socket.sock", "/dev/null" };

    /* The first path is not there, the second is there and is not a socket: both
     * fail at connect, and neither may leave the socket or the address behind. */
    for (size_t i = 0; i < sizeof(unreachable) / sizeof(unreachable[0]); i++) {
        WnwIpc *ipc = wnw_ipc_open(unreachable[i], s, &err);
        TEST_ASSERT_NULL_MESSAGE(ipc, unreachable[i]);
        TEST_ASSERT_NOT_NULL_MESSAGE(err, unreachable[i]);
        g_clear_pointer(&err, g_free);
    }

    wnw_state_free(s);
}

void test_umbriel_ipc_suite(void) {
    RUN_TEST(test_socket_path_prefers_umbriel_socket);
    RUN_TEST(test_socket_path_falls_back_to_xdg_runtime_dir);
    RUN_TEST(test_socket_path_error_names_both_variables);
    RUN_TEST(test_feed_handles_partial_lines);
    RUN_TEST(test_feed_keeps_a_trailing_partial);
    RUN_TEST(test_feed_drops_an_oversized_line);
    RUN_TEST(test_feed_dispatches_every_complete_line_in_one_buffer);
    RUN_TEST(test_feed_dispatches_a_reassembled_line_and_the_one_behind_it);
    RUN_TEST(test_handle_line_ignores_unknown_events_and_replies);
    RUN_TEST(test_handle_line_replaces_the_matching_family_only);
    RUN_TEST(test_handle_line_empty_data_array_clears_without_error);
    RUN_TEST(test_handle_line_event_table_matches_every_family);
    RUN_TEST(test_action_line_wire_format);
    RUN_TEST(test_action_refuses_an_empty_id);
    RUN_TEST(test_open_subscribes_and_writes_actions);
    RUN_TEST(test_open_deferred_accepts_a_socket_that_is_not_there_yet);
    RUN_TEST(test_open_deferred_dials_once_the_socket_appears);
    RUN_TEST(test_open_deferred_dials_at_once_when_the_socket_is_there);
    RUN_TEST(test_a_successful_dial_logs_no_glib_critical);
    RUN_TEST(test_open_reports_a_socket_it_cannot_reach);
    RUN_TEST(test_write_action_reports_every_failure_path);
    RUN_TEST(test_open_watches_the_socket_for_snapshot_lines);
}

/* Umbriel window-minimap module for Waybar — push a line through the real IPC
 * decoder. See feed.h for why tests do not build state by hand. */
#include "feed.h"

#include <stdlib.h>

#include <glib.h>

#include "runner.h"

void wnw_test_feed(WnwIpc *ipc, const char *line) {
    char *err = NULL;

    TEST_ASSERT_TRUE_MESSAGE(wnw_ipc_handle_line(ipc, line, &err), line);
    TEST_ASSERT_NULL_MESSAGE(err, line);
    free(err);
}

static void feed_event(WnwIpc *ipc, const char *event, const char *array_json) {
    char *line = g_strdup_printf("{\"event\":\"%s\",\"data\":%s}", event, array_json);

    wnw_test_feed(ipc, line);
    g_free(line);
}

void wnw_test_outputs(WnwIpc *ipc, const char *array_json) {
    feed_event(ipc, "outputs", array_json);
}

void wnw_test_workspaces(WnwIpc *ipc, const char *array_json) {
    feed_event(ipc, "workspaces", array_json);
}

void wnw_test_windows(WnwIpc *ipc, const char *array_json) {
    feed_event(ipc, "windows", array_json);
}

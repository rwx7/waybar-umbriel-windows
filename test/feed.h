/* Umbriel window-minimap module for Waybar — push a line through the real IPC
 * decoder, so a test's state arrives the way the module's does.
 *
 * Building WnwState by hand would let a test pass while the decoder was broken,
 * and the selection and text tests are only worth anything if they exercise the
 * bytes Umbriel actually sends. A bad fixture fails here with the offending line
 * in the message, which points at the test rather than at the module.
 */
#ifndef WNW_TEST_FEED_H
#define WNW_TEST_FEED_H

#include "umbriel_ipc.h"

void wnw_test_feed(WnwIpc *ipc, const char *line);

/* Each takes the JSON array that goes in the event's "data" field. */
void wnw_test_outputs(WnwIpc *ipc, const char *array_json);
void wnw_test_workspaces(WnwIpc *ipc, const char *array_json);
void wnw_test_windows(WnwIpc *ipc, const char *array_json);

#endif /* WNW_TEST_FEED_H */

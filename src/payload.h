/* Umbriel window-minimap module for Waybar — the payload boundary.
 *
 * Decode and release, for the three snapshot families. Both halves are here
 * because they are one job: the field list of a snapshot type and the list of
 * what has to be freed for it drift apart the moment they live in different
 * files, and the drift shows up as a leak nobody can see.
 */
#ifndef WNW_PAYLOAD_H
#define WNW_PAYLOAD_H

#include <cJSON.h>

#include "state.h"

/*
 * Each decoder reads the fields the design lists and nothing else: the outputs
 * payload carries 25 video modes nobody reads, so the decoder stops at the four
 * usable_area numbers. `data` must be a JSON array -- the dispatcher checks, so
 * a missing or wrong-typed data member is refused there rather than here, and a
 * NULL decodes to the same { NULL, 0 } an empty array does. An element that is
 * not an object is skipped, and a missing or wrong-typed field falls back to
 * 0 / false / "".
 *
 * The array, its elements and their strings are freed by wnw_state_replace_*,
 * which takes the array struct and zeroes it. The three free functions below are
 * what it releases each element with, and they read the same string tables the
 * decoders do.
 */
WnwWindowArray wnw_decode_windows(const cJSON *data);
WnwWorkspaceArray wnw_decode_workspaces(const cJSON *data);
WnwOutputArray wnw_decode_outputs(const cJSON *data);

void wnw_window_free(WnwWindow *w);
void wnw_workspace_free(WnwWorkspace *ws);
void wnw_output_free(WnwOutput *o);

#endif /* WNW_PAYLOAD_H */

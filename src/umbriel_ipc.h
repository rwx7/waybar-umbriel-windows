/* Umbriel window-minimap module for Waybar — the Umbriel IPC client.
 *
 * One connection, and it is the subscribed one: Umbriel closes any connection
 * that never subscribes, so actions go back out on the same socket that streams
 * the snapshots. Lines are one JSON object each way; snapshots arrive as
 * {"event":...,"data":[...]}, replies as {"ok":...} or {"err":...}. Reading a
 * payload is not part of the job: the field lists are in payload.h.
 */
#ifndef WNW_UMBRIEL_IPC_H
#define WNW_UMBRIEL_IPC_H

#include <stdbool.h>
#include <stddef.h>

#include <cJSON.h>

#include "state.h"

/*
 * $UMBRIEL_SOCKET if set and non-empty, else
 * $XDG_RUNTIME_DIR/umbriel-$WAYLAND_DISPLAY.sock with WAYLAND_DISPLAY defaulting
 * to "wayland-0", else NULL with *err naming both variables the operator may
 * have forgotten to set.
 */
char *wnw_ipc_socket_path(char **err);

typedef struct WnwIpc WnwIpc;

/*
 * An instance with its read buffer and its state, but no socket: every pure
 * piece below works on it, and the two functions that write report that no
 * connection is open. wnw_ipc_open builds on this and then dials.
 */
WnwIpc *wnw_ipc_new(WnwState *state);

/* Dials path non-blocking, writes the subscribe line, and watches the socket on
 * the GLib main context for G_IO_IN | G_IO_HUP | G_IO_ERR. Snapshots go straight
 * into wnw_state_replace_*, which fires the state's own update callbacks, so
 * there is no snapshot callback here to register. On hangup or error the watch is
 * removed and a fixed 1 s timer redials and re-subscribes. */
WnwIpc *wnw_ipc_open(const char *path, WnwState *state, char **err);

/*
 * An instance that dials at once and, if nothing is listening yet, keeps dialing on
 * the same 1 s timer the drop path uses. Waybar and Umbriel start in whatever order
 * the session manager likes, and a client that gives up because the socket was two
 * seconds late leaves an empty bar until Waybar restarts. A path that cannot be
 * reached yet is therefore not an error here; NULL means no path or no memory. The
 * first attempt is not one of the timer's, because the common case is a restarted
 * bar whose compositor has been up for hours.
 */
WnwIpc *wnw_ipc_open_deferred(const char *path, WnwState *state);

void wnw_ipc_close(WnwIpc *ipc);

/*
 * Writes one action line. A window_id that is the empty string is refused
 * without writing: an empty id is a window Umbriel cannot name, so the click
 * would be answered by an error naming the field. A NULL window_id is allowed
 * and omits the "window" key, which is what `window-close` with no id means.
 */
bool wnw_ipc_action(WnwIpc *ipc, const char *action, const char *window_id, char **err);

/*
 * Framing and dispatch. Every byte of buf is taken; anything after the last
 * newline stays in the internal buffer until the next call, so a caller that
 * read half a snapshot line never has to resend it. Dispatch -- and therefore
 * any state change -- happens only on complete lines. Returns the number of
 * bytes taken from buf, which is len.
 */
size_t wnw_ipc_feed(WnwIpc *ipc, const char *buf, size_t len);

/*
 * One complete line. windows / workspaces / outputs replace their snapshot;
 * anything else, including submap events and ok / err replies, is true with no
 * state change. False with *err set when the line is not JSON, or when a
 * snapshot family's data is not an array: a malformed snapshot must never clear
 * the bar.
 */
bool wnw_ipc_handle_line(WnwIpc *ipc, const char *line, char **err);

/* {"cmd":"action","action":"<action>","window":"<id>"}, or without the window
 * key when window_id is NULL. malloc'd; escaping is cJSON's, so an action name
 * holding a quote cannot break out of its string. */
char *wnw_ipc_encode_action(const char *action, const char *window_id);

#endif /* WNW_UMBRIEL_IPC_H */

/* Umbriel window-minimap module for Waybar — the shared snapshot state.
 *
 * One WnwState holds the three Umbriel snapshots. The GSource that reads the Umbriel
 * socket and the code that draws the bar both run on the GLib main context in one
 * thread, so nothing here locks -- there is nothing to lock against. What this
 * file does order is lifetimes across a replace: a snapshot is swapped whole, and
 * the old one is freed only after the update callbacks have run, because a
 * callback (the draw) may still be holding pointers into it.
 */
#ifndef WNW_STATE_H
#define WNW_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * One window. Every string is owned by the struct and strdup'd by the IPC
 * layer, because state frees them along with the struct.
 *
 * has_id is false when Umbriel gave the window no id. Those windows are keyed by a
 * synthetic "#N" written into id, so they cannot collide with each other or with
 * a real one -- and that id is NOT a compositor window id, so it must never go back
 * over the IPC socket.
 */
typedef struct {
    char *id;
    char *workspace, *output, *app_id, *title, *scratchpad;
    int x, y, w, h;
    bool floating, pinned, urgent, minimized, tab_hidden, fullscreen, active;
    bool has_id;
} WnwWindow;

/* One workspace. id is always present, so workspaces are keyed by id. layout is the
 * layout the workspace is actually using -- "scrolling", "dwindle", "master" or
 * "stacking", and "" when the entry named none -- already reflecting a runtime
 * workspace-set-layout, which is what the draw decision needs. */
typedef struct {
    char *id, *name, *output, *layout;
    int index;
    bool active, focused, urgent;
} WnwWorkspace;

/* One output. x/y/width/height are its usable_area, not its full extent. */
typedef struct {
    char *name;
    bool enabled;
    int x, y, width, height;
} WnwOutput;

/*
 * One decoded snapshot. `items` is a malloc'd array of n pointers, or { NULL, 0 }
 * for an empty snapshot -- an empty array needs no buffer, and NULL no longer
 * means "the payload was malformed" because the caller checks the JSON array
 * before asking for a decode.
 *
 * wnw_state_replace_* takes the array, and zeroes it, so the caller cannot use
 * it twice by accident.
 */
typedef struct {
    WnwWindow **items;
    size_t n;
} WnwWindowArray;
typedef struct {
    WnwWorkspace **items;
    size_t n;
} WnwWorkspaceArray;
typedef struct {
    WnwOutput **items;
    size_t n;
} WnwOutputArray;

/* Opaque: the three hash tables and the update callbacks are internal. */
typedef struct WnwState WnwState;

WnwState *wnw_state_new(void);
void wnw_state_free(WnwState *s);

/*
 * Each replace takes ownership of items->items, of every element in it, and of
 * every string inside those elements, and frees the snapshot it drops. The
 * array, each element and every string must come from malloc/calloc/strdup,
 * since state frees them with free(); payload.c is what allocates them and what
 * knows what each element owns. The call zeroes *items, so passing the same
 * array twice is a no-op rather than a double free. n == 0 with items == NULL
 * clears the table. Duplicate keys: the last one wins and the earlier one is
 * freed.
 */
void wnw_state_replace_windows(WnwState *s, WnwWindowArray *items);
void wnw_state_replace_workspaces(WnwState *s, WnwWorkspaceArray *items);
void wnw_state_replace_outputs(WnwState *s, WnwOutputArray *items);

/* Every lookup returns a pointer owned by state: valid until the next replace
 * on that table, and NULL when absent. */
const WnwWindow *wnw_state_find_window(const WnwState *s, const char *id);
const WnwWorkspace *wnw_state_active_workspace(const WnwState *s, const char *monitor);
const WnwOutput *wnw_state_output(const WnwState *s, const char *monitor);

/* Whether the compositor knows this name at all, disabled included -- the one
 * thing wnw_state_output cannot say, since hiding a disabled output is why it
 * returns NULL. */
bool wnw_state_output_exists(const WnwState *s, const char *name);

/*
 * Read-only iteration over a whole snapshot, for the selector, which has no ids
 * to ask for. Unlike wnw_state_output, the output visitor also sees the disabled
 * entries, so an error can tell "disabled" apart from "typo". The callback may
 * read the structs but must not free, modify, or replace them.
 */
void wnw_state_each_window(const WnwState *s, void (*cb)(WnwWindow *, void *), void *user);
void wnw_state_each_output(const WnwState *s, void (*cb)(WnwOutput *, void *), void *user);

/*
 * cb runs at the end of every replace, after the new snapshot is visible and
 * before the old one is freed, so a callback may still read a pointer it captured
 * from the previous snapshot. key is the caller's handle: re-registering a key
 * replaces that callback, and remove_update with an unknown key does nothing.
 */
void wnw_state_on_update(WnwState *s, uint64_t key, void (*cb)(void *), void *user);
void wnw_state_remove_update(WnwState *s, uint64_t key);

size_t wnw_state_window_count(const WnwState *s);

#endif /* WNW_STATE_H */

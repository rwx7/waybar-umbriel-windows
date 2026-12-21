/* Umbriel window-minimap module for Waybar — per-monitor selection and the anchor. */
#include "select.h"

#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "log.h"

typedef struct {
    const char *workspace;
    GPtrArray *tiled;
    GPtrArray *floating;
} Collect;

static void collect_window(WnwWindow *w, void *user) {
    Collect *c = user;

    if (w->workspace == NULL || strcmp(w->workspace, c->workspace) != 0) {
        return;
    }
    if (w->minimized || w->tab_hidden) {
        return;
    }
    if (w->scratchpad != NULL && w->scratchpad[0] != '\0') {
        return;
    }
    /* floating || pinned is the overlay set: a pinned window keeps its size and
     * floats over the tiles, so drawing it as a tile would misreport its width. */
    g_ptr_array_add(w->floating || w->pinned ? c->floating : c->tiled, w);
}

static int by_position(const void *a, const void *b) {
    const WnwWindow *wa = *(WnwWindow *const *)a;
    const WnwWindow *wb = *(WnwWindow *const *)b;

    if (wa->x != wb->x) {
        return wa->x < wb->x ? -1 : 1;
    }
    if (wa->y != wb->y) {
        return wa->y < wb->y ? -1 : 1;
    }
    return 0;
}

/* Hands the array's buffer to the list and sorts it in place. An empty list keeps
 * a NULL buffer, so clear() has nothing to release for it. */
static void take_list(WnwWindowList *list, GPtrArray *array) {
    list->n = array->len;
    if (list->n == 0) {
        list->items = NULL;
        g_ptr_array_free(array, TRUE);
        return;
    }
    list->items = (WnwWindow **)g_ptr_array_free(array, FALSE);
    qsort(list->items, list->n, sizeof(*list->items), by_position);
}

static void collect_output_name(WnwOutput *o, void *user) {
    GPtrArray *names = user;

    if (o->name != NULL) {
        g_ptr_array_add(names, o->name);
    }
}

static int by_name(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Sorted so the same mistake logs the same line every time. */
static char *known_outputs_list(WnwState *s) {
    GPtrArray *names = g_ptr_array_new();
    char *joined;

    wnw_state_each_output(s, collect_output_name, names);
    g_ptr_array_sort(names, by_name);
    /* g_strjoinv reads until it hits NULL, and g_ptr_array_new does not add one
     * for you -- the auto-terminated variant is GLib 2.74, and this module builds
     * against 2.70. The names themselves are borrowed from the state. */
    g_ptr_array_add(names, NULL);
    joined = g_strjoinv(", ", (gchar **)names->pdata);
    g_ptr_array_free(names, TRUE);
    return joined;
}

/*
 * The anchor and the width of the strip. The leftmost tiled window is the workspace's
 * left edge; floating windows do not get to move it, because a dialog opened at the
 * far left would slide every tile in the bar over. extent_w then measures how far
 * anything drawn reaches, so nothing that should be visible falls off the end.
 */
static void measure(WnwSelection *out, const WnwOutput *box) {
    const WnwWindowList *lists[] = { &out->tiled, &out->floating };

    out->origin_x = out->tiled.n > 0 ? out->tiled.items[0]->x : 0;
    out->origin_y = box->y;
    out->extent_w = 0;

    for (size_t list = 0; list < sizeof lists / sizeof lists[0]; list++) {
        const WnwWindowList *l = lists[list];

        for (size_t i = 0; i < l->n; i++) {
            const WnwWindow *w = l->items[i];
            int right = w->x - out->origin_x + w->w;

            if (right > out->extent_w) {
                out->extent_w = right;
            }
        }
    }
}

bool wnw_select_monitor(WnwState *s, const char *monitor, WnwSelection *out) {
    const WnwOutput *box;
    const WnwWorkspace *ws;
    Collect c;
    char *known;

    if (out == NULL) {
        return false;
    }
    /* First thing, so every failure path below leaves an empty selection rather
     * than last snapshot's pointers. */
    wnw_selection_clear(out);

    if (s == NULL || monitor == NULL || monitor[0] == '\0') {
        LOGE("umbriel: a bar instance has no monitor name to select");
        return false;
    }

    /*
     * The output box before the workspace, so a wrong name in the config says
     * which name it wanted and what exists. wnw_state_output hides a disabled
     * output, so the disabled-vs-typo question is answered by asking state
     * whether it knows the name at all: the operator needs to know which of the
     * two it was.
     */
    box = wnw_state_output(s, monitor);
    if (box == NULL) {
        if (wnw_state_output_exists(s, monitor)) {
            LOGE("umbriel: output \"%s\" is disabled, so this bar has nothing to draw", monitor);
        } else {
            known = known_outputs_list(s);
            if (known == NULL || known[0] == '\0') {
                /*
                 * The compositor has named nothing at all, which is how every bar
                 * starts: the subscribe line goes out, then the first snapshots a
                 * moment later, and a draw can be queued in between. An ERROR here
                 * reads as a broken config to someone whose bar is about to work, so
                 * it is a DEBUG line -- and the first real snapshot makes it moot.
                 */
                LOGD("umbriel: the compositor has named no outputs yet");
            } else {
                LOGE("umbriel: no output named \"%s\"; the compositor has: %s", monitor, known);
            }
            g_free(known);
        }
        return false;
    }

    ws = wnw_state_active_workspace(s, monitor);
    if (ws == NULL || ws->id == NULL) {
        LOGE("umbriel: output \"%s\" has no active workspace to draw", monitor);
        return false;
    }

    /* The anchor is the workspace's left edge, not the output's: see the header.
     * Taking it from the active window would slide the whole strip on every focus
     * change. */
    c.workspace = ws->id;
    c.tiled = g_ptr_array_new();
    c.floating = g_ptr_array_new();
    wnw_state_each_window(s, collect_window, &c);
    take_list(&out->tiled, c.tiled);
    take_list(&out->floating, c.floating);
    out->area_x = box->x;
    out->area_y = box->y;
    out->area_w = box->width;
    out->area_h = box->height;
    measure(out, box);
    return true;
}

void wnw_selection_clear(WnwSelection *out) {
    if (out == NULL) {
        return;
    }
    /* g_free, not free: the buffers come out of a GPtrArray. */
    g_free(out->tiled.items);
    g_free(out->floating.items);
    out->tiled.items = NULL;
    out->tiled.n = 0;
    out->floating.items = NULL;
    out->floating.n = 0;
    out->origin_x = 0;
    out->origin_y = 0;
    out->extent_w = 0;
    out->area_x = 0;
    out->area_y = 0;
    out->area_w = 0;
    out->area_h = 0;
}

size_t wnw_selection_window_count(const WnwSelection *sel) {
    if (sel == NULL) {
        return 0;
    }
    return sel->tiled.n + sel->floating.n;
}

bool wnw_selection_has_offscreen_window(const WnwSelection *sel) {
    const WnwWindowList *lists[2];
    int left, right, top, bottom;

    /* Before anything reads the selection, and before the zero-area guard below can be
     * reached by a NULL. */
    if (sel == NULL) {
        return false;
    }
    /* An output with no positive area is not a viewport anything can fall outside of.
     * wnw_select_monitor cannot produce one from a sized output, but a compositor that
     * has not arranged yet can, and "nothing is inside" must not answer true. */
    if (sel->area_w <= 0 || sel->area_h <= 0) {
        return false;
    }

    lists[0] = &sel->tiled;
    lists[1] = &sel->floating;
    left = sel->area_x;
    right = sel->area_x + sel->area_w;
    top = sel->area_y;
    bottom = sel->area_y + sel->area_h;

    for (size_t list = 0; list < sizeof lists / sizeof lists[0]; list++) {
        for (size_t i = 0; i < lists[list]->n; i++) {
            const WnwWindow *w = lists[list]->items[i];

            if (w->x < left || w->x + w->w > right || w->y < top || w->y + w->h > bottom) {
                return true;
            }
        }
    }
    return false;
}

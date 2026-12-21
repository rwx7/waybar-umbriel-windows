/* Umbriel window-minimap module for Waybar — the payload boundary.
 *
 * What a compositor's JSON becomes, and what puts it back. Each snapshot type's
 * fields are read and released here, next to each other, so adding a field to
 * WnwWindow means editing one file and seeing both halves of the job at once.
 * The IPC layer keeps framing, dispatch and actions; the state layer keeps the
 * tables and decides when a snapshot replaces the one it holds.
 */
#include "payload.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "jsonc.h"

/* ---- the string members, one table per family ---- */

/* The JSON key a value comes from, and the member it lands in. The decoder reads
 * through these rows and the release frees through the same ones, so the two
 * cannot disagree about which members of a struct own strings -- which is what
 * had gone wrong when the reads lived in umbriel_ipc.c and the frees in state.c.
 * A new string field in src/state.h is one row here and no other edit. */
typedef struct {
    const char *key;
    size_t offset;
} StrField;

static const StrField WINDOW_STRS[] = {
    { "id", offsetof(WnwWindow, id) },         { "workspace", offsetof(WnwWindow, workspace) },
    { "output", offsetof(WnwWindow, output) }, { "app_id", offsetof(WnwWindow, app_id) },
    { "title", offsetof(WnwWindow, title) },   { "scratchpad", offsetof(WnwWindow, scratchpad) },
};

static const StrField WORKSPACE_STRS[] = {
    { "id", offsetof(WnwWorkspace, id) },
    { "name", offsetof(WnwWorkspace, name) },
    { "output", offsetof(WnwWorkspace, output) },
    { "layout", offsetof(WnwWorkspace, layout) },
};

static const StrField OUTPUT_STRS[] = {
    { "name", offsetof(WnwOutput, name) },
};

#define N_STRS(fields) (sizeof(fields) / sizeof((fields)[0]))

static char **slot(void *item, const StrField *f) {
    return (char **)((char *)item + f->offset);
}

static char *own(const char *s) {
    return strdup(s != NULL ? s : "");
}

/* Every string of `item` read from `j`, or none left behind: the first strdup
 * that fails releases what was already written and says so, so an element is
 * either complete or dropped, never half-owned. calloc put NULLs in first, which
 * is what makes the unwind safe. */
static bool own_strings(void *item, const cJSON *j, const StrField *fields, size_t n) {
    for (size_t i = 0; i < n; i++) {
        *slot(item, &fields[i]) = own(jsonc_str(j, fields[i].key, ""));
        if (*slot(item, &fields[i]) == NULL) {
            for (size_t k = 0; k < i; k++) {
                free(*slot(item, &fields[k]));
            }
            return false;
        }
    }
    return true;
}

static void free_strings(void *item, const StrField *fields, size_t n) {
    for (size_t i = 0; i < n; i++) {
        free(*slot(item, &fields[i]));
    }
}

/* ---- decode ---- */

WnwWindowArray wnw_decode_windows(const cJSON *data) {
    WnwWindowArray out = { NULL, 0 };
    WnwWindow **items;
    int count;

    /* The caller checked the array; a non-array answers zero here rather than
     * reaching into a node that is not one. */
    count = cJSON_IsArray(data) ? cJSON_GetArraySize(data) : 0;
    /* An empty snapshot needs no buffer, and a NULL array no longer means
     * "malformed payload" now that the dispatcher reads the JSON itself. */
    if (count <= 0) {
        return out;
    }
    items = malloc((size_t)count * sizeof(*items));
    if (items == NULL) {
        return out;
    }

    for (int i = 0; i < count; i++) {
        const cJSON *j = cJSON_GetArrayItem(data, i);
        WnwWindow *w;

        if (!cJSON_IsObject(j)) {
            continue;
        }
        w = calloc(1, sizeof(*w));
        if (w == NULL) {
            continue;
        }
        if (!own_strings(w, j, WINDOW_STRS, N_STRS(WINDOW_STRS))) {
            free(w);
            continue;
        }
        w->x = jsonc_int(j, "x", 0);
        w->y = jsonc_int(j, "y", 0);
        w->w = jsonc_int(j, "w", 0);
        w->h = jsonc_int(j, "h", 0);
        w->floating = jsonc_bool(j, "floating", false);
        w->pinned = jsonc_bool(j, "pinned", false);
        w->urgent = jsonc_bool(j, "urgent", false);
        w->minimized = jsonc_bool(j, "minimized", false);
        w->tab_hidden = jsonc_bool(j, "tab_hidden", false);
        w->fullscreen = jsonc_bool(j, "fullscreen", false);
        /* active, not focused: focused is workspace-local remembered focus and
         * would light up an unfocused workspace's tile. */
        w->active = jsonc_bool(j, "active", false);

        items[out.n++] = w;
    }
    out.items = items;
    return out;
}

WnwWorkspaceArray wnw_decode_workspaces(const cJSON *data) {
    WnwWorkspaceArray out = { NULL, 0 };
    WnwWorkspace **items;
    int count;

    count = cJSON_IsArray(data) ? cJSON_GetArraySize(data) : 0;
    if (count <= 0) {
        return out;
    }
    items = malloc((size_t)count * sizeof(*items));
    if (items == NULL) {
        return out;
    }

    for (int i = 0; i < count; i++) {
        const cJSON *j = cJSON_GetArrayItem(data, i);
        WnwWorkspace *ws;

        if (!cJSON_IsObject(j)) {
            continue;
        }
        ws = calloc(1, sizeof(*ws));
        if (ws == NULL) {
            continue;
        }
        if (!own_strings(ws, j, WORKSPACE_STRS, N_STRS(WORKSPACE_STRS))) {
            free(ws);
            continue;
        }
        ws->index = jsonc_int(j, "index", 0);
        ws->active = jsonc_bool(j, "active", false);
        ws->focused = jsonc_bool(j, "focused", false);
        ws->urgent = jsonc_bool(j, "urgent", false);

        items[out.n++] = ws;
    }
    out.items = items;
    return out;
}

WnwOutputArray wnw_decode_outputs(const cJSON *data) {
    WnwOutputArray out = { NULL, 0 };
    WnwOutput **items;
    int count;

    count = cJSON_IsArray(data) ? cJSON_GetArraySize(data) : 0;
    if (count <= 0) {
        return out;
    }
    items = malloc((size_t)count * sizeof(*items));
    if (items == NULL) {
        return out;
    }

    for (int i = 0; i < count; i++) {
        const cJSON *j = cJSON_GetArrayItem(data, i);
        WnwOutput *o;

        if (!cJSON_IsObject(j)) {
            continue;
        }
        o = calloc(1, sizeof(*o));
        if (o == NULL) {
            continue;
        }
        if (!own_strings(o, j, OUTPUT_STRS, N_STRS(OUTPUT_STRS))) {
            free(o);
            continue;
        }
        o->enabled = jsonc_bool(j, "enabled", false);
        /* The four numbers of usable_area, and nothing below modes: the live
         * payload carries 25 video modes and is about 4 KB of it. A missing or
         * malformed box stays 0,0,0,0 rather than failing the snapshot. */
        jsonc_parse_box(j, "usable_area", &o->x, &o->y, &o->width, &o->height);

        items[out.n++] = o;
    }
    out.items = items;
    return out;
}

/* ---- release ---- */

/* The other half of the same table, which is the point of this file: a struct
 * gains a string here at the same moment it gains one in a decoder, not in a
 * different file where nobody looks. NULL is a negative slot or an element
 * dropped for having no key, and both come through here. */
void wnw_window_free(WnwWindow *w) {
    if (w == NULL) {
        return;
    }
    free_strings(w, WINDOW_STRS, N_STRS(WINDOW_STRS));
    free(w);
}

void wnw_workspace_free(WnwWorkspace *ws) {
    if (ws == NULL) {
        return;
    }
    free_strings(ws, WORKSPACE_STRS, N_STRS(WORKSPACE_STRS));
    free(ws);
}

void wnw_output_free(WnwOutput *o) {
    if (o == NULL) {
        return;
    }
    free_strings(o, OUTPUT_STRS, N_STRS(OUTPUT_STRS));
    free(o);
}

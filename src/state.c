/* Umbriel window-minimap module for Waybar — the shared snapshot state. */
#include "state.h"

#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "payload.h"

struct WnwState {
    /* All three keyed by string, values owned by the table. */
    GHashTable *windows, *workspaces, *outputs;
    /* guint64 keys stored as pointers (the module is LP64-only), values a
     * malloc'd Update. */
    GHashTable *updates;
    /* Counter behind the "#N" keys for windows Umbriel gave no id. */
    size_t synthetic;
};

typedef struct {
    void (*cb)(void *);
    void *user;
} Update;

/* What a snapshot element costs to release is payload.c's business, not this
 * file's: it knows which strings a WnwWindow owns because it is the code that
 * filled them in. */

/* Keys are never freed separately: each one is a string the value owns, so the
 * value's free function releases it. */
static GHashTable *table_new(GDestroyNotify free_value) {
    return g_hash_table_new_full(g_str_hash, g_str_equal, NULL, free_value);
}

WnwState *wnw_state_new(void) {
    WnwState *s = calloc(1, sizeof(*s));

    if (s == NULL) {
        return NULL;
    }
    s->windows = table_new((GDestroyNotify)wnw_window_free);
    s->workspaces = table_new((GDestroyNotify)wnw_workspace_free);
    s->outputs = table_new((GDestroyNotify)wnw_output_free);
    s->updates = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, free);
    return s;
}

void wnw_state_free(WnwState *s) {
    if (s == NULL) {
        return;
    }
    g_hash_table_destroy(s->windows);
    g_hash_table_destroy(s->workspaces);
    g_hash_table_destroy(s->outputs);
    g_hash_table_destroy(s->updates);
    free(s);
}

/*
 * Copy the registry out before running it: a GHashTable must not be modified
 * while it is iterated, and a callback is allowed to register or remove one. A
 * callback that removes itself still runs this round -- the removal takes effect
 * at the next replace -- so the caller must keep `user` alive until the replace
 * returns.
 */
static void fire_updates(WnwState *s) {
    GArray *pending = g_array_new(FALSE, FALSE, (guint)sizeof(Update));
    GHashTableIter it;
    gpointer key, value;

    g_hash_table_iter_init(&it, s->updates);
    while (g_hash_table_iter_next(&it, &key, &value)) {
        g_array_append_val(pending, *(Update *)value);
    }
    for (guint i = 0; i < pending->len; i++) {
        Update u = g_array_index(pending, Update, i);
        u.cb(u.user);
    }
    g_array_free(pending, TRUE);
}

/*
 * The swap is the lifetime rule of this file, and its order is the whole point:
 *
 *   1. install the new table, so a callback that looks anything up sees the new
 *      snapshot rather than the one being replaced;
 *   2. run the callbacks -- they may still dereference pointers captured from
 *      the old snapshot, because nothing has freed it yet;
 *   3. free the old table and everything in it, as the last step.
 *
 * Swapping 2 and 3 hands the draw code a freed window; running the callbacks
 * before 1 makes them draw the snapshot that is about to be replaced.
 */
static void swap(WnwState *s, GHashTable **slot, GHashTable *fresh) {
    GHashTable *old = *slot;

    *slot = fresh;
    fire_updates(s);
    g_hash_table_destroy(old);
}

/* Which member of an item is its key, and whether it has one at all: NULL says
 * this element cannot be keyed and the caller releases it. Only windows need
 * `s` -- an id-less window gets a synthetic key counted from s->synthetic. */
typedef const char *(*key_of_fn)(void *item, WnwState *s);

static const char *window_key(void *item, WnwState *s) {
    WnwWindow *w = item;

    w->has_id = w->id != NULL && w->id[0] != '\0';
    if (w->has_id) {
        return w->id;
    }
    /* A synthetic key inside id, so its lifetime is the window's and no key
     * needs its own allocation. has_id == false is what tells every consumer
     * this id is invented and must not go back over IPC. */
    char key[32];

    snprintf(key, sizeof(key), "#%zu", ++s->synthetic);
    free(w->id);
    /* NULL on allocation failure, which is what drops the window rather than
     * putting a NULL key in the table. */
    w->id = strdup(key);
    return w->id;
}

static const char *workspace_key(void *item, WnwState *s) {
    WnwWorkspace *ws = item;

    (void)s;
    return ws->id;
}

static const char *output_key(void *item, WnwState *s) {
    WnwOutput *o = item;

    (void)s;
    return o->name;
}

/*
 * Rebuild one family's table from the array the IPC layer handed over. The
 * families differ only in what a key is and what an element costs to release, so
 * those two things are arguments and the loop exists once. `items` is the array
 * itself, read as an array of pointers: every element is a pointer to one type,
 * and key_of and free_item are the only things that look inside it.
 */
static void replace_table(WnwState *s, GHashTable **slot, GDestroyNotify free_item, key_of_fn key_of,
                          void *items, size_t n) {
    void **raw = items;
    GHashTable *fresh = table_new(free_item);

    if (raw == NULL) {
        n = 0;
    }
    for (size_t i = 0; i < n; i++) {
        void *item = raw[i];
        const char *key;

        if (item == NULL) {
            continue;
        }
        key = key_of(item, s);
        if (key == NULL) {
            free_item(item);
            continue;
        }
        /* A duplicate key destroys the earlier element: last snapshot order wins. */
        g_hash_table_replace(fresh, (gpointer)key, item);
    }
    free(raw);
    swap(s, slot, fresh);
}

/* The caller's array is emptied as ownership transfers, so replacing with the
 * same struct again clears rather than double-frees. */
void wnw_state_replace_windows(WnwState *s, WnwWindowArray *items) {
    replace_table(s, &s->windows, (GDestroyNotify)wnw_window_free, window_key, items->items, items->n);
    items->items = NULL;
    items->n = 0;
}

void wnw_state_replace_workspaces(WnwState *s, WnwWorkspaceArray *items) {
    replace_table(s, &s->workspaces, (GDestroyNotify)wnw_workspace_free, workspace_key, items->items,
                  items->n);
    items->items = NULL;
    items->n = 0;
}

void wnw_state_replace_outputs(WnwState *s, WnwOutputArray *items) {
    replace_table(s, &s->outputs, (GDestroyNotify)wnw_output_free, output_key, items->items, items->n);
    items->items = NULL;
    items->n = 0;
}

const WnwWindow *wnw_state_find_window(const WnwState *s, const char *id) {
    if (s == NULL || id == NULL) {
        return NULL;
    }
    return g_hash_table_lookup(s->windows, id);
}

/* A linear scan, not a second index: a desktop has a handful of workspaces and
 * this runs once per draw. */
const WnwWorkspace *wnw_state_active_workspace(const WnwState *s, const char *monitor) {
    GHashTableIter it;
    gpointer key, value;

    if (s == NULL || monitor == NULL) {
        return NULL;
    }
    g_hash_table_iter_init(&it, s->workspaces);
    while (g_hash_table_iter_next(&it, &key, &value)) {
        WnwWorkspace *ws = value;

        if (ws->active && ws->output != NULL && strcmp(ws->output, monitor) == 0) {
            return ws;
        }
    }
    return NULL;
}

const WnwOutput *wnw_state_output(const WnwState *s, const char *monitor) {
    const WnwOutput *o;

    if (s == NULL || monitor == NULL) {
        return NULL;
    }
    o = g_hash_table_lookup(s->outputs, monitor);
    return (o != NULL && o->enabled) ? o : NULL;
}

/* The question wnw_state_output cannot answer, because hiding a disabled output
 * is its job: does the compositor know this name at all? Without it a wrong name
 * in a config cannot be told apart from a monitor the user switched off, and the
 * operator gets told the wrong thing. */
bool wnw_state_output_exists(const WnwState *s, const char *name) {
    if (s == NULL || name == NULL) {
        return false;
    }
    return g_hash_table_lookup(s->outputs, name) != NULL;
}

void wnw_state_each_window(const WnwState *s, void (*cb)(WnwWindow *, void *), void *user) {
    GHashTableIter it;
    gpointer key, value;

    if (s == NULL || cb == NULL) {
        return;
    }
    g_hash_table_iter_init(&it, s->windows);
    while (g_hash_table_iter_next(&it, &key, &value)) {
        cb(value, user);
    }
}

void wnw_state_each_output(const WnwState *s, void (*cb)(WnwOutput *, void *), void *user) {
    GHashTableIter it;
    gpointer key, value;

    if (s == NULL || cb == NULL) {
        return;
    }
    /* Deliberately the raw table and not the enabled-only getter: the caller
     * building an error message has to be able to name a disabled output. */
    g_hash_table_iter_init(&it, s->outputs);
    while (g_hash_table_iter_next(&it, &key, &value)) {
        cb(value, user);
    }
}

void wnw_state_on_update(WnwState *s, uint64_t key, void (*cb)(void *), void *user) {
    Update *u;

    if (s == NULL || cb == NULL) {
        return;
    }
    u = malloc(sizeof(*u));
    if (u == NULL) {
        return;
    }
    u->cb = cb;
    u->user = user;
    /* Re-using a key replaces that callback rather than stacking a second copy. */
    g_hash_table_replace(s->updates, (gpointer)(uintptr_t)key, u);
}

void wnw_state_remove_update(WnwState *s, uint64_t key) {
    if (s == NULL) {
        return;
    }
    g_hash_table_remove(s->updates, (gpointer)(uintptr_t)key);
}

size_t wnw_state_window_count(const WnwState *s) {
    return s == NULL ? 0 : g_hash_table_size(s->windows);
}

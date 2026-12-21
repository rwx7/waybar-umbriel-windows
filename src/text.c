/* Umbriel window-minimap module for Waybar — text mode. */
#include "text.h"

#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "columns.h"
#include "select.h"

/*
 * The urgent window's colour, pinned by name in test/test_text.c: the only thing
 * that distinguishes a bar that keeps the user's urgent colour from one that
 * quietly changed it is that these bytes do not move.
 */
#define URGENT_BEGIN "<span color=\"#fb2c36\">"
#define URGENT_END "</span>"

/*
 * Symbols are operator config, so they are text: escape them and the two span
 * constants become the only markup in the result. A bar configured with "<" as its
 * unfocused symbol would otherwise hand Pango malformed markup, and Pango answers
 * that by drawing nothing -- a config typo taking the widget down is not a failure
 * this module may have. NULL is allowed because a hand-built WnwSymbols can hold
 * one where the config always puts a string.
 */
static void append(GString *out, const char *str) {
    if (str == NULL) {
        return;
    }
    char *escaped = g_markup_escape_text(str, -1);
    g_string_append(out, escaped);
    g_free(escaped);
}

/*
 * Whether any window in the column is active, urgent, or both. The render loop wants
 * the pair for every column, so one walk answers both rather than two walking the
 * same handful of tiles twice.
 */
static void column_flags(const WnwColumn *col, bool *active, bool *urgent) {
    *active = false;
    *urgent = false;
    for (size_t i = 0; i < col->n; i++) {
        *active = *active || col->tiles[i]->active;
        *urgent = *urgent || col->tiles[i]->urgent;
    }
}

char *wnw_text_render(WnwState *s, const char *monitor, const WnwSymbols *sym) {
    WnwSelection sel = { 0 };
    GString *out;
    WnwColumn *cols;
    const char *text;
    char *result;
    size_t n_cols = 0;

    if (s == NULL || sym == NULL) {
        return NULL;
    }
    if (monitor == NULL || monitor[0] == '\0') {
        return strdup("couldn't determine monitor");
    }

    /*
     * One string either way, because this is what
     * the bar shows: the user gets "couldn't determine workspace" and the log gets
     * the exact reason out of wnw_select_monitor -- including the difference between
     * a monitor that is disabled and a name that was never typed correctly, which
     * the bar itself has no way to express.
     */
    if (!wnw_select_monitor(s, monitor, &sel)) {
        return strdup("couldn't determine workspace");
    }

    cols = wnw_columns_group(&sel.tiled, &n_cols);
    out = g_string_new(NULL);

    for (size_t i = 0; i < n_cols; i++) {
        bool active, urgent;

        column_flags(&cols[i], &active, &urgent);
        if (urgent) {
            g_string_append(out, URGENT_BEGIN);
        }
        append(out, active ? sym->focused : sym->unfocused);
        if (urgent) {
            g_string_append(out, URGENT_END);
        }
    }

    /*
     * The floating run is a tail, not a column: no span even for an urgent floating
     * window. The separator is one space and it
     * only appears after a column run, since with no columns there is nothing to
     * separate it from.
     */
    if (sel.floating.n > 0) {
        if (n_cols > 0) {
            g_string_append_c(out, ' ');
        }
        for (size_t i = 0; i < sel.floating.n; i++) {
            append(out, sel.floating.items[i]->active ? sym->focused_floating : sym->unfocused_floating);
        }
    }

    wnw_columns_free(cols, n_cols);
    wnw_selection_clear(&sel);

    text = out->len == 0 ? (sym->empty != NULL ? sym->empty : "") : out->str;
    /* malloc'd, per the header: a GString buffer is glib's and the caller uses free. */
    result = strdup(text);
    g_string_free(out, TRUE);
    return result;
}

/* Umbriel window-minimap module for Waybar — positional columns. */
#include "columns.h"

#include <stdlib.h>

/*
 * Two passes over the sorted list: one to find the column boundaries and their
 * sizes, one to fill them. A column is a contiguous run of the walk, so filling in
 * walk order is what puts the tiles top to bottom inside it.
 */
WnwColumn *wnw_columns_group(const WnwWindowList *tiled, size_t *out_n) {
    WnwColumn *cols;
    size_t *which;
    size_t *cursor;
    size_t n = 0;
    size_t i;
    int prev_x = 0;
    bool prev_fullscreen = false;

    if (out_n == NULL) {
        return NULL;
    }
    *out_n = 0;
    if (tiled == NULL || tiled->items == NULL || tiled->n == 0) {
        return NULL;
    }

    /* Worst case is one column per window, so both arrays fit in tiled->n slots. */
    cols = calloc(tiled->n, sizeof(*cols));
    which = calloc(tiled->n, sizeof(*which));
    cursor = calloc(tiled->n, sizeof(*cursor));
    if (cols == NULL || which == NULL || cursor == NULL) {
        goto fail;
    }

    for (i = 0; i < tiled->n; i++) {
        const WnwWindow *w = tiled->items[i];

        /*
         * A new column starts when x moves, and on either side of a fullscreen
         * window: it reports the output box, so its x is the same as its
         * neighbour's, and without the prev_fullscreen test the tile after it would
         * be pulled into the fullscreen column.
         */
        if (n == 0 || prev_fullscreen || w->fullscreen || w->x != prev_x) {
            n++;
        }
        which[i] = n - 1;
        cols[n - 1].n++;
        prev_x = w->x;
        prev_fullscreen = w->fullscreen;
    }

    for (size_t c = 0; c < n; c++) {
        cols[c].tiles = calloc(cols[c].n, sizeof(*cols[c].tiles));
        if (cols[c].tiles == NULL) {
            goto fail;
        }
    }

    for (i = 0; i < tiled->n; i++) {
        size_t c = which[i];
        cols[c].tiles[cursor[c]++] = tiled->items[i];
    }

    free(which);
    free(cursor);
    *out_n = n;
    return cols;

fail:
    free(which);
    free(cursor);
    wnw_columns_free(cols, n);
    return NULL;
}

void wnw_columns_free(WnwColumn *cols, size_t n) {
    if (cols == NULL) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        free(cols[i].tiles);
    }
    free(cols);
}

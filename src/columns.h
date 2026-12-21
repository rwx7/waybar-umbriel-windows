/* Umbriel window-minimap module for Waybar — positional columns. */
#ifndef WNW_COLUMNS_H
#define WNW_COLUMNS_H

#include <stddef.h>

#include "select.h" /* WnwWindowList */

typedef struct {
    WnwWindow **tiles;
    size_t n;
} WnwColumn;

/*
 * Group a monitor's tiled windows into the columns the bar draws, left to right,
 * tiles top to bottom within a column. The group key is x -- Umbriel's IPC carries
 * no column index -- with one exception: a window with fullscreen set reports the
 * whole output box, so its x collides with the leftmost column's x and it must
 * stand alone. The window after it starts a fresh column too, or the fullscreen
 * tile would absorb its neighbours.
 *
 * Precondition: tiled->items is sorted by x then y, which is what
 * wnw_select_monitor guarantees. Grouping an unsorted list splits columns that
 * belong together.
 *
 * *out_n is the number of columns, and the caller releases them with
 * wnw_columns_free -- the outer array and each tiles array, never the windows
 * inside them, which stay state's.
 */
WnwColumn *wnw_columns_group(const WnwWindowList *tiled, size_t *out_n);

void wnw_columns_free(WnwColumn *cols, size_t n);

#endif /* WNW_COLUMNS_H */

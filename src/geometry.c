/* Umbriel window-minimap module for Waybar — tile geometry. */
#include "geometry.h"

#include <math.h>
#include <stdlib.h>

static int scaled_round(double v) {
    /* lround rounds half away from zero, so a window that is exactly half a pixel
     * wide lands on the same pixel every time instead of alternating with its
     * neighbours. */
    return (int)lround(v);
}

int wnw_geometry_inner(int outer, int borders) {
    int inner = outer - borders;

    return inner < 0 ? 0 : inner;
}

int wnw_geometry_strip_height(int bar_h, int max_h) {
    return max_h > 0 && max_h < bar_h ? max_h : bar_h;
}

void wnw_geometry_tile(const WnwWindow *win, const WnwConfig *cfg, const WnwTileView *view, WnwTileBox *box) {
    int px = 0, py = 0, pw = 0, ph = 0;

    if (box == NULL || view == NULL) {
        return;
    }
    if (win != NULL) {
        int floor_size = cfg != NULL && cfg->minimum_size > 0 ? cfg->minimum_size : 0;

        /* The anchor is the output's usable_area corner, so subtracting it turns the
         * window's workspace position into a position inside the bar. A window
         * scrolled off the workspace lands outside it, negative or otherwise, and the
         * clamps below are what keep that from becoming a bad widget request. */
        px = scaled_round(((double)win->x - (double)view->origin_x) * view->scale);
        py = scaled_round(((double)win->y - (double)view->origin_y) * view->scale);

        pw = scaled_round((double)win->w * view->scale);
        ph = scaled_round((double)win->h * view->scale);
        /*
         * A window scrolled off the left or top edge is only partly on the bar, and
         * clamping its position to 0 without touching its width would paint the whole
         * of it at the near edge -- a window that is not on screen at all would look
         * like it was. The part that hangs off the near side is subtracted.
         */
        if (px < 0) {
            pw += px;
            px = 0;
        }
        if (py < 0) {
            ph += py;
            py = 0;
        }
        if (pw < 0) {
            pw = 0;
        }
        if (ph < 0) {
            ph = 0;
        }
        /* Only something that is on the bar gets the floor: minimum-size exists so a
         * tiny window stays clickable, and a window with nothing of it on screen has
         * nothing to click. Flooring it here would turn an annihilated tile back into
         * a stray pixel and take away the caller's cue to skip it. */
        if (pw > 0 && pw < floor_size) {
            pw = floor_size;
        }
        if (ph > 0 && ph < floor_size) {
            ph = floor_size;
        }
        if (pw > view->bar_w) {
            pw = view->bar_w;
        }
        if (ph > view->bar_h) {
            ph = view->bar_h;
        }
        /* Clipping beats overflowing: a tile that runs off the end of the bar pushes
         * the rest of the bar's contents out of place. When the tile starts at or
         * past the edge, the clip leaves nothing, and a 0 width is the caller's cue
         * that there is nothing to draw. */
        if (px + pw > view->bar_w) {
            pw = view->bar_w - px;
        }
        if (py + ph > view->bar_h) {
            ph = view->bar_h - py;
        }
        if (pw < 0) {
            pw = 0;
        }
        if (ph < 0) {
            ph = 0;
        }
    }

    *box = (WnwTileBox){ .x = px, .y = py, .w = pw, .h = ph };
}

int wnw_geometry_column_width(const WnwColumn *col, double scale) {
    if (col == NULL || col->n == 0 || col->tiles == NULL || col->tiles[0] == NULL) {
        return 0;
    }
    return scaled_round((double)col->tiles[0]->w * scale);
}

void wnw_geometry_gap(int spacing, int h, int natural, int *out_tile_h, int *out_gap_h) {
    int tile = h, gap = 0;

    if (h > 0 && spacing > 0) {
        /* Top up to spacing and no further: the room the geometry already left between
         * the two tiles is part of the gap the operator asked for, not extra. A
         * negative natural is two tiles rounding over each other, and since the gap
         * cannot pull the lower tile back it is read as no room at all. */
        gap = spacing - (natural > 0 ? natural : 0);
        if (h - gap < 1) {
            gap = h - 1;
        }
        if (gap < 0) {
            gap = 0;
        }
        tile = h - gap;
    }

    if (out_tile_h != NULL) {
        *out_tile_h = tile;
    }
    if (out_gap_h != NULL) {
        *out_gap_h = gap;
    }
}

int wnw_geometry_column_x(int x, int prev_right, int spacing) {
    if (spacing > 0 && x < prev_right + spacing) {
        return prev_right + spacing;
    }
    return x;
}

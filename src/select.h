/* Umbriel window-minimap module for Waybar — per-monitor selection and the anchor. */
#ifndef WNW_SELECT_H
#define WNW_SELECT_H

#include <stdbool.h>
#include <stddef.h>

#include "state.h"

typedef struct {
    WnwWindow **items; /* NULL when n is 0 */
    size_t n;
} WnwWindowList;

/*
 * The windows one bar instance draws, split into the tiled row and the floating
 * overlay, plus the anchor and the extent of the strip they need.
 *
 * Umbriel reports a window's x relative to the VIEWPORT, so scrolling the workspace
 * moves every x by the same amount. The anchor is therefore the workspace's own left
 * edge -- the leftmost tiled window -- because that is the only origin under which the
 * drawn offsets stay put when the viewport scrolls. Anchoring on the output's
 * usable_area.x instead makes the strip shrink as you scroll right: the columns that
 * leave the viewport go negative, clamp to the near edge and shrink to nothing, so a
 * four-column workspace shows three columns, then two. Vertical is the output's
 * usable_area.y: in every snapshot measured here, scrolling moved x and never y, and
 * Umbriel's own scroll actions move the strip along its length. Should a vertical
 * scroll ever move y, this is the assumption that breaks and the shrink above is the
 * way it would show.
 *
 * extent_w is how far right anything drawn reaches, measured from the anchor, so the
 * strip is as wide as the workspace needs rather than as wide as one screen.
 *
 * Filter: windows on the monitor's active workspace, not minimized, not a hidden
 * tab, not in a scratchpad. floating || pinned goes to the floating list, the
 * rest to tiled. Both lists are sorted by x then y.
 *
 * The two arrays belong to the selection -- glib-allocated, released by
 * wnw_selection_clear, never by the caller: wnw_select_monitor releases what the
 * previous call allocated, so a draw loop may reuse one WnwSelection forever. The
 * WnwWindow pointers inside them are state's -- never free those either -- and stay
 * valid until the next snapshot replace.
 */
typedef struct {
    WnwWindowList tiled, floating;
    int origin_x, origin_y;
    int extent_w;
    /*
     * The output's usable_area extent. area_h is what the bar's height is divided
     * into to get the scale; area_w is the narrowest strip worth drawing, so a
     * one-column workspace does not leave a sliver where a bar should be.
     *
     * area_x/area_y are that box's origin, in the same global output-layout coordinates
     * a window's own x/y arrive in, which is what makes them comparable -- and they are
     * NOT the drawing anchor: origin_x is the leftmost tiled window on purpose, so the
     * strip does not slide when the workspace scrolls. The two coincide on y today and
     * are still different things.
     */
    int area_x, area_y, area_w, area_h;
} WnwSelection;

/*
 * false, with both lists empty, when the monitor cannot be resolved: no name, no
 * such output, a disabled output, or no active workspace on it. Each case logs one
 * ERROR, and the unknown-name case lists the outputs the operator can paste back
 * into the config. The return value is the only success signal: a selection that
 * came back true can still hold two empty lists, because a workspace with no windows
 * on it is a thing the compositor really has, and what to draw for it is the caller's
 * business -- src/visibility.h says graphical mode draws nothing.
 */
bool wnw_select_monitor(WnwState *s, const char *monitor, WnwSelection *out);

void wnw_selection_clear(WnwSelection *out);

/*
 * How many windows this selection would draw: both lists, because the floating
 * overlay is drawn too. Not how many the workspace has -- minimized, hidden-tab
 * and scratchpad windows are already out of the lists, which is what makes
 * "exactly one window" mean one window the operator can see.
 */
size_t wnw_selection_window_count(const WnwSelection *sel);

/*
 * Whether any window this bar would draw lies outside its output, on either axis --
 * which is the same question as "is there anything here to scroll to", and the answer
 * the visibility gate needs for "hide-when-all-visible".
 *
 * A window is inside when its own box sits wholly within the output's usable_area: x
 * not left of area_x, x + w not past area_x + area_w, and the same pair on y. Strict on
 * every edge, so a window flush with one is inside -- the layout arranges inside the
 * usable area, so the only windows that exceed it are genuinely off screen, and a
 * non-strict test would call a full-height tile outside on any bar with an exclusive
 * zone and keep the strip up forever. Any window failing any edge answers true, and that
 * is the same question as whether the set's bounding box crosses the output somewhere: a
 * bounding box crosses an edge only when some window's box does. One walk therefore
 * covers both axes, and so both scrolling directions, because Umbriel's "scrolling"
 * covers a vertical direction the payload does not name.
 *
 * extent_w is deliberately not the measurement: it is taken from the leftmost *tiled*
 * window, which is right for drawing and blind to a floating window hanging off the near
 * edge, and it is horizontal only.
 *
 * False for a selection with nothing in it -- no window is outside then, and an empty
 * workspace must not be judged by a box it does not have -- and false when the output
 * has no positive area, since nothing fits in a zero box and "nothing fits" is not
 * evidence that something is outside.
 */
bool wnw_selection_has_offscreen_window(const WnwSelection *sel);

#endif /* WNW_SELECT_H */

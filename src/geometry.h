/* Umbriel window-minimap module for Waybar — tile geometry.
 *
 * All the arithmetic the graphical bar needs, in one GTK-free file so the test
 * binary can reach it. The widgets ask for boxes; they never compute one.
 *
 * The scale factor comes from the bar and the compositor: scale is the allocated
 * bar height divided by the selected output's usable_area height, so a tile is the
 * same fraction of the bar that its window is of the workspace. Width and height of
 * the bar itself follow from the same number, which is why the bar's width is
 * round(screen_width * scale) rather than the monitor's pixel width.
 *
 * The bar is a canvas, not a row of stacks. A tile's own x and y both matter, which
 * is what makes scrolling the workspace move the drawn columns and lets a floating
 * window sit where it really is. Each tile keeps its own scaled height, so there is
 * no stacking algorithm to run: nothing has to be fitted to anything.
 */
#ifndef WNW_GEOMETRY_H
#define WNW_GEOMETRY_H

#include <stddef.h>

#include "columns.h"
#include "config.h"
#include "state.h"

/*
 * The box a widget draws its contents in: its own outer size less the total width of
 * its own CSS border. column-borders and floating-borders are documented as that
 * total, so each widget pays its own once -- paying it twice is what made a bar
 * configured by the README's example draw 2 px short of the room it was given. The
 * result is never negative, because a negative size request is one GTK does not
 * honour. A negative border is config the parser stores as given (see
 * test_int_floors_match_the_go_module), so it grows the box here exactly as it did
 * before this function existed.
 */
int wnw_geometry_inner(int outer, int borders);

/*
 * The height the minimap is scaled into, never more than the bar gave the module.
 *
 * max_h is the "max-height" config key: 0 means no cap, and a cap at or above the bar's own
 * height changes nothing, because the cap only ever reduces. Scaling rather than cropping is
 * the whole point -- the caller derives its scale from the result, so a 20 px cap in a 40 px
 * bar draws the entire workspace at half the size instead of drawing half of it.
 */
int wnw_geometry_strip_height(int bar_h, int max_h);

/*
 * The box one tile occupies inside the bar, in bar-local pixels.
 *
 * Position is the window's position relative to the anchor, scaled. It is never
 * negative: a window scrolled off the near side of the viewport sits at a negative x
 * there, and a negative x is a widget request GTK will not honour.
 *
 * Size is the window's own box scaled, floored at minimum-size so a tiny window is
 * still clickable, then clamped at both ends so the tile cannot hang off the bar. A
 * column scrolled partly past either edge is drawn as the part that is left: the
 * overhang is taken off the width, so a window that is wholly off the near side comes
 * out 0 wide, which is the caller's cue that there is nothing to draw. Clamping the
 * position without shrinking the size would paint an off-screen window as a full tile
 * at the near edge of the bar.
 *
 * The clamp wins over the floor when they disagree: 5 px of room and a minimum-size
 * of 20 draws 5, because overflowing the bar pushes the rest of the bar's contents
 * out and a slightly narrow tile does not.
 */
typedef struct {
    int x, y, w, h;
} WnwTileBox;

/*
 * What a tile is mapped through: the scale, the box it has to fit inside, and the
 * anchor its workspace position is measured from. One struct because these five
 * belong together -- every caller has all of them at hand and passes the same five to
 * every tile in a snapshot -- and because eleven arguments made the clamp ladder in
 * wnw_geometry_tile the hardest thing in the tree to read. bar_w and bar_h are the
 * widget's own inner box, from wnw_geometry_inner, so the tile's borders are already
 * paid for.
 */
typedef struct {
    double scale;
    int bar_w, bar_h;
    int origin_x, origin_y;
} WnwTileView;

/*
 * Fill box with where win lands in view. A NULL win, the one case a caller can hit
 * when a snapshot entry has no geometry, leaves box zeroed, which reads as "nothing
 * to draw". A NULL box or view is a programming error, and is refused rather than
 * obeyed, because a module that segfaults takes the whole bar down with it.
 */
void wnw_geometry_tile(const WnwWindow *win, const WnwConfig *cfg, const WnwTileView *view, WnwTileBox *box);

/*
 * A column is as wide as its first tile, because every tile in an Umbriel column has
 * the same width.
 */
int wnw_geometry_column_width(const WnwColumn *col, double scale);

/*
 * Splits one tile's height into the tile and the gap below it, so stacked windows in
 * a column read as separate windows instead of one block.
 *
 * spacing is the config knob, in pixels, and natural is the separation the scaled
 * geometry already leaves between this tile's bottom and the next tile's top. The gap
 * makes up the difference and nothing more: the two rects end up max(natural, spacing)
 * apart, which is the same rule wnw_geometry_column_x applies sideways. Adding spacing
 * on top of natural instead -- the first version -- made the vertical gaps read as
 * about double the horizontal ones, because rounding y and height independently
 * already leaves a pixel between stacked tiles.
 *
 * spacing 0 means the operator asked for no gap, and no gap is what they get. The gap
 * comes off the tile it follows, so the column's total height does not grow and no
 * tile is pushed off the bottom of the bar. A tile too short to give the room keeps
 * what it has: a window is never drawn as nothing so that a line can be drawn. A
 * negative natural is two tiles rounding on top of each other; the gap cannot pull the
 * lower tile back, so it pays the whole spacing and the separation stays short. Only
 * tiles with a follower get a gap; below the last tile in a column there is nothing to
 * separate.
 */
void wnw_geometry_gap(int spacing, int h, int natural, int *out_tile_h, int *out_gap_h);

/*
 * Where a column goes, given where the previous one ended. Columns are placed at
 * their real scaled x, and at a bar's scale the workspace's own gaps between columns
 * (14 px on the owner's output) round to zero, so neighbours touch and the strip
 * reads as one block. A column is therefore pulled right until it is at least
 * spacing clear of the previous one -- pulled, not narrowed, because the rectangles
 * are measurements of real windows and their widths are the part worth keeping
 * true. Never pulled left: a column that has room keeps its position.
 */
int wnw_geometry_column_x(int x, int prev_right, int spacing);

#endif /* WNW_GEOMETRY_H */

/* Umbriel window-minimap module for Waybar — tile geometry. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "columns.h"
#include "config.h"
#include "geometry.h"
#include "runner.h"
#include "state.h"

static WnwWindow *mk(int x, int y, int w, int h) {
    WnwWindow *win = calloc(1, sizeof(*win));

    win->x = x;
    win->y = y;
    win->w = w;
    win->h = h;
    return win;
}

static void free_wins(WnwWindow **wins, size_t n) {
    for (size_t i = 0; i < n; i++) {
        free(wins[i]);
    }
}

/* Every test here works at scale 0.5 with the anchor at 0,20, so only the bar's own
 * box changes from one case to the next. */
static WnwTileView view(int bar_w, int bar_h) {
    return (WnwTileView){ .scale = 0.5, .bar_w = bar_w, .bar_h = bar_h, .origin_x = 0, .origin_y = 20 };
}

/* scale 0.5, anchor 0,20: a 1000x800 window at 100,30 lands at 50,5 and is 500 wide.
 * The bar is 1280 wide because that is what a 2560 px output becomes at this scale;
 * a window inside the output is therefore inside the bar. Its scaled height of 400
 * runs past the bottom of a 20 px bar, so it is drawn as the 15 px that are left. */
static void test_a_window_fully_inside_the_bar_gets_its_own_box(void) {
    WnwConfig cfg;
    WnwWindow *win = mk(100, 30, 1000, 800);
    WnwTileView v = view(1280, 20);
    WnwTileBox box;

    wnw_config_init(&cfg);
    wnw_geometry_tile(win, &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(50, box.x);
    TEST_ASSERT_EQUAL_INT(5, box.y);
    TEST_ASSERT_EQUAL_INT(500, box.w);
    TEST_ASSERT_EQUAL_INT(15, box.h);

    wnw_config_free(&cfg);
    free(win);
}

/* Half of a column scrolled past the right edge is drawn as the part that is left,
 * not as a tile wider than the bar: overflowing pushes everything else in the bar out
 * of place, which is a bigger lie than a narrow tile. */
static void test_a_column_partly_past_the_right_edge_is_clipped(void) {
    WnwConfig cfg;
    WnwWindow *win = mk(900, 20, 1000, 800); /* scaled x 450, scaled w 500 in a 512 bar */
    WnwTileView v = view(512, 20);
    WnwTileBox box;

    wnw_config_init(&cfg);
    wnw_geometry_tile(win, &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(450, box.x);
    TEST_ASSERT_EQUAL_INT(62, box.w);

    wnw_config_free(&cfg);
    free(win);
}

/* Wholly past the edge there is nothing to draw, and the caller needs a number that
 * says so rather than a negative width handed to GTK. */
static void test_a_column_wholly_past_the_right_edge_has_no_width(void) {
    WnwConfig cfg;
    WnwWindow *win = mk(1100, 20, 1000, 800); /* scaled x 550 in a 512 bar */
    WnwTileView v = view(512, 20);
    WnwTileBox box;

    wnw_config_init(&cfg);
    wnw_geometry_tile(win, &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(0, box.w);

    wnw_config_free(&cfg);
    free(win);
}

/* Scrolled off the near side, a window is only partly on the bar: the overhang comes
 * off the size as well as the position, so a window that is not on screen at all does
 * not become a full tile at the edge. Negative geometry is also a widget request GTK
 * does not honour. */
static void test_a_window_off_the_near_edge_shrinks_as_well_as_clamps(void) {
    WnwConfig cfg;
    WnwWindow *partly = mk(-40, 5, 400, 400);     /* anchor 0,20 -> -20 and -8 scaled */
    WnwWindow *wholly = mk(-2000, 20, 1000, 400); /* scaled -1000, 500 wide */
    WnwTileView v = view(512, 200);
    WnwTileBox box;

    wnw_config_init(&cfg);
    wnw_geometry_tile(partly, &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(0, box.x);
    TEST_ASSERT_EQUAL_INT(0, box.y);
    TEST_ASSERT_EQUAL_INT(180, box.w); /* 200 scaled, less the 20 px off the left */
    TEST_ASSERT_EQUAL_INT(192, box.h); /* 200 scaled, less the 8 px off the top */

    wnw_geometry_tile(wholly, &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(0, box.x);
    TEST_ASSERT_EQUAL_INT(0, box.w);

    wnw_config_free(&cfg);
    free(partly);
    free(wholly);
}

/* A tiny window still has to be clickable, so minimum-size is a floor -- and the
 * floor loses to the bar's box, because overflowing the bar is worse. */
static void test_minimum_size_floors_a_tiny_window(void) {
    WnwConfig cfg;
    WnwWindow *win = mk(0, 20, 10, 10); /* scaled 5x5 */
    WnwTileView v = view(512, 20);
    WnwTileBox box;

    wnw_config_init(&cfg);
    cfg.minimum_size = 8;
    wnw_geometry_tile(win, &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(8, box.w);
    TEST_ASSERT_EQUAL_INT(8, box.h);

    /* 10 px of room in the bar, minimum-size 20: the bar's edge wins. */
    cfg.minimum_size = 20;
    wnw_geometry_tile(win, &cfg, &(WnwTileView){ .scale = 0.5, .bar_w = 10, .bar_h = 20 }, &box);
    TEST_ASSERT_EQUAL_INT(10, box.w);

    wnw_config_free(&cfg);
    free(win);
}

/* Every tile in an Umbriel column is the same width, so the column takes the first
 * tile's. The Go loop kept overwriting its width variable and so used the last
 * one's; the two only agree while the widths match, so the test makes them differ. */
static void test_column_width_is_the_first_tile_scaled(void) {
    WnwWindow *w[] = { mk(0, 20, 1000, 400), mk(0, 420, 800, 400) };
    WnwColumn col = { (WnwWindow **)w, 2 };

    TEST_ASSERT_EQUAL_INT(500, wnw_geometry_column_width(&col, 0.5));
    TEST_ASSERT_EQUAL_INT(1000, wnw_geometry_column_width(&col, 1.0));
    free_wins(w, 2);
}

/* A bar with no width has no tiles, and an empty column has no width. */
static void test_degenerate_inputs_produce_nothing(void) {
    WnwConfig cfg;
    WnwWindow *w[] = { mk(0, 20, 1000, 1000) };
    WnwColumn none = { NULL, 0 };
    WnwTileView v = view(512, 20);
    WnwTileBox box;

    wnw_config_init(&cfg);
    TEST_ASSERT_EQUAL_INT(0, wnw_geometry_column_width(&none, 0.5));
    TEST_ASSERT_EQUAL_INT(0, wnw_geometry_column_width(NULL, 0.5));

    /* NULL arguments are programming errors, but they must not take the bar with
     * them: a module that segfaults takes the whole panel down with it. */
    wnw_geometry_tile(w[0], &cfg, &v, NULL);
    wnw_geometry_tile(w[0], &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(500, box.w);
    /* A window with no geometry is a zero box -- and it has to overwrite whatever the
     * previous call left in the caller's box, which is the box above. */
    wnw_geometry_tile(NULL, &cfg, &v, &box);
    TEST_ASSERT_EQUAL_INT(0, box.w);
    wnw_geometry_tile(w[0], NULL, &v, &box);
    wnw_geometry_tile(w[0], &cfg, NULL, &box);

    wnw_config_free(&cfg);
    free_wins(w, 1);
}

/*
 * The line between two stacked windows in a column, which is the only thing that
 * says "two windows" when they are the same colour and touch.
 */
static void test_a_gap_is_taken_off_the_tile_it_follows(void) {
    int tile = -1, gap = -1;

    /* spacing is the space between rects, taken literally when the geometry leaves
     * nothing between the two tiles: 1 means 1. */
    wnw_geometry_gap(1, 18, 0, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(17, tile);
    TEST_ASSERT_EQUAL_INT(1, gap);

    /* A bigger spacing is taken literally. */
    wnw_geometry_gap(4, 18, 0, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(14, tile);
    TEST_ASSERT_EQUAL_INT(4, gap);

    /* 0 means the operator asked for no gap, so no gap -- even though 2 px would be
     * easier to see. */
    wnw_geometry_gap(0, 18, 0, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(18, tile);
    TEST_ASSERT_EQUAL_INT(0, gap);
    wnw_geometry_gap(-3, 18, 0, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(18, tile);
    TEST_ASSERT_EQUAL_INT(0, gap);

    /* A tile too short to pay for the gap keeps what it has: a window is never drawn
     * as nothing so a line can be drawn instead. */
    wnw_geometry_gap(2, 2, 0, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(1, tile);
    TEST_ASSERT_EQUAL_INT(1, gap);
    wnw_geometry_gap(2, 1, 0, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(1, tile);
    TEST_ASSERT_EQUAL_INT(0, gap);
    wnw_geometry_gap(2, 0, 0, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(0, tile);
    TEST_ASSERT_EQUAL_INT(0, gap);

    wnw_geometry_gap(2, 18, 0, NULL, NULL);
}

/* The gap tops up whatever the scaled geometry already left between two stacked
 * windows; it is not added on top of it. This is the same rule wnw_geometry_column_x
 * applies sideways -- pull up to spacing, never past what is really there -- and
 * breaking it is what made the vertical gaps read as double the horizontal ones:
 * rounding y and height independently already leaves 1 px between tiles, and carving a
 * full spacing on top of that made 2. */
static void test_a_gap_only_makes_up_the_room_that_is_missing(void) {
    int tile = -1, gap = -1;

    /* The residual already clears the spacing: pay nothing, and the tiles keep their
     * measured heights. This is the case that used to draw 2 px of gap for spacing 1. */
    wnw_geometry_gap(1, 18, 1, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(18, tile);
    TEST_ASSERT_EQUAL_INT(0, gap);

    /* Roomier than spacing is left alone, exactly as a column that is already clear of
     * its neighbour keeps its x. */
    wnw_geometry_gap(1, 18, 3, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(18, tile);
    TEST_ASSERT_EQUAL_INT(0, gap);

    /* Half clear: make up the difference, so the two axes end up the same width. */
    wnw_geometry_gap(4, 18, 2, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(16, tile);
    TEST_ASSERT_EQUAL_INT(2, gap);

    /* A negative natural separation is two tiles rounding on top of each other. The
     * gap cannot pull the lower tile back, so it pays the whole spacing and the
     * separation stays a pixel short rather than the tile losing a pixel more. */
    wnw_geometry_gap(1, 18, -1, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(17, tile);
    TEST_ASSERT_EQUAL_INT(1, gap);

    /* Even a residual this wide cannot push a tile to nothing. */
    wnw_geometry_gap(4, 2, 1, &tile, &gap);
    TEST_ASSERT_EQUAL_INT(1, tile);
    TEST_ASSERT_EQUAL_INT(1, gap);
}

/*
 * The box a widget draws its contents in is its own size less its own CSS border,
 * once. The tiled path used to subtract column-borders in draw_graphical and then
 * again in draw_columns, so a bar sized by the README's own worked example
 * (column-borders 2) laid its tiles out 2 px short of the room it was given, and the
 * floating overlay lost the column's border on top of its own. One function, one
 * subtraction, so the second one cannot come back.
 */
static void test_a_widgets_box_subtracts_its_border_once(void) {
    /* The README's example: a 40 px bar with a 2 px total border. */
    TEST_ASSERT_EQUAL_INT(38, wnw_geometry_inner(40, 2));
    /* A border taller than the widget leaves nothing to draw, and never a negative
     * size request, which GTK reads as "use the natural size". */
    TEST_ASSERT_EQUAL_INT(0, wnw_geometry_inner(2, 4));
    TEST_ASSERT_EQUAL_INT(0, wnw_geometry_inner(0, 0));
    /* No border is the default, and the common case. */
    TEST_ASSERT_EQUAL_INT(40, wnw_geometry_inner(40, 0));
}

/* At a bar's scale the workspace's gaps between columns round to nothing, so the
 * columns touch and the strip reads as one block. A column is pulled right until it
 * is clear of its neighbour, never narrowed and never pulled left. */
static void test_columns_are_pulled_apart_until_they_are_clear(void) {
    /* Touching: one pixel of clearance, taken by moving the later column. */
    TEST_ASSERT_EQUAL_INT(17, wnw_geometry_column_x(16, 16, 1));
    /* Overlapping, which rounding can do: still clear of the previous right edge. */
    TEST_ASSERT_EQUAL_INT(17, wnw_geometry_column_x(15, 16, 1));
    /* Already clear: the measured position stands. */
    TEST_ASSERT_EQUAL_INT(20, wnw_geometry_column_x(20, 16, 1));
    TEST_ASSERT_EQUAL_INT(16, wnw_geometry_column_x(16, 0, 1));
    /* spacing 0 is the operator asking for no clearance. */
    TEST_ASSERT_EQUAL_INT(16, wnw_geometry_column_x(16, 16, 0));
    /* The first column has nothing before it. */
    TEST_ASSERT_EQUAL_INT(0, wnw_geometry_column_x(0, -1, 1));
}

/*
 * "max-height" caps the height the minimap is scaled into, and draw_graphical derives
 * its scale from the result, so a cap draws the whole workspace smaller rather than
 * cropping the bottom off it. 0 means no cap, and a cap the bar cannot reach is the
 * same as none: the module has no way to make the bar taller and must not pretend.
 */
static void test_a_cap_shortens_the_strip_and_never_lengthens_it(void) {
    /* The case it exists for: a 20 px minimap in a 40 px bar. */
    TEST_ASSERT_EQUAL_INT(20, wnw_geometry_strip_height(40, 20));
    /* No cap, the default. */
    TEST_ASSERT_EQUAL_INT(40, wnw_geometry_strip_height(40, 0));
    /* A cap at or past the bar's own height changes nothing. */
    TEST_ASSERT_EQUAL_INT(40, wnw_geometry_strip_height(40, 40));
    TEST_ASSERT_EQUAL_INT(40, wnw_geometry_strip_height(40, 60));
    /* A tall cap on a thin bar is still no cap, and a 1 px strip is a 1 px strip. */
    TEST_ASSERT_EQUAL_INT(8, wnw_geometry_strip_height(8, 20));
    TEST_ASSERT_EQUAL_INT(1, wnw_geometry_strip_height(40, 1));
    /* A negative is config's floor to catch, and reads as no cap here rather than as
     * nothing to draw. */
    TEST_ASSERT_EQUAL_INT(40, wnw_geometry_strip_height(40, -5));
    /* An empty bar: the caller rejects this before drawing, and no cap invents height. */
    TEST_ASSERT_EQUAL_INT(0, wnw_geometry_strip_height(0, 20));
}

void test_sizing_suite(void) {
    RUN_TEST(test_a_window_fully_inside_the_bar_gets_its_own_box);
    RUN_TEST(test_a_column_partly_past_the_right_edge_is_clipped);
    RUN_TEST(test_a_column_wholly_past_the_right_edge_has_no_width);
    RUN_TEST(test_a_window_off_the_near_edge_shrinks_as_well_as_clamps);
    RUN_TEST(test_minimum_size_floors_a_tiny_window);
    RUN_TEST(test_column_width_is_the_first_tile_scaled);
    RUN_TEST(test_a_gap_is_taken_off_the_tile_it_follows);
    RUN_TEST(test_a_gap_only_makes_up_the_room_that_is_missing);
    RUN_TEST(test_columns_are_pulled_apart_until_they_are_clear);
    RUN_TEST(test_a_widgets_box_subtracts_its_border_once);
    RUN_TEST(test_a_cap_shortens_the_strip_and_never_lengthens_it);
    RUN_TEST(test_degenerate_inputs_produce_nothing);
}

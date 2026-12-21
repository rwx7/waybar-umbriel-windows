/* Umbriel window-minimap module for Waybar — whether this workspace is drawn at all.
 *
 * The two rules an operator can turn on, in one place, as a pure function of the
 * config and two facts about the workspace. Kept free of GTK so the policy is
 * testable: src/module.c asks, then does what the answer says to its widgets.
 */
#ifndef WNW_VISIBILITY_H
#define WNW_VISIBILITY_H

#include <stdbool.h>
#include <stddef.h>

#include "config.h"

/* Why the module is not drawing, so the log can say which option stopped it. */
typedef enum {
    WNW_DRAW,
    WNW_DRAW_NO_LAYOUT,  /* its layout is not in the configured allowlist */
    WNW_DRAW_NO_WINDOWS, /* graphical mode: nothing to draw, so no strip either */
    WNW_DRAW_ALL_VISIBLE /* all of them fit on the output, and hide-when-all-visible is on */
} WnwDraw;

/*
 * The answer for one workspace: `layout` as the compositor named it (NULL or "" for
 * one it did not name, which is not drawn), `n_windows` as many as the bar would
 * draw, and `any_offscreen` whether any of those windows lies outside the output --
 * from wnw_selection_has_offscreen_window, on the same selection the drawing uses.
 * The caller must have selected first -- wnw_selection_window_count gives the
 * count that matches the strip -- because a count of what exists rather than what is
 * drawn would hide a lone visible window behind a minimized one nobody draws.
 *
 * The answer depends on the mode in the config in one place only: a graphical workspace
 * with no windows is not drawn, while a text one is, because "empty" is how text mode
 * speaks about an empty workspace.
 */
WnwDraw wnw_visibility_check(const WnwConfig *c, const char *layout, size_t n_windows, bool any_offscreen);

#endif /* WNW_VISIBILITY_H */

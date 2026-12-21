/* Umbriel window-minimap module for Waybar — whether this workspace is drawn at all. */
#include "visibility.h"

#include "config.h"

WnwDraw wnw_visibility_check(const WnwConfig *c, const char *layout, size_t n_windows, bool any_offscreen) {
    /* Layout first: a workspace in a layout the minimap cannot report on is not
     * worth drawing however many windows it holds, and that is the reason an
     * operator needs to see when a bar goes blank after a layout switch. */
    if (!wnw_config_has_layout(c, layout)) {
        return WNW_DRAW_NO_LAYOUT;
    }
    /* A graphical workspace with no windows still reserved a canvas the width of the
     * workspace and put nothing on it, which is bar width spent on nothing. Text mode
     * keeps drawing, because "empty" is how that mode says a workspace is empty -- an
     * operator who set "empty": "○" would otherwise lose the symbol. */
    if (n_windows == 0 && c->mode != WNW_MODE_TEXT) {
        return WNW_DRAW_NO_WINDOWS;
    }
    /* Last, because each rule above is more specific than "the workspace happens to fit"
     * and the operator reading the log wants the reason that explains the most. The count
     * is in the condition and not just the geometry: an empty workspace has nothing off
     * screen, so a rule that looked only at any_offscreen would take text mode's "empty"
     * symbol away, which the README promises against for every other visibility option.
     * Graphical mode never reaches here with no windows -- the rule above stops it. */
    if (c->hide_when_all_visible && n_windows > 0 && !any_offscreen) {
        return WNW_DRAW_ALL_VISIBLE;
    }
    return WNW_DRAW;
}

/* Umbriel window-minimap module for Waybar — text mode. */
#ifndef WNW_TEXT_H
#define WNW_TEXT_H

#include "config.h"
#include "state.h"

/*
 * The whole text-mode widget as one Pango markup string: one symbol per column,
 * `focused` when any window in the column is active, wrapped in the urgent span
 * when any window in it is urgent; then, if there is at least one column and the
 * floating set is not empty, exactly one space followed by one symbol per floating
 * window in x order. No columns and no floating windows gives `empty`.
 *
 * The urgent markup is a fixed colour, because a bar upgrade must not change what
 * an urgent window looks like. See the constants in
 * src/text.c and the test that pins them.
 *
 * The result is Pango markup, ready for gtk_label_set_markup: the urgent span
 * constants are the only markup in it, because every symbol is escaped on the way
 * out. Handing it to gtk_label_set_text instead would print the span tags.
 *
 * The result is malloc'd, so the caller releases it with free(); it is never NULL
 * for a real render, and may be "". Failure reaches the bar as text rather than as
 * an error return -- "couldn't determine monitor" for an empty monitor,
 * "couldn't determine workspace" for a monitor with no active workspace --
 * because this string is the only thing the user sees. The precise
 * reason goes to stderr from wnw_select_monitor.
 *
 * NULL is returned only for NULL arguments or an allocation failure.
 */
char *wnw_text_render(WnwState *s, const char *monitor, const WnwSymbols *sym);

#endif /* WNW_TEXT_H */

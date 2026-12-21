# `hide-when-all-visible`: a minimap that appears only for what is scrolled off

Date: 2026-11-20. Chosen from three approaches put to the owner in conversation; the owner
picked the bounding-box fact in the selection, on condition that it covers vertical scrolling
as well as horizontal. Small change, so this is the short design. A second, smaller change —
deleting `hide-single-window` — is agreed but staged behind the owner verifying this one on a
live bar.

## Intent and why

The minimap is a scrolling instrument: it earns its bar width by showing the columns that are
scrolled off and where the viewport sits among them. When a scrolling workspace's whole strip
fits inside the output, the strip draws a scaled copy of what the operator can already see. The
owner wants the strip off the bar in that case, and on it whenever a window lies outside the
output — a window they could scroll to but cannot currently see.

## Goals

- `"hide-when-all-visible"`: a boolean, off by default, that takes the module off screen when
  every window the bar would draw lies wholly inside the output, on both axes.
- Works for horizontal and vertical scrolling workspaces alike.
- Tests the windows the strip would draw, so the gate and the drawing never disagree about
  which windows count.
- One place in the module decides whether it is on screen; both modes obey it.
- An empty workspace keeps drawing text mode's `"empty"` symbol with this option on, as it does
  with every other visibility option.
- The debug build names the reason, once per change of reason, like the other three.

## Non-goals

- Non-scrolling layouts. The owner is optimising for scrolling, and the `layouts` allowlist
  already keeps the module off screen in `dwindle`, `master` and `stacking` by default. This
  rule is layout-agnostic and will apply in any layout the operator names; no new layout work.
- Knowing about edge-pad, struts or the bar's exclusive zone. They only ever shrink the region
  the layout arranges inside, so ignoring them cannot hide a window that is really off screen.
- A tolerance, a percentage-of-visibility threshold, or a per-edge form. Either a window's box
  clears the output or it does not.

## Anti-goals

- The strip flickering on and off while a workspace is being scrolled.
- A rule that hides the strip while something is genuinely scrolled off — a missed window is
  far worse than an unnecessary strip, since the strip is the only way to see it.
- A second place in the module deciding what is on screen, or a second definition of which
  windows count.

## Constraints found in the code

- `wnw_select_monitor` is the module's only definition of "the windows this bar draws": it
  keeps the active workspace on this output and drops minimized, tab-hidden, scratchpad and
  other-workspace windows (`src/select.c:17-33`). The existing gate decides on
  `wnw_selection_window_count` for exactly that reason, and this rule takes the same list.
- Window `x`/`y` and the output's `usable_area` are in the same coordinate space, the global
  output layout. Tiled positions come from `ScrollingLayout::arrange` as
  `usable.x + edgePad + columnX - scroll` (`~/lab/umbriel/src/layout/scrolling.cpp:1195`) and
  reach the payload through `Workspace::presentedTiledBox`
  (`~/lab/umbriel/src/server/ipc_commands.cpp:867`); `Output::usableArea()` adds the output's
  own layout origin (`~/lab/umbriel/src/output/output.cpp:371-377`), which is what the outputs
  payload reports. So the comparison needs no conversion, and the module's drawing anchor does
  not take part in it.
- `sel->extent_w` cannot be reused for this. It is measured from `origin_x`, the leftmost
  *tiled* window, which is deliberate for drawing (a dialog at the far left must not slide the
  strip) but makes it blind to a floating window hanging further left, and it is horizontal
  only. The off-screen test needs the true bounds of both lists against the output's own origin.
- There is no compositor shortcut for this. The windows payload carries a `visible` flag, and it
  means "on the active workspace, not tab-hidden, not minimized, or pinned"
  (`~/lab/umbriel/src/server/ipc_commands.cpp:801`), not "inside the viewport", so geometry is
  the only route; `column`, `row` and `region` describe the layout slot, not on-screen state.
- The vertical slack is small. On the owner's output the bar takes the top 27 px, so
  `usable_area` is `(0,27 2560x1413)` while a full-height tile occupies `y 35..1428` — 8 px of
  headroom above and 12 below, the top 8 being the scrolling layout's edge-pad. A window whose
  committed content box overshoots its tile vertically by more than that would trip the Y axis
  and keep the strip up permanently. Nothing in the live session does, and `maximized_to_edges`
  maps to `usable_area` exactly, which the strict `>` comparison treats as fitting. If it ever
  misfires, a few pixels of tolerance is the fix and it is a config-free change to one function.
- A fullscreen window reports the whole output box
  (`~/lab/umbriel/src/workspace/workspace.cpp:1749-1774`), which exceeds `usable_area` by the
  bar's height, so a workspace holding one keeps the strip up. Accepted: the error is towards
  showing the minimap, which is the safe direction, and `hide-single-window` covers the plainest
  instance of it until that option goes away.
- Visibility is recomputed on every snapshot replace, and the answer does not move with scroll
  position in the case that matters: a strip longer than the viewport always has a window
  hanging off one end at any scroll offset, so the rule flips only when the workspace starts or
  stops fitting.

## Approaches considered

- **Bounding box of the selection, in `select.c` (chosen).** One pass over both lists taking
  min/max of `x`, `x + w`, `y`, `y + h`, compared against the output's `usable_area`. Comparing
  the four box edges is exactly equivalent to the per-window test the owner asked for — the box
  edge exceeds only when some window's edge exceeds — so it covers both axes for the price of
  the walk, and it keeps the gate a pure function of config plus facts.
- **The gate walks the selection itself.** Same answer, one fewer function, but
  `src/visibility.c` would have to take the selection and every existing visibility test would
  have to build one, to no gain.
- **Reuse `extent_w` against `area_w` in `measure()`.** Cheapest of all and rejected: horizontal
  only, and anchored on the leftmost tiled window, so it misses vertical scrolling, which the
  owner requires.

## Checked against the live session (2026-11-20)

Run read-only against the owner's compositor (`umbriel windows`, `workspaces`, `outputs`), with
`select.c`'s filter and the proposed bbox test applied in a throwaway script. Output
`HDMI-A-1 (0,27 2560x1413)`, every workspace `scrolling`:

| workspace | windows drawn | bbox | verdict |
|---|---|---|---|
| 1 | 0 | — | already hidden: no windows |
| 2 | 5 | `[-1518,35 4066x1393]` | DRAW — 2 windows past the left edge (by 702 and 1518 px) |
| 3 | 5 | `[-804,35 4500x1393]` | DRAW — 2 past the right (320, 1136), 1 past the left (804) |
| 4 | 1 | `[879,35 802x1393]` | HIDE — all fit |
| 5 | 0 | — | already hidden: no windows |

Three things this settles. The bbox verdict and the per-window walk agree on every workspace, as
the equivalence argument says they must, and nothing trips the Y axis. Window `x` really is
usable-area-relative with scroll applied — negative `x` for columns scrolled off the left — so
no coordinate conversion is needed. And the verdict for workspace 4 is the one
`hide-single-window` produces today, so removing that option later does not change how this
session looks.

What it does not cover: the live session has no workspace holding several windows that all fit,
which is the case the option exists for. Verification needs one — spread three or four windows,
then scroll them all into view — or the rule will only have been seen saying DRAW.

## Design

- `WnwConfig.hide_when_all_visible`, `BOOL_KEY("hide-when-all-visible", hide_when_all_visible)`,
  default false like every other visibility option. The name is my call, following the
  `hide-*` shape the module already uses; it is the only user-visible word here that is not the
  owner's.
- `WnwSelection` gains `area_x` and `area_y`, set from the output box in `wnw_select_monitor`
  beside `area_w`/`area_h`. `origin_y` stays what it is: the drawing anchor, which happens to
  equal `area_y` today and is documented as something else.
- `bool wnw_selection_has_offscreen_window(const WnwSelection *sel)` in `src/select.c`, beside
  `wnw_selection_window_count`. True when any window in either list fails to lie wholly inside
  `[area_x, area_x + area_w] x [area_y, area_y + area_h]`. False for an empty selection, since
  no window is off screen then, and false when `area_w` or `area_h` is not positive, which
  `wnw_select_monitor` cannot currently produce but which must not read as "off screen".
- `wnw_visibility_check` takes one more fact: `bool any_offscreen`. It returns
  `WNW_DRAW_ALL_VISIBLE` when `hide_when_all_visible` is on, `any_offscreen` is false and
  `n_windows > 0`, checked after the layout, zero-window and `hide-single-window` rules so those
  more specific reasons keep winning the log line while all four exist. The `n_windows > 0` guard
  is not decoration: an empty workspace has nothing off screen, so without it the option would
  take text mode's `"empty"` symbol away, breaking the contract the README already states — "text
  mode keeps drawing an empty workspace whatever else is set". Graphical mode never reaches the
  new rule with a zero count, because the zero-window rule stops it first.
- `wnw_module_update` passes `wnw_selection_has_offscreen_window(&sel)` next to the count it
  already passes, and logs `not drawing (every window fits on the output, and
  hide-when-all-visible is on)` once per change of reason.
- README: the option in the "when the module draws at all" block, and a fifth bullet in "When
  the module draws nothing".
- Tests: the new key in `test/test_config.c` (default, `true`/`false`, refuses other words),
  `has_offscreen_window` in `test/test_select.c` against the existing fixtures — inside, past
  each of the four edges, floating-only, empty, and a vertical case — and the gate's truth
  table in `test/test_visibility.c`.

## Removing `hide-single-window`, after the owner verifies this

Staged as its own commit, on the owner's word that the new rule behaves. Note when verifying
that the owner's live config sets `"hide-single-window": true`, which already hides the
one-window workspace, so the new rule must be checked with that line removed or on a
many-windows workspace, or it will look like it is doing nothing. It deletes the config
key and field, `WNW_DRAW_ONE_OR_NONE` and its log line, the `n_windows <= 1` branch, and the
matching tests and README text. Two consequences to keep in view:

- A workspace holding one window that is itself scrolled partly off screen will keep drawing,
  where that option hid it. That is the new rule working as intended — there is something to
  scroll to — but it is a behaviour change beyond the deletion. The same goes for a lone fullscreen
  window, which is hidden by the accepted over-report above rather than by anything intended, and
  which `hide-single-window` is also what hides today. Both are worth a look during verification,
  before the deletion rather than after.
- A config that still sets `"hide-single-window"` is not fatal: an unknown member inside
  `options` is skipped rather than refused (`src/config.h`), so an old config keeps loading and
  simply stops having that effect. The owner's own `~/.config/waybar/config.jsonc` sets it and
  needs the line dropped; it lives outside this repo.

## Left to the builder

Test names and the README wording. Nothing that changes what gets built.

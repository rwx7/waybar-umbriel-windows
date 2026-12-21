# Minimap visibility gate — design

Date: 2026-11-18. Adds two config options that decide when the module is on screen at all:
one for a workspace holding a single window, one for the workspace's layout. Follows
`2026-11-17-umbriel-c-rewrite-design.md` and `2026-11-18-umbriel-c17-idioms-design.md`;
nothing here reopens either.

## Intent and why

The minimap is a scrolling-layout instrument. It earns its bar width by showing what is
scrolled off — the shape of a strip longer than the viewport, and where the viewport sits in
it. Two situations produce a strip that says nothing:

- A workspace with exactly one window. That window is focused, so the bar is already telling
  the operator what they can see on screen.
- A workspace in `dwindle`, `master` or `stacking`. Those layouts arrange windows inside the
  output's current viewport, so there is nothing off-screen to place, and the strip is a
  scaled screenshot of what is already visible.

Today both cases draw anyway. The module wants an option for each, so the bar can spend its
width where the minimap actually reports something.

## Goals

- `"hide-single-window"`: a boolean, off by default, that takes the module off screen when
  the active workspace holds one window or none.
- `"layouts"`: an array of layout names, defaulting to `["scrolling"]`, that takes the module
  off screen when the active workspace's effective layout is not named in it.
- Graphical mode draws nothing for a workspace with no windows, option or not: the canvas it
  used to size to the workspace's width held no tiles, so the width was spent on nothing.
- One place in the module decides whether it is on screen, and both drawing modes obey it.
- Off-screen means off screen: no width, no share of the bar's spacing, no leftover widgets.

## Non-goals

- Per-direction layout filtering. Umbriel's `scrolling` layout covers both horizontal and
  vertical (`ScrollingDirection` in `~/lab/umbriel/src/layout/layout.h:28-31`), and the
  direction is not in the IPC payload, so filtering on it would need a new compositor field
  and a release dependency between the two projects. `"scrolling"` is one switch.
- Per-output or per-workspace layout lists. One list, for every bar instance.
- Changing what `"empty"` means, or the text-mode hide-when-empty behaviour that already works.
  Text mode is exempt from the zero-window rule for exactly that reason.

## Anti-goals

- A module that flickers between on and off screen while a workspace is being worked in.
- Bar layout that shifts under the operator for a reason they cannot see in the config.
- Silently doing nothing when a config names a layout that does not exist.

## Constraints

- The module draws the active workspace only: `wnw_select_monitor` anchors on
  `wnw_state_active_workspace` and `collect_window` (`src/select.c:17-33`) drops other
  workspaces, minimized, tab-hidden and scratchpad windows. So "the workspace's windows" is
  already a defined quantity — the selection itself — and any count that disagrees with it
  would be a second, wrong answer.
- The effective layout is already sent and already ignored. Workspace entries carry `layout`
  as `"scrolling"`, `"dwindle"`, `"master"` or `"stacking"`
  (`~/lab/umbriel/docs/user/ipc.md:97`, serialized from `workspace->layoutMode()` at
  `src/server/ipc_commands.cpp:1013`, names from `layoutModeName` at
  `src/config/keybind_parse.cpp:682-694`), and `layout_override` only flags that a runtime
  `workspace-set-layout` replaced the configured one. No `src/*.c` file mentions `layout`.
- `m->box` visibility is currently write-once in practice: `draw_graphical` ends with
  `gtk_widget_show_all(m->box)` and the text path shows its label. A gate that hides the box
  has to survive that call and re-assert itself on the next update.
- Config keys go through the one writer in `src/config.c` that every scalar and enum key uses,
  and the whole-object `"config"`/`"options"` entry shares that path.

## Approaches

**A — one visibility gate in `wnw_module_update`.** Ask one function whether the module should
draw, before it dispatches to `draw_graphical` or the text path. If not, hide the box and tear
down the widgets holding the last snapshot. Both modes, both options, one decision point.
Costs: the decision needs the selection and the workspace, so the update path asks for them
even when it will not draw.

**B — bail inside each draw path.** `draw_graphical` returns early after hiding, and the text
path does the same. No new concept and everything stays local, but the same two conditions are
written twice, and the next option has to be written twice too. Rejected: this design is about
putting "should this module be on screen" in one place, and B is that decision split in two.

**C — filter in the selector.** `wnw_select_monitor` returns an empty selection when the layout
is off or the count is one, so both paths draw nothing for free. Rejected: an empty selection
means "this workspace has no windows", and text mode reacts to that by honouring `"empty"` —
so a disabled layout would print the empty symbol instead of vanishing. C is wrong, not merely
worse.

**Chosen: A**, the operator's pick as well as mine.

## Behaviour, as decided

- `hide-single-window` is **exactly** one window, not one-or-fewer. Zero windows keeps today's
  behaviour in both modes.
- The count is `sel.tiled.n + sel.floating.n` — what would be drawn, floating and pinned
  overlay windows included, since a tiled window plus a floating one is not redundant.
- Both options apply in text mode as well as graphical mode.
- `"layouts"` is an allowlist. A workspace whose layout is not named in it draws nothing,
  floating overlay included: a floating window on a dwindling workspace is still inside the
  viewport.
- Off screen means `gtk_widget_set_visible(m->box, FALSE)` and the children destroyed, so the
  module takes no width and no spacing, and coming back starts from nothing rather than from
  the last drawn snapshot.

## Calls I made, not the operator's

- Key names `"hide-single-window"` and `"layouts"`, kebab-case like every existing key.
- `"layouts"` is stored as an array of owned strings and compared literally, rather than
  decoded into an enum on both sides. The workspace's `layout` string is kept as a `char *` on
  `WnwWorkspace`, which makes the unknown-name case fall out for free and lets the log name the
  string it saw. The table-driven decoder makes this one line.
- An unknown or absent `layout` string is not in the allowlist, so the module stays off screen.
  Strict allowlist, because "only these layouts draw" is what the option says. A `LOGD` names
  the layout string the first time an update is hidden by the layout rule, so the failure is
  findable from the log.
- An unknown name in the config's `"layouts"` array is refused at load, the way an invalid
  value for an enum key is refused today, and the message names the four valid spellings.
- The gate calls `wnw_select_monitor` for the count and `wnw_state_active_workspace` for the
  layout, and `draw_graphical` selects again for itself. That is one extra walk over the
  window array per update — tens of pointers, once per event — taken so the count and the
  drawing share one definition of "what would be drawn". Threading a single selection through
  both is a possible follow-up, not part of this.
- `hide-single-window` hides the box; it does not draw an empty column or a placeholder.

## Tests

- `test/test_config.c`: defaults are `false` and `["scrolling"]`; a list applies; an unknown
  layout name refuses with a message naming the valid ones; the whole-object `"options"` path
  reaches the same writer; a repeated apply replaces the list instead of appending.
- `test/test_state.c`: a workspace entry's `layout` lands in the struct; a missing or unmapped
  value yields the unknown case; the field is freed by the one release path.
- Gate tests, in whichever suite owns `wnw_module_update` today: one window with the option on
  hides the box; one window with it off draws; two windows draw; `dwindle` with the default
  list hides; `dwindle` with `["dwindle", "scrolling"]` draws; a hide-then-show round trip
  leaves no stale children; text mode obeys both rules.
- `make test` and `make test-asan` clean, and a warning-free `make all` with `-Werror`.

## Docs

- README: both keys in the example config block with their defaults, and a short section on
  when the module draws nothing, naming both options and the zero-window case it does not
  cover.
- One correction to the operator's `~/.config/waybar/style-tile.css`, outside this repo: its
  selector map calls `.column` "a workspace, or a monitor with no workspaces". It is a niri
  column — a vertical stack of windows sharing an x, per `wnw_columns_group` — and the module
  only ever draws the active workspace.

## Amendment, same day, before release

Two rulings from the operator after the six tasks were done and checked on a live bar:

- `"hide-single-window"` is `<= 1`, not `== 1`. The reason for the option — the bar repeating
  what the screen already shows — applies to an empty workspace as hard as to a lone one, so an
  option that hid one and drew the other asked the operator to hold a distinction they did not
  make. `WNW_DRAW_ONE_WINDOW` became `WNW_DRAW_ONE_OR_NONE`.
- The zero-window width leak moved from Non-goals to Goals, as `WNW_DRAW_NO_WINDOWS`, and is not
  configurable. It stays out of text mode, where `"empty"` is the answer to an empty workspace:
  a rule that hid that too would take a symbol away from an operator who set one.

Both are decided in `wnw_visibility_check`, so `src/module.c` did not change except to name the
third reason in its log line. The count rule is checked before the option rule, so an empty
workspace in graphical mode reports "no windows" rather than the option, which is the reason that
would have stopped it first. Cost of the ordering being wrong: an operator with
`"hide-single-window": true` reads a log line blaming an option they did not need to set.

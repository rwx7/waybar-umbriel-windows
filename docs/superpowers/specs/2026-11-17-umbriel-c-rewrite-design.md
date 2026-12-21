# Umbriel port in C — design

Date: 2026-11-17
Branch: `umbriel` (rebased onto `origin/main` @ `17828f9`; BASE `34f9689`)
Supersedes: `docs/superpowers/specs/2026-11-17-umbriel-ipc-port-design.md` and its plan
`docs/superpowers/plans/2026-11-17-umbriel-ipc-port.md`. Both are Go-shaped and are deleted by
the commit that lands this design. The Umbriel protocol research in the old spec survives and is
reproduced here in condensed form so this document is self-contained.

Protocol claims were re-checked against `~/lab/umbriel` at `a49ea5a` and against a live Umbriel
session on the owner's machine: one output `HDMI-A-1`, `logical_size` 2560x1440 at `position` `{0, 0}`,
`usable_area` 2560x1420 at `{0, 20}` under a 20 px top Waybar, `scale` 1.0, and six tiled windows on
the active workspace. `file:line` citations point at that tree so a builder can re-check them.

## Intent and why

This module is a Waybar CFFI module that draws a window minimap of the active workspace. Today it
is 2,297 lines of Go plus 96 lines of C, talking to the niri compositor over `$NIRI_SOCKET`. The
owner now runs [Umbriel](https://github.com/noctalia-dev/umbriel), a wlroots compositor whose
scrolling layout descends from niri but whose IPC is a different wire protocol.

Two changes happen at once, and the owner chose both:

1. **Backend:** niri IPC is replaced by Umbriel IPC. This is a port, not a fork with two backends;
   the niri path is removed.
2. **Language:** the module is rewritten in C. The owner's stated reasons are a smaller executable
   and one language — the module's boundary with Waybar is a C ABI, so writing the module in C
   removes the foreign-function-interface layer entirely rather than bridging it.

The Go runtime is what makes the shipped object 7.9 MB. A C module linking system GTK3 should land
near 100 KB. Everything the cgo layer exists to mediate — the 182-line `waybar_cffi_module.go`, the
nine `unsafe.Pointer` casts `go vet` reports, and both SIGSEGV fixes on `main` (`17828f9`
GC finalizers racing the GTK main thread, `e0dbcd1` double `g_object_unref`) — has no reason to
exist in a single-language module.

## Goals

- Both modes work: `graphical` draws scaled tiles grouped into columns, `text` draws one symbol per
  column plus floating symbols.
- Correct on all four Umbriel layouts (scrolling, dwindle, master, stacking), not only scrolling.
- The minimap shows what is on screen: a strip scrolled away from its left end still draws its
  visible columns, not the left end of the strip.
- Click-to-focus and click-to-close work through Umbriel actions.
- The existing product surface survives unchanged: config keys, CSS classes, `rules` custom classes
  and icons, tooltips, the pointer cursor, hover and active and urgency styling, text-mode markup.
- The module is C only. No Go, no cgo, no `unsafe.Pointer`.
- The module is single-threaded. Every GTK call happens on the GLib main context.
- Umbriel restart recovers without restarting Waybar.
- Every user-visible name says umbriel.

## Non-goals

- Drawing output topology, resolution lists, or per-output bars. `windows`, `workspaces`, and
  `outputs` are subscribed; `outputs` is read only for the target output's box (Geometry and
  anchoring) and never drawn.
- Distinguishing tabs inside a tab group beyond hiding the hidden ones.
- Keeping any niri code path, alias, or config key.
- HDR, VRR, effects, screencast, and the other IPC families.
- A persistent widget pool. Tiles are rebuilt per snapshot, as today. That refactor is real and
  worth doing later, but it belongs in its own change, not smuggled into a language migration.
- Changing the default stylesheet. Corner rounding and similar cosmetics stay a user CSS concern.

## Anti-goals

- A minimap that renders nothing or garbage on dwindle, master, or stacking workspaces.
- A minimap that draws the whole scrolling strip scaled down to a sliver, so no window is legible.
- A half-port that renames the build output but still reads `NIRI_SOCKET`, or the other way round.
- A module that reaches GTK from a thread other than the main one. That is the fault behind both
  historical segfaults, and this design exists partly to make it impossible.
- Pure logic that cannot be tested without a display server.

## Constraints

- Go 1.24.3 and `gotk3` leave the project. `go.mod` and `go.sum` are deleted.
- GTK3 via `pkg-config gtk+-3.0`, dynamically linked. Not GTK4: the CSS node structure, the widget
  set (`GtkEventBox` survives in GTK3 only), and the `:hover`/`:active` behavior documented in the
  README are GTK3.
- Waybar's CFFI contract is fixed by `lib/waybar_cffi_module.h`: the `wbcffi_version` symbol
  (currently `2`), `wbcffi_init_info` (`obj`, `get_root_widget`, `queue_update`),
  `wbcffi_config_entry` (`key`, `value`), and the five exported functions `wbcffi_init`,
  `wbcffi_deinit`, `wbcffi_update`, `wbcffi_refresh`, `wbcffi_doaction`. None of these change.
- Window and workspace ids are strings. Umbriel ids are ext-foreign identifiers, not numbers.
- Umbriel action names in config are passed through verbatim; an empty string disables a binding.
- The repository directory and the GitHub remote keep their names.

## Umbriel IPC

Socket path: `$UMBRIEL_SOCKET`, else `$XDG_RUNTIME_DIR/umbriel-$WAYLAND_DISPLAY.sock`, else fail
naming both variables. One JSON object per line in each direction. Replies are `{"ok": ...}` or
`{"err": "..."}`. Request lines are capped at 65536 bytes.

`{"cmd":"subscribe","events":["windows","workspaces","outputs"]}` answers with the current snapshot
of each family as `{"event":"windows","data":[...]}` lines, then a further line whenever that family
changes. The subscribe reply *is* the initial snapshot; there is no separate `{"ok"}` for it
(`src/server/ipc.cpp:635-676` builds the reply out of the snapshot lines and nothing else). Payloads
are complete snapshots, never deltas, and identical consecutive payloads are omitted. `windows`,
`workspaces`, and `outputs` are paced to at most one snapshot per 16 ms
(`kSnapshotEventIntervalMs`, `src/server/ipc.cpp:35`). Events and command replies interleave on one
socket.

**One connection, and it is the subscribed one.** Umbriel closes any connection that has not
subscribed: a 1 s deadline is armed at accept and re-armed only for frame-waits and the audio feed
(`kConnectionTimeoutMs`, `src/server/ipc.cpp:36, 278-281, 396-408`), and `writeResponse` returns
false for a connection with `subscribedEvents == 0`, so the reply to the first command is the last
thing ever written on it (`src/server/ipc.cpp:369-388`). The Go module being replaced dials a second
socket for actions because niri's `EventStream` was exclusive (`niri/niri_ipc.go:66`); porting that
shape would ship a module whose second and later clicks write to a socket the compositor closed
long ago. Actions therefore go on the subscribed connection, their `ok`/`err` replies are logged and
discarded, and the line reader demuxes on the `event` key versus `ok`/`err`.

Actions: `{"cmd":"action","action":"window-focus","window":"<window-id>"}`.
`window-close [<window-id>]` is the close counterpart. A wrong or missing field is rejected with an
`err` naming the field.

### `windows` fields this module reads

| Field | Shape |
| ----- | ----- |
| `id` | string, the handle actions take |
| `workspace` | string workspace id, `""` when the view has none |
| `output` | string output name |
| `app_id`, `title` | string, empty when unset, never null |
| `x`, `y` | layout coordinates of the tile slot or float position |
| `w`, `h` | committed content box, borders excluded |
| `floating`, `pinned`, `urgent`, `minimized`, `tab_hidden` | bool |
| `active` | bool, the seat-activated window, the one actions target |
| `fullscreen` | bool, and the one boolean that changes column grouping (Columns) |
| `scratchpad` | string, `""` when the window is not in one |

`id` falls back to `""` when the view has no ext-foreign identifier (`src/server/ipc_commands.cpp:682`);
see Which windows are drawn for what that costs.

Fields Umbriel also sends and this module ignores: `column`, `row`, `tabbed`, `tab_index`,
`maximized`, `maximized_to_edges`, `title_bar`, `focused`, `minimizable`, `region`, `parent`,
`xdg_tag`, `content_type`, `pid`, `border_effect`, `window_effect`, and `visible`. `visible` is not
read because it does not mean what its name suggests: it is "on its output's active workspace, not a
hidden tab, not minimized" and explicitly "may still be scrolled out of view"
(`src/server/ipc_commands.cpp:698`, `docs/user/ipc.md:91`), so it cannot say what is on screen.

`focused` is deliberately not read. It is workspace-local remembered focus and would light up an
unfocused workspace's tile.

### `workspaces` fields this module reads

| Field | Shape |
| ----- | ----- |
| `id`, `name`, `output` | string |
| `index` | int, 1-based position on its output |
| `active` | bool, the workspace visible on that output |
| `focused`, `urgent` | bool |

### `outputs` fields this module reads

| Field | Shape |
| ----- | ----- |
| `name` | string connector name, the join key against the monitor name from GDK |
| `enabled` | bool, part of the desktop |
| `position` | `{x, y}`, the output's corner in global layout coordinates |
| `usable_area` | `{x, y, width, height}`, what layer-shell exclusive zones leave for the layout, in the same global coordinates |

Everything else is ignored, including `modes`: the payload here carries 27 of them and is about 4 KB,
so the decoder reads these four keys and walks no deeper. The event reuses the `umbriel outputs`
handler, so the snapshot and the query cannot diverge (`src/server/ipc.cpp:134`).

## Approaches

1. **Faithful port, layering enforced (chosen).** Same product: same config keys, same CSS classes,
   same visuals, same two modes, niri replaced by umbriel. C files split so the pure logic —
   snapshot maps, per-monitor selection and anchor, column grouping, text symbols, the IPC wire
   format — lives in files that include no GTK header, and only the module and CFFI files touch
   GTK. Redraw keeps today's strategy: rebuild the tiled columns per snapshot, reuse floating
   widgets by window id. Roughly 2,000 lines of C. Trades a slightly larger source tree for the
   identical product and logic that links into a test binary with no display server.
2. **Same product, persistent widget pool.** Every tile created once, keyed by window id, then
   reused, restyled, and destroyed when a snapshot stops naming it. Removes the per-frame churn
   behind the duplicate-icon-label and floating-view-destroy bugs and makes redraws cheaper.
   Rejected: it is a behavior-preserving internal redesign landing inside a language migration, so
   a regression cannot be attributed to one or the other.
3. **Minimal single-file module.** About 800 lines, everything in one translation unit. Fastest to
   write and the smallest object. Rejected: columns, selection, and text rendering end up welded to
   GTK and cannot be unit tested without a display server, which discards the only mechanism that
   made the abandoned Go plan reviewable.

Option 1 was picked by the owner.

## The how

### Process model

Single-threaded. The Umbriel socket is a non-blocking unix socket registered with
`g_io_add_watch()` on `G_IO_IN | G_IO_HUP | G_IO_ERR`, so snapshot parsing and the redraw it
triggers run on the GLib main context, the same thread that owns every GTK call. There are no
worker threads, no mutexes, no condition variables, and no cross-thread idle marshalling in this
module.

Line framing is done by a small buffered reader over the watch callback, because `GSource` hands
back whatever bytes arrived, not lines. A snapshot callback must not re-enter the socket; the
reader drains available bytes, dispatches complete lines, and returns.

Reconnect is in scope. On `G_IO_HUP`, `G_IO_ERR`, or a read returning 0, remove the watch and start
a `g_timeout_add_seconds` retry (1 s, fixed; a watch for backoff is not worth it) that redials and
re-subscribes. This is the design's one behavioral improvement over today's module, and it is cheap
here specifically because the reader is a watch callback rather than a goroutine.

### Dependencies

Two, both vendored in-tree as plain C, so the built object gains no runtime dependency and a
prebuilt release stays self-contained:

- `cJSON` from [DaveGamble/cJSON](https://github.com/DaveGamble/cJSON), MIT, for JSON.
- Unity from ThrowTheSwitch, MIT, for tests.

cJSON does not skip `//` or `/* */` comments, and this project has a dedicated `jsonc` package
because Waybar configs contain them (commit `dee2e4b`). A small hand-written pass strips comments
and hands clean JSON to cJSON, preserving today's behavior. It must respect JSON string literals —
a `//` inside a quoted value is data, not a comment.

### Window rules and regex

Rules match `app-id` and `title` with regular expressions. Today those are Go `regexp`, which is
RE2. The C port uses POSIX ERE from libc (`regcomp`/`regexec`/`REG_STARTEND`), which keeps the
one-language and no-dependency goals. This is a user-visible breaking change and must be documented
in the README: POSIX ERE has no `\d`, `\w`, `\b`, no lazy quantifiers, and no non-capturing groups,
so `foo\d+` becomes `foo[[:digit:]]+`. A failed `regcomp` is a config error and must name the
offending pattern, as the Go code does.

### Monitor identity

The module needs three numbers Waybar does not hand it: which monitor this bar lives on, and that
monitor's width and height. Width and height come from Umbriel's `outputs` snapshot. Only GDK can say
which output the bar's own window is on, so `module.c` keeps today's two deprecated calls verbatim,
`gdk_screen_get_monitor_at_window` then `gdk_screen_get_monitor_plug_name`, ported from
`lib/waybar_cffi_module.go:160-190`, and they are the only deprecated `GdkScreen` code in the tree.

They stay because GTK3 3.24.52 has no `gdk_monitor_get_connector`: `gdk/gdkmonitor.h` offers
manufacturer and model and no connector name, so the deprecated pair is the only way to get one.
Measured on the owner's session, `gdk_screen_get_monitor_plug_name` returns `HDMI-A-1` under both the
Wayland and the X11 backend, which is exactly Umbriel's `outputs[].name`, so the two sources join on
a plain string compare. The Go code also read width and height from
`gdk_screen_get_monitor_workarea`; that call is dropped rather than ported.

### Layering

GTK-free, and unit tested:

```
src/umbriel_ipc.c/.h    socket path, dial, GSource, framing, subscribe, action encode
src/payload.c/.h        snapshot struct read and free, the three string-field tables
src/state.c/.h          windows and workspaces maps, wholesale snapshot replace, active workspace
src/select.c/.h         per-monitor window set, floating split, anchor origin
src/columns.c/.h        positional column grouping
src/text.c/.h           text-mode symbol string
src/jsonc.c/.h          comment stripping, cJSON helpers
src/config.c/.h         config parse, defaults, enum validation, rules compile
```

Uses GTK, not unit tested here:

```
src/module.c/.h         widget tree, drawing, sizing, events, tooltips, icons, rules application
src/cffi.c              the five wbcffi_* exports, wbcffi_version, instance registry
src/log.c/.h            debug logging, compiled out unless -DDEBUG
vendor/cJSON.c/.h
vendor/unity/           test harness
test/                   one binary per GTK-free module, `make test`
```

The rule is mechanical and reviewable: no file in the first group includes a `gtk/` header. That is
what makes the pure logic testable headless, and it is the reason option 1 was chosen.

### State

`windows`, `workspaces`, and `outputs` are hash tables keyed by string id, replaced wholesale when
the matching snapshot arrives, so a window absent from a new snapshot disappears rather than
lingering as a ghost tile. `state` owns every entry it holds: the previous snapshot is freed only
after the update callbacks return, and anything a consumer keeps across a swap is copied (the id
string, the widget pointer keyed by id), never a `Window` pointer. The active workspace for a monitor is the one whose `output` equals the monitor name Waybar
gave the module and whose `active` is true; none matching yields the empty string, never a fallback
guess. There is no `currentWindowId` and no `needsRedraw` flag: neither has a consumer, and the
redraw is driven by the watch callback directly.

`OnUpdate`/`RemoveOnUpdate` survives as a callback list the IPC layer fires after the maps are
swapped, so `module.c` subscribes to changes without the state layer knowing about GTK.

### Which windows are drawn

Shared by both modes, computed once against the target workspace:

- Window set: `workspace == target`, `!minimized`, `!tab_hidden`, `scratchpad == ""`. A window with
  `workspace == ""` (unmanaged or transient view) belongs to no monitor and is drawn nowhere.
- A window whose `id` is `""` is drawn but inert. Two of them must not collapse into one map entry,
  so `state` keys such a window by a synthetic `#<n>` instead of the empty string, and `module.c`
  draws its tile, sends no action when it is clicked, and logs once per click. Every other tile
  sends its real id.
- Floating set: `floating || pinned` within the window set.
- Tiled set: the window set minus the floating set.
- The focused tile is the window with `active` true.

### Columns

Columns come from geometry, for every layout. Sort the tiled set by `x` then `y` and group windows
whose `x` is equal. Umbriel reports `x` as an integer layout coordinate taken from the window's
layout slot, so two windows stacked in one column carry the identical `x` and no tolerance constant
is needed. Columns run left to right, windows within a column top to bottom. Windows inside a tab
group share a slot `x` and land in one column, which is the desired picture.

A fullscreen window is the exception the rule needs. It reports the output box it covers instead of
its slot (`src/server/ipc_commands.cpp:755`), so its `x` equals the output's left edge and equal-`x`
grouping would bury it in the leftmost column, where the niri module gave it a column of its own for
free through the compositor's column index. A fullscreen window therefore always starts a new column.
`maximized` tiles ("a full-width column") do merge with the leftmost column: Umbriel gives them a
real slot `x`, so they are drawn where they are laid out.

### Geometry and anchoring

`scale = allocated_bar_height / screen_height`, unchanged. `screenHeightScale` stays at 0.90 — the
assumption that the maximum normal window height is 90% of the screen — and its comment loses the
niri issue link, which explains nothing after the port.

Umbriel's `x`/`y` are **viewport-relative**, not global layout coordinates: focusing the
last column of a four-column workspace moved every window's `x` by −2448 on the live
session (12, 1262, 1262, 2511, 3761 became −2436, −1186, −1186, 63, 1313) while
`column`, `row`, `w` and `h` were unchanged. The payload carries no layout-position
field — only `column` and `row` indices — so the strip's own left edge is the only
stable origin available, and it is the one a minimap needs:

- `origin_x` = the `x` of the leftmost tiled window, the workspace's left edge. Every
  drawn offset is then scroll-invariant, because scrolling shifts all `x` by the same
  amount. Anchoring on `usable_area.x` instead made the bar **shrink** as the owner
  scrolled right: the columns that left the viewport went negative, clamped to the near
  edge and shrank to nothing, so four columns drew as three, then two.
- `origin_y` = the `y` of `usable_area`, unchanged: niri does not scroll vertically, and
  the vertical box the tiles live in is the output's. On the owner's output that is `20`
  inside a `logical_size` of 2560x1440. Floating windows do not get to move `origin_x`
  either, or a dialog opened at the far left would slide every tile in the bar over.
- `extent_w` = how far right anything drawn reaches, measured from `origin_x`. The strip
  is `max(extent_w, usable_area.width)` wide at the scale, so it is as wide as the
  workspace needs and never a sliver: a four-column workspace on the owner's output is
  `extent_w` 4984 → a 64 px strip holding all four columns at `x` 0, 16, 32, 48.
- No `outputs` entry with that name means no origin and no tiles, and the module logs one error
  naming the requested name and every name Umbriel reported. This is what a disagreement between
  GDK's connector name and Umbriel's output name looks like, and it has to be loud rather than an
  empty bar.

Subtracting that origin maps the visible screen onto the bar and lets scrolled-off neighbours fall
outside the drawn area, exactly as niri's view-relative coordinates did. Umbriel's own overview makes
the same subtraction (`src/overview/overview.cpp:1579` subtracts `metrics.outputBox.x`, and
`src/server/server_events.cpp:2896` normalizes by the same box).

`screen_width` and `screen_height` come from that same entry's `usable_area.width` and `.height`.
Measured on the owner's monitor, GDK's workarea is the full 2560x1440 on both the Wayland and the
X11 backend, while Umbriel reports `usable_area` 2560x1420 at `y` 20, because Umbriel subtracts the
bar's own exclusive zone. Taking the size from the compositor makes `scale`, the anchor, and the
drawn coordinate space one source of truth, at the cost of a divisor of 1420 instead of 1440, so
every tile comes out about 1.4% larger than today. That is the one visual change beyond the renames.

Floating windows share the coordinate space and use the same origin, keeping their real relationship
to the tiles. Sizes come from `w` and `h` scaled by `scale`, floored at `minimum-size` and clamped
to the bar's box, preserving today's negative-position clamp and the zero-pixel floor. A column takes
the width of its first window, as today (`module/module.go:598-613` uses `column[0]`'s tile width for
the whole column); in dwindle and master, windows sharing a slot `x` can differ in `w`, and the
column is drawn at the first one's width.
`column-borders` and `floating-borders` keep their current meaning as user-supplied allowances,
because Umbriel reports the client's committed size rather than a tile box. `spacing`,
`show-floating`, `floating-position`, `icon-minimum-size`, `symbols`, and `rules` are unchanged.

Umbriel's `x`/`y` are layout targets, not animation positions, so the minimap jumps where niri's
animated. That is the compositor's choice, not this port's.

### Text mode

One symbol per column, `focused` when any window in that column is `active`, wrapped in the urgent
span markup when any window in it is `urgent`. Then, when there is at least one column and the
floating set is non-empty, one space and one symbol per floating window in x order,
`focused-floating` when `active`. `empty` is returned when nothing was written.

Unlike niri's version this iterates the column slice rather than a 1-based column index, because
positional columns have no gaps to skip: today's loop runs `for i := 1; i <= maxColumn` over niri's
compositor-supplied column index (`niri/niri_state.go:272`) and cannot be ported as-is. The
separating space keeps today's rule, restated as "at least one column" in place of the old
`maxColumn > 0` (`niri/niri_state.go:286-288`), so it is still absent when there are no tiled columns
and still present otherwise. Both failure strings survive unchanged: `couldn't determine monitor`
when Waybar hands the module no monitor name, and `couldn't determine workspace` when no active
workspace carries that name (`niri/niri_state.go:216, 224, 235`).

### Actions

`on-tile-click`, `on-tile-middle-click`, and `on-tile-right-click` take Umbriel action names.
Defaults become `window-focus` and `window-close`, with the right click still unset. An empty string
still disables a binding. Action names are passed through without validation; Umbriel rejects a bad
name or an inapplicable field with an `err` naming the problem, and the reply is logged.

### Renames

| Today | Becomes |
| ----- | ------- |
| `modules-left: ["cffi/niri-windows"]` | `cffi/umbriel-windows` |
| `.cffi-niri-windows` CSS class | `.cffi-umbriel-windows` |
| `waybar-niri-windows.so`, `...-debug.so` | `waybar-umbriel-windows.so`, `...-debug.so` |
| `NIRI_SOCKET` | `UMBRIEL_SOCKET` / `$XDG_RUNTIME_DIR/umbriel-$WAYLAND_DISPLAY.sock` |
| `on-tile-click: "FocusWindow"` | `"window-focus"` |
| `on-tile-middle-click: "CloseWindow"` | `"window-close"` |
| package `wnw/niri`, `niri/*.go` | `src/umbriel_ipc.c` and friends |
| Makefile targets and `sources` glob | umbriel names, plain `gcc` |
| `.goreleaser.yaml` and `setup-go` in the release workflow | deleted; the workflow runs `make` and uploads the object |
| README title, config sample, action link, styling selectors | Umbriel wording and links |
| `.gitignore` `waybar-niri-windows*` | `waybar-umbriel-windows*` |
| `make waybar` reading gitignored `test/config.jsonc`, `test/style.css` | reading tracked `example/config.jsonc`, `example/style.css` |

`niri/`, `module/`, `lib/state/`, `main/`, `log/`, `jsonc/`, `go.mod`, and `go.sum` are deleted.
`lib/waybar_cffi_module.h` stays as Waybar's contract; `lib/waybar_cffi_module.c` (3 lines, the
`wbcffi_version` definition) folds into `src/cffi.c`. The README gains a line noting that
`border-radius` on `.tile` is a supported user CSS knob, since the module deliberately does not set
it.

Source comments that record what the Go module did cite a path and line range **as they stood at
`d748bf7`**, the last commit containing the Go tree: `git show d748bf7:module/module.go` reads any of
them. Provenance worth keeping survives a deletion; a bare "the Go module did X" is the thing that
cannot be checked and should not be written.

### Tests

Unity, vendored. `make test` builds one binary per GTK-free module from the same object files the
shared object uses. Coverage concentrates where the Go plan put it, because these are the cases a
normal Umbriel session reaches and no happy-path test sees:

- A `windows` entry with `workspace: ""` lands on no monitor's strip.
- An active workspace with no windows, and a target output missing from the `outputs` snapshot, both
  return the `empty` symbol and no tiles rather than a garbage origin or a division by zero.
- The anchor is the workspace's left edge and scrolling cannot move the strip: the same
  five windows drawn at `x` 0, 16, 32, 48 both with the viewport at 12 and with it
  scrolled to −2436, because every offset is measured off the leftmost tiled window.
  The anchor is also not the active window, which would slide the strip on every focus
  change.
- A monitor name that no `outputs` entry carries yields no tiles and one error naming the requested
  name and the names Umbriel reported.
- Two windows with `id: ""` produce two tiles under two synthetic keys, and neither click sends an
  action.
- A fullscreen window at the output's left edge starts its own column instead of joining the leftmost
  tiled column.
- An `outputs` snapshot decodes `name`, `enabled`, `position`, and `usable_area` and ignores the mode
  list.
- A window marked `active` on another monitor's workspace marks no tile on this monitor's bar.
- A snapshot omitting a previously seen window drops it, with no ghost tile.
- `UMBRIEL_SOCKET` unset and `XDG_RUNTIME_DIR` unset yields an error naming both variables.
- The wire format both ways: the subscribe line, `windows` and `workspaces` decoding, an unknown
  event name ignored without error, an action line with a window id and one without.
- Column grouping across equal `x` values, ordering within a column, and `Columns(NULL)`.
- Text output: one symbol per column, the urgent span wrapping one column only, floating symbols
  appended with the single separating space, the empty case, and the unknown-monitor string.
- Config: enum validation messages, defaults, and comment-stripping including `//` inside a string.

## What is left to the builder

- Whether the retry timer should be configurable. It is not in scope now; a fixed 1 s is the call.
- Log wording, and whether the debug build should print snapshot sizes.
- The exact hash table used for the id maps (a small open-addressing table, `g_hash_table`, or a
  sorted vector) — none of these are hot enough to matter at a few hundred windows.
- Whether `make test` runs each module's binary separately or as one binary with suites.
- The precise `pkg-config` module list if a needed symbol turns out to live outside `gtk+-3.0`.

## Settled while writing this document

These are calls I made, not decisions the owner gave. Check them.

- **Single-threaded `GSource`, no threads.** Serves both stated goals and makes the historical
  segfault class unreachable. It is also what makes reconnect cheap.
- **Reconnect is in scope.** The old spec excluded it because retrofitting it into the existing
  connection code was real work; that reason disappears here.
- **GTK3, not GTK4.** `GtkEventBox` and the documented CSS node structure are GTK3.
- **cJSON and Unity vendored in-tree.** Keeps the prebuilt object self-contained. `libcjson` is
  installed on this machine, but a runtime dependency nobody asked for is a bad trade for 3,000
  lines of MIT-licensed C.
- **POSIX ERE for rule regexes,** with the README documenting the RE2-to-ERE syntax differences.
  The alternative was vendoring an RE2 implementation to preserve exact regex compatibility, which
  is a larger dependency than the feature warrants.
- **Comment stripping hand-written** rather than switching to a JSON parser that tolerates comments.
- **Widget tree over a cairo canvas.** The rectangles are the cheap part; per-tile hit-testing,
  tooltips, `:hover`/`:active`, and user CSS are the product. Both designs link GTK3 dynamically, so
  a canvas buys no size either way.
- **No `border-radius` in the default stylesheet.** Owner's call: it is a user CSS knob.
- **`icon-minimum-size`, `show-floating`, `floating-position`, and the fitting loop's arithmetic and
  warnings are preserved exactly.** Only the field access changes shape when the types move.
- **The old Go spec and plan are deleted** by the commit that lands this design, rather than left
  as a plausible-looking dead end for whoever reads the repo next.

## Settled by the owner on 2026-11-17 review

Four calls the review put to the owner, each of which changes the product or the dependency list:

- **Subscribe `outputs` and anchor on its `usable_area`.** This replaces the min-over-`visible`
  origin, which anchored at the left end of the whole strip because `visible` means "on the active
  workspace", not "on screen", and it also replaces GDK's workarea as the source of `screen_width`
  and `screen_height`. `visible` is no longer read at all.
  - **Corrected 2026-11-17, Task 10.** The `screen_width`/`screen_height` half still holds and is
    what `scale` uses. The anchoring half was built on `x` being a layout coordinate, which
    measurement says it is not, and it is what made the bar shrink as the owner scrolled. The
    anchor is now the workspace's left edge (`origin_x`) with `usable_area.y` still vertical; see
    *Geometry and anchoring*.
- **Fullscreen gets its own column; maximized does not.** Keeps the picture the niri module drew.
- **A window with an empty `id` is drawn and inert.** The tile is worth more than a click that could
  not work.
- **GDK keeps the monitor name, Umbriel keeps the geometry.** Forced by GTK3 3.24.52 having no
  connector name outside the deprecated `GdkScreen` API; porting to `gdk_monitor_*` would silently
  change every tile's size in the same commit as the language switch.

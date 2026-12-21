# Umbriel C Port Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace this Waybar module's niri-over-cgo-Go backend with a C module that draws the same window minimap from Umbriel's IPC, and delete the Go tree.

**Architecture:** One process, one thread. A `GSource` on the Umbriel socket parses snapshot lines on the GLib main context, swaps them into a shared state object, and redraws the GTK3 widget tree for every bar instance. Pure logic (wire format, state, per-monitor selection, columns, text symbols, config) lives in files that include no `gtk/` header and is unit tested headless by one Unity binary.

**Tech Stack:** C11, GTK3 (`pkg-config gtk+-3.0`, GIO for the socket watch), POSIX `regex.h`, vendored cJSON and Unity, `gcc` + GNU make. No Go, no cgo.

**Spec:** `docs/superpowers/specs/2026-11-17-umbriel-c-rewrite-design.md` — read it before Task 1; it carries the protocol research, the measured live-session numbers, and every decision below.

## Global Constraints

- C only. No Go, no cgo, no `unsafe.Pointer`, no `go.mod`.
- Single-threaded. Every GTK call happens on the GLib main context. No threads, no mutexes, no condition variables, no idle marshalling.
- GTK3 from `pkg-config gtk+-3.0`, dynamically linked. Not GTK4: `GtkEventBox` and the documented CSS node structure are GTK3.
- Vendored dependencies only: `vendor/cJSON.c|cJSON.h` (MIT) and `vendor/unity/` (MIT). No other new runtime dependency.
- Layering rule, mechanically checkable: every file that `make test` links includes no header matching `gtk/`. `src/module.c` and `src/cffi.c` may.
- Waybar's CFFI contract is unchanged: `wbcffi_version` is `2`, and the only exports are `wbcffi_init`, `wbcffi_deinit`, `wbcffi_update`, `wbcffi_refresh`, `wbcffi_doaction`.
- Socket path: `$UMBRIEL_SOCKET`, else `$XDG_RUNTIME_DIR/umbriel-$WAYLAND_DISPLAY.sock`, else an error naming both variables.
- One connection, and it is the subscribed one: `{"cmd":"subscribe","events":["windows","workspaces","outputs"]}`. Actions go on that same connection and its `ok`/`err` replies are logged and discarded.
- Rule regexes use POSIX ERE via `regcomp`/`regexec` with `REG_STARTEND`.
- `scale = allocated_bar_height / screen_height`, and `screen_height` and `screen_width` are the target output's `usable_area.height` and `.width`. Anchor `origin_x`/`origin_y` are that entry's `usable_area.x` and `.y`.
- `SCREEN_HEIGHT_SCALE` stays `0.90` (`module/module.go:56`).
- `make test` must build and pass with no display server and no running compositor.
- `LOGE` is compiled in unconditionally and writes to stderr; only `LOGT`/`LOGD` expand to nothing without `-DDEBUG`. A config or IPC refusal must reach the user in a release build: when `wbcffi_init` returns NULL, Waybar's own message is the fixed text `Failed to initialize C ABI module` (`lab/Waybar/src/modules/cffi.cpp:93-94`), which names no reason, so the module is the only thing that can say why.
- Every user-visible name says umbriel; config keys keep their current spelling otherwise.
- Naming prefix: types `WnwWindow`, `WnwWorkspace`, `WnwOutput`, `WnwState`, `WnwIpc`, `WnwModule`, `WnwConfig`; functions `wnw_<module>_<verb>`.
- Commits stage with `git add -u` (tracked modifications and deletions) plus an explicit `git add` of the paths that task creates — never `git add -A`. `CLAUDE.md` and `Runtfile` are untracked in the owner's tree on purpose and belong to no task.

## Review Focus

Each line is a condition no task's happy path exercises, the behavior a person using this bar expects, and the task whose tests pin it.

1. A scrolling strip scrolled away from its left end (live fixture: windows at `x` 12, 1262, 2511, 3761, 5393, 3761 on a 2560-wide output): the columns actually on screen are drawn and the far ones fall past the bar's right edge — not the strip's left end dragged into view. Task 6.
2. GDK's connector name and Umbriel's `outputs[].name` disagree, or the output is disabled: the bar draws nothing and logs one error naming the requested name and every name Umbriel reported. Task 6.
3. Two mapped views report `id: ""`: two tiles appear, keyed apart, and clicking either sends no action. Tasks 4 and 11.
4. A workspace with no windows, or one holding only a fullscreen window: text mode returns the `empty` symbol and graphical mode divides nothing by zero and gives the fullscreen window its own column. Tasks 7 and 8.
5. Umbriel is killed and restarted while Waybar keeps running: the bar recovers within about a second with no restart. Task 9 (fake-socket step, then the owner's own restart).

## File Structure

| File | Responsibility | Tested headless |
| ---- | -------------- | --------------- |
| `src/jsonc.c/.h` | strip `//` and `/* */` comments outside string literals; typed `cJSON` getters | yes |
| `src/config.c/.h` | defaults, per-key parse, enum validation, POSIX ERE rule compile | yes |
| `src/state.c/.h` | `GHashTable`s of windows/workspaces/outputs, wholesale replace with lifetime rule, active-workspace and output-box lookup, update callbacks | yes |
| `src/umbriel_ipc.c/.h` | socket path, dial + `GSource` watch + reconnect, line framing, decode to structs, encode actions | yes (path, framing, decode, encode) |
| `src/select.c/.h` | per-monitor window set, floating split, anchor from the output box | yes |
| `src/geometry.c/.h` | tile and column sizing arithmetic, clamps and floors | yes |
| `src/columns.c/.h` | positional column grouping, fullscreen exception | yes |
| `src/text.c/.h` | text-mode symbol string | yes |
| `src/module.c/.h` | widget tree, sizing, drawing, rules application, icons, tooltips, click events, monitor identity | no |
| `src/cffi.c` | the five exports, `wbcffi_version`, instance registry, shared socket | no |
| `src/log.c/.h` | `LOGE` always compiled and writing to stderr; `LOGT`/`LOGD` compiled out unless `-DDEBUG` | no |
| `vendor/cJSON.{c,h}`, `vendor/unity/` | vendored deps | — |
| `test/main.c`, `test/runner.h`, `test/test_*.c` | one Unity binary, `build/test_all` | — |
| `Makefile`, `Runtfile`, `.goreleaser.yaml`, `example/config.jsonc`, `example/style.css` | build, install, release, dev loop | — |

---

### Task 1: C scaffold and test harness

**Files:**
- Create: `src/log.h`, `src/log.c`, `vendor/cJSON.c`, `vendor/cJSON.h`, `vendor/unity/` (from ThrowTheSwitch `Unity` v2.6.x: `unity.c`, `unity.h`, `unity_internals.h`), `test/main.c`, `test/runner.h`, `test/test_smoke.c`, `example/config.jsonc`, `example/style.css`
- Modify: `Makefile`, `.gitignore`
- Delete: `docs/superpowers/specs/2026-11-17-umbriel-ipc-port-design.md`, `docs/superpowers/plans/2026-11-17-umbriel-ipc-port.md`

**Interfaces:**
- Consumes: nothing.
- Produces: `LOGD(...)`, `LOGE(...)`, `LOGT(...)` varargs macros writing to stderr — `LOGE` always, `LOGD`/`LOGT` only under `-DDEBUG` (`src/log.h`); `make test` → `build/test_all`; `make objects` → the GTK-free objects in `build/`.

- [ ] **Step 1: Vendor the two dependencies**

Copy `cJSON.c`/`cJSON.h` from `~/lab/cJSON` (or the pinned upstream release) into `vendor/`, and `unity.c`, `unity.h`, `unity_internals.h` into `vendor/unity/`. Both keep their MIT license files in `vendor/`.

- [ ] **Step 2: Write the runner so no codegen is needed**

`test/runner.h` declares `void setUp(void); void tearDown(void);`, includes `<unity.h>` and then `#undef RUN_TEST` — `unity_internals.h` already defines `RUN_TEST`, so redefining it without the `#undef` is a macro-redefinition warning and `-Werror` kills the build, and the `#undef` needs a comment saying why so nobody "cleans it up" — before defining `RUN_TEST(fn)` as `UnityDefaultTestRun(fn, #fn, __LINE__)`. `test/main.c` defines `setUp`/`tearDown` empty, calls `UnityBegin("test")`, calls each suite entry point declared in `test/suites.h`, calls `UnityEnd()`, prints its own summary line, and returns `Unity.TestFailures == 0 ? 0 : 1`. Unity 2.6.1 exposes no `UnityGetNumberOfTests()`/`UnityGetNumberOfFailures()` accessor; the counts are the struct fields `Unity.NumberOfTests`, `Unity.TestFailures`, `Unity.TestIgnores`, and the summary line is `printf("%u tests %u failures %u ignored\n", ...)` with casts matching `UNITY_COUNTER_TYPE`. `test/suites.h` starts with one declaration: `void test_smoke_suite(void);`. `test/test_smoke.c` defines `test_smoke_suite` with one `RUN_TEST` of `test_smoke_harness_runs`, which asserts `1`.

- [ ] **Step 3: Add the C targets to `Makefile`, keeping the Go targets for now**

`CFLAGS := -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -fPIC`, `PKG_CFLAGS := $(shell pkg-config --cflags gio-2.0 gtk+-3.0)`, `PKG_LIBS := $(shell pkg-config --libs gio-2.0)`. `GTK_FREE_SRC := $(wildcard src/jsonc.c src/config.c src/state.c src/umbriel_ipc.c src/select.c src/geometry.c src/columns.c src/text.c src/log.c)` and `GTK_SRC := $(wildcard src/module.c src/cffi.c)`, so a file added by a later task is picked up by being listed here once. `objects` compiles both lists plus `vendor/cJSON.c` into `build/`. `test` links only the GTK-free objects and `vendor/cJSON.c` with `$(wildcard test/*.c)` and `vendor/unity/unity.c` into `build/test_all`, and runs it. `waybar-umbriel-windows.so` links every object in `build/` and `waybar-umbriel-windows-debug.so` links every object in `build/debug/` — the same sources compiled twice, the second set with `-DDEBUG` on the *compile* line, since `LOGD`/`LOGT` expand at compile time and a `-DDEBUG` on the link line would be dead text. `-DDEBUG` reaches neither `build/` objects nor the test binary. Both targets depend on their own object set. Outputs land in the repo root, keeping today's location; `clean` removes `build/` and both `.so` files, and every rule that writes under `build/` creates it with `mkdir -p build build/debug` (or an order-only prerequisite), so a tree with no `build/` builds from clean. Nothing under `build/` is tracked — no `.gitkeep`. Evidence the two compile lines really differ, in the task report: `nm -D` shows `wnw_log` in both `.so` files (so `LOGE` is live in the release object), and the `umbriel-windows: ` prefix is present in both. The trace/debug channel's absence from the release object is proven from Task 3 on, where a real `LOGD` call site exists — `strings waybar-umbriel-windows.so | grep -c '<a LOGD-only message>'` prints 0 and the debug `.so` prints nonzero. They are expected to link before any `wbcffi_*` symbol exists and to be loadable by Waybar only from Task 9 on. `clean` removes `build/` and the two `.so` files.

- [ ] **Step 4: Run the harness**

Run: `make test`
Expected: compiles clean under `-Werror`, then `1 tests 0 failures 0 ignored`, exit 0.

- [ ] **Step 5: Write `src/log.h`/`src/log.c`**

Three levels — trace, debug, error — each a macro that expands to a `wnw_log(const char *level, const char *fmt, ...)` call that prefixes `umbriel-windows: ` and writes one newline-terminated line to stderr. `LOGE` expands in every build; `LOGT` and `LOGD` expand to nothing unless `DEBUG` is defined. The `wnw_log` definition itself is compiled unconditionally, since the release `.so` must be able to report a refused config.

- [ ] **Step 6: Track the dev-loop config**

The owner's live module block is in `~/.config/waybar/config.jsonc.j2` (the rendered `config.jsonc` has no cffi block at all); copy its keys into `example/config.jsonc`, without the jinja machinery, with `"mode": "graphical"` and the module renamed to `cffi/umbriel-windows`. Waybar hands `module_path` straight to `dlopen` (`lab/Waybar/src/modules/cffi.cpp:14-19`), which expands neither `~` nor `$HOME`, so the example carries the absolute path `/home/ccc/.config/waybar/waybar-umbriel-windows.so` and a comment above it telling the reader to change that one line. Plus `example/style.css` with the README's sample selectors. Point nothing at them yet. Add `build/` to `.gitignore`, and replace the `/test/` line with `/test/config.jsonc` and `/test/style.css` — that rule hides the Go dev loop's untracked config, and left alone it would silently ignore `test/main.c`, `test/runner.h`, `test/suites.h` and every `test/test_*.c` this plan adds. Verify with `git check-ignore -v test/main.c test/runner.h test/suites.h test/test_smoke.c` printing nothing and `git ls-files test/` listing all four after the commit. Never use `git add -f` on a test file..

- [ ] **Step 7: Delete the superseded Go spec and plan, then commit**

```bash
git rm docs/superpowers/specs/2026-11-17-umbriel-ipc-port-design.md docs/superpowers/plans/2026-11-17-umbriel-ipc-port.md
git add -u
git add src test vendor example
git commit -m "build: scaffold the C module and its headless test harness"
```

---

### Task 2: JSONC comment stripping and getters

**Files:**
- Create: `src/jsonc.c`, `src/jsonc.h`, `test/test_jsonc.c`
- Modify: `test/suites.h`

**Interfaces:**
- Consumes: `vendor/cJSON.h`.
- Produces:
  - `char *jsonc_strip_comments(const char *src)` — malloc'd copy, `//` to end of line and `/* ... */` removed, both inert inside `"` ... `"` strings, backslash escapes respected, unterminated block comment treated as running to end of input.
  - `const char *jsonc_str(const cJSON *obj, const char *key, const char *fallback)`
  - `bool jsonc_bool(const cJSON *obj, const char *key, bool fallback)`
  - `int jsonc_int(const cJSON *obj, const char *key, int fallback)`
  - `bool jsonc_parse_box(const cJSON *obj, const char *key, int *x, int *y, int *w, int *h)` — reads an object with `x`, `y`, `width`, `height`; false if absent or malformed.

- [ ] **Step 1: Write the failing tests in `test/test_jsonc.c`**

`test_strip_line_comment_after_value`: `{"a":1} // hi` → parses with `cJSON_Parse` and `a == 1`.
`test_strip_block_comment_between_keys`: `{ /* x */ "a":2}` → `a == 2`.
`test_double_slash_inside_string_is_data`: `{"app-id":"https://x/y"}` → the value is exactly `https://x/y`.
`test_escaped_quote_inside_string`: `{"title":"say \"hi\" // not a comment"}` → value keeps `// not a comment`.
`test_unterminated_block_comment`: `{"a":3} /* oops` → `a == 3`.
`test_getters_return_fallback_when_absent_or_wrong_type`: missing key, `null`, and a number asked for as `jsonc_str` all give the fallback.
`test_parse_box_reads_the_umbriel_shape`: `{"usable_area":{"x":0,"y":20,"width":2560,"height":1420}}` with `key = "usable_area"` fills `0, 20, 2560, 1420`; `{"usable_area":{"x":0}}` returns false.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: link failure on `jsonc_strip_comments` and friends.

- [ ] **Step 3: Implement `src/jsonc.c`**

One pass over the input with a small state machine (`in_string`, `in_line_comment`, `in_block_comment`) and an output cursor; copy verbatim except inside comments. The getters wrap `cJSON_GetObjectItemCaseSensitive` with type checks.

- [ ] **Step 4: Run the tests**

Run: `make test`
Expected: all jsonc tests pass.

- [ ] **Step 5: Commit**

```bash
git add src/jsonc.c src/jsonc.h test/
git commit -m "feat: strip jsonc comments and read typed cJSON fields"
```

---

### Task 3: Config, defaults, and POSIX ERE rules

**Files:**
- Create: `src/config.c`, `src/config.h`, `test/test_config.c`
- Modify: `test/suites.h`

**Interfaces:**
- Consumes: `jsonc_*`.
- Produces:
  - `typedef enum { WNW_MODE_GRAPHICAL, WNW_MODE_TEXT } WnwMode;`
  - `typedef enum { WNW_FLOAT_ALWAYS, WNW_FLOAT_AUTO, WNW_FLOAT_NEVER } WnwShowFloating;`
  - `typedef enum { WNW_FLOAT_POS_LEFT, WNW_FLOAT_POS_RIGHT } WnwFloatingPosition;`
  - `typedef struct { char *unfocused, *focused, *unfocused_floating, *focused_floating, *empty; } WnwSymbols;`
  - `typedef struct { regex_t *app_id, *title; char *cls, *icon; bool cont; } WnwWindowRule;`
  - `typedef struct { WnwMode mode; WnwShowFloating show_floating; WnwFloatingPosition floating_position; int minimum_size, spacing, icon_min_size, column_borders, floating_borders; char *on_tile_click, *on_tile_middle_click, *on_tile_right_click; WnwSymbols symbols; WnwWindowRule *rules; size_t n_rules; } WnwConfig;`
  - `void wnw_config_init(WnwConfig *c)` — the defaults below.
  - `bool wnw_config_apply(WnwConfig *c, const char *key, const char *value, char **err)` — one `wbcffi_config_entry` at a time, exactly as today's `ApplyConfig`.
  - `void wnw_config_free(WnwConfig *c)`

Defaults, copied from `module/module.go:60-85` with the two action names renamed per the spec: `mode` `graphical`, `show-floating` `auto`, `floating-position` `right`, `minimum-size` `1`, `spacing` `1`, `icon-minimum-size` `0`, `column-borders` `0`, `floating-borders` `0`, `on-tile-click` `window-focus`, `on-tile-middle-click` `window-close`, `on-tile-right-click` `""`, `symbols` `⋅` `⊙` `∗` `⊛` and `empty` `""`, no rules.

Error strings, copied from the Go so a person's existing config produces the same complaint: `unknown mode %s (expected text or graphical)`, `unknown show-floating value %s (expected always, auto, or never)`, `unknown floating-position value %s (expected left or right)`, `invalid app-id regex: %s`, `invalid title regex: %s` where `%s` is `regerror(...)`.

- [ ] **Step 1: Write the failing tests**

`test_defaults_match_the_go_module` asserts every default above, including the two new action names.
`test_mode_enum_accepts_both_and_rejects_others`: `text` and `graphical` parse; `Graphical` and `graph` fail with the message naming the bad value.
`test_show_floating_and_floating_position_enums` covers `always`/`auto`/`never` and `left`/`right` plus one rejection each.
`test_symbols_keys_are_the_documented_json_names`: `{"unfocused":"a","focused":"b","unfocused-floating":"c","focused-floating":"d","empty":"e"}` maps one-to-one.
`test_rule_regex_is_posix_ere`: `foo[[:digit:]]+` compiles; `foo\d+` fails with a message containing `foo\d+`; a rule with only `class` and `icon` compiles with both regexes NULL.
`test_rule_parses_app_id_title_class_icon_continue` asserts all five fields of a two-rule array.
`test_int_keys_reject_non_numbers`: `minimum-size` `abc` fails and leaves the previous value in place.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: undefined `wnw_config_*`.

- [ ] **Step 3: Implement `src/config.c`**

A table of `{key, kind}` driving a switch; `rules` is parsed with `jsonc_strip_comments` + `cJSON_Parse` and compiled with `regcomp(REG_EXTENDED | REG_NOSUB)`, storing `NULL` for an empty pattern. Every accepted value is `strdup`d and the previous one freed.

- [ ] **Step 4: Run the tests**

Run: `make test`
Expected: all config tests pass.

- [ ] **Step 5: Commit**

```bash
git add src/config.c src/config.h test/
git commit -m "feat: parse module config with posix ere window rules"
```

---

### Task 4: Shared state, snapshots, and lifetimes

**Files:**
- Create: `src/state.c`, `src/state.h`, `test/test_state.c`
- Modify: `test/suites.h`

**Interfaces:**
- Consumes: `jsonc_*`, `GHashTable` (glib, not GTK).
- Produces:
  - `typedef struct { char *id; char *workspace, *output, *app_id, *title, *scratchpad; int x, y, w, h; bool floating, pinned, urgent, minimized, tab_hidden, fullscreen, active; bool has_id; } WnwWindow;`
  - `typedef struct { char *id, *name, *output; int index; bool active, focused, urgent; } WnwWorkspace;`
  - `typedef struct { char *name; bool enabled; int x, y, width, height; } WnwOutput;` — `x`/`y`/`width`/`height` are `usable_area`.
  - `WnwState *wnw_state_new(void); void wnw_state_free(WnwState *s);`
  - `void wnw_state_replace_windows(WnwState *s, WnwWindow **items, size_t n);` — takes ownership of the array and its elements. Same shape for `wnw_state_replace_workspaces` and `wnw_state_replace_outputs`.
  - `const WnwWindow *wnw_state_find_window(const WnwState *s, const char *id);`
  - `const WnwWorkspace *wnw_state_active_workspace(const WnwState *s, const char *monitor);`
  - `const WnwOutput *wnw_state_output(const WnwState *s, const char *monitor);` — NULL when absent or `!enabled`.
  - `void wnw_state_on_update(WnwState *s, uint64_t key, void (*cb)(void *), void *user);` and `void wnw_state_remove_update(WnwState *s, uint64_t key);`
  - `size_t wnw_state_window_count(const WnwState *s);`
- Structs are allocated by the IPC layer (Task 5) and freed by state.

- [ ] **Step 1: Write the failing tests**

`test_replace_windows_is_wholesale`: three windows, then a snapshot of one; `wnw_state_window_count` is 1 and the dropped id finds nothing.
`test_empty_id_windows_do_not_collide`: two windows both with `id == ""` and different `app_id` → count 2, both findable, each assigned a synthetic unique key, and `has_id == false` on both.
`test_active_workspace_matches_output_and_active_flag`: two workspaces on `HDMI-A-1` (one `active`) plus one `active` on `DP-1`; lookup for `HDMI-A-1` returns the first, for `DP-2` returns NULL.
`test_output_lookup_requires_enabled`: a disabled entry returns NULL.
`test_callbacks_fire_after_the_swap_and_before_the_old_snapshot_dies`: the callback, invoked during a replace, still reads a `WnwWindow *` captured from the previous snapshot and finds it intact; after the replace returns, that pointer is not touched again.
`test_remove_update_stops_the_callback`.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: undefined `wnw_state_*`.

- [ ] **Step 3: Implement `src/state.c`**

Three `GHashTable`s with string keys. A replace builds the new table, keeps the old one in a local, fires the registered callbacks, then frees the old table and its entries — that order is the lifetime rule, so put it in a comment at the top of the function. Windows with `id == ""` are keyed `#1`, `#2`, ... with a per-state counter, and get `has_id = false`.

- [ ] **Step 4: Run the tests**

Run: `make test`
Expected: all state tests pass.

- [ ] **Step 5: Commit**

```bash
git add src/state.c src/state.h test/
git commit -m "feat: hold umbriel snapshots in a shared state with a swap lifetime rule"
```

---

### Task 5: Umbriel IPC — path, framing, decode, actions

**Files:**
- Create: `src/umbriel_ipc.c`, `src/umbriel_ipc.h`, `test/test_umbriel_ipc.c`, `test/fixtures.h`
- Modify: `test/suites.h`

**Interfaces:**
- Consumes: `jsonc_*`, `wnw_state_replace_*`, GIO (`gio/gio.h` is allowed here; it is not a `gtk/` header).
- Produces:
  - `char *wnw_ipc_socket_path(char **err)` — malloc'd; the error names both variables.
  - `typedef struct WnwIpc WnwIpc;`
  - `WnwIpc *wnw_ipc_open(const char *path, WnwState *state, char **err)` — dials non-blocking, writes the subscribe line, registers the `GSource` on `G_IO_IN | G_IO_HUP | G_IO_ERR`, and on hangup/error removes the watch and starts a fixed 1 s `g_timeout_add_seconds` redial that re-subscribes. It takes no snapshot callback: `wnw_state_replace_*` fires the state's own update callbacks (Task 4), and `module.c` registers `queue_update` there, so the IPC layer has nothing to notify.
  - `void wnw_ipc_close(WnwIpc *ipc);`
  - `bool wnw_ipc_action(WnwIpc *ipc, const char *action, const char *window_id, char **err)` — returns false without writing when `window_id` is an empty id.
  - Pure pieces exposed for tests: `size_t wnw_ipc_feed(WnwIpc *ipc, const char *buf, size_t len)` (framing + dispatch, returns bytes consumed), `bool wnw_ipc_handle_line(WnwIpc *ipc, const char *line, char **err)`, `char *wnw_ipc_encode_action(const char *action, const char *window_id)`, `WnwWindow **wnw_decode_windows(const cJSON *data, size_t *n)`, `WnwWorkspace **wnw_decode_workspaces(const cJSON *data, size_t *n)`, `WnwOutput **wnw_decode_outputs(const cJSON *data, size_t *n)`.
- `test/fixtures.h` holds trimmed real payloads as string constants: `FIXTURE_WINDOWS_ACTIVE_WORKSPACE` (the six live windows at `x` 12, 1262, 2511, 3761, 5393, 3761 on `HDMI-A-1:1`, one `active`), `FIXTURE_WORKSPACES` (three workspaces, `HDMI-A-1:1` active), `FIXTURE_OUTPUTS` (the live `HDMI-A-1` entry with `usable_area` 2560x1420 at `0, 20` and its `modes` array reduced to two entries), `FIXTURE_WINDOW_NO_ID` (one window with `"id":""`).

- [ ] **Step 1: Write the failing tests**

`test_socket_path_prefers_umbriel_socket` / `test_socket_path_falls_back_to_xdg_runtime_dir` (`/run/user/1000/umbriel-wayland-0.sock` with `WAYLAND_DISPLAY=wayland-0`) / `test_socket_path_error_names_both_variables` (assert the message contains both `UMBRIEL_SOCKET` and `XDG_RUNTIME_DIR`) — use `g_setenv`/`g_unsetenv` and restore after.
`test_feed_handles_partial_lines`: feed `{"event":"workspaces","data":[]` then `}\n`; the state changes exactly once, on the second call.
`test_feed_keeps_a_trailing_partial`: a trailing `{"ev` stays buffered and consumes nothing more.
`test_decode_windows_reads_only_the_documented_fields`: the six-window fixture yields six structs with the right `id`, `x`, `y`, `w`, `h`, `active`, and the fixture's `visible`/`pid`/`modes` keys are ignored without error.
`test_decode_outputs_reads_the_box`: `usable_area` lands in `x`/`y`/`width`/`height` and `modes` is not walked.
`test_handle_line_ignores_unknown_events_and_replies`: `{"event":"submap","data":null}`, `{"ok":null}`, and `{"err":"nope"}` all return true with no state change.
`test_action_line_wire_format`: `wnw_ipc_encode_action("window-focus", "d46b5649")` equals `{"cmd":"action","action":"window-focus","window":"d46b5649"}`; with a NULL `window_id` the `window` key is absent.
`test_action_refuses_an_empty_id`: `wnw_ipc_action(ipc, "window-focus", "", &err)` returns false and writes nothing.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: undefined `wnw_ipc_*`.

- [ ] **Step 3: Implement `src/umbriel_ipc.c`**

An internal `struct WnwIpc` holds the `GSocket`/`GSource`, a `GByteArray` input buffer, and the `WnwState *`. `handle_line` parses with `jsonc_strip_comments` + `cJSON_Parse`, dispatches on `event` being `windows` / `workspaces` / `outputs`, decodes, and hands the result to the matching `wnw_state_replace_*`; anything else is logged at trace and freed. `wnw_ipc_open` writes the subscribe line and never dials a second socket — record why in a comment citing `src/server/ipc.cpp:369-388` of Umbriel. The reconnect timer lives here, not in `module.c`.

- [ ] **Step 4: Run the tests**

Run: `make test`
Expected: all ipc tests pass.

- [ ] **Step 5: Commit**

```bash
git add src/umbriel_ipc.c src/umbriel_ipc.h test/
git commit -m "feat: subscribe to umbriel snapshots on one glib-watched socket"
```

---

### Task 6: Per-monitor selection and the anchor

**Files:**
- Create: `src/select.c`, `src/select.h`, `test/test_select.c`
- Modify: `test/suites.h`

**Interfaces:**
- Consumes: `wnw_state_active_workspace`, `wnw_state_output`, `WnwWindow`.
- Produces:
  - `typedef struct { WnwWindow **items; size_t n; } WnwWindowList;`
  - `typedef struct { WnwWindowList tiled, floating; int origin_x, origin_y; bool ok; } WnwSelection;` — pointers into state; never freed by the caller.
  - `bool wnw_select_monitor(WnwState *s, const char *monitor, WnwSelection *out);` — false with `ok == false` and one `LOGE` naming the requested monitor and the known output names.
  - `void wnw_selection_clear(WnwSelection *out);`
- The window set is `workspace == target`, `!minimized`, `!tab_hidden`, `scratchpad == ""`. Floating set is `floating || pinned`; tiled is the rest. `origin_x`/`origin_y` are the target output's `usable_area.x`/`.y`.

- [ ] **Step 1: Write the failing tests**

`test_live_strip_anchors_on_the_output_box`: feed `FIXTURE_OUTPUTS` + `FIXTURE_WINDOWS_ACTIVE_WORKSPACE` + `FIXTURE_WORKSPACES`; assert `origin_x == 0`, `origin_y == 20`, six tiled windows sorted by `x` then `y` (12, 1262, 2511, 3761, 3761, 5393), and that `x - origin_x` puts the 5393 column past a 2560-wide bar.
`test_scrolled_off_windows_are_not_the_anchor`: a synthetic fixture where the active window is at `x` 6000 and the strip's left end is at `x` 0 — origin stays 0.
`test_floating_and_pinned_split_out_of_the_tiled_set`.
`test_excludes_minimized_hidden_tabs_scratchpad_and_orphan_workspace`: one window of each kind, including `workspace: ""`, all absent from both lists.
`test_unknown_monitor_name_reports_known_names`: select for `DP-9` fails, and the captured log line names `DP-9` and `HDMI-A-1`.
`test_disabled_output_fails_the_selection`.
`test_empty_workspace_is_ok_with_empty_lists`.
`test_active_window_on_another_monitor_marks_nothing_here`: a window `active` on `DP-1`'s active workspace never appears in the selection for `HDMI-A-1`, and the `active` flag of the returned tiles is the window's own.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: undefined `wnw_select_monitor`.

- [ ] **Step 3: Implement `src/select.c`**

Resolve the workspace, then the output box, then filter and `qsort` by `x` then `y`. The error path builds its message from the `outputs` table so the names in the log are the ones the owner can paste into a config.

- [ ] **Step 4: Run the tests**

Run: `make test`
Expected: all select tests pass.

- [ ] **Step 5: Commit**

```bash
git add src/select.c src/select.h test/
git commit -m "feat: select per-monitor windows and anchor them on the output box"
```

---

### Task 7: Positional columns

**Files:**
- Create: `src/columns.c`, `src/columns.h`, `test/test_columns.c`
- Modify: `test/suites.h`

**Interfaces:**
- Consumes: `WnwWindowList`.
- Produces:
  - `typedef struct { WnwWindow **tiles; size_t n; } WnwColumn;`
  - `WnwColumn *wnw_columns_group(const WnwWindowList *tiled, size_t *out_n);` — columns left to right, tiles top to bottom; caller frees each `tiles` array and the outer array, never the windows.
  - `void wnw_columns_free(WnwColumn *cols, size_t n);`

Group key is `x`, except that a window with `fullscreen` true always starts a new column (it reports the output box, so its `x` collides with the leftmost column).

- [ ] **Step 1: Write the failing tests**

`test_equal_x_groups_one_column`: the live six-window fixture gives five columns, and the two windows sharing `x` 3761 land in one column ordered top to bottom, `[y 32, y 906]`.
`test_columns_ordered_left_to_right`.
`test_fullscreen_gets_its_own_column`: a fullscreen window at `x` 0 plus two tiled windows at `x` 0 form two columns, the fullscreen one alone.
`test_maximized_merges_by_x`: two non-fullscreen windows sharing `x` share a column.
`test_empty_and_null_input_yield_zero_columns`.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: undefined `wnw_columns_group`.

- [ ] **Step 3: Implement `src/columns.c`**

Walk the already-sorted list, starting a new column when `x` changes or when the current window is fullscreen.

- [ ] **Step 4: Run the tests**

Run: `make test`
Expected: all column tests pass.

- [ ] **Step 5: Commit**

```bash
git add src/columns.c src/columns.h test/
git commit -m "feat: group tiles into positional columns with a fullscreen exception"
```

---

### Task 8: Text mode

**Files:**
- Create: `src/text.c`, `src/text.h`, `test/test_text.c`
- Modify: `test/suites.h`

**Interfaces:**
- Consumes: `wnw_select_monitor`, `wnw_columns_group`, `WnwConfig::symbols`.
- Produces: `char *wnw_text_render(WnwState *s, const char *monitor, const WnwSymbols *sym);` — malloc'd; may be `""`.
- Rules: one symbol per column, `focused` when any window in it is `active`, wrapped in `<span foreground="#fb2c36">` ... `</span>` when any window in it is `urgent`; then, when there is at least one column and the floating set is non-empty, one space and one symbol per floating window in `x` order, `focused_floating` when `active`. `couldn't determine monitor` when `monitor` is empty, `couldn't determine workspace` when no active workspace matches. The urgent markup must match what `module/module.go` emits today — copy the two constants from `niri/niri_state.go` in the same commit and assert them.

- [ ] **Step 1: Write the failing tests**

`test_one_symbol_per_column_in_order` — five live columns give five symbols, the active window's column uses `focused`.
`test_urgent_span_wraps_only_the_urgent_column`.
`test_floating_symbols_are_separated_by_exactly_one_space`.
`test_no_floating_separator_without_any_column`.
`test_empty_symbol_when_the_workspace_has_no_windows`.
`test_unknown_monitor_returns_couldnt_determine_workspace` and `test_empty_monitor_returns_couldnt_determine_monitor`.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: undefined `wnw_text_render`.

- [ ] **Step 3: Implement `src/text.c`**

Select, group, then `GString` out the result, and free the column array with `wnw_columns_free` and the selection's two arrays with `wnw_selection_clear` before returning; the windows themselves belong to state.

- [ ] **Step 4: Run the tests**

Run: `make test`
Expected: all text tests pass.

- [ ] **Step 5: Commit**

```bash
git add src/text.c src/text.h test/
git commit -m "feat: render text mode from positional columns"
```

---

### Task 9: Module skeleton, CFFI exports, and the first loadable module

**Files:**
- Create: `src/module.c`, `src/module.h`, `src/cffi.c`, `test/fake_socket.py`
- Modify: `Makefile` (`src/module.c` and `src/cffi.c` are already in `GTK_SRC` from Task 1, so they reach `build/` but never `build/test_all`)

**Interfaces:**
- Consumes: `wnw_state_*`, `wnw_ipc_open`, `wnw_text_render`, `lib/waybar_cffi_module.h` (`wbcffi_init_info` with `get_root_widget` and `queue_update`), everything from Tasks 1-8.
- Produces:
  - `WnwModule *wnw_module_new(GtkContainer *root, const wbcffi_init_info *info, uint64_t id);`
  - `bool wnw_module_configure(WnwModule *m, const char *key, const char *value, char **err);`
  - `void wnw_module_realize(WnwModule *m);` — reads monitor identity and starts the socket-independent work.
  - `void wnw_module_update(WnwModule *m);`
  - `void wnw_module_attach_state(WnwModule *m, WnwState *s);` — registers an `on_update` callback keyed by the instance id that calls `info->queue_update(info->obj)`.
  - `void wnw_module_free(WnwModule *m);`
  - `src/cffi.c` produces `const size_t wbcffi_version = 2;` and the five exports, replacing `lib/waybar_cffi_module.c` and `main/main.go`.
- Registry, in `src/cffi.c`: one process-wide `WnwState *` and `WnwIpc *` created on the first `wbcffi_init` (today's `lib/state/state.go:22-40` shares one connection across bars), plus a `GHashTable` of `WnwModule *` keyed by instance id. Every module is attached with `wnw_module_attach_state`, which is what routes a snapshot to `queue_update`. `wbcffi_update` and `wbcffi_refresh` iterate instances; `wbcffi_refresh` logs the signal and does nothing else, as `module/module.go:687-689` does; `wbcffi_doaction` forwards. `wbcffi_init` order, matching `lib/waybar_cffi_module.go:43-108`: create the instance, register it, `wnw_module_new` (CSS and box), then apply every config entry, returning NULL and unregistering on any error.
- `monitor_identity()` is a file-static helper in `module.c`: the deprecated pair `gdk_screen_get_monitor_at_window` then `gdk_screen_get_monitor_plug_name`, ported from `lib/waybar_cffi_module.go:160-190`, plus a comment saying GTK3 3.24.52 has no `gdk_monitor_get_connector` and that width/height deliberately come from Umbriel instead.
- Root widget: `gtk_widget_set_name(root, "<id in hex>")`, style class `cffi-umbriel-windows`, and a `GtkCssProvider` at `STYLE_PROVIDER_PRIORITY_APPLICATION` loading the default stylesheet — the Go text from `module/module.go:88-110` with `.cffi-niri-windows` renamed to `.cffi-umbriel-windows` and no `border-radius`.
- `realize` is wired the way today's module does it: connect the root's `realize` signal, then a 100 ms `g_timeout_add` before reading monitor identity, so Waybar has settled.

- [ ] **Step 1: Implement the skeleton**

The container box (`GtkBox`, horizontal, spacing from config) is created in `wnw_module_new` and holds everything drawn later. `wnw_module_update` dispatches on `config.mode`: text mode renders with `wnw_text_render` into a single `GtkLabel` (destroyed when the string is empty, created lazily otherwise, exactly as `module/module.go:208-240`), graphical mode is a stub that logs until Task 10.

- [ ] **Step 2: Write `src/cffi.c`**

No logic of its own beyond the registry, the shared socket, and the iteration.

- [ ] **Step 3: Build both shared objects and check the exported surface**

Run: `make waybar-umbriel-windows.so waybar-umbriel-windows-debug.so && nm -D --defined-only waybar-umbriel-windows.so | grep -i wbcffi && ldd waybar-umbriel-windows.so`
Expected: both build warning-free under `-Werror`; `nm` lists exactly `wbcffi_version`, `wbcffi_init`, `wbcffi_deinit`, `wbcffi_update`, `wbcffi_refresh`, `wbcffi_doaction`; `ldd` shows system GTK3, GIO, glib, libc and no `libcjson` (cJSON is vendored and compiled in).

- [ ] **Step 4: Check the layering and single-thread rules**

Run: `make test && grep -rl 'include <gtk/' src/ | grep -vE 'src/(module|cffi)\.(c|h)' && grep -rn "g_thread\|GThread\|pthread_create\|g_async_queue\|g_main_context_invoke" src/`
Expected: tests green, both greps print nothing. The only cross-context hop in the module is Waybar's own `queue_update`, called from a main-context callback already.

- [ ] **Step 5: Live text-mode check**

Ask the owner first — this restarts their bar. `RUNT_DANGEROUSLY_BYPASS_SCRIPT_HASH=1 runt build`, point a `cffi/umbriel-windows` block at the debug object with `"mode": "text"`, restart waybar.
Expected: one symbol per column, the focused symbol tracking `umbriel msg window-focus`, and the column count agreeing with `umbriel windows --json`.

- [ ] **Step 6: Reconnect check without touching the compositor (Review Focus 5)**

`test/fake_socket.py` listens on a unix socket, accepts, replies to the subscribe line with one valid `workspaces` snapshot, waits 2 s, and closes; it then re-accepts and logs the second subscribe line. Start it on `/tmp/umbriel-fake.sock`, start `waybar -c` a throwaway config that uses the module, with `UMBRIEL_SOCKET=/tmp/umbriel-fake.sock` in its environment, and watch the debug log.
Expected: after the fake server closes, the module logs the drop, retries about once a second, and redraws when the server re-accepts and re-subscribes. Never kill the real umbriel process for this — that takes the owner's whole session down with it.

- [ ] **Step 7: Commit**

```bash
git add src/module.c src/module.h src/cffi.c test/fake_socket.py Makefile
git commit -m "feat: export the waybar cffi surface and render text mode in C"
```

---

### Task 10: Graphical drawing, sizing, and rules

**Files:**
- Create: `src/geometry.c`, `src/geometry.h`, `test/test_sizing.c`
- Modify: `src/module.c`, `src/module.h`, `Makefile` (`src/geometry.c` is already in `GTK_FREE_SRC` from Task 1)

**Interfaces:**
- Consumes: `wnw_select_monitor`, `wnw_columns_group`, `WnwConfig`, `WnwState`.
- Produces: `wnw_module_update` graphical branch; static helpers `draw_columns`, `draw_floating`, `apply_window_rules` in `module.c`; and in `src/geometry.c`, `void wnw_geometry_tile(const WnwWindow *win, const WnwConfig *cfg, double scale, int bar_w, int bar_h, int origin_x, int origin_y, int *x, int *y, int *w, int *h)` plus `int wnw_geometry_column_width(const WnwColumn *col, double scale)`.
- Geometry: `scale = allocated_bar_height / screen_height` where `screen_height` is the selected output's `usable_area.height`; bar width `round(screen_width * scale)`; tile position `(x - origin_x) * scale`, `(y - origin_y) * scale`; width/height from `w`/`h` scaled, floored at `minimum-size`, clamped to the bar box; a column takes the first tile's scaled width; `spacing` between tiles in a column and `column-borders`/`floating-borders` as user allowances. Port `calculateWindowSizes` (`module/module.go:598-630`) including the `SCREEN_HEIGHT_SCALE` `0.90` divisor, the "bar too small, dropping window from display" warning and the `minimum-size > bar height` clamp.
- Widgets: `GtkEventBox` per tile with style class `tile` (`urgent` toggled per snapshot) inside a `GtkBox` with class `column`; floating tiles under a box with class `floating`, reused by window id across snapshots as today; tooltips from `title`/`app_id`; the `rules` match applying `class` and `icon` with `continue`, and an icon label drawn when the rule has one or `icon-minimum-size` is met (`module/module.go:480-520`).

- [ ] **Step 1: Port the sizing arithmetic first, as `src/geometry.c`**

`wnw_geometry_tile` is the only new pure logic in this task, and it lives in a GTK-free file so `build/test_all` can reach it. `test/test_sizing.c` covers: a window fully inside the bar; one scrolled past the right edge (still drawn, clipped by the bar box); a window above the origin (position clamped to 0, never negative); `minimum-size` flooring a tiny window; a column of eight windows in a 20 px bar dropping tiles with the warning rather than dividing by zero; and `wnw_geometry_column_width` returning the first tile's scaled width.

- [ ] **Step 2: Run the sizing tests**

Run: `make test`
Expected: all sizing tests pass before any widget exists.

- [ ] **Step 3: Implement the drawing in `module.c`**

Rebuild the column children per snapshot (destroy non-floating children of the bar box, as `module/module.go:245-250` does), reuse floating event boxes by window id, size everything through `wnw_geometry_tile` and `wnw_geometry_column_width` rather than recomputing arithmetic inline, free the per-update `WnwColumn` and `WnwSelection` arrays with `wnw_columns_free` and `wnw_selection_clear`, and apply rules classes and icons.

- [ ] **Step 4: Build and check the layering rule**

Run: `make test && grep -rl 'include <gtk/' src/ | grep -vE 'src/(module|cffi)\.(c|h)'`
Expected: green tests, empty grep.

- [ ] **Step 5: Manual graphical check on the live session**

`RUNT_DANGEROUSLY_BYPASS_SCRIPT_HASH=1 runt build`, restart waybar with the owner's consent.
Expected on the owner's real workspace: five columns matching `umbriel windows --json`; scrolling the strip right moves the drawn columns left and brings previously off-bar columns into view; a fullscreen window occupies a column of its own; a rule with `"icon"` shows the icon and `"class"` shows up in `gtk-inspector` or a user CSS override.

- [ ] **Step 6: Commit**

```bash
git add src/geometry.c src/geometry.h src/module.c src/module.h test/test_sizing.c
git commit -m "feat: draw scaled tile columns and floating tiles in C"
```

---

### Task 11: Clicks, actions, and floating layout options

**Files:**
- Modify: `src/module.c`, `src/module.h`

**Interfaces:**
- Consumes: `wnw_ipc_action`, `WnwConfig::on_tile_click` / `on_tile_middle_click` / `on_tile_right_click`.
- Produces: button-press handler on every tile's event box; `show-floating` (`always`/`auto`/`never`) and `floating-position` (`left`/`right`) honored; `on-tile-*` empty string disabling a binding.

- [ ] **Step 1: Wire the handler**

Map GDK button numbers 1/2/3 to the three config keys; skip the action entirely when the tile's window has `has_id == false`, logging once per click at debug level.

- [ ] **Step 2: Build**

Run: `make test && make objects`
Expected: green, no warnings.

- [ ] **Step 3: Manual action check**

Restart waybar with consent, then on the live session: left-click a tile and confirm the window activates and `umbriel windows --json` shows exactly one `"active": true`; middle-click a tile and confirm the window closes; set `on-tile-right-click` to `"window-close"` in the config and confirm it closes too; set it back to `""` and confirm the click is inert; click a tile whose window reported `"id":""` and confirm the debug log names the skipped action.

- [ ] **Step 4: Manual floating-option check**

`show-floating: never` hides floating tiles, `always` shows them even when none are on screen, `floating-position: left` puts them before the columns.

- [ ] **Step 5: Commit**

```bash
git add src/module.c src/module.h
git commit -m "feat: send umbriel actions from tile clicks"
```

---

### Task 12: Delete the Go tree, finish the renames, document the break

**Files:**
- Delete: `niri/`, `module/`, `lib/state/`, `main/`, `log/`, `jsonc/`, `go.mod`, `go.sum`, `lib/waybar_cffi_module.c`
- Modify: `Makefile`, `Runtfile`, `.goreleaser.yaml`, `.gitignore`, `README.md`, `example/config.jsonc`

**Interfaces:**
- Consumes: nothing.
- Produces: a repository with no Go in it, and `make waybar` running the dev loop off the tracked `example/` files.

- [ ] **Step 1: Delete the Go tree and retarget the dev loop**

Drop the Go targets from `Makefile`; the C `.so` targets from Task 1 are the only build. `make waybar` runs `waybar -c example/config.jsonc -s example/style.css`. `Runtfile`'s `build()` echoes and copies the umbriel name. `.goreleaser.yaml` build name and IDs change to umbriel. `.gitignore` becomes `waybar-umbriel-windows*` plus `build/`, and the two `/test/...` lines from Task 1 go with it now that `make waybar` reads `example/`.

- [ ] **Step 2: Verify nothing Go is left**

Run: `grep -rn "niri\|NIRI\|golang\|go build" --include='*' --exclude-dir=.git --exclude-dir=build --exclude-dir=docs . | grep -v README`
Expected: no hits outside `docs/` (the spec and this plan keep the word niri on purpose).

- [ ] **Step 3: Rewrite the README**

Title, badge text, install paths, the `cffi/umbriel-windows` module name, `.cffi-umbriel-windows` selectors, `UMBRIEL_SOCKET` and the `$XDG_RUNTIME_DIR` fallback, `on-tile-click: "window-focus"` / `on-tile-middle-click: "window-close"`, the link to Umbriel's action list, and two breaking-change notes: rule regexes are now POSIX ERE (`foo\d+` becomes `foo[[:digit:]]+`), and tile sizes come out about 1.4% larger because the screen height is Umbriel's `usable_area` rather than GDK's workarea. Add the `border-radius` line: it is a user CSS knob on `.tile`, not a module default.

- [ ] **Step 4: Full verification**

Run: `make clean && make test && make waybar-umbriel-windows.so waybar-umbriel-windows-debug.so`
Expected: tests green headless, both objects built, `ls -la *.so` showing roughly 100 KB per object rather than 7.9 MB.

- [ ] **Step 5: Manual acceptance sweep on the live session**

With consent, run the new object for a normal working session and check: text and graphical modes; scrolling, dwindle, master and stacking workspaces (`umbriel msg workspace-set-layout ...`); two windows on a scrolled strip; a pinned window; a hidden tab group; `umbriel msg window-close`; and, at the owner's discretion, a real umbriel restart.

- [ ] **Step 6: Commit**

```bash
git add -u
git add src test example
git commit -m "feat!: replace the niri Go backend with the umbriel C module"
```

---

## Left as the spec's builder choices

Deliberately open, and safe to decide in the moment: log wording, whether the debug build prints snapshot sizes, and whether `make test` runs each suite as its own binary. This plan collapses two of the spec's open items on purpose — `GHashTable` for the id maps and one test binary with suites — because neither is hot and neither is worth a decision per task.

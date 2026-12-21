# `hide-when-all-visible` Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a config option that takes the minimap off the bar when every window it would draw already lies wholly inside the output, so the strip appears only when there is something to scroll to.

**Architecture:** One new boolean in the existing visibility gate. The fact it needs — "is any of this bar's windows outside the output" — is computed in `src/select.c`, where the output box and the drawable window lists already meet, and handed to `wnw_visibility_check` as a fourth argument beside the window count it already takes. The gate stays a pure function of config plus facts, and stays GTK-free so `make test` reaches it.

**Tech Stack:** Strict ISO C17, GLib (`GPtrArray`, `g_strdup`), cJSON, Unity for tests, GTK 3 in the module objects only.

**Spec:** `docs/superpowers/specs/2026-11-20-offscreen-visibility-design.md` — read it first; it carries the live-session measurements and the reasons behind every value below.

## Global Constraints

- Strict ISO C17: `-std=c17 -D_DEFAULT_SOURCE -Wall -Wextra -Wpedantic -Werror -fPIC` must stay clean, with no GNU extensions (`typeof`, statement expressions, VLAs). `.cursor/rules/c17.mdc` is the rule set; read it before writing C.
- `bool`/`true`/`false` from `<stdbool.h>`, fixed-width ints or `size_t` for counts, designated initializers, `{ 0 }` at declaration.
- Every comment explains *why*, in the file's existing voice, and names the failure it prevents. Match the density of the file being edited; this repo comments decisions, not lines.
- `make test` and `make test-asan` must pass at the end of every task. The ASan build is the one that catches the real mistakes here (UBSan on integer overflow in the box arithmetic).
- Format with `runt format` before each commit; `vendor/` is not ours and must not change.
- The test binary links gio only — no new file may include a GTK header, and `src/select.c`, `src/visibility.c`, `src/config.c` must stay that way.
- Option names are kebab-case in JSON and snake_case in the struct, matching the keys already in `KEYS[]`.

## Review Focus

These are the cases the spec implies that no single task's happy path covers. Each line has a test in the task named.

1. **A window whose content box overshoots its tile vertically by a few pixels.** The owner's output leaves 8 px of headroom above a full-height tile and 12 below, so a strict `>` comparison against `usable_area` is what keeps a flush window reading as inside; `>=` would pin the strip on permanently. (Task 2)
2. **A fullscreen window**, which reports the whole output box and therefore exceeds `usable_area` by the bar's height. The agreed answer is that it keeps the strip up. Pin that so a later change cannot quietly flip it. (Task 2)
3. **An empty selection, and a selection whose output area is not positive.** Both must answer "nothing is off screen", or a workspace with no windows would be judged by a box that does not exist. (Task 2)
4. **An empty workspace in text mode with the option on.** It must keep drawing its `"empty"` symbol — the README promises that for every visibility option — so the rule needs the window count, not just the geometry. (Task 3)
5. **A floating window hanging off an edge with no tiled window near it.** `extent_w` is anchored on the leftmost *tiled* window and would miss this; the new function must not. (Task 2)
6. **A stale `"hide-single-window"` in someone's config after Task 5.** It must be skipped or accepted, never refused, so the bar still loads — inside `options` it is skipped, and at the module's top level it is refused, which is why Task 5 retires the name instead of deleting it. (Task 5)

---

### Task 1: The config key

**Files:**
- Modify: `src/config.h` (the `bool hide_single_window;` member, around line 57)
- Modify: `src/config.c` (`KEYS[]` around line 511, and the defaults comment around line 35)
- Test: `test/test_config.c`

**Interfaces:**
- Consumes: nothing.
- Produces: `bool WnwConfig.hide_when_all_visible`, default `false`, set by `wnw_config_apply(&c, "hide-when-all-visible", "true"|"false", NULL)`. Task 3 reads the field.

- [ ] **Step 1: Write the failing tests** in `test/test_config.c`, following the three `hide_single_window` tests directly above, and register them in `test_config_suite()`.

```c
static void test_hide_when_all_visible_defaults_off(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_FALSE(c.hide_when_all_visible);
    wnw_config_free(&c);
}

static void test_hide_when_all_visible_accepts_true_and_false(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    apply_ok(&c, "hide-when-all-visible", "true");
    TEST_ASSERT_TRUE(c.hide_when_all_visible);
    apply_ok(&c, "hide-when-all-visible", "false");
    TEST_ASSERT_FALSE(c.hide_when_all_visible);
    wnw_config_free(&c);
}

static void test_hide_when_all_visible_refuses_other_words(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    apply_err(&c, "hide-when-all-visible", "yes",
              "invalid hide-when-all-visible value yes (expected true or false)");
    wnw_config_free(&c);
}
```

- [ ] **Step 2: Run them and confirm they fail to compile** on the missing member.

Run: `make test 2>&1 | tail -20`
Expected: compile error naming `hide_when_all_visible`.

- [ ] **Step 3: Add the member and the key.** In `src/config.h`, put `bool hide_when_all_visible;` immediately after `hide_single_window`, with a comment in that field's style: what it hides, that "all visible" means every window the bar would draw lies wholly inside the output, and that the fact comes from `src/select.c` rather than from the config. In `src/config.c`, add `BOOL_KEY("hide-when-all-visible", hide_when_all_visible),` next to the existing `BOOL_KEY`. Extend the defaults comment that says `hide_single_window is not set here` to cover both bools.

- [ ] **Step 4: Run the tests** — `make test` and `make test-asan`.
Expected: all suites pass, no sanitizer output.

- [ ] **Step 5: Commit**

```bash
runt format && git add src/config.h src/config.c test/test_config.c
git commit -m "feat: the hide-when-all-visible config key"
```

---

### Task 2: The off-screen fact

**Files:**
- Modify: `src/select.h` (`WnwSelection`, and a declaration beside `wnw_selection_window_count`)
- Modify: `src/select.c` (`wnw_select_monitor`, and a new function)
- Test: `test/test_select.c`

**Interfaces:**
- Consumes: nothing new.
- Produces: `int WnwSelection.area_x, area_y` (the output's `usable_area` origin, in the same global layout coordinates window `x`/`y` arrive in); `bool wnw_selection_has_offscreen_window(const WnwSelection *sel)`. Tasks 3 and 4 use the function.

- [ ] **Step 1: Write the failing tests** in `test/test_select.c`, registered in `test_select_suite()`. They feed state through the real decoder with `wnw_test_feed`/`wnw_test_windows` like every other test in the file, and `FIXTURE_OUTPUTS` gives `usable_area` `(0,20 2560x1420)`, so the right edge is 2560 and the bottom is 1440.

```c
/* The real live capture: three windows, every one of them inside the output, so the
   answer is false and the option would take the strip off the bar. */
static void test_offscreen_is_false_when_the_live_capture_fits(void)
{
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_feed(ipc, FIXTURE_OUTPUTS);
    wnw_test_feed(ipc, FIXTURE_WORKSPACES);
    wnw_test_feed(ipc, FIXTURE_WINDOWS_ACTIVE_WORKSPACE);

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_FALSE(wnw_selection_has_offscreen_window(&sel));
    /* The same snapshot the anchor test reads: usable_area 0,20 2560x1420. */
    TEST_ASSERT_EQUAL_INT(0, sel.area_x);
    TEST_ASSERT_EQUAL_INT(20, sel.area_y);

    wnw_selection_clear(&sel);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* One pixel past each edge is off screen. The bottom case decides the comparison: a
   full-height tile in the owner's session ends 12 px inside the usable area, so a flush
   window must still read as inside, and >= would pin the strip on. */
static void test_offscreen_is_true_one_pixel_past_each_edge(void)
{
    /* One window per feed, workspace "HDMI-A-1:1", each asserted true on its own:
       {"x":2561,"y":100,"w":100,"h":100}  right
       {"x":-1,"y":100,"w":100,"h":100}    left
       {"x":100,"y":1441,"w":100,"h":10}   bottom
       {"x":100,"y":19,"w":100,"h":10}     top
       Loop over the four so the fixture line is written once. */
}

/* Exactly on the edge is inside: the strict comparison is the whole point. */
static void test_offscreen_is_false_exactly_on_the_edge(void)
{
    /* {"x":2460,"y":1340,"w":100,"h":100} -> right edge 2560, bottom edge 1440, both
       equal to the area's. Assert false. */
}

/* A floating window at the far left, with the tiled set nowhere near it, still counts.
   extent_w is anchored on the leftmost tiled window and cannot see this one, which is
   why this function does not use it. */
static void test_offscreen_sees_a_floating_window_past_the_left_edge(void)
{
    /* tiled {"x":300,"y":100,"w":600,"h":600} and
       floating {"x":-50,"y":100,"w":400,"h":400,"floating":true}.
       Assert true, and assert sel.origin_x == 300 so the drawing anchor did not move. */
}

/* A fullscreen window reports the whole output box (umbriel
   src/workspace/workspace.cpp:1749-1774), which is taller than usable_area by the bar's
   height, so it reads as off screen and the strip stays up. Agreed in the spec; pinned
   here so a later change cannot flip it by accident. */
static void test_offscreen_counts_a_fullscreen_window_as_outside(void)
{
    /* {"x":0,"y":0,"w":2560,"h":1440,"fullscreen":true}. Assert true. */
}

/* Nothing to draw, nothing off screen: a workspace with no windows must not answer true,
   and neither must a box the compositor never sized. */
static void test_offscreen_is_false_for_an_empty_or_unsized_selection(void)
{
    /* Three asserts, in this order:
       1. the active workspace with no windows at all: select succeeds, both list counts
          are 0, has_offscreen_window is false;
       2. the same after wnw_selection_clear, and for a NULL selection: false;
       3. an output whose usable_area is {"x":0,"y":0,"width":0,"height":0} with one
          window inside it: false, because a zero box must not read as "off screen". */
}
```

- [ ] **Step 2: Run them and confirm they fail** — `make test 2>&1 | tail -20`.
Expected: link error on `wnw_selection_has_offscreen_window`.

- [ ] **Step 3: Add `int area_x, area_y;` to `WnwSelection`** beside `area_w`/`area_h`, documented as the `usable_area` origin in the same coordinates window `x`/`y` arrive in, and as *not* the drawing anchor (`origin_x`/`origin_y` stay what they are, and `origin_y` happens to equal `area_y` today). Set both in `wnw_select_monitor` where `area_w`/`area_h` are set, and to 0 in `wnw_selection_clear`.

- [ ] **Step 4: Implement `bool wnw_selection_has_offscreen_window(const WnwSelection *sel)` in `src/select.c`**, placed beside `wnw_selection_window_count` and declared in `src/select.h` with a header comment in that file's voice. It walks `sel->tiled` then `sel->floating` and returns true for the first window failing all four of `x >= area_x`, `x + w <= area_x + area_w`, `y >= area_y`, `y + h <= area_y + area_h` — strict on the near edges, strict on the far ones, so exactly-on-the-edge is inside. False for `sel == NULL`, for an empty selection, and when `area_w <= 0 || area_h <= 0`, since a bogus box must not read as "off screen". The header comment carries the two decisions the code cannot show: that the four comparisons are the same question as the bounding box's four edges, so both scrolling directions are covered by one walk, and that `extent_w` is deliberately not reused because it is anchored on the leftmost tiled window and is horizontal only.

- [ ] **Step 5: Run `make test` and `make test-asan`.**
Expected: all pass. If UBSan names signed overflow in the `x + w` arithmetic, the fixture numbers are wrong, not the comparison — real boxes are well inside `INT_MAX`.

- [ ] **Step 6: Commit**

```bash
runt format && git add src/select.h src/select.c test/test_select.c
git commit -m "feat: whether any of a bar's windows lie outside its output"
```

---

### Task 3: The gate, the wiring, the docs

**Files:**
- Modify: `src/visibility.h`, `src/visibility.c`
- Modify: `src/module.c` (`wnw_module_update`, around lines 1043-1062)
- Modify: `README.md` (the options block, and the "When the module draws nothing" list)
- Test: `test/test_visibility.c`

**Interfaces:**
- Consumes: `WnwConfig.hide_when_all_visible` (Task 1), `wnw_selection_has_offscreen_window(&sel)` (Task 2).
- Produces: `WnwDraw wnw_visibility_check(const WnwConfig *c, const char *layout, size_t n_windows, bool any_offscreen)` and the new enumerator `WNW_DRAW_ALL_VISIBLE`, last in the enum. This is the module's only visibility decision.

- [ ] **Step 1: Write the failing tests** in `test/test_visibility.c`, registered in `test_visibility_suite()`.

```c
/* Off by default: a workspace that fits the output still draws. */
static void test_check_all_visible_draws_unless_asked(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 4, false));
    wnw_config_free(&c);
}

/* On, and every window fits: the strip has nothing to say, so it goes off the bar. */
static void test_check_all_visible_hides_when_asked(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_ALL_VISIBLE, wnw_visibility_check(&c, "scrolling", 4, false));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 4, true));
    wnw_config_free(&c);
}

/* It holds in text mode too, the way hide-single-window does: an operator who asked for
   the strip to go when nothing is off screen does not mean "except in text mode". */
static void test_check_all_visible_applies_in_text_mode(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "mode", "text", NULL);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_ALL_VISIBLE, wnw_visibility_check(&c, "scrolling", 3, false));
    wnw_config_free(&c);
}

/* The guard is the window count, not just the geometry: an empty workspace has nothing
   off screen, and taking text mode's "empty" symbol away would break what the README
   promises for every visibility option. This test must survive Task 5. */
static void test_check_all_visible_keeps_the_empty_symbol(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "mode", "text", NULL);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 0, false));
    wnw_config_free(&c);
}

/* The more specific reasons keep the log line, because each explains more than "the
   workspace fits". */
static void test_check_all_visible_loses_both_ties(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "hide-when-all-visible", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "dwindle", 4, false));
    wnw_config_apply(&c, "hide-single-window", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_ONE_OR_NONE, wnw_visibility_check(&c, "scrolling", 1, false));
    wnw_config_free(&c);
}
```

- [ ] **Step 2: Update every existing call in `test/test_visibility.c` to pass `true`** as the new fourth argument, with one comment at the first of them: `true` means "something is off screen", which is the value that leaves all of those tests asserting what they asserted before.

- [ ] **Step 3: Run them and confirm they fail** — `make test 2>&1 | tail -20`.
Expected: compile error on the argument count and on `WNW_DRAW_ALL_VISIBLE`.

- [ ] **Step 4: Add `WNW_DRAW_ALL_VISIBLE` last in `WnwDraw`** with a comment in the enum's style, and the fourth parameter to `wnw_visibility_check`, documented in the header as "whether any window this bar would draw lies outside the output, from `wnw_selection_has_offscreen_window`". Return it when `c->hide_when_all_visible && n_windows > 0 && !any_offscreen`, as the last check in the function, after the layout, zero-window and `hide-single-window` rules. Two comments here: why it is last (the three existing reasons are each more specific than "everything fits", so the operator gets the log line that explains the most), and why the count is in the condition at all (an empty workspace has nothing off screen, and hiding it would take text mode's `"empty"` symbol away, which the README promises against for every other visibility option).

- [ ] **Step 5: Wire it in `src/module.c`.** Compute the fact once beside the count it already passes, and extend the `if (why != WNW_DRAW)` reason chain — which today ends in a bare `else` standing for `WNW_DRAW_ONE_OR_NONE` — with an explicit `else if (why == WNW_DRAW_ALL_VISIBLE)` before it, so each reason keeps its own sentence.

```c
WnwDraw why = wnw_visibility_check(&m->config, ws != NULL ? ws->layout : NULL,
                                   wnw_selection_window_count(&sel),
                                   wnw_selection_has_offscreen_window(&sel));
```

In the existing `if (why != WNW_DRAW)` chain, add a case logging `id=%" PRIx64 ": not drawing (every window fits on the output, and hide-when-all-visible is on)"` at `LOGD`, once per change of reason like the others.

- [ ] **Step 6: Document it in `README.md`.** In the "when the module draws at all (both modes)" block, after `hide-single-window`:

```jsonc
// hide the module when every window it would draw already fits inside the output: with
// nothing scrolled off to scroll to, the strip only repeats the screen (default: false)
// an empty workspace keeps drawing text mode's "empty" symbol, whatever this is set to
"hide-when-all-visible": false,
```

And a fifth bullet in "When the module draws nothing", naming the one case it can over-report: a fullscreen window reports the whole output box, so a workspace holding one keeps the strip up.

- [ ] **Step 7: Run `make test` and `make test-asan`.**
Expected: all pass.

- [ ] **Step 8: Commit**

```bash
runt format && git add src/visibility.h src/visibility.c src/module.c test/test_visibility.c README.md
git commit -m "feat: hide the minimap when everything on the output already fits"
```

---

### Task 4: Live check on the owner's session

Owner-driven. Nothing is committed here; this task is the gate on Task 5. The spec records what the same rule predicted from the socket on 2026-11-20 — workspaces 2 and 3 draw (windows 320 to 1518 px past an edge), workspace 4 hides, 1 and 5 are empty — so the bar must agree with that, workspace by workspace.

**Files:** none.

**Interfaces:**
- Consumes: the whole feature.
- Produces: the owner's go-ahead for Task 5, or the defect that sends Task 2 or 3 back.

- [ ] **Step 1: Build the debug object and install it under the name the config loads.**

Run: `make waybar-umbriel-windows-debug.so && cp waybar-umbriel-windows-debug.so ~/.config/waybar/waybar-umbriel-windows.so`

- [ ] **Step 2: Set the option, and take the other one off.** In `~/.config/waybar/config.jsonc`, add `"hide-when-all-visible": true` to the module's `options` and comment out the existing `"hide-single-window": true` — with it on, the one-window workspace is already hidden by that rule and the new one looks like it is doing nothing. Restart Waybar.

- [ ] **Step 3: Walk the workspaces and read the bar.** Scroll a workspace until a column hangs off either edge: strip present. Scroll so the whole strip fits: strip gone. Then the case the live session was missing on 2026-11-20, and the one the option exists for: a workspace with three or four windows that all fit, which must show nothing.

- [ ] **Step 4: Read the log.** Run Waybar from a terminal and grep for `not drawing`.
Expected: `not drawing (every window fits on the output, and hide-when-all-visible is on)`, once per change of reason rather than once per workspace event.

- [ ] **Step 5: Watch for the two known failure modes.** A strip that will not go away on a workspace where everything is visible means the vertical slack bit — a window whose content box overshoots its tile by more than the 12 px below — and the fix is a few pixels of tolerance in `wnw_selection_has_offscreen_window`, which is a config-free change to one function. A strip that vanishes while a column is still off the edge is a coordinate bug, and the first thing to check is that the comparison uses `area_x`/`area_y` and not the drawing anchor.

- [ ] **Step 6: Ask the owner to confirm**, and stop here until they do.

---

### Task 5: Remove `hide-single-window`

Only after the owner confirms Task 4. Deleting the option is a behaviour change in its own right: a workspace holding one window that is itself scrolled partly off now keeps drawing, because there is something to scroll to — and so does a workspace holding one fullscreen window, whose reported box exceeds the usable area by the bar's height. `hide-single-window` is what hides both of those today, so look at both during Task 4, before the deletion, not after.

**Files:**
- Modify: `src/config.h`, `src/config.c`
- Modify: `src/visibility.h`, `src/visibility.c`
- Modify: `src/module.c`
- Modify: `README.md`
- Test: `test/test_config.c`, `test/test_visibility.c`

**Interfaces:**
- Consumes: `WNW_DRAW_ALL_VISIBLE` and `hide_when_all_visible` must already exist, so the "everything fits" case is still covered when the older rule goes.
- Produces: `WnwDraw wnw_visibility_check(const WnwConfig *c, const char *layout, size_t n_windows, bool any_offscreen)` unchanged in signature; `WnwDraw` without `WNW_DRAW_ONE_OR_NONE`; no `hide-single-window` key.

- [ ] **Step 1: Pin the stale-config consequence first.** `test_unknown_and_ignored_top_level_keys` in `test/test_config.c:483` already proves that an unrecognized member inside the `options` object is skipped and the rest of the object still applies (`{"mode":"text","bogus":1,"spacing":9}`). Add one line to it so the proof names the key this task removes, and confirm it passes before deleting anything:

```c
    /* A config that still names hide-single-window after this build removed it keeps
       loading, and simply stops having that effect. */
    apply_ok(&c, "options", "{\"hide-single-window\":true,\"spacing\":11}");
    TEST_ASSERT_EQUAL_INT(11, c.spacing);
```

Expect it to pass both before and after Step 2 — before, because the key is still known; after, because an unknown member is nothing to do. That is the point: the deletion must not turn into a refusal that stops a bar loading.

- [ ] **Step 2: Delete the option.** `BOOL_KEY("hide-single-window", ...)` and `WnwConfig.hide_single_window`; the `n_windows <= 1` branch in `wnw_visibility_check` and `WNW_DRAW_ONE_OR_NONE` from the enum; the log branch that named it in `src/module.c`; the three `hide_single_window` tests in `test/test_config.c`; every `test_check_*` in `test/test_visibility.c` that set the key — `test_check_one_window_draws_unless_asked` and `test_check_hide_single_window_is_one_or_none` go, `test_check_all_visible_loses_both_ties` loses its `hide-single-window` apply line and its `WNW_DRAW_ONE_OR_NONE` assertion while keeping the layout one, and the rest lose their `wnw_config_apply` line. `test_check_all_visible_keeps_the_empty_symbol` and `test_check_no_windows_still_draws_in_text_mode` must pass untouched: they are what proves the "empty" symbol survived the deletion.

In `src/module.c` the reason chain ends in a bare `else` that stands for the reason being deleted, so make it an explicit `else if (why == WNW_DRAW_ALL_VISIBLE)` with that reason's message, and keep the `LOGD` once-per-change-of-reason behaviour. A bare `else` left behind would print the deleted sentence for a workspace that is hidden for a different reason.

- [ ] **Step 3: Update the README.** Drop the key from the options block and its bullet from "When the module draws nothing", and add the four-ways list back as three. Say plainly in the bullet's place what replaced it, for whoever's config still has the line: `hide-when-all-visible` hides a lone window that fills the output, and keeps drawing one that is scrolled partly off.

- [ ] **Step 4: Run the full gate** — `make test`, `make test-asan`, `runt format`, `git diff --stat` to confirm nothing outside the listed files moved.

- [ ] **Step 5: Commit**

```bash
git add src test README.md
git commit -m "feat!: drop hide-single-window; hide-when-all-visible covers it"
```

- [ ] **Step 6: Tell the owner to drop the line from `~/.config/waybar/config.jsonc`.** It lives outside the repo, and while it is harmless it does nothing, which is worse than saying so.

**What Task 5 did, where it differed from the above.** The key is retired rather than deleted:
`src/cffi.c:136-154` does not load the module at all when one config entry is refused, and
`wnw_config_apply` looks a single-key entry up by name whatever its placement, so a config that
spelled `"hide-single-window"` at the module's top level — not inside `options` — is accepted
today and would have lost the minimap entirely after a clean delete. The name therefore stays in
`KEYS[]` as a `KIND_RETIRED` entry that is accepted, logs `config: hide-single-window is retired:
replaced by hide-when-all-visible` at debug level, and writes no field, which is what makes this
plan's stale-config promise true on every path instead of one. Two tests pin it:
`test_hide_single_window_is_retired_and_does_nothing` (the effect — a lone window with something
off screen still draws, which is the assertion that fails while the old rule is live), and the
`{"hide-single-window":true,"spacing":11}` object in `test_unknown_and_ignored_top_level_keys`.
`test_check_layout_wins_the_tie` also went, unlisted above: its tie was layout against the window
count, and with the count rule gone `test_check_all_visible_loses_the_layout_tie` covers what
remains. The README's list is four ways, not three, because the layouts, no-windows and text
rules are three bullets of their own.

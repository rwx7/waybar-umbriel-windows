# Minimap visibility gate Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add `hide-single-window` and `layouts` config options that take the minimap off screen when the active workspace has exactly one window, or is in a layout the minimap cannot report on.

**Architecture:** Three new pieces, each in the file that owns its question. `src/config.c` owns the two new keys and the layout allowlist. `src/payload.c` decodes the workspace `layout` string it already receives and discards. `src/visibility.c` (new) answers "may this workspace be drawn" from those two, as a pure function of config plus two facts, so the rule is unit-tested with no GTK in sight. `src/module.c` keeps only the GTK shell: select once, ask, then draw or withdraw the box.

**Tech Stack:** C17, GLib/GTK 3, cJSON (vendored), Unity tests (vendored), GNU make.

**Spec:** `docs/superpowers/specs/2026-11-18-minimap-visibility-gate-design.md`

## Global Constraints

- Strict ISO C17: `-std=c17 -D_DEFAULT_SOURCE -Wall -Wextra -Wpedantic -Werror -fPIC`. No GNU extensions; the only accepted extension is `WNW_PRINTF_LIKE` in `src/log.h`.
- `make test` links `GTK_FREE_SRC` (Makefile:38) against gio only, never GTK. Nothing added to that list may include `gtk/`.
- Debug builds run under ASan and UBSan; `make test-asan` must stay clean, including leaks.
- Allocation is sized from the dereferenced pointer (`calloc(n, sizeof *p)`), freed pointers are set to `NULL`, and multi-resource functions use a single `goto cleanup`.
- Config refusal messages keep the existing house wording: array keys say `error unmarshaling config: <key> must be a JSON array`, enum-ish keys say `unknown <key> value %s (expected ...)`, integers say `invalid <key> value %s (expected an integer)`. Tests byte-compare these.
- Commit messages are `feat:` / `refactor:` / `fix:` / `test:` + a plain-English clause, lower case, no period, matching `git log --oneline`.

## Review Focus

Each line is a condition no task's happy path exercises. A test pinning it is named in the task that owns the code.

- A workspace whose `layout` is absent or an unrecognised word — a compositor adding a fifth layout to an older bar — must keep the module off screen rather than draw a strip for a layout it cannot name, and the log must say which word it saw. Task 1 and Task 4.
- `"layouts": []` is a valid allowlist that draws nothing, not "all layouts". Task 3.
- A config naming an unknown layout is refused at load, leaving the previously applied value in place rather than half-applying the array. Task 3.
- Coming back on screen after a hide must draw the *current* snapshot, with no widget left in the tile pool pointing at a destroyed tile. Task 6, and the manual check.
- Two bar instances on two outputs, one scrolling and one dwindling, decide from their own active workspace. Task 4 pins the function; Task 6 is the manual check that the shell passes `m->monitor` and not a global.

---

### Task 1: Decode the workspace `layout`

The IPC already sends it (`~/lab/umbriel/src/server/ipc_commands.cpp:1013`, names from `layoutModeName` at `src/config/keybind_parse.cpp:682-694`: `scrolling`, `dwindle`, `master`, `stacking`) and the module drops it on the floor.

**Files:**
- Modify: `src/state.h:36` (the `WnwWorkspace` string line)
- Modify: `src/payload.c:39-43` (`WORKSPACE_STRS`)
- Test: `test/test_payload.c`

**Interfaces:**
- Produces: `WnwWorkspace.layout`, a `char *` owned by the workspace, `NULL` when the entry has no `layout` string.

- [x] **Step 1: Write the failing test** in `test/test_payload.c`.

Two assertions in the existing workspace-decode test (`test/test_payload.c:173`, which already parses `FIXTURE_WORKSPACES` through `parse_or_fail` + `data_of` and asserts every other `WnwWorkspace` field) — the fixture line carries `"layout":"scrolling"` on all three entries:

```c
    TEST_ASSERT_EQUAL_STRING("scrolling", active->layout);
```

and one new test for the case the fixture cannot express, an entry that names no layout, in the shape of the synthetic test at `test/test_payload.c:202`:

```c
/* A workspace entry with no layout key is the unknown case: NULL, not "", not a
   crash. The caller has to be able to tell "not named" from "named, odd word". */
static void test_workspaces_layout_absent_is_null(void)
{
    WnwState *s = wnw_state_new();
    cJSON *synthetic = parse_or_fail("{\"data\":[{\"id\":\"1\",\"name\":\"1\"}]}");
    WnwWorkspaceArray decoded = wnw_decode_workspaces(data_of(synthetic));

    TEST_ASSERT_EQUAL_UINT64(1, decoded.n);
    TEST_ASSERT_NULL(decoded.items[0]->layout);

    wnw_state_replace_workspaces(s, &decoded);
    wnw_state_free(s);
    cJSON_Delete(synthetic);
}
```

The JSON is deliberately minimal — the decoder must not require the keys it is not given. Ownership follows the existing test: `wnw_state_replace_workspaces` takes the array and `wnw_state_free` releases it.

- [x] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | tail -20`
Expected: FAIL — `WnwWorkspace has no member named layout` (a compile error is the correct failure here).

- [x] **Step 3: Implement the decode.** In `src/state.h`, add `layout` to the `WnwWorkspace` string line so it reads `char *id, *name, *output, *layout;`. In `src/payload.c`, add `{ "layout", offsetof(WnwWorkspace, layout) },` to `WORKSPACE_STRS`. Nothing else: `own_strings` reads it and `wnw_workspace_free`'s `free_strings` releases it.

- [x] **Step 4: Run the tests to verify they pass**

Run: `make test 2>&1 | tail -5`
Expected: all tests pass, no new failures.

- [x] **Step 5: Verify no leak**

Run: `make test-asan 2>&1 | grep -E 'LeakSanitizer|runtime error|^[0-9]+ Tests'`
Expected: no `LeakSanitizer` or `runtime error` lines, and the test count line present.

- [x] **Step 6: Commit**

```bash
git add src/state.h src/payload.c test/test_payload.c
git commit -m "feat: read the workspace layout the compositor already sends"
```

---

### Task 2: The `hide-single-window` key

**Files:**
- Modify: `src/config.h` (`WnwConfig`, near `int mode;`)
- Modify: `src/config.c` (`enum kind`, `apply_spec`, `KEYS`, `wnw_config_init`)
- Test: `test/test_config.c`

**Interfaces:**
- Produces: `WnwConfig.hide_single_window`, a `bool`, default `false`.
- Produces: a `KIND_BOOL` case in `apply_spec`, reusable by any later boolean key.

- [x] **Step 1: Write the failing tests** in `test/test_config.c`, using that file's `apply_ok` / `apply_err` helpers.

```c
static void test_hide_single_window_defaults_off(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_FALSE(c.hide_single_window);
    wnw_config_free(&c);
}

static void test_hide_single_window_accepts_true_and_false(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    apply_ok(&c, "hide-single-window", "true");
    TEST_ASSERT_TRUE(c.hide_single_window);
    apply_ok(&c, "hide-single-window", "false");
    TEST_ASSERT_FALSE(c.hide_single_window);
    wnw_config_free(&c);
}

/* Anything else is refused, and the value stays as it was. */
static void test_hide_single_window_refuses_other_words(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    apply_err(&c, "hide-single-window", "yes",
              "invalid hide-single-window value yes (expected true or false)");
    TEST_ASSERT_FALSE(c.hide_single_window);
    apply_ok(&c, "hide-single-window", "true");
    apply_err(&c, "hide-single-window", "1",
              "invalid hide-single-window value 1 (expected true or false)");
    TEST_ASSERT_TRUE(c.hide_single_window);
    wnw_config_free(&c);
}
```

Add one `RUN_TEST(...)` line per function to `test_config_suite()`, matching the existing lines there.

- [x] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | tail -20`
Expected: FAIL — no member named `hide_single_window`.

- [x] **Step 3: Implement.** Add `bool hide_single_window;` to `WnwConfig` in `src/config.h`, with a comment naming the key that writes it. In `src/config.c`: add `KIND_BOOL` to `enum kind`; add a `BOOL_KEY(name, member)` macro alongside `INT_KEY`; add the `KIND_BOOL` case to `apply_spec` accepting exactly `true` and `false` and writing `*(bool *)((char *)c + spec->offset)`, refusing with `wnw_set_error(err, "invalid %s value %s (expected true or false)", spec->key, value)`; add `BOOL_KEY("hide-single-window", hide_single_window)` to `KEYS` after the `ENUM_KEY` rows. `wnw_config_init` needs no line — `memset` gives `false`, which is the default, and that is worth a comment so nobody adds a redundant assignment.

- [x] **Step 4: Run the tests to verify they pass**

Run: `make test 2>&1 | tail -5`
Expected: all pass.

- [x] **Step 5: Commit**

```bash
git add src/config.h src/config.c test/test_config.c
git commit -m "feat: one boolean config key, and the kind to write one"
```

---

### Task 3: The `layouts` allowlist

**Files:**
- Modify: `src/config.h` (`WnwConfig`, `wnw_config_has_layout`)
- Modify: `src/config.c` (`wnw_config_init`, `wnw_config_free`, `apply_layouts`, `KEYS`, `apply_spec`)
- Test: `test/test_config.c`

**Interfaces:**
- Consumes: `parse_json` and the `apply_rules` build-then-swap shape (`src/config.c:229-262`).
- Produces: `WnwConfig.layouts` (`char **`, `n_layouts` owned count), default `["scrolling"]`.
- Produces: `bool wnw_config_has_layout(const WnwConfig *c, const char *layout)` — `false` for a `NULL` layout, `false` for an empty list.

- [x] **Step 1: Write the failing tests** in `test/test_config.c`.

```c
static void test_layouts_defaults_to_scrolling(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(1, (int)c.n_layouts);
    TEST_ASSERT_EQUAL_STRING("scrolling", c.layouts[0]);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "scrolling"));
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, "dwindle"));
    /* The unknown case: no layout named, and a word the compositor invented. */
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, NULL));
    wnw_config_free(&c);
}

static void test_layouts_applies_a_list(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    apply_ok(&c, "layouts", "[\"scrolling\", \"master\"]");
    TEST_ASSERT_EQUAL_INT(2, (int)c.n_layouts);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "master"));
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, "stacking"));
    /* Replace, never append: a second entry refines the config. */
    apply_ok(&c, "layouts", "[\"stacking\"]");
    TEST_ASSERT_EQUAL_INT(1, (int)c.n_layouts);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "stacking"));
    wnw_config_free(&c);
}

/* An empty allowlist is an allowlist that draws nothing, not "all of them". */
static void test_layouts_empty_list_draws_nothing(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    apply_ok(&c, "layouts", "[]");
    TEST_ASSERT_EQUAL_INT(0, (int)c.n_layouts);
    TEST_ASSERT_FALSE(wnw_config_has_layout(&c, "scrolling"));
    wnw_config_free(&c);
}

static void test_layouts_refuses_bad_values(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    apply_err(&c, "layouts", "\"scrolling\"",
              "error unmarshaling config: layouts must be a JSON array");
    apply_err(&c, "layouts", "[3]",
              "error unmarshaling config: layouts must be an array of strings");
    apply_err(&c, "layouts", "[\"scrolling\", \"columns\"]",
              "error unmarshaling config: unknown layout columns "
              "(expected scrolling, dwindling, master, or stacking)");
    /* The refusal leaves the default alone, not half-applied. */
    TEST_ASSERT_EQUAL_INT(1, (int)c.n_layouts);
    TEST_ASSERT_TRUE(wnw_config_has_layout(&c, "scrolling"));
    wnw_config_free(&c);
}
```

- [x] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | tail -20`
Expected: FAIL — no member named `layouts`, no `wnw_config_has_layout`.

- [x] **Step 3: Implement.** In `src/config.h` add to `WnwConfig`:

```c
    /* The layout names this module draws, owned by the struct; "layouts". */
    char **layouts;
    size_t n_layouts;
```

and declare `bool wnw_config_has_layout(const WnwConfig *c, const char *layout);` with a comment saying a `NULL` layout is not in the list, because an unidentified layout is not a drawn one.

In `src/config.c`: default the list in `wnw_config_init` with `c->layouts = calloc(1, sizeof *c->layouts);` and `c->layouts[0] = strdup("scrolling"); c->n_layouts = 1;` so `wnw_config_free` keeps its one rule for every string. Add `layouts_free(char **list, size_t n)` modelled on `rules_free`, and call it from `wnw_config_free` before nulling both fields. Write `apply_layouts(c, value, err)` in the `apply_rules` shape — `parse_json`, `cJSON_IsArray` with the message above, one `cJSON_IsString` check per element, validate every name against the four, build a fresh `calloc`'d list, and swap only on success so a refusal leaves the old list intact. Add `{ .key = "layouts", .kind = KIND_LAYOUTS }` to `KEYS`, `KIND_LAYOUTS` to `enum kind`, and the `apply_spec` case. Define the four names once as `static const char *const LAYOUT_NAMES[]` and use it for both validation and the refusal wording, so the list and its error message cannot drift.

- [x] **Step 4: Run the tests to verify they pass**

Run: `make test 2>&1 | tail -5`
Expected: all pass.

- [x] **Step 5: Verify no leak from the replaced and refused lists**

Run: `make test-asan 2>&1 | grep -E 'LeakSanitizer|runtime error|^[0-9]+ Tests'`
Expected: no `LeakSanitizer` lines.

- [x] **Step 6: Commit**

```bash
git add src/config.h src/config.c test/test_config.c
git commit -m "feat: an allowlist of layouts the minimap draws"
```

---

### Task 4: The decision, and the count it decides on

Both rules in one pure function, so the whole policy is unit-testable without GTK.

**Files:**
- Create: `src/visibility.h`, `src/visibility.c`
- Modify: `Makefile:38` (`GTK_FREE_SRC`)
- Modify: `src/select.h`, `src/select.c` (`wnw_selection_window_count`)
- Create: `test/test_visibility.c`
- Modify: `test/suites.h`, `test/main.c`
- Test: `test/test_select.c`

**Interfaces:**
- Consumes: `wnw_config_has_layout` from Task 3, `WnwConfig.hide_single_window` from Task 2.
- Produces:

```c
typedef enum {
    WNW_DRAW,            /* draw this workspace */
    WNW_DRAW_NO_LAYOUT,  /* its layout is not in the allowlist */
    WNW_DRAW_ONE_WINDOW  /* exactly one window, and hide-single-window is on */
} WnwDraw;

WnwDraw wnw_visibility_check(const WnwConfig *c, const char *layout, size_t n_windows);
```

- Produces: `size_t wnw_selection_window_count(const WnwSelection *sel)` — the windows the selection would draw, `tiled.n + floating.n`.

- [x] **Step 1: Write the failing tests** in `test/test_visibility.c`, one file per suite as the other test files are shaped.

```c
static void test_check_draws_a_multi_window_scrolling_workspace(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 2));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 9));
    wnw_config_free(&c);
}

/* Off by default: one window still draws until the operator asks otherwise. */
static void test_check_one_window_draws_unless_asked(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 1));
    wnw_config_apply(&c, "hide-single-window", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_ONE_WINDOW, wnw_visibility_check(&c, "scrolling", 1));
    wnw_config_free(&c);
}

/* Exactly one, not one-or-fewer: an empty workspace is "empty"'s business. */
static void test_check_zero_windows_is_not_the_single_window_rule(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "hide-single-window", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "scrolling", 0));
    wnw_config_free(&c);
}

static void test_check_layout_not_in_list(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "dwindle", 4));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "stacking", 0));
    wnw_config_apply(&c, "layouts", "[\"dwindle\", \"scrolling\"]", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW, wnw_visibility_check(&c, "dwindle", 4));
    wnw_config_free(&c);
}

/* Layout outranks the window count: the reason an operator sees in the log is the
   one that would have stopped the draw first. */
static void test_check_layout_wins_the_tie(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    wnw_config_apply(&c, "hide-single-window", "true", NULL);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "master", 1));
    wnw_config_free(&c);
}

/* A layout word this module has never heard of is not in the allowlist, so an
   older bar on a newer compositor draws nothing rather than a wrong strip. */
static void test_check_unknown_layout(void)
{
    WnwConfig c;
    wnw_config_init(&c);
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, "columns", 3));
    TEST_ASSERT_EQUAL_INT(WNW_DRAW_NO_LAYOUT, wnw_visibility_check(&c, NULL, 3));
    wnw_config_free(&c);
}
```

Add `void test_visibility_suite(void);` to `test/suites.h` and `test_visibility_suite();` to `main()` in `test/main.c`, after `test_text_suite()`.

- [x] **Step 2: Write the failing count test** in `test/test_select.c`, in the shape of `test_live_strip_anchors_on_the_workspace_left_edge` there — `wnw_state_new`, `wnw_ipc_new`, `wnw_test_feed` with `FIXTURE_OUTPUTS` and `FIXTURE_WORKSPACES`, then synthetic windows through `wnw_test_windows`.

```c
/* The count the visibility gate decides on is the count that would be drawn.
   Floating and pinned windows are drawn, so they count; a minimized window is
   not drawn, so it must not. */
static void test_selection_window_count_is_what_would_be_drawn(void)
{
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSelection sel = { 0 };

    wnw_test_feed(ipc, FIXTURE_OUTPUTS);
    wnw_test_feed(ipc, FIXTURE_WORKSPACES);
    wnw_test_windows(ipc,
        "[{\"id\":\"a\",\"workspace\":\"HDMI-A-1:1\",\"x\":100,\"y\":20,\"w\":600,\"h\":700},"
        "{\"id\":\"b\",\"workspace\":\"HDMI-A-1:1\",\"x\":800,\"y\":20,\"w\":600,\"h\":700,\"floating\":true},"
        "{\"id\":\"c\",\"workspace\":\"HDMI-A-1:1\",\"x\":1500,\"y\":20,\"w\":600,\"h\":700,\"minimized\":true}]");

    TEST_ASSERT_TRUE(wnw_select_monitor(s, "HDMI-A-1", &sel));
    TEST_ASSERT_EQUAL_UINT64(2, (uint64_t)wnw_selection_window_count(&sel));

    wnw_selection_clear(&sel);
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)wnw_selection_window_count(&sel));

    wnw_ipc_close(ipc);
    wnw_state_free(s);
}
```

The `minimized` window must be excluded by the existing `collect_window` filter — that assertion is the point of the test, since it is what makes "exactly one window" mean one *drawn* window.

- [x] **Step 3: Run the tests to verify they fail**

Run: `make test 2>&1 | tail -20`
Expected: FAIL — `visibility.h` not found, `wnw_selection_window_count` undeclared.

- [x] **Step 4: Implement.** `src/visibility.h` carries the enum, the function, and a comment saying the caller must have selected first, because `n_windows` is what would be drawn rather than what exists. `src/visibility.c` includes `config.h` and implements the three lines of policy: layout first (`!wnw_config_has_layout(...)` → `WNW_DRAW_NO_LAYOUT`), then `c->hide_single_window && n_windows == 1` → `WNW_DRAW_ONE_WINDOW`, else `WNW_DRAW`. Add `size_t wnw_selection_window_count(const WnwSelection *sel);` to `src/select.h` and its one-line body to `src/select.c`. Add `src/visibility.c` to `GTK_FREE_SRC` in `Makefile:38`.

- [x] **Step 5: Run the tests to verify they pass**

Run: `make test 2>&1 | tail -5`
Expected: all pass, including the new suite in the count.

- [x] **Step 6: Commit**

```bash
git add src/visibility.h src/visibility.c src/select.h src/select.c Makefile test/
git commit -m "feat: one answer to whether a workspace should be drawn"
```

---

### Task 5: One selection, handed to the draw path

A refactor with no behaviour change, so Task 6 can ask the gate without selecting twice.

**Files:**
- Modify: `src/module.c` (`draw_graphical`, `wnw_module_update`)

**Interfaces:**
- Consumes: `wnw_select_monitor`, `wnw_selection_clear` (unchanged).
- Produces: `static void draw_graphical(WnwModule *m, const WnwSelection *sel)` — the selection is the caller's, already filled, and `draw_graphical` no longer selects or clears.

- [x] **Step 1: Change the signature and move the select.** In `src/module.c`, give `draw_graphical` the `const WnwSelection *sel` parameter, delete its local `WnwSelection sel = { 0 }`, its `wnw_select_monitor` call and its `wnw_selection_clear`, and replace every `sel.` with `sel->`. Keep the `wnw_selection_clear` calls on the two early-return paths out of it entirely — the caller owns the selection now — and say so in the function's existing comment block so the next reader knows who frees what.

- [x] **Step 2: Select in `wnw_module_update`.** After the `applied_spacing` block and before the mode dispatch, declare `WnwSelection sel = { 0 };`, call `wnw_select_monitor(m->state, m->monitor, &sel)`, and on false `return` — that path already logged its one ERROR, and drawing could not have proceeded anyway. Pass `&sel` to `draw_graphical`, and `wnw_selection_clear(&sel)` immediately before `wnw_module_update` returns from the graphical branch. The text branch clears and returns; the text renderer still selects for itself, which is one extra walk over tens of pointers per event, and that is a deliberate trade recorded in the spec.

- [x] **Step 3: Verify the build is warning-free and no behaviour changed**

Run: `make clean >/dev/null && make all 2>&1 | grep -E ': (error|warning):'`
Expected: no output.

Run: `make test 2>&1 | tail -3 && make test-asan 2>&1 | grep -E 'LeakSanitizer|runtime error|^[0-9]+ Tests'`
Expected: clean build, all tests pass, no leak or UB reports. The suite does not link `module.c`, so this step proves compilation only — Task 6's manual check is what proves behaviour.

- [x] **Step 4: Commit**

```bash
git add src/module.c
git commit -m "refactor: select once per update and hand the strip to the draw path"
```

---

### Task 6: The gate, and two documented keys

**Files:**
- Modify: `src/module.c` (`struct WnwModule`, `wnw_module_update`, a new `hide_for` helper)
- Modify: `README.md` (the example config block near line 70, and a short section)
- Test: manual, on the operator's bar

**Interfaces:**
- Consumes: `wnw_visibility_check` and `wnw_selection_window_count` from Task 4, `wnw_config_has_layout` from Task 3, the caller-owned `sel` from Task 5.
- Produces: `WnwModule.hidden` (`bool`), and `static void hide_module(WnwModule *m, WnwDraw why)` — the only place that withdraws the box.

- [x] **Step 1: Write the teardown.** Add `bool hidden;` to `struct WnwModule` next to `scale_problem`, with a comment saying it is why `gtk_widget_show_all` at the end of `draw_graphical` is not enough to come back. Add `static void hide_module(WnwModule *m, WnwDraw why)`: destroy `m->label` and null it (the text path's own idiom, `gtk_widget_destroy`), destroy `m->floating` and null it, `clear_tiled_pool(m)`, destroy `m->canvas` and null it, then `gtk_widget_set_visible(m->box, FALSE)` and set `m->hidden = true`. Destroying the canvas rather than emptying it is the point: the next draw starts from nothing, so no widget survives a hide holding a stale snapshot.

- [x] **Step 2: Wire the gate** into `wnw_module_update` between the select and the mode dispatch:

```c
    const WnwWorkspace *ws = wnw_state_active_workspace(m->state, m->monitor);
    WnwDraw why = wnw_visibility_check(&m->config, ws != NULL ? ws->layout : NULL,
                                       wnw_selection_window_count(&sel));
    if (why != WNW_DRAW) {
        /* Said once per reason, the way scale_problem says "I cannot scale" once, and
         * naming the layout: an operator whose bar went blank because Umbriel learned a
         * fifth layout needs the word, not the fact that the list refused it. */
        if (!m->hidden || m->hidden_reason != why)
            LOGD("id=%" PRIx64 ": not drawing (%s%s%s)", m->id,
                 why == WNW_DRAW_NO_LAYOUT ? "layout " : "one window, hide-single-window",
                 why == WNW_DRAW_NO_LAYOUT ? (ws != NULL && ws->layout != NULL ? ws->layout
                                                                                : "(none)")
                                           : "",
                 "");
        hide_module(m, why);
        m->hidden_reason = why;
        wnw_selection_clear(&sel);
        return;
    }
    if (m->hidden) {
        m->hidden = false;
        gtk_widget_set_visible(m->box, TRUE);
    }
```

Rewriting that `LOGD` as a two-branch `if` with its own format string is fine and clearer; the requirement is the two facts it carries, the reason and the layout word.

Add `WnwDraw hidden_reason;` to `struct WnwModule` alongside `hidden` (include `visibility.h` in `src/module.c`), and keep `wnw_selection_clear(&sel)` on the remaining exit paths from Task 5.

- [x] **Step 3: Verify the build and the suite**

Run: `make clean >/dev/null && make all 2>&1 | grep -E ': (error|warning):'`
Expected: no output.

Run: `make test 2>&1 | tail -3 && make test-asan 2>&1 | grep -E 'LeakSanitizer|runtime error|^[0-9]+ Tests'`
Expected: all pass, clean.

Run: `nm -D --defined-only waybar-umbriel-windows-release.so | grep -c wbcffi_`
Expected: `6` — the exported surface is unchanged.

- [x] **Step 4: Document both keys in README.md.** Add to the example config block, next to the other keys and in their comment style:

```jsonc
      "hide-single-window": false, // hide the module when the active workspace has exactly one window
      // which layouts to draw; the others arrange windows inside the viewport, so there is
      // nothing scrolled off to show. One of: scrolling, dwindling, master, stacking
      "layouts": ["scrolling"],
```

Then add a short section, `## When the module draws nothing`, listing the three ways it is silent: `"layouts"` excludes the active workspace's layout, `"hide-single-window"` with exactly one window, and text mode's existing `"empty": ""` with no windows. State plainly that `"layouts"` defaulting to `["scrolling"]` changes what a dwindling, master or stacking session looked like before, that `scrolling` covers both horizontal and vertical because Umbriel reports direction nowhere, and that graphical mode still reserves its strip for a workspace with no windows.

- [x] **Step 5: Commit**

```bash
git add src/module.c README.md
git commit -m "feat: take the minimap off screen for one window and for other layouts"
```

- [x] **Step 6: Manual check — the operator's bar, since no test links `module.c`**

Build and install as the README describes, then restart waybar and walk the four cases, reading the debug `.so`'s log for the `not drawing` line:

1. One window on a scrolling workspace, `hide-single-window` off → the tile draws, as before.
2. Same workspace, `hide-single-window` on → the module vanishes and the bar's other modules close the gap. Open a second window → both tiles appear, and they are the current windows, not the pre-hide snapshot.
3. Switch that workspace to `dwindle` via `umbriel msg workspace-set-layout` → the module vanishes with the layout reason in the log, and returns when switched back.
4. A second bar on a second output in a different layout → each bar decides from its own output.

Report what each case did, including the log line, before the branch is considered done.

- [x] **Step 7: Correct the operator's stylesheet comment**

In `~/.config/waybar/style-tile.css`, the selector map describes `.column` as "a workspace, or a monitor with no workspaces". Replace that line with `a niri column: a vertical stack of windows sharing an x` and add that the module draws the active workspace only, since the selector map is the file a person reads to learn what they can style.

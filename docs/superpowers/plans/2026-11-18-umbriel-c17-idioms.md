# Umbriel C17 Idiom Refactor Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the Go-shaped code left by the port with idiomatic C17 — one array type per
snapshot family, one source of truth for each snapshot type's shape, table-driven dispatch, one
state replace, and `goto cleanup` where a function holds more than one resource — with zero
behaviour change.

**Architecture:** Decoding and freeing of the three Umbriel payload types move into a new
GTK-free `src/payload.c` driven by string-field tables, so `src/umbriel_ipc.c` keeps only
framing, dispatch, actions and the socket. `src/state.c` collapses its three wholesale replaces
into one implementation. `src/select.c` and `src/cffi.c` get small mechanical cleanups. Task 1
settles the shared signatures first, so every later task rewrites code that is already on its
final interface.

**Tech Stack:** C17, GLib/GIO (no GTK outside `src/module.c` and `src/cffi.c`), vendored cJSON,
vendored Unity, GNU make, GCC with ASan/UBSan.

**Spec:** `docs/superpowers/specs/2026-11-18-umbriel-c17-idioms-design.md`

## Global Constraints

- `CFLAGS := -std=c17 -D_DEFAULT_SOURCE -Wall -Wextra -Wpedantic -Werror -fPIC -MMD -MP`
  (`Makefile:12`). It stays warning-free for every object set: dev, debug, release, asan, test.
- `-Wno-unused-parameter` stays off. Nothing reintroduces it.
- Zero observable behaviour change. No config key, CSS class, tooltip, action wire format, or
  log/error message string changes. Error message text is byte-identical, including the three
  `"umbriel: … snapshot has no data array"` messages and the two `"disabled"` / `"no output
  named"` lines in `src/select.c:169-177`.
- Payload objects stay on `malloc`/`calloc`/`strdup`/`free`. A failed allocation skips that one
  item; it never aborts.
- `src/payload.c` includes no `gtk/` header. It joins `GTK_FREE_SRC` in the Makefile.
- `nm -D --defined-only waybar-umbriel-windows-release.so` keeps listing exactly `wbcffi_deinit`,
  `wbcffi_doaction`, `wbcffi_init`, `wbcffi_refresh`, `wbcffi_update`, `wbcffi_version`.
- `make test` reports 102 tests, 0 failures at the start of this plan. The count may rise, never
  fall, and failures stay 0.
- Every allocation stays sized as `sizeof(*ptr)`, and no `#define` is used for an integer
  constant.
- Commit after every task with the message given in that task's last step.

## Review Focus

The spec implies these and no single task's headline tests exercise them. Each line gets its
test in the named task.

1. A `data` array whose elements are not objects — the element is skipped, the rest of the array
   still decodes, and nothing leaks. Task 2.
2. An empty `data` array (`"data": []`) — the table is cleared and no `"no data array"` line is
   logged. Task 1.
3. A `data` member that is not an array (absent, `null`, or an object) — the unchanged
   `"… snapshot has no data array"` message, and the previous snapshot is untouched. Task 1.
4. A window whose `"id"` is `""` after the synthetic-key path moves into `key_of` — still keyed
   `#N`, still `has_id == false`, still no action sent on click. Task 4.
5. A snapshot arriving while a draw callback still holds pointers into the previous one — the
   old table is freed only after the callbacks return, in all three families. Task 4.

---

### Task 1: One array type per snapshot family

Findings 12 and 11. The array check moves to the dispatcher so `NULL` stops meaning two things,
which is what lets the empty-array allocation guard go.

**Files:**
- Modify: `src/state.h` (after `WnwOutput`, `:47`), `src/umbriel_ipc.h:94-96`,
  `src/umbriel_ipc.c:136-336`, `src/state.h:55-58` (the ownership note), `src/state.c:133-196`
- Test: `test/test_state.c` (19 call sites), `test/test_umbriel_ipc.c` (15 call sites)

**Interfaces:**
- Consumes: `cJSON_IsArray`, `wnw_state_replace_*`, the existing fixtures in
  `test/test_umbriel_ipc.c`.
- Produces:
  - `typedef struct { WnwWindow **items; size_t n; } WnwWindowArray;` and
    `WnwWorkspaceArray`, `WnwOutputArray` — in `src/state.h`, next to the element structs.
  - `WnwWindowArray wnw_decode_windows(const cJSON *data);` and the workspace/output twins.
    `data` must be a JSON array; the caller checks. Returns `{ NULL, 0 }` for an empty array.
  - `void wnw_state_replace_windows(WnwState *s, WnwWindowArray *items);` and the
    workspace/output twins. Takes ownership of `items->items` and every element, and sets
    `items->items = NULL; items->n = 0;` before returning.

- [ ] **Step 1: Write the failing tests**

In `test/test_umbriel_ipc.c`, three new tests next to `test_handle_line_replaces_the_matching_family_only`:

- `test_handle_line_empty_data_array_clears_without_error`: seed the windows table via
  `wnw_ipc_handle_line`, then feed `{"event":"windows","data":[]}`; assert it returns true,
  `*err == NULL`, and `wnw_state_window_count` is 0. Capture stderr with `CAPTURE` from
  `test/capture.h` and assert the captured text does not contain `no data array`.
- `test_handle_line_non_array_data_reports_the_existing_message`: feed
  `{"event":"windows","data":{"id":"x"}}`; assert it returns false, `err` is non-NULL and equals
  `umbriel: windows snapshot has no data array`, and the previous snapshot's count is unchanged.
- `test_decode_empty_array_allocates_nothing_and_reports_zero`: `wnw_decode_windows` of
  `[]` returns `.items == NULL` and `.n == 0`.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: compile failure on `WnwWindowArray`, or the three new assertions failing.

- [ ] **Step 3: Add the array types and change the signatures**

In `src/state.h`, add the three typedefs after `WnwOutput` with the comment from the spec.
Rewrite the ownership paragraph at `:55-58` so it says the array, each element and every string
inside them must come from `malloc`/`calloc`/`strdup`, that the call takes ownership and zeroes
the caller's array, and that `payload.c` is what allocates them (Task 2 makes that true; the
wording can name it now).

In `src/umbriel_ipc.c`, change each decoder to return its array by value: drop the `size_t *n`
parameter and the `if (n == NULL) return NULL;` guard, keep the local `n` counter, and return
`{ items, n }`. Move `if (!cJSON_IsArray(data)) return NULL;` out of the decoders into each
`apply_*` in `src/umbriel_ipc.c:299-336`, which keeps its own error message and returns false
before calling the decoder. Replace `malloc((size_t)(count > 0 ? count : 1) * sizeof(*items))`
with an early `if (count <= 0) { WnwWindowArray empty = { NULL, 0 }; return empty; }` in each
decoder, and put one comment there saying why an empty array needs no buffer.

In `src/state.c`, change the three `wnw_state_replace_*` to take `WnwArray *items`, read through
`items->items` / `items->n`, `free(items->items)` where the old code did `free(items)`, and zero
the caller's struct at the end.

- [ ] **Step 4: Update the 34 test call sites**

`test/test_state.c`: the helpers already hand back a pointer array, so keep the existing
`WnwWindow **raw = mkwin_array(3);` line and add `WnwWindowArray three = { raw, 3 };` under it,
then pass `&three`. That is the whole change at all 19 sites; the `wnw_state_replace_windows(s,
NULL, 0)` calls at `:290` and `:370` become a `WnwWindowArray empty = { NULL, 0 };` passed as
`&empty`.
`test/test_umbriel_ipc.c`: `WnwWindow **w = wnw_decode_windows(data_of(root), &n);` becomes
`WnwWindowArray wa = wnw_decode_windows(data_of(root));` with `wa.items` / `wa.n` in place of
`w` / `n`. Move `test_decode_windows_reads_only_the_documented_fields`'s final assertion at
`:341` off the decoder and onto `test_handle_line_non_array_data_reports_the_existing_message`,
which now owns that case.

- [ ] **Step 5: Verify**

Run: `make test && make test-asan`
Expected: both `102 Tests 0 Failures 0 Ignored` plus the three new tests, so 105. No
`runtime error`, no `LeakSanitizer`.
Run: `make all && nm -D --defined-only waybar-umbriel-windows-release.so | awk '{print $3}'`
Expected: the six `wbcffi_*` names only.

- [ ] **Step 6: Commit**

```bash
git add src/state.h src/state.c src/umbriel_ipc.c src/umbriel_ipc.h test/test_state.c test/test_umbriel_ipc.c
git commit -m "refactor: return each snapshot family as one array struct"
```

---

### Task 2: `src/payload.c` — every snapshot type read and freed in one place

Findings 1 and 4. One string-field table per family replaces three `fields[]` lists, three
`strings_ok` calls, three hand-written free cascades and three free functions.

**Files:**
- Create: `src/payload.c`, `src/payload.h`, `test/test_payload.c`
- Modify: `src/umbriel_ipc.c` (delete `---- decoders ----` at `:119-295` and `own` at `:121`),
  `src/umbriel_ipc.h:94-96`, `src/state.c:24-53`, `Makefile` (`GTK_FREE_SRC`),
  `test/suites.h`, `test/main.c`, `test/test_umbriel_ipc.c` (move the decode tests out),
  `docs/superpowers/specs/2026-11-17-umbriel-c-rewrite-design.md` (the layering table at `:246-252`)
- Test: `test/test_payload.c`

**Interfaces:**
- Consumes: `jsonc_str`, `jsonc_int`, `jsonc_bool`, `jsonc_parse_box`, `WnwWindowArray` and
  friends from Task 1.
- Produces, in `src/payload.h` (which includes `cJSON.h` and `state.h`):
  - `void wnw_window_free(WnwWindow *w);`
  - `void wnw_workspace_free(WnwWorkspace *ws);`
  - `void wnw_output_free(WnwOutput *o);`
  - `WnwWindowArray wnw_decode_windows(const cJSON *data);` — `data` must be a JSON array.
  - `WnwWorkspaceArray wnw_decode_workspaces(const cJSON *data);`
  - `WnwOutputArray wnw_decode_outputs(const cJSON *data);`
  - `src/umbriel_ipc.h` no longer declares the decoders.
- Internal to `src/payload.c`:
  - `typedef struct { const char *key; size_t offset; } StrField;`
  - `static const StrField WINDOW_STRS[]`, `WORKSPACE_STRS[]`, `OUTPUT_STRS[]` — the JSON key
    written as a literal, `offsetof(Type, member)` as the destination, one row per string member
    of the struct in `src/state.h`.
  - `static bool own_strings(void *item, const cJSON *j, const StrField *f, size_t n);` — reads
    each member through `own()`; on the first `NULL` it frees what it already wrote and returns
    false.
  - `static void free_strings(void *item, const StrField *f, size_t n);`

- [ ] **Step 1: Write the failing tests**

Create `test/test_payload.c` with `#include "payload.h"` and `#include "runner.h"`, and move the
four decode tests from `test/test_umbriel_ipc.c` into it unchanged in intent:
`test_decode_windows_reads_only_the_documented_fields`,
`test_decode_workspaces_reads_the_documented_fields`, `test_decode_outputs_reads_the_box`,
`test_decode_passes_an_empty_id_through`. They keep their fixtures by moving `data_of` and the
payload string constants they use, or by including `test/fixtures.h` if that already holds them.

Add the two new cases the spec asks for, once per family:

- `test_decode_windows_skips_non_object_elements` / `test_decode_workspaces_skips_non_object_elements`
  / `test_decode_outputs_skips_non_object_elements`: a `data` array of
  `[{"id":"a",...}, 7, "junk", null, {"id":"b",...}]` returns `n == 2` with ids `a` and `b`.
- `test_free_release_every_table_row`: for each family, build a struct by decoding a one-element
  fixture and free it with the matching `wnw_*_free`; the assertion is that LeakSanitizer reports
  nothing, which is what `make test-asan` proves.

Register the suite: `void test_payload_suite(void);` in `test/suites.h`, and call it in
`test/main.c` after `test_state_suite()`.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: `payload.h: No such file or directory`.

- [ ] **Step 3: Write `src/payload.h` and `src/payload.c`**

`payload.h` gets the six declarations above plus a header comment saying this file is the shape
of the three snapshot types: how one is read out of a `cJSON` object and how it is freed, and
that everything it returns is `malloc`-owned.

In `payload.c`, move `own`, the three decoders, and `free_window` / `free_workspace` /
`free_output` in. Each decoder's body becomes: `calloc` the struct, then
`bool ok = own_strings(w, j, WINDOW_STRS, sizeof WINDOW_STRS / sizeof WINDOW_STRS[0]);`, then the
numeric and boolean reads as they are today, then `if (!ok) { wnw_window_free(w); continue; }`
where the old code had `strings_ok` and a hand-written cascade. The outputs decoder's
`name == NULL` check becomes the same `wnw_output_free(o); continue;` shape. Each `wnw_*_free` is
`free_strings(...)` with its table and `sizeof(table)/sizeof(table[0])`, then `free(...)`.

- [ ] **Step 4: Point the callers at it**

`src/umbriel_ipc.c`: include `payload.h`, delete the moved code, keep `apply_*` calling the
decoders by the same names. `src/state.c`: delete `free_window`/`free_workspace`/`free_output`,
include `payload.h`, and pass `(GDestroyNotify)wnw_window_free` and friends to `table_new` — the
same cast the file already uses for plain `free` at `:71`. `src/state.h`'s ownership note now
names `payload.c` as the allocator.

Makefile: add `src/payload.c` to the `GTK_FREE_SRC` list. Layering table in
`2026-11-17-umbriel-c-rewrite-design.md`: `src/umbriel_ipc.c/.h` loses "decode" from its line,
and a new `src/payload.c/.h` row reads "snapshot struct read and free, the three string-field
tables".

- [ ] **Step 5: Verify**

Run: `make test && make test-asan`
Expected: 102 existing tests still present (four now in `test_payload`), plus the four new ones,
0 failures, no `LeakSanitizer` report.
Run: `grep -c 'gtk/' src/payload.c` — Expected: `0`.
Run: `wc -l src/umbriel_ipc.c` — Expected: roughly 580, down from 745.

- [ ] **Step 6: Commit**

```bash
git add src/payload.c src/payload.h src/umbriel_ipc.c src/umbriel_ipc.h src/state.c src/state.h Makefile test/ docs/
git commit -m "refactor: one table per snapshot type for reading and freeing"
```

---

### Task 3: Event dispatch is a table

Finding 2. The three `apply_*` functions stay; the `strcmp` chain goes.

**Files:**
- Modify: `src/umbriel_ipc.c:299-336` (order, so the three are before the table), `:366-381`
- Test: `test/test_umbriel_ipc.c`

**Interfaces:**
- Consumes: `apply_windows`, `apply_workspaces`, `apply_outputs` (all `static bool (WnwState *,
  const cJSON *, char **)`).
- Produces: `static const struct { const char *event; bool (*apply)(WnwState *, const cJSON *,
  char **); } EVENTS[];` in `src/umbriel_ipc.c`. No public change.

- [ ] **Step 1: Write the failing test**

`test_handle_line_event_table_matches_every_family`: for each of the three families, feed that
family's fixture line and assert only the matching table's count changed — the assertion
`test_handle_line_replaces_the_matching_family_only` already makes, but for all three from one
table-driven path, and it must hold for an event name no row claims (`{"event":"submap","data":[]}`)
returning true with no state change.

- [ ] **Step 2: Run it and confirm it passes or fails honestly**

Run: `make test`
Expected: passes against today's `strcmp` chain. That is intended: this test pins behaviour
across the swap, so a later edit that drops a family fails it.

- [ ] **Step 3: Add the table and the walk**

Define `EVENTS` after the three `apply_*` functions, in windows, workspaces, outputs order. In
`wnw_ipc_handle_line`, replace the `if (strcmp) / else if (strcmp) / else if (strcmp) / else`
block with the `for (size_t i = 0; i < sizeof EVENTS / sizeof EVENTS[0]; i++)` walk the config
parser uses at `src/config.c:351`, breaking on a `strcmp` match and falling through to the
existing `LOGT("umbriel: ignoring %s event", name)` when no row matched.

- [ ] **Step 4: Verify**

Run: `make test && make test-asan`
Expected: same count as before this task, 0 failures.

- [ ] **Step 5: Commit**

```bash
git add src/umbriel_ipc.c test/test_umbriel_ipc.c
git commit -m "refactor: dispatch snapshot events from a table"
```

---

### Task 4: One wholesale replace

Findings 3 and 10. Three near-identical replaces become one, with the per-family difference in a
`key_of` callback.

**Files:**
- Modify: `src/state.c:133-196`
- Test: `test/test_state.c`

**Interfaces:**
- Consumes: `table_new`, `swap`, `s->synthetic`, `WnwWindowArray` / `WnwWorkspaceArray` /
  `WnwOutputArray` from Task 1, and the existing
  `test_callbacks_fire_after_the_swap_and_before_the_old_snapshot_dies` at `test/test_state.c:212`.
- Produces, internal to `src/state.c`:
  - `typedef const char *(*key_of_fn)(void *item, WnwState *s);`
  - `static void replace_table(WnwState *s, GHashTable **slot, GDestroyNotify free_item,
    key_of_fn key_of, void **items, size_t n);`
  - `static const char *window_key(void *item, WnwState *s);`, `workspace_key`, `output_key`.
  - The three public `wnw_state_replace_*` keep their Task 1 signatures.

- [ ] **Step 1: Write the failing tests**

In `test/test_state.c`:

- `test_replace_windows_synthetic_keys_do_not_collide`: two windows with `id == ""` in one
  snapshot leave `wnw_state_window_count` at 2 and both `has_id == false`. This is
  `test_state.c:281` territory; name it explicitly so the `key_of` move cannot regress it.
- `test_replace_workspaces_drops_entries_without_id` and
  `test_replace_outputs_drops_entries_without_name`: one valid and one entry with a `NULL` key
  leave a count of 1, and `make test-asan` reports no leak for the dropped one.
- `test_replace_windows_survives_a_failed_synthetic_key`: seed one window with `id == ""`, and
  assert that when the key rewrite cannot allocate the window is dropped and the count is 0
  rather than the table holding a `NULL` key. Drive it through the existing allocation-failure
  seam if `test/` has one; if it does not, assert the `key_of` contract directly instead and say
  so in the commit message.
- `test_callbacks_fire_after_the_swap_and_before_the_old_snapshot_dies` already pins the
  install-fire-free order for windows. Add the workspace and output equivalents
  (`test_callbacks_fire_before_the_old_workspaces_dies`,
  `test_callbacks_fire_before_the_old_outputs_dies`) using the same `Ctx` and capture pattern, so
  the single shared `replace_table` is proven on all three families rather than the one that
  already had the test.

- [ ] **Step 2: Run them and confirm the state of the tree**

Run: `make test && make test-asan`
Expected: the collision and dropped-entry cases already pass today — they pin behaviour the new
`key_of` split must preserve. Add only what is missing.

- [ ] **Step 3: Implement `replace_table` and the three `key_of` functions**

`replace_table` checks `items == NULL` once and sets `n = 0` in that case, so the loop condition
never re-tests it. Inside the loop: skip a `NULL` element; ask `key_of` for the key; when it
returns `NULL`, call `free_item` on the element and continue; otherwise
`g_hash_table_replace(fresh, key, item)`. Then `free(items)` and `swap(s, slot, fresh)` exactly
as today, leaving `swap` and its documented install-fire-free order untouched.

`window_key` sets `has_id`, and when the id is empty rewrites `w->id` with
`snprintf(key, sizeof(key), "#%zu", ++s->synthetic)` plus `strdup`, returning `NULL` if the
`strdup` fails. `workspace_key` returns `ws->id` or `NULL`; `output_key` returns `o->name` or
`NULL`. Each public wrapper casts its `items->items` to `void **` with a one-line comment saying
why the cast is safe here, calls `replace_table`, and zeroes the caller's array.

- [ ] **Step 4: Verify**

Run: `make test && make test-asan`
Expected: unchanged counts, 0 failures, no leaks.
Run: `grep -n '&& items != NULL' src/state.c` — Expected: no output.
Run: `wc -l src/state.c` — Expected: about 40 lines fewer than 298.

- [ ] **Step 5: Commit**

```bash
git add src/state.c test/test_state.c
git commit -m "refactor: one wholesale replace for all three snapshot families"
```

---

### Task 5: `goto cleanup` in the two multi-resource functions

Finding 5, and `.cursor/rules/c17.mdc` §3. Nothing else in the tree changes.

**Files:**
- Modify: `src/umbriel_ipc.c:468-508` (`ipc_write_line`), `:569-634`
  (`ipc_connect_and_watch`)
- Test: `test/test_umbriel_ipc.c`

**Interfaces:**
- Consumes: nothing new.
- Produces: no signature change. `ipc_write_line` and `ipc_connect_and_watch` keep their
  behaviour and their error messages exactly.

- [ ] **Step 1: Write the failing tests**

- `test_write_line_frees_its_buffer_on_every_exit`: exercise the three false paths — a `NULL`
  `ipc->socket`, a `g_socket_send` that returns 0 (peer gone), and a full non-blocking send that
  reports an error other than `WOULD_BLOCK`. Assert false each time and that `err` carries the
  existing message. LeakSanitizer is the actual assertion: the buffer must not survive.
- `test_connect_and_watch_leaves_nothing_behind_when_connect_fails`: point the module at a path
  that exists but does not accept (`/dev/null` is not a socket, so it fails at connect), assert
  false, and assert the `GError` and both `GObject` refs are gone — proven by a clean
  `make test-asan`.

- [ ] **Step 2: Run them and confirm they pass today**

Run: `make test-asan`
Expected: pass. These tests exist so the restructure cannot leak where the four hand-written
`free(full)` calls used to be.

- [ ] **Step 3: Restructure `ipc_write_line`**

Declare `bool ok = false;` and `char *full = NULL;` at the top with the rest. Every `return
false;` becomes `goto cleanup;` and the success path sets `ok = true`. One `cleanup:` label at
the bottom does `free(full); return ok;`. Keep each branch's own `g_clear_error` and
`wnw_set_error` call where it is, since the messages differ.

- [ ] **Step 4: Restructure `ipc_connect_and_watch`**

Declare `addr`, `sock` and `gerr` at the top, `sock = NULL` and `addr = NULL` included. One
`cleanup:` label at the bottom does `g_object_unref(sock); g_object_unref(addr);` unconditionally,
which is safe because `g_object_unref(NULL)` is a no-op. On the success path, immediately after
`ipc->socket = sock;`, set `sock = NULL` so the label cannot drop the reference the `WnwIpc` now
owns — that line is what makes a single label correct here, and it gets a comment saying so.

- [ ] **Step 5: Verify**

Run: `make test && make test-asan`
Expected: unchanged counts, 0 failures, no `LeakSanitizer` report.
Run: `grep -n 'free(full)\|g_object_unref' src/umbriel_ipc.c` — Expected: one `free(full)` and
two `g_object_unref` lines total in those two functions.

- [ ] **Step 6: Commit**

```bash
git add src/umbriel_ipc.c test/test_umbriel_ipc.c
git commit -m "refactor: one cleanup label per multi-resource ipc function"
```

---

### Task 6: A lookup where the code iterates, and a join where it appends

Findings 6 and 8.

**Files:**
- Modify: `src/state.c` (add one getter), `src/state.h`, `src/select.c:78-93`, `:95-105`, `:160-167`
- Test: `test/test_state.c`, `test/test_select.c`

**Interfaces:**
- Consumes: `s->outputs` (the raw table, which includes disabled entries).
- Produces: `bool wnw_state_output_exists(const WnwState *s, const char *name);` in
  `src/state.h` — true for a disabled output, false for an unknown name, false for `NULL`
  arguments. Deletes `Probe` and `probe_output` from `src/select.c`.

- [ ] **Step 1: Write the failing tests**

- `test_output_exists_distinguishes_disabled_from_unknown` in `test/test_state.c`: seed one
  enabled and one disabled output; assert `wnw_state_output_exists` is true for both names, false
  for `"DP-9"`, and false for `NULL` state and `NULL` name.
- Keep `test_unknown_monitor_name_reports_known_names` (`test/test_select.c:272`) and
  `test_disabled_output_fails_the_selection` (`:323`) exactly as they are. They pin the two
  distinct log lines this task must preserve.

- [ ] **Step 2: Run them and confirm they fail**

Run: `make test`
Expected: `wnw_state_output_exists` undefined.

- [ ] **Step 3: Add the getter and use it**

`wnw_state_output_exists` is a `g_hash_table_lookup` on `s->outputs` returning
`found != NULL`, guarded like `wnw_state_output` at `src/state.c:206-215`. In
`src/select.c:160-167`, replace the `Probe` setup and the `wnw_state_each_output` call with one
`if (wnw_state_output_exists(s, monitor))` and delete `Probe` and `probe_output`. Keep both log
lines byte-identical, and keep the `LOGD` branch for a compositor that has named nothing yet.

- [ ] **Step 4: Replace the hand-rolled join**

In `known_outputs_list` (`src/select.c:78-93`), keep the `GPtrArray` and the sort, and replace
the `GString` loop with `return (char *)g_strjoinv(", ", (gchar **)names->pdata);` after
`g_ptr_array_free(names, TRUE)`. `GPtrArray` keeps its buffer `NULL`-terminated, which is what
`g_strjoinv` needs, and the names are borrowed from the state so nothing else is freed. The
caller's `g_free(known)` at `:177` is already the right release.

- [ ] **Step 5: Verify**

Run: `make test && make test-asan`
Expected: unchanged counts, 0 failures.
Run: `grep -n 'Probe\|probe_output' src/select.c` — Expected: no output.
Run: `grep -n 'the compositor has' src/select.c` — Expected: the same single line as before.

- [ ] **Step 6: Commit**

```bash
git add src/state.c src/state.h src/select.c test/test_state.c
git commit -m "refactor: look an output up directly and join its names in one call"
```

---

### Task 7: One success flag and one readable loop in the selection

Findings 7 and 9.

**Files:**
- Modify: `src/select.h` (drop `ok` from `WnwSelection`), `src/select.c:121-131`, `:205`, `:226`
- Test: `test/test_select.c:47`, `:272`, `:323`, `:348`, `:427`, `:451`

**Interfaces:**
- Consumes: nothing new.
- Produces: `WnwSelection` without an `ok` member. `wnw_select_monitor` keeps
  `bool wnw_select_monitor(WnwState *s, const char *monitor, WnwSelection *out)` as the single
  success signal.

- [ ] **Step 1: Move the six assertions first**

In `test/test_select.c`, capture `wnw_select_monitor`'s return value into a `bool selected` in
`test_live_strip_anchors_on_the_workspace_left_edge`,
`test_unknown_monitor_name_reports_known_names`, `test_disabled_output_fails_the_selection`,
`test_empty_workspace_is_ok_with_empty_lists`, `test_selecting_twice_rebuilds_the_lists` and
`test_null_arguments_are_refused`, and change each `TEST_ASSERT_TRUE/FALSE(sel.ok)` to assert on
`selected`. Leave every other assertion in those six tests alone.

- [ ] **Step 2: Verify the tests are now independent of the field**

Run: `make test`
Expected: pass, with `sel.ok` still present in the struct. This ordering means the deletion is
provably not what made the tests pass.

- [ ] **Step 3: Delete the field**

Remove `ok` from `WnwSelection` in `src/select.h`, `out->ok = true;` at `src/select.c:205` and
`out->ok = false;` at `:226`. Nothing else reads it: confirm with
`grep -rn '\->ok\|\.ok\b' src/ test/` before moving on.

- [ ] **Step 4: Make `measure` read as C**

Replace the `for (int list = 0; list < 2; list++)` loop and its ternary at `src/select.c:121-131`
with `const WnwWindowList *lists[2] = { &out->tiled, &out->floating };` before the loop and
`lists[list]` inside it. Same order, same accumulation, same result.

- [ ] **Step 5: Verify**

Run: `make test && make test-asan`
Expected: unchanged counts, 0 failures.
Run: `grep -n 'ok' src/select.h` — Expected: no `ok` member.

- [ ] **Step 6: Commit**

```bash
git add src/select.h src/select.c test/test_select.c
git commit -m "refactor: one success signal for a selection, one loop over the two lists"
```

---

### Task 8: One registry struct, and `bool` where `gboolean` was decorative

Findings 14 and 13.

**Files:**
- Modify: `src/cffi.c:28-31`, `:39-49` (`next_id`), `:44-49` (`lookup`), `:57-88`
  (`ensure_registry`), every later `g_state` / `g_ipc` / `g_instances` / `g_next_id` use in that
  file; `src/module.c:144` (`monitor_identity`)
- Test: `test/test_smoke.c` or the existing module-path tests; no new file

**Interfaces:**
- Consumes: nothing new.
- Produces: no public change. `monitor_identity` returns `bool` instead of `gboolean`, still
  `static`, still called only at `src/module.c:185`.

- [ ] **Step 1: Confirm the registry's current contract is pinned**

Run: `make test && grep -rn 'wbcffi_' test/ | head`
Expected: whatever coverage exists today passes unchanged. If no test reaches the CFFI surface
(it is in `GTK_SRC`, which the test binary does not link), say so in the commit message and rely
on `make all` plus a manual `make waybar` load check for this task only.

- [ ] **Step 2: Bundle the globals**

In `src/cffi.c`, replace the four file-scope variables with
`static struct { WnwState *state; WnwIpc *ipc; GHashTable *instances; uint64_t next_id; } reg = { NULL, NULL, NULL, 1 };`
and update every use: `next_id()` returns `reg.next_id++`, `lookup` reads `reg.instances`,
`ensure_registry` reads and writes `reg.state` / `reg.ipc` / `reg.instances`. Keep the existing
comments and the order of the checks, so the deferred-open behaviour and the
already-connected fast path are untouched.

- [ ] **Step 3: Change `monitor_identity`'s return type**

`static bool monitor_identity(GtkWidget *root, char **out_name, char **err)` in `src/module.c`,
with `return true;` at the end. Its body already returns `wnw_set_error(...)` for every failure,
which is `bool`. The caller at `:185` uses it as a plain condition and needs no change. Leave
every other `gboolean` in the file alone — they are GTK and GLib callback signatures.

- [ ] **Step 4: Verify**

Run: `make all && make test && make test-asan`
Expected: all three object sets build warning-free; unchanged test counts; 0 failures.
Run: `grep -n '^static .*g_state\|^static .*g_ipc\|^static .*g_instances\|^static .*g_next_id' src/cffi.c`
— Expected: no output.
Run: `nm -D --defined-only waybar-umbriel-windows-release.so | awk '{print $3}'` — Expected: the
six `wbcffi_*` names only.
Run: `make waybar` and confirm the bar draws, then quit it. This is the only task whose code is
not in the test binary, so this is its real check.

- [ ] **Step 5: Commit**

```bash
git add src/cffi.c src/module.c
git commit -m "refactor: one registry struct, and bool where gboolean was decorative"
```

---

## Left as the spec's builder choices

- Statement order inside `replace_table`'s loop, provided `swap` and its documented order are
  untouched and `fire_updates` still runs once per replace.
- Whether `test_payload.c` reuses `test/fixtures.h` or carries its own fixture block.
- Whether `own_strings` frees incrementally as it fails or in a second pass over the table.
- Whether the `EVENTS` walk is inline in `wnw_ipc_handle_line` or a small static helper.

## Final check before the branch is done

```bash
make clean && make all          # three objects, no ': error:' or ': warning:' lines
make test                       # 102 or more tests, 0 failures
make test-asan                  # same, and no sanitizer or leak report
nm -D --defined-only waybar-umbriel-windows-release.so
make waybar                     # bar draws both modes; quit cleanly
git log --oneline -8            # one commit per task
```

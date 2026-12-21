# Umbriel C17 idiom refactor — design

Date: 2026-11-18. Refactors the 14 findings from the 2026-11-18 Go-idiom audit of the C
module. Changes no behaviour the operator, the bar, or Umbriel can see. The original port
design is `2026-11-17-umbriel-c-rewrite-design.md`; nothing here reopens it.

## Intent and why

The C module is a port of a Go module, and the shapes are still Go's. The cost is concrete
rather than aesthetic: the shape of one Umbriel snapshot type is written out in four places
(the field reads, the `strings_ok` list, a hand-written free cascade in the decoder, and the
hash table's value-free function), so adding one string to `WnwWindow` means finding all
four, and the two easiest to miss leak instead of crashing. Three near-identical decode
functions, three near-identical dispatch functions and three near-identical state replaces
each carry a copy of the same loop, and one of the three carries the lifetime rule the whole
file depends on. An empty snapshot, a non-object array element, and a partially-read window
object are all handled three slightly different ways.

Make the code say what it means in C, so the next change to a snapshot type is one line in
one table, and so the places that own a resource own it in one place a reviewer can check.

## Goals

- One array type per payload family, returned by value, so `(pointer, size_t *n)` pairs stop
  crossing module boundaries.
- One source of truth for the three snapshot types' shape: their string fields, how they are
  read from JSON, and how they are freed, all in one file.
- Event dispatch driven by a table, the way `src/config.c` already drives config keys.
- One `replace` implementation in `src/state.c` instead of three, so the documented
  install-fire-free order has exactly one copy.
- `goto cleanup` in the two functions that acquire more than one resource, as
  `.cursor/rules/c17.mdc` §3 asks for and the tree currently does not do anywhere.
- A dead second success flag deleted, a hash lookup that iterates the table replaced by a
  lookup, a hand-rolled `strings.Join` replaced by the GLib call.
- Roughly 175 lines out, no new dependencies, and one new source pair.
- All 102 tests still pass, plus new ones pinning the cases that are handled inconsistently
  today. `make test` and `make test-asan` green at every commit.

## Non-goals

- Not switching allocators. `malloc`/`calloc`/`strdup`/`free` stay the allocator for payload
  objects, and a failed allocation still skips that one item rather than aborting. The owner
  chose this.
- Not changing what the bar draws, logs, or sends. No user-visible string, config key, CSS
  class, tooltip, or action wire format changes, including the exact text of every error
  message.
- Not changing the snapshot swap order in `src/state.c:104-127`, which is documented and
  load-bearing.
- Not touching `gboolean` in GTK or GLib callback signatures, where the type is required.
- Not splitting `src/module.c`, which is 1034 lines and is on the list for a different day.
- Not touching `vendor/`.

## Anti-goals

- A generic JSON binding layer, a reflection-ish field descriptor with int, bool and box
  kinds, or any abstraction with one caller. The tables cover string fields only, because
  string fields are the only ones that need a matching free.
- A refactor that is only visible in the tests: tests must keep asserting behaviour, not the
  new structure.
- A plan that needs a behaviour change to be convenient. Where the idiomatic-C form would
  change an observable, this design keeps the observable and takes the smaller win.

## Constraints

- `CFLAGS := -std=c17 -D_DEFAULT_SOURCE -Wall -Wextra -Wpedantic -Werror -fPIC -MMD -MP`, and
  it stays warning-free for every object set: dev, debug, release, asan, and the test binary.
- `-Wno-unused-parameter` stays off. Nothing reintroduces it.
- `src/payload.c` must include no `gtk/` header, so it lands in `GTK_FREE_SRC` and links into
  the test binary. That link-isolation is deliberate: `make test` must fail to link if tested
  code ever reaches GTK.
- The dynamic symbol table stays at the six `wbcffi_*` symbols in `src/exports.map`.
- Every payload allocation stays `sizeof(*ptr)` sized, per `.cursor/rules/c17.mdc` §3.
- `make test` runs 102 tests today; the count may rise, never fall, and failures stay at 0.

## Approaches

1. **Signature first, one plan (chosen).** Land the array-by-value signature before the
   dedup, so the decode, dispatch and state trio is rewritten once, on the signature it keeps,
   and the 34 test call sites move once. Trades the largest diff up front for every later diff
   being small and independent.
2. **Dedup first, one plan.** Land the three dedups on today's `(ptr, size_t *n)` signatures
   and the array signature last. Smaller, calmer first diff and the dedup value arrives
   earlier, but the trio and the 34 test call sites are rewritten twice.
3. **Two specs, two plans.** The payload pipeline (array type, payload file, dispatch,
   replace) as one reviewable change, and the `select.c` / `cffi.c` / `module.c` cleanups as a
   second. Each half is reviewable and shippable alone. Costs a second design doc, a second
   plan, and a second review pass, for two halves that share no test fixture.

Option 1 was picked by the owner, because the shared signatures are what four of the findings
depend on and settling them first makes each remaining task independent.

## The how

### One array type per payload family

Declared in `src/state.h`, next to the element structs they hold, because `wnw_state_replace_*`
is a `state.h` signature and it must not need `payload.h`:

```c
/* A decoded snapshot: a malloc'd array of n pointers, or { NULL, 0 } for an empty one.
 * wnw_state_replace_* takes it, and zeroes it, so the caller cannot use it twice. */
typedef struct { WnwWindow **items; size_t n; } WnwWindowArray;
typedef struct { WnwWorkspace **items; size_t n; } WnwWorkspaceArray;
typedef struct { WnwOutput **items; size_t n; } WnwOutputArray;
```

`WnwWindowList` in `src/select.h` stays exactly as it is. It is the same shape, and reusing it
here was the audit's suggestion, but it is wrong: its `items` buffer comes from a `GPtrArray`
and is released with `g_free` at `src/select.c:215-216`, while a decoded array is `malloc`'d
and released with `free`. One struct name covering two allocators is the hazard this refactor
is meant to remove, not spread. Two named types with one comment each is the cheaper answer.

The decoders become:

```c
WnwWindowArray wnw_decode_windows(const cJSON *data);
WnwWorkspaceArray wnw_decode_workspaces(const cJSON *data);
WnwOutputArray wnw_decode_outputs(const cJSON *data);
```

with `data` required to be a JSON array, checked by the caller. The `cJSON_IsArray` guard moves
up into the dispatcher, which is where the `cJSON` value is in hand and where the
`"… snapshot has no data array"` message is already written, so that message survives
unchanged and the guard stops being written three times. This is what lets `NULL` stop meaning
two things: an empty array now returns `{ NULL, 0 }` without allocating, which deletes the
`malloc(count > 0 ? count : 1)` guard from all three decoders with no observable change,
because the dispatcher no longer reads `NULL` as an error.

`wnw_state_replace_*` takes the array through a pointer and zeroes it:

```c
void wnw_state_replace_windows(WnwState *s, WnwWindowArray *items);
```

so the ownership transfer `src/state.h:55-58` currently only describes in prose is visible in
the signature and cannot be used twice by accident.

### The payload shape lives in one file

New `src/payload.c` and `src/payload.h`, and nothing else. It owns the three snapshot types end
to end: how a struct is read out of a `cJSON` object, and how it is freed.

```c
/* src/payload.h */
void wnw_window_free(WnwWindow *w);
void wnw_workspace_free(WnwWorkspace *ws);
void wnw_output_free(WnwOutput *o);
/* data must be a JSON array. */
WnwWindowArray wnw_decode_windows(const cJSON *data);
WnwWorkspaceArray wnw_decode_workspaces(const cJSON *data);
WnwOutputArray wnw_decode_outputs(const cJSON *data);
```

Inside, one table per family lists the string fields, and two functions work off the tables:

```c
typedef struct { const char *key; size_t offset; } StrField;
static const StrField WINDOW_STRS[] = {
    { "id", offsetof(WnwWindow, id) },
    { "workspace", offsetof(WnwWindow, workspace) },
    { "output", offsetof(WnwWindow, output) },
    { "app_id", offsetof(WnwWindow, app_id) },
    { "title", offsetof(WnwWindow, title) },
    { "scratchpad", offsetof(WnwWindow, scratchpad) },
};
/* Read each member into item. On a failed strdup, free what was already read and
 * return false; the caller still owns the struct itself. */
static bool own_strings(void *item, const cJSON *j, const StrField *f, size_t n);
static void free_strings(void *item, const StrField *f, size_t n);
```

The JSON key is written out rather than generated from the member name with `#member`, because
a future rename of the C member must not silently rename the wire format. The `offsetof`
pattern is the one `src/config.c:326-333` and `:403` already use, so this adds no new idea to
the tree.

`strings_ok` and its three call sites go away: `own_strings` reports the same failure at the
same point, and frees the partial read itself, so the three hand-written free cascades in the
decoders go away with it. `own()` stays as the one place `strdup` is called for a payload
string. `free_window`, `free_workspace` and `free_output` move from `src/state.c` to
`src/payload.c` and shrink to `free_strings(...)` plus `free(...)`, so allocation and release
of a payload object live in the same translation unit — which is most of what finding 4 asked
for, without changing allocators. `src/state.c` passes them to `table_new` with a
`(GDestroyNotify)` cast, the same cast it already uses for plain `free` at `src/state.c:71`.

`src/umbriel_ipc.c` loses its `---- decoders ----` section (about 160 lines) and keeps framing,
dispatch, actions and the socket. `test/test_umbriel_ipc.c` keeps the socket and framing tests;
the decode tests move to a new `test/test_payload.c`, registered in `test/suites.h` and
`test/main.c` the way the other nine suites are.

`src/payload.c` must be added to the `GTK_FREE_SRC` list in the Makefile, which is an explicit
list of names and does not pick up new files by itself.

### Event dispatch is a table

The three `apply_*` functions stay, because the three array types are genuinely different and
folding them into one would need a type-punned struct. What goes is the `strcmp` chain at
`src/umbriel_ipc.c:372-380`:

```c
static const struct { const char *event; bool (*apply)(WnwState *, const cJSON *, char **); }
    EVENTS[] = {
        { "windows", apply_windows },
        { "workspaces", apply_workspaces },
        { "outputs", apply_outputs },
    };
```

`wnw_ipc_handle_line` walks `EVENTS` with the same `sizeof / sizeof` loop `src/config.c:351`
uses, and an event name that matches nothing still falls through to the existing
`LOGT("umbriel: ignoring %s event", name)`. Each `apply_*` keeps its own error string, so all
three messages are byte-identical to today's.

### One replace

`src/state.c` gets one implementation:

```c
/* Return the key item belongs under, or NULL to have item freed and skipped. */
typedef const char *(*key_of_fn)(void *item, WnwState *s);
static void replace_table(WnwState *s, GHashTable **slot, GDestroyNotify free_item,
                          key_of_fn key_of, void **items, size_t n);
```

`key_of` is where the three families differ: windows set `has_id` and rewrite `id` to a
synthetic `#N` from `s->synthetic` when Umbriel gave none, and return `NULL` if that `strdup`
fails; workspaces return `NULL` when `id` is absent; outputs return `NULL` when `name` is
absent. The three public functions become thin wrappers that cast their array's `items` to
`void **`, call `replace_table`, and zero the caller's array. `void **` rather than a type-pun
is deliberate, and matches how GLib itself passes element-agnostic arrays.

`replace_table` also settles the nil-guard placement: it checks `items == NULL` once before the
loop instead of re-testing it in the loop condition three times over.

### goto cleanup

Two functions, and only these, are the ones that hold more than one resource:

- `ipc_write_line` (`src/umbriel_ipc.c:468-508`) writes `free(full)` on four exits. One
  `cleanup:` label, `full` declared and initialised at the top, every `return` becoming a
  `goto cleanup` with the result set first.
- `ipc_connect_and_watch` (`src/umbriel_ipc.c:569-634`) writes `g_object_unref(addr)` on three
  paths and `g_object_unref(sock)` on one. The single label must not over-free on the success
  path, where `sock` must survive because `ipc->socket` takes it, so the success path sets
  `sock = NULL` immediately after `ipc->socket = sock;` and the label unrefs both
  unconditionally. `addr` is unreferenced on every path today, so that half needs no flag.

The `GError *gerr` locals stay as they are: `g_clear_error` is already idempotent and each
branch's message differs.

### select.c: a lookup, a join, one flag, one readable loop

- `wnw_state_output_exists(const WnwState *s, const char *name)` is added to `src/state.c` and
  does one `g_hash_table_lookup` on the raw `outputs` table, so it sees disabled entries the
  way `wnw_state_each_output` does. `Probe` and `probe_output` (`src/select.c:95-105`) and the
  iterator call at `:165` are deleted. The two distinct log lines for "disabled" and "typo"
  must come out exactly as they read today.
- `known_outputs_list` (`src/select.c:78-93`) keeps the `GPtrArray` and the sort and replaces
  the append-with-separator loop with one `g_strjoinv(", ", (gchar **)names->pdata)`.
  `GPtrArray` keeps its element buffer `NULL`-terminated, which is what `g_strjoinv` needs, and
  the names are borrowed from the state, so nothing else changes.
- `WnwSelection.ok` is deleted. It has no reader in production code — only
  `test/test_select.c:47,272,323,348,427,451` assert on it — and `wnw_select_monitor` already
  returns the same truth. `out->ok = true` at `:205` and `out->ok = false` at `:226` go away,
  and the six assertions move to the return value. The struct field that made a stale
  selection look usable to a caller that forgot to check the return value stops existing.
- `measure` (`src/select.c:121-131`) stops choosing between `&out->tiled` and
  `&out->floating` with a ternary inside the loop body and iterates a
  `const WnwWindowList *lists[2]` built before the loop.

### cffi.c registry and one gboolean

The four file-scope mutable globals at `src/cffi.c:28-31` become one
`static struct { WnwState *state; WnwIpc *ipc; GHashTable *instances; uint64_t next_id; } reg;`
so the registry has one initialisation point and `ensure_registry` asks one question. Names and
behaviour are otherwise untouched, including the ids handed to Waybar as pointers.

`monitor_identity` (`src/module.c:144`) returns `bool` rather than `gboolean`. Its only caller
(`src/module.c:185`) already uses it as a plain condition, and the value comes from
`wnw_set_error`, which is `bool`. Every other `gboolean` in the file is a GTK or GLib callback
signature and stays.

## Test strategy

Behaviour, not structure. The existing 102 tests are the contract: each task keeps them green,
and the only test edits are (a) the mechanical `(ptr, &n)` to array change, (b) the decode
tests moving to their own suite, and (c) the six `sel.ok` assertions moving to the return value.
New tests pin the cases the audit found handled three different ways, so the shared
implementation is proven on the widest input rather than the easiest:

- a `data` array whose elements are not objects, for each of the three families;
- an empty `data` array: the table is cleared, and no `"no data array"` message is logged;
- a `data` member that is not an array: the existing message, unchanged;
- a window whose `id` is `""`, which still gets a synthetic `#N` key and `has_id == false`;
- duplicate ids in one snapshot: last wins, the earlier one is freed (LeakSanitizer proves the
  free, the existing count assertion proves the win);
- a snapshot where a string field's allocation fails, which must leave no partially-owned
  struct — driven through `g_set_mem_functions`-free means where possible, otherwise asserted
  by the `own_strings` contract directly.

## What is left to the builder

- The exact order of statements inside `replace_table`'s loop, provided the documented
  install-fire-free order in `swap` is untouched and `fire_updates` still runs once per replace.
- Whether `test_payload.c` reuses `test/fixtures.h` or gains its own fixture block.
- Whether `own_strings` frees as it fails or frees in a second pass over the table.
- Local naming inside the new payload file, provided the public names above are exactly these.
- Whether the `EVENTS` loop lives inline in `wnw_ipc_handle_line` or in a small static helper.

## Settled by the builder check, as the builder's call

- The three `replace_*` wrappers pass their array's `items` to `replace_table` as `void **` with
  a cast. ISO C does not promise a `WnwWindow **` to `void **` round trip, but no target this
  module builds for has a different representation, and the tree already casts the other way at
  `src/select.c:59` on a `g_ptr_array_free` result. A comment at `replace_table` records it.
- `src/payload.h` includes `cJSON.h`, since its decoder signatures name `const cJSON *`. cJSON
  is vendored and GTK-free, so this keeps `payload.c` in the unit-tested group.
- `own()` moves to `src/payload.c`. Verified: its only callers are the three decoders, at
  `src/umbriel_ipc.c:165-170`, `:230-232` and the outputs decoder.
- `wnw_state_output_exists` guards `s == NULL` and `name == NULL` the way its neighbours in
  `src/state.c` do, and returns false.

## Settled while writing this document

- `WnwWindowList` is not reused for decoded arrays, against the audit's own suggestion, because
  its buffer is GLib-allocated and a decoded array is `malloc`'d. Corrected here rather than
  spread.
- The three `apply_*` functions survive as three functions; only the `strcmp` chain becomes a
  table. Collapsing them would need a type-punned array struct, which trades one Go-shaped
  shortcut for a C-shaped one.
- The decode functions move to `src/payload.c` rather than being table-ified in place, so a
  snapshot type's read and free sit in one file. This adds one source pair and removes about
  160 lines from `src/umbriel_ipc.c`, which currently does framing, dispatch, actions and
  decoding in 745 lines.
- Finding 11 stays in scope after all. The audit called it a behaviour change because `NULL`
  currently means both "no data array" and "empty"; once the array check moves to the
  dispatcher, returning `{ NULL, 0 }` for an empty array is unobservable and the guard goes.
- Finding 7 resolves by deleting `WnwSelection.ok` and keeping the `bool` return, since no
  production code reads the field.
- Findings 10 and 11 land inside the tasks that already touch their lines rather than as
  separate tasks, and findings 6, 8, 9, 7, 13 and 14 are grouped into two small tasks by file.

## Settled by the owner on 2026-11-18 review

- Zero behaviour change. `malloc`/`free` stay the payload allocator, a failed allocation still
  skips that one item rather than aborting, `own()` and `own_strings` keep their `NULL` checks,
  and `src/state.h`'s allocator note stays — shortened, now that one file both allocates and
  frees a payload object.
- Signature first, one spec and one plan, in that order: array type, payload file, dispatch
  table, one replace, then the cleanups.
- `src/payload.c` is added, and the layering table in `2026-11-17-umbriel-c-rewrite-design.md`
  is amended in the same change: `src/payload.c/.h` gains "snapshot struct read and free, the
  three string-field tables", and `src/umbriel_ipc.c/.h` keeps "socket path, dial, GSource,
  framing, subscribe, wire encode". The mechanical rule is unchanged — no `gtk/` header in the
  first group — and `src/payload.c` joins that group.

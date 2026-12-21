/* Umbriel window-minimap module for Waybar — config defaults, per-key parse, ERE rules. */
#include "config.h"

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jsonc.h"
#include "log.h"

void wnw_config_init(WnwConfig *c) {
    memset(c, 0, sizeof *c);

    c->mode = WNW_MODE_GRAPHICAL;
    c->show_floating = WNW_FLOAT_AUTO;
    c->floating_position = WNW_FLOAT_POS_RIGHT;
    c->minimum_size = 1;
    c->spacing = 1;

    /* The one layout the minimap has anything to say about, by default. Out of memory
     * leaves the list empty, which draws nothing instead of crashing a bar that is
     * already failing to allocate. */
    c->layouts = calloc(1, sizeof *c->layouts);
    if (c->layouts != NULL) {
        c->layouts[0] = strdup("scrolling");
        if (c->layouts[0] != NULL) {
            c->n_layouts = 1;
        }
    }

    /* Neither bool is set here: the memset above is their default, not an omission,
     * and a bool has no heap string to give free a rule to follow. */

    /*
     * Defaults are heap copies, including the empty ones, so wnw_config_free has
     * exactly one rule for every string in the struct.
     */
    c->on_tile_click = strdup("window-focus");
    c->on_tile_middle_click = strdup("window-close");
    c->on_tile_right_click = strdup("");

    c->symbols.unfocused = strdup("⋅");
    c->symbols.focused = strdup("⊙");
    c->symbols.unfocused_floating = strdup("∗");
    c->symbols.focused_floating = strdup("⊛");
    c->symbols.empty = strdup("");
}

/*
 * The one way a rule is released: both the whole config and a rejected new rule set
 * go through here, so a field added to WnwWindowRule cannot be freed in one place and
 * leaked in the other.
 */
static void rule_clear(WnwWindowRule *rule) {
    if (rule->app_id != NULL) {
        regfree(rule->app_id);
        free(rule->app_id);
        rule->app_id = NULL;
    }
    if (rule->title != NULL) {
        regfree(rule->title);
        free(rule->title);
        rule->title = NULL;
    }
    free(rule->cls);
    free(rule->icon);
    rule->cls = NULL;
    rule->icon = NULL;
    rule->cont = false;
}

/* Safe on a partially filled array: every slot is either complete or zeroed. */
static void rules_free(WnwWindowRule *rules, size_t n) {
    for (size_t i = 0; i < n; i++)
        rule_clear(&rules[i]);
    free(rules);
}

/* The layouts Umbriel has, as the IPC spells them. One table for the check that
 * accepts a name and for the words the refusal tells the operator, so a name added
 * here cannot be missing from the message that names what is valid. */
static const char *const LAYOUT_NAMES[] = { "scrolling", "dwindle", "master", "stacking" };

static bool layout_known(const char *name) {
    for (size_t i = 0; i < sizeof LAYOUT_NAMES / sizeof LAYOUT_NAMES[0]; i++) {
        if (strcmp(name, LAYOUT_NAMES[i]) == 0) {
            return true;
        }
    }
    return false;
}

/* "scrolling, dwindling, master, or stacking" -- built from the table above. */
static void layout_names(char *buf, size_t size) {
    const size_t n = sizeof LAYOUT_NAMES / sizeof LAYOUT_NAMES[0];
    size_t used = 0;

    buf[0] = '\0';
    for (size_t i = 0; i < n && used + 1 < size; i++) {
        int wrote = snprintf(buf + used, size - used, "%s%s", i ? (i + 1 == n ? ", or " : ", ") : "",
                             LAYOUT_NAMES[i]);
        if (wrote < 0 || (size_t)wrote >= size - used) {
            break;
        }
        used += (size_t)wrote;
    }
}

/* Safe on a partially filled list, the way rules_free is. */
static void layouts_free(char **list, size_t n) {
    if (list == NULL) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        free(list[i]);
    }
    free(list);
}

void wnw_config_free(WnwConfig *c) {
    if (c == NULL)
        return;

    free(c->on_tile_click);
    free(c->on_tile_middle_click);
    free(c->on_tile_right_click);
    c->on_tile_click = NULL;
    c->on_tile_middle_click = NULL;
    c->on_tile_right_click = NULL;

    free(c->symbols.unfocused);
    free(c->symbols.focused);
    free(c->symbols.unfocused_floating);
    free(c->symbols.focused_floating);
    free(c->symbols.empty);
    memset(&c->symbols, 0, sizeof c->symbols);

    rules_free(c->rules, c->n_rules);
    c->rules = NULL;
    c->n_rules = 0;

    layouts_free(c->layouts, c->n_layouts);
    c->layouts = NULL;
    c->n_layouts = 0;
}

bool wnw_config_has_layout(const WnwConfig *c, const char *layout) {
    if (c == NULL || layout == NULL) {
        return false;
    }
    for (size_t i = 0; i < c->n_layouts; i++) {
        if (c->layouts[i] != NULL && strcmp(c->layouts[i], layout) == 0) {
            return true;
        }
    }
    return false;
}

/*
 * Replaces *field with a copy of value. The copy comes first because value is
 * often the field itself: jsonc_str hands back its fallback, which here is the
 * value already stored.
 */
static bool set_string(char **field, const char *value, char **err) {
    char *copy = strdup(value);
    if (copy == NULL)
        return wnw_set_error(err, "out of memory");

    free(*field);
    *field = copy;
    return true;
}

/* The same, for a rule field where an absent value stays NULL instead of "". */
static bool set_string_or_null(char **field, const char *value, char **err) {
    if (value == NULL) {
        *field = NULL;
        return true;
    }
    return set_string(field, value, err);
}

/*
 * The floors that keep a negative minimum-size or spacing out of the sizing
 * arithmetic later on. Every write of these members passes through here, so a
 * single-key entry cannot smuggle one in. The clamp is unconditional, and only
 * the explanation is debug-only, so release builds get the same numbers with no
 * message.
 */
static void clamp_floors(WnwConfig *c) {
    if (c->minimum_size < 1) {
        LOGD("minimum-size must be at least 1, setting to 1");
        c->minimum_size = 1;
    }
    if (c->spacing < 0) {
        LOGD("spacing must be at least 0, setting to 0");
        c->spacing = 0;
    }
    if (c->icon_min_size < 0) {
        LOGD("icon-minimum-size must be at least 0, setting to 0");
        c->icon_min_size = 0;
    }
    /* A negative cap is not "a very small minimap", it is a mistake, and 0 is the value
     * that means "no cap" -- so a negative one means that too rather than nothing drawn. */
    if (c->max_height < 0) {
        LOGD("max-height must be at least 0, setting to 0");
        c->max_height = 0;
    }
}

/* A whole number and nothing else: an empty string, trailing junk, or a value
 * outside int is refused rather than truncated. */
static bool parse_int(const char *value, int *out) {
    if (value[0] == '\0')
        return false;

    errno = 0;
    char *end = NULL;
    const long parsed = strtol(value, &end, 10);
    if (end == value || *end != '\0')
        return false;
    if (errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX)
        return false;

    *out = (int)parsed;
    return true;
}

/* Comment-stripped JSON, or NULL when the text is not JSON. The tree owns its
 * own copies, so the stripped buffer is released here. */
static cJSON *parse_json(const char *value) {
    char *clean = jsonc_strip_comments(value);
    if (clean == NULL)
        return NULL;

    cJSON *root = cJSON_Parse(clean);
    free(clean);
    return root;
}

/*
 * One rule pattern, compiled as POSIX ERE — the syntax the config documents, so a
 * bracket class such as [[:digit:]] and a plain plus are what a person's rules use.
 * An absent or empty pattern is NULL, meaning no constraint, rather than a pattern
 * that matches nothing. The message carries
 * both the reason and the pattern, because a config with six rules and one bad
 * pattern has to say which one broke.
 */
static bool compile_pattern(const char *key, const char *pattern, regex_t **out, char **err) {
    *out = NULL;
    if (pattern == NULL || pattern[0] == '\0')
        return true;

    regex_t compiled;
    const int rc = regcomp(&compiled, pattern, REG_EXTENDED | REG_NOSUB);
    if (rc != 0) {
        char reason[256];
        regerror(rc, &compiled, reason, sizeof reason);
        return wnw_set_error(err, "invalid %s regex: %s: `%s`", key, reason, pattern);
    }

    regex_t *heap = malloc(sizeof *heap);
    if (heap == NULL) {
        regfree(&compiled);
        return wnw_set_error(err, "out of memory");
    }

    /* The struct copy transfers the compiled program; only regfree releases it. */
    *heap = compiled;
    *out = heap;
    return true;
}

static bool read_rule(const cJSON *item, WnwWindowRule *rule, char **err) {
    if (!cJSON_IsObject(item))
        return wnw_set_error(err, "error unmarshaling config: each rule must be a JSON object");

    if (!compile_pattern("app-id", jsonc_str(item, "app-id", NULL), &rule->app_id, err))
        return false;
    if (!compile_pattern("title", jsonc_str(item, "title", NULL), &rule->title, err))
        return false;
    if (!set_string_or_null(&rule->cls, jsonc_str(item, "class", NULL), err))
        return false;
    if (!set_string_or_null(&rule->icon, jsonc_str(item, "icon", NULL), err))
        return false;

    rule->cont = jsonc_bool(item, "continue", false);
    return true;
}

/* Builds the whole new rule set before releasing the old one, so a rule that
 * fails to compile leaves the config exactly as it was. */
static bool apply_rules(WnwConfig *c, const char *value, char **err) {
    cJSON *root = parse_json(value);
    if (root == NULL)
        return wnw_set_error(err, "error unmarshaling config: malformed JSON");
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return wnw_set_error(err, "error unmarshaling config: rules must be a JSON array");
    }

    const int count = cJSON_GetArraySize(root);
    WnwWindowRule *fresh = NULL;
    if (count > 0) {
        fresh = calloc((size_t)count, sizeof *fresh);
        if (fresh == NULL) {
            cJSON_Delete(root);
            return wnw_set_error(err, "out of memory");
        }
    }

    bool ok = true;
    for (int i = 0; ok && i < count; i++)
        ok = read_rule(cJSON_GetArrayItem(root, i), &fresh[i], err);
    cJSON_Delete(root);

    if (ok) {
        rules_free(c->rules, c->n_rules);
        c->rules = fresh;
        c->n_rules = (size_t)count;
    } else {
        rules_free(fresh, (size_t)count);
    }
    return ok;
}

/* Builds the whole new list before releasing the old one, in the shape apply_rules
 * uses: a name this module does not know leaves the config exactly as it was. */
static bool apply_layouts(WnwConfig *c, const char *value, char **err) {
    cJSON *root = parse_json(value);
    if (root == NULL)
        return wnw_set_error(err, "error unmarshaling config: malformed JSON");
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return wnw_set_error(err, "error unmarshaling config: layouts must be a JSON array");
    }

    const int count = cJSON_GetArraySize(root);
    char **fresh = NULL;

    if (count > 0) {
        fresh = calloc((size_t)count, sizeof *fresh);
        if (fresh == NULL) {
            cJSON_Delete(root);
            return wnw_set_error(err, "out of memory");
        }
    }

    bool ok = true;
    for (int i = 0; ok && i < count; i++) {
        const cJSON *item = cJSON_GetArrayItem(root, i);
        if (!cJSON_IsString(item)) {
            wnw_set_error(err, "error unmarshaling config: layouts must be an array of strings");
            ok = false;
            break;
        }
        if (!layout_known(item->valuestring)) {
            char names[128];

            layout_names(names, sizeof names);
            wnw_set_error(err, "error unmarshaling config: unknown layout %s (expected %s)",
                          item->valuestring, names);
            ok = false;
            break;
        }
        fresh[i] = strdup(item->valuestring);
        if (fresh[i] == NULL) {
            cJSON_Delete(root);
            layouts_free(fresh, (size_t)count);
            return wnw_set_error(err, "out of memory");
        }
    }
    cJSON_Delete(root);

    if (ok) {
        layouts_free(c->layouts, c->n_layouts);
        c->layouts = fresh;
        c->n_layouts = (size_t)count;
    } else {
        layouts_free(fresh, (size_t)count);
    }
    return ok;
}

/*
 * The five documented symbol names. One the object leaves out keeps the value it
 * already had, so a second entry refines a config instead of blanking it.
 */
static bool apply_symbols(WnwConfig *c, const char *value, char **err) {
    cJSON *root = parse_json(value);
    if (root == NULL)
        return wnw_set_error(err, "error unmarshaling config: malformed JSON");
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return wnw_set_error(err, "error unmarshaling config: symbols must be a JSON object");
    }

    struct slot {
        const char *key;
        char **field;
    };
    const struct slot slots[] = {
        { "unfocused", &c->symbols.unfocused },
        { "focused", &c->symbols.focused },
        { "unfocused-floating", &c->symbols.unfocused_floating },
        { "focused-floating", &c->symbols.focused_floating },
        { "empty", &c->symbols.empty },
    };

    bool ok = true;
    for (size_t i = 0; ok && i < sizeof slots / sizeof slots[0]; i++)
        ok = set_string(slots[i].field, jsonc_str(root, slots[i].key, *slots[i].field), err);

    cJSON_Delete(root);
    return ok;
}

enum kind { KIND_ENUM, KIND_BOOL, KIND_INT, KIND_ACTION, KIND_LAYOUTS, KIND_SYMBOLS, KIND_RULES };

/* One accepted spelling of an enum config value, and what it sets. Terminated by a
 * NULL text so the table carries its own length. */
struct enum_val {
    const char *text;
    int value;
};

struct key_spec {
    const char *key;
    enum kind kind;
    /* The WnwConfig member this key writes, for the kinds that name one of
     * several same-typed members. The macros below keep member and kind paired. */
    size_t offset;
    /* KIND_ENUM only: the words the key accepts, and the refusal for a word that is
     * none of them. The refusal is written out rather than built from the table, so
     * that a key can be added without rewording the other two -- mode has never had
     * the word "value" in it, and an operator reads these. */
    const struct enum_val *vals;
    const char *refusal;
};

/* Designated initializers throughout: a row names the fields it sets, so adding a
 * field to key_spec cannot silently leave one uninitialised in the other kinds. */
#define INT_KEY(name, member) { .key = name, .kind = KIND_INT, .offset = offsetof(WnwConfig, member) }
#define BOOL_KEY(name, member) { .key = name, .kind = KIND_BOOL, .offset = offsetof(WnwConfig, member) }
#define ACTION_KEY(name, member) { .key = name, .kind = KIND_ACTION, .offset = offsetof(WnwConfig, member) }
#define ENUM_KEY(name, member, vals_, refusal_)                                                              \
    { .key = name,                                                                                           \
      .kind = KIND_ENUM,                                                                                     \
      .offset = offsetof(WnwConfig, member),                                                                 \
      .vals = vals_,                                                                                         \
      .refusal = refusal_ }

static const struct enum_val MODE_VALS[] = {
    { "graphical", WNW_MODE_GRAPHICAL },
    { "text", WNW_MODE_TEXT },
    { NULL, 0 },
};

static const struct enum_val SHOW_FLOATING_VALS[] = {
    { "always", WNW_FLOAT_ALWAYS },
    { "auto", WNW_FLOAT_AUTO },
    { "never", WNW_FLOAT_NEVER },
    { NULL, 0 },
};

static const struct enum_val FLOATING_POSITION_VALS[] = {
    { "left", WNW_FLOAT_POS_LEFT },
    { "right", WNW_FLOAT_POS_RIGHT },
    { NULL, 0 },
};

/* Every key the module reads. Anything else is refused, because a typo in a
 * config is worth a log line. */
static const struct key_spec KEYS[] = {
    ENUM_KEY("mode", mode, MODE_VALS, "unknown mode %s (expected text or graphical)"),
    ENUM_KEY("show-floating", show_floating, SHOW_FLOATING_VALS,
             "unknown show-floating value %s (expected always, auto, or never)"),
    ENUM_KEY("floating-position", floating_position, FLOATING_POSITION_VALS,
             "unknown floating-position value %s (expected left or right)"),
    BOOL_KEY("hide-when-all-visible", hide_when_all_visible),
    INT_KEY("minimum-size", minimum_size),
    INT_KEY("spacing", spacing),
    INT_KEY("icon-minimum-size", icon_min_size),
    INT_KEY("column-borders", column_borders),
    INT_KEY("floating-borders", floating_borders),
    INT_KEY("max-height", max_height),
    ACTION_KEY("on-tile-click", on_tile_click),
    ACTION_KEY("on-tile-middle-click", on_tile_middle_click),
    ACTION_KEY("on-tile-right-click", on_tile_right_click),
    { .key = "symbols", .kind = KIND_SYMBOLS },
    { .key = "rules", .kind = KIND_RULES },
    { .key = "layouts", .kind = KIND_LAYOUTS },
};

static const struct key_spec *find_spec(const char *key) {
    for (size_t i = 0; i < sizeof KEYS / sizeof KEYS[0]; i++) {
        if (strcmp(KEYS[i].key, key) == 0)
            return &KEYS[i];
    }
    return NULL;
}

static bool apply_spec(WnwConfig *c, const struct key_spec *spec, const char *value, char **err) {
    switch (spec->kind) {
    case KIND_ENUM: {
        const struct enum_val *v;

        for (v = spec->vals; v->text != NULL; v++) {
            if (strcmp(value, v->text) == 0) {
                *(int *)((char *)c + spec->offset) = v->value;
                return true;
            }
        }
        return wnw_set_error(err, spec->refusal, value);
    }

    case KIND_INT: {
        int parsed = 0;
        if (!parse_int(value, &parsed))
            return wnw_set_error(err, "invalid %s value %s (expected an integer)", spec->key, value);
        *(int *)((char *)c + spec->offset) = parsed;
        clamp_floors(c);
        return true;
    }

    /* Exactly the two JSON spellings, and nothing else: "1" and "yes" are the words
     * that quietly mean something else in someone else's config. */
    case KIND_BOOL: {
        if (strcmp(value, "true") == 0) {
            *(bool *)((char *)c + spec->offset) = true;
            return true;
        }
        if (strcmp(value, "false") == 0) {
            *(bool *)((char *)c + spec->offset) = false;
            return true;
        }
        return wnw_set_error(err, "invalid %s value %s (expected true or false)", spec->key, value);
    }

    case KIND_ACTION:
        return set_string((char **)((char *)c + spec->offset), value, err);

    case KIND_SYMBOLS:
        return apply_symbols(c, value, err);

    case KIND_RULES:
        return apply_rules(c, value, err);

    case KIND_LAYOUTS:
        return apply_layouts(c, value, err);
    }

    return wnw_set_error(err, "unknown config key: %s", spec->key);
}

static bool apply_entry(WnwConfig *c, const char *key, const char *value, char **err);

/*
 * The config and options entry: Waybar hands the whole options object over as
 * one JSON string, pretty-printed by jsoncpp. Each member goes through the same
 * path a single-key entry uses, so both spellings agree, refusal included: a key
 * this module does not know costs the whole module, which is the point -- a typo
 * in a config should be loud. A member's text is its bare string when it is a
 * string and its JSON otherwise. Members go in document order and the entry stops
 * at the first refusal. An explicit null is skipped, because null and absent mean
 * the same thing here: leave that member alone.
 */
static bool apply_object(WnwConfig *c, const char *value, char **err) {
    cJSON *root = parse_json(value);
    if (root == NULL)
        return wnw_set_error(err, "error unmarshaling config: malformed JSON");
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return wnw_set_error(err, "error unmarshaling config: expected a JSON object");
    }

    bool ok = true;
    for (const cJSON *member = root->child; member != NULL && ok; member = member->next) {
        if (member->string == NULL)
            continue;
        if (cJSON_IsNull(member))
            continue;

        char *printed = NULL;
        const char *text = NULL;
        if (cJSON_IsString(member))
            text = member->valuestring;
        else
            text = printed = cJSON_PrintUnformatted(member);
        if (text == NULL) {
            ok = wnw_set_error(err, "out of memory");
            break;
        }

        ok = apply_entry(c, member->string, text, err);
        free(printed);
    }

    cJSON_Delete(root);
    return ok;
}

static bool apply_entry(WnwConfig *c, const char *key, const char *value, char **err) {
    if (strcmp(key, "config") == 0 || strcmp(key, "options") == 0)
        return apply_object(c, value, err);

    /* Waybar hands these two over and the module has no use for either. */
    if (strcmp(key, "module_path") == 0 || strcmp(key, "actions") == 0)
        return true;

    const struct key_spec *spec = find_spec(key);
    if (spec == NULL)
        return wnw_set_error(err, "unknown config key: %s", key);
    if (value == NULL)
        return wnw_set_error(err, "missing value for %s", key);

    return apply_spec(c, spec, value, err);
}

bool wnw_config_apply(WnwConfig *c, const char *key, const char *value, char **err) {
    if (c == NULL || key == NULL)
        return false;

    return apply_entry(c, key, value, err);
}

bool wnw_rule_matches(const WnwWindowRule *rule, const char *app_id, const char *title) {
    if (rule == NULL)
        return false;

    /* A set pattern with nothing to match against is a non-match, not a pass: the
     * window simply is not the kind the rule is talking about. */
    if (rule->app_id != NULL && (app_id == NULL || regexec(rule->app_id, app_id, 0, NULL, 0) != 0))
        return false;
    if (rule->title != NULL && (title == NULL || regexec(rule->title, title, 0, NULL, 0) != 0))
        return false;
    return true;
}

/* Umbriel window-minimap module for Waybar — text mode. */
#include <stdbool.h>
#include <stdlib.h>

#include <glib.h>
#include <string.h>

#include "columns.h"
#include "config.h"
#include "feed.h"
#include "fixtures.h"
#include "runner.h"
#include "select.h"
#include "state.h"
#include "text.h"
#include "umbriel_ipc.h"

static WnwSymbols syms(const char *unfocused, const char *focused, const char *unfocused_floating,
                       const char *focused_floating, const char *empty) {
    WnwSymbols s;

    s.unfocused = strdup(unfocused);
    s.focused = strdup(focused);
    s.unfocused_floating = strdup(unfocused_floating);
    s.focused_floating = strdup(focused_floating);
    s.empty = strdup(empty);
    return s;
}

static void free_syms(WnwSymbols *s) {
    free(s->unfocused);
    free(s->focused);
    free(s->unfocused_floating);
    free(s->focused_floating);
    free(s->empty);
}

/* One enabled monitor with an active workspace, the shape every case below fills
 * in with windows. */
static void one_output(WnwIpc *ipc) {
    wnw_test_outputs(ipc, "[{\"name\":\"HDMI-A-1\",\"enabled\":true,"
                          "\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}]");
    wnw_test_workspaces(ipc, "[{\"id\":\"w1\",\"output\":\"HDMI-A-1\",\"active\":true}]");
}

/* The live capture: three windows in two columns, the active one in the second. */
static void test_one_symbol_per_column_in_order(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");
    wnw_test_feed(ipc, FIXTURE_OUTPUTS);
    wnw_test_feed(ipc, FIXTURE_WORKSPACES);
    wnw_test_feed(ipc, FIXTURE_WINDOWS_ACTIVE_WORKSPACE);

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL_STRING(".#", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Only the urgent column is wrapped, and the span covers its symbol alone: a
 * span around the whole run would colour the neighbouring columns too. */
static void test_urgent_span_wraps_only_the_urgent_column(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    one_output(ipc);
    wnw_test_windows(ipc, "[{\"id\":\"a\",\"workspace\":\"w1\",\"x\":0,\"y\":0},"
                          "{\"id\":\"b\",\"workspace\":\"w1\",\"x\":100,\"y\":0,\"urgent\":true},"
                          "{\"id\":\"c\",\"workspace\":\"w1\",\"x\":200,\"y\":0,\"active\":true}]");

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_EQUAL_STRING(".<span color=\"#fb2c36\">.</span>#", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The bar's urgent colour, pinned here as well as in src/text.c.
 * The literals are spelled out again on purpose: if someone edits either
 * side, one of the two comparisons stops, and the bar's urgent colour is exactly
 * what that test protects. */
#define PIN_URGENT_BEGIN "<span color=\"#fb2c36\">"
#define PIN_URGENT_END "</span>"

static void test_urgent_markup_matches_the_go_module(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms("", "", "", "", "~");

    one_output(ipc);
    wnw_test_windows(ipc, "[{\"id\":\"a\",\"workspace\":\"w1\",\"x\":0,\"y\":0,\"urgent\":true}]");

    /* Empty symbols, so the whole string is the two constants and nothing else:
     * a span that opened without closing, or one that leaked into the neighbours,
     * fails here on the exact bytes. */
    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_EQUAL_STRING(PIN_URGENT_BEGIN PIN_URGENT_END, out);
    TEST_ASSERT_EQUAL_INT((int)(strlen(PIN_URGENT_BEGIN) + strlen(PIN_URGENT_END)), (int)strlen(out));
    TEST_ASSERT_NOT_NULL(strstr(out, PIN_URGENT_END));
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Exactly one space between the tiled run and the floating run, no more: the bar
 * renders this literally, so a second space is a visible defect. */
static void test_floating_symbols_are_separated_by_exactly_one_space(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    one_output(ipc);
    wnw_test_windows(ipc, "[{\"id\":\"t1\",\"workspace\":\"w1\",\"x\":0,\"y\":0},"
                          "{\"id\":\"t2\",\"workspace\":\"w1\",\"x\":100,\"y\":0},"
                          "{\"id\":\"f1\",\"workspace\":\"w1\",\"x\":500,\"y\":0,\"floating\":true},"
                          "{\"id\":\"f2\",\"workspace\":\"w1\",\"x\":600,\"y\":0,\"floating\":true,"
                          "\"active\":true}]");

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_EQUAL_STRING(".. fF", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* With no tiled columns there is nothing before the separator, and the space
 * only appears after a column run. */
static void test_no_floating_separator_without_any_column(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    one_output(ipc);
    wnw_test_windows(ipc, "[{\"id\":\"f1\",\"workspace\":\"w1\",\"x\":500,\"y\":0,"
                          "\"floating\":true},"
                          "{\"id\":\"f2\",\"workspace\":\"w1\",\"x\":600,\"y\":0,"
                          "\"floating\":true,\"active\":true}]");

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_EQUAL_STRING("fF", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* Urgency is ignored for floating windows, so a pinned or floating
 * tile that happens to be urgent must not drag a span into the tail. */
static void test_urgent_floating_window_is_not_wrapped(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    one_output(ipc);
    wnw_test_windows(ipc, "[{\"id\":\"f1\",\"workspace\":\"w1\",\"x\":500,\"y\":0,"
                          "\"floating\":true,\"urgent\":true}]");

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_EQUAL_STRING("f", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* An empty workspace is the `empty` symbol, and the shipped default for that
 * symbol is "", which is what makes the bar draw nothing. */
static void test_empty_symbol_when_the_workspace_has_no_windows(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    one_output(ipc);
    wnw_test_windows(ipc, "[]");

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_EQUAL_STRING("~", out);
    free(out);

    WnwConfig c;
    wnw_config_init(&c);
    out = wnw_text_render(s, "HDMI-A-1", &c.symbols);
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_EQUAL_STRING("", out);
    free(out);
    wnw_config_free(&c);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The symbols are operator config, so they are text and not markup: only the two
 * span constants may be markup in the result. Without escaping, a bar configured
 * with "<" as its unfocused symbol hands Pango malformed markup and the whole
 * widget goes blank -- a config typo taking the bar down is exactly the failure
 * class this port is not allowed to introduce. */
static void test_symbols_are_escaped_into_markup(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms("&", "<", "'", "\"", "~");

    one_output(ipc);
    wnw_test_windows(ipc, "[{\"id\":\"a\",\"workspace\":\"w1\",\"x\":0,\"y\":0},"
                          "{\"id\":\"b\",\"workspace\":\"w1\",\"x\":100,\"y\":0,\"urgent\":true},"
                          "{\"id\":\"c\",\"workspace\":\"w1\",\"x\":200,\"y\":0,\"active\":true},"
                          "{\"id\":\"f\",\"workspace\":\"w1\",\"x\":300,\"y\":0,\"floating\":true}]");

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    TEST_ASSERT_EQUAL_STRING("&amp;<span color=\"#fb2c36\">&amp;</span>&lt; &apos;", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* The stronger claim, and the one that matters to the bar: whatever the five
 * symbols contain, the result still parses as Pango markup. */
static void test_rendered_markup_always_parses(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms("<a>", "&amp;", "<", ">", "'");

    one_output(ipc);
    wnw_test_windows(ipc, "[{\"id\":\"a\",\"workspace\":\"w1\",\"x\":0,\"y\":0,\"urgent\":true},"
                          "{\"id\":\"f\",\"workspace\":\"w1\",\"x\":100,\"y\":0,\"floating\":true}]");

    char *out = wnw_text_render(s, "HDMI-A-1", &sym);
    /* g_markup's parser wants one root element and Pango hands it a fragment, so
     * the wrap is Pango's own trick rather than part of what we emit. */
    char *wrapped = g_strconcat("<root>", out, "</root>", NULL);
    static const GMarkupParser no_callbacks = { 0 }; /* g_markup refuses a NULL parser */
    GMarkupParseContext *ctx = g_markup_parse_context_new(&no_callbacks, (GMarkupParseFlags)0, NULL, NULL);
    GError *parse_err = NULL;
    gboolean parsed = g_markup_parse_context_parse(ctx, wrapped, -1, &parse_err) &&
                      g_markup_parse_context_end_parse(ctx, &parse_err);
    g_free(wrapped);
    if (parse_err != NULL) {
        printf("markup did not parse: %s\n", parse_err->message);
        g_error_free(parse_err);
    }
    g_markup_parse_context_free(ctx);
    TEST_ASSERT_TRUE_MESSAGE(parsed, out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_unknown_monitor_returns_couldnt_determine_workspace(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    one_output(ipc);

    char *out = wnw_text_render(s, "DP-9", &sym);
    TEST_ASSERT_EQUAL_STRING("couldn't determine workspace", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

static void test_empty_monitor_returns_couldnt_determine_monitor(void) {
    WnwState *s = wnw_state_new();
    WnwIpc *ipc = wnw_ipc_new(s);
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    one_output(ipc);

    char *out = wnw_text_render(s, "", &sym);
    TEST_ASSERT_EQUAL_STRING("couldn't determine monitor", out);
    free(out);

    out = wnw_text_render(s, NULL, &sym);
    TEST_ASSERT_EQUAL_STRING("couldn't determine monitor", out);
    free(out);

    free_syms(&sym);
    wnw_ipc_close(ipc);
    wnw_state_free(s);
}

/* NULL arguments are a programmer error, not a bar state, so they must not be
 * dressed up as "couldn't determine" text the user would read. */
static void test_null_arguments_return_null(void) {
    WnwState *s = wnw_state_new();
    WnwSymbols sym = syms(".", "#", "f", "F", "~");

    TEST_ASSERT_NULL(wnw_text_render(NULL, "HDMI-A-1", &sym));
    TEST_ASSERT_NULL(wnw_text_render(s, "HDMI-A-1", NULL));

    free_syms(&sym);
    wnw_state_free(s);
}

void test_text_suite(void) {
    RUN_TEST(test_one_symbol_per_column_in_order);
    RUN_TEST(test_urgent_span_wraps_only_the_urgent_column);
    RUN_TEST(test_urgent_markup_matches_the_go_module);
    RUN_TEST(test_floating_symbols_are_separated_by_exactly_one_space);
    RUN_TEST(test_no_floating_separator_without_any_column);
    RUN_TEST(test_urgent_floating_window_is_not_wrapped);
    RUN_TEST(test_empty_symbol_when_the_workspace_has_no_windows);
    RUN_TEST(test_symbols_are_escaped_into_markup);
    RUN_TEST(test_rendered_markup_always_parses);
    RUN_TEST(test_unknown_monitor_returns_couldnt_determine_workspace);
    RUN_TEST(test_empty_monitor_returns_couldnt_determine_monitor);
    RUN_TEST(test_null_arguments_return_null);
}

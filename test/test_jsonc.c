/* Umbriel window-minimap module for Waybar — JSONC stripping and typed getters. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "jsonc.h"
#include "runner.h"

static void test_strip_line_comment_after_value(void) {
    char *clean = jsonc_strip_comments("{\"a\":1} // hi");
    TEST_ASSERT_NOT_NULL(clean);

    cJSON *root = cJSON_Parse(clean);
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_EQUAL_INT(1, jsonc_int(root, "a", -1));

    cJSON_Delete(root);
    free(clean);
}

static void test_strip_block_comment_between_keys(void) {
    char *clean = jsonc_strip_comments("{ /* x */ \"a\":2}");
    TEST_ASSERT_NOT_NULL(clean);

    cJSON *root = cJSON_Parse(clean);
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_EQUAL_INT(2, jsonc_int(root, "a", -1));

    cJSON_Delete(root);
    free(clean);
}

static void test_double_slash_inside_string_is_data(void) {
    char *clean = jsonc_strip_comments("{\"app-id\":\"https://x/y\"}");
    TEST_ASSERT_NOT_NULL(clean);

    cJSON *root = cJSON_Parse(clean);
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_EQUAL_STRING("https://x/y", jsonc_str(root, "app-id", NULL));

    cJSON_Delete(root);
    free(clean);
}

static void test_escaped_quote_inside_string(void) {
    /* The JSON text is {"title":"say \"hi\" // not a comment"}; the // is data. */
    char *clean = jsonc_strip_comments("{\"title\":\"say \\\"hi\\\" // not a comment\"}");
    TEST_ASSERT_NOT_NULL(clean);

    cJSON *root = cJSON_Parse(clean);
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_EQUAL_STRING("say \"hi\" // not a comment", jsonc_str(root, "title", NULL));

    cJSON_Delete(root);
    free(clean);
}

static void test_unterminated_block_comment(void) {
    char *clean = jsonc_strip_comments("{\"a\":3} /* oops");
    TEST_ASSERT_NOT_NULL(clean);

    cJSON *root = cJSON_Parse(clean);
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_EQUAL_INT(3, jsonc_int(root, "a", -1));

    cJSON_Delete(root);
    free(clean);
}

static void test_getters_return_fallback_when_absent_or_wrong_type(void) {
    cJSON *root = cJSON_Parse("{\"num\":7,\"txt\":\"s\",\"t\":true,\"f\":false,\"nul\":null}");
    TEST_ASSERT_NOT_NULL(root);

    /* Absent key. */
    TEST_ASSERT_EQUAL_STRING("fb", jsonc_str(root, "absent", "fb"));
    TEST_ASSERT_EQUAL_INT(42, jsonc_int(root, "absent", 42));
    TEST_ASSERT_TRUE(jsonc_bool(root, "absent", true));
    TEST_ASSERT_FALSE(jsonc_bool(root, "absent", false));

    /* Explicit null is present but has no usable value. */
    TEST_ASSERT_EQUAL_STRING("fb", jsonc_str(root, "nul", "fb"));
    TEST_ASSERT_EQUAL_INT(42, jsonc_int(root, "nul", 42));
    TEST_ASSERT_FALSE(jsonc_bool(root, "nul", false));

    /* Wrong type: a number asked for as a string, a string as number/bool. */
    TEST_ASSERT_EQUAL_STRING("fb", jsonc_str(root, "num", "fb"));
    TEST_ASSERT_EQUAL_INT(42, jsonc_int(root, "txt", 42));
    TEST_ASSERT_TRUE(jsonc_bool(root, "txt", true));

    /* Right type still reads through. */
    TEST_ASSERT_EQUAL_STRING("s", jsonc_str(root, "txt", "fb"));
    TEST_ASSERT_EQUAL_INT(7, jsonc_int(root, "num", 42));
    TEST_ASSERT_TRUE(jsonc_bool(root, "t", false));
    TEST_ASSERT_FALSE(jsonc_bool(root, "f", true));

    cJSON_Delete(root);
}

static void test_parse_box_reads_the_umbriel_shape(void) {
    int x = -1, y = -1, w = -1, h = -1;

    cJSON *root = cJSON_Parse("{\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560,\"height\":1420}}");
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_TRUE(jsonc_parse_box(root, "usable_area", &x, &y, &w, &h));
    TEST_ASSERT_EQUAL_INT(0, x);
    TEST_ASSERT_EQUAL_INT(20, y);
    TEST_ASSERT_EQUAL_INT(2560, w);
    TEST_ASSERT_EQUAL_INT(1420, h);
    cJSON_Delete(root);

    /* A partial box is malformed, not a zero-filled box. */
    x = y = w = h = -1;
    cJSON *partial = cJSON_Parse("{\"usable_area\":{\"x\":0}}");
    TEST_ASSERT_NOT_NULL(partial);
    TEST_ASSERT_FALSE(jsonc_parse_box(partial, "usable_area", &x, &y, &w, &h));
    /* An absent key is malformed too. */
    TEST_ASSERT_FALSE(jsonc_parse_box(partial, "absent", &x, &y, &w, &h));
    cJSON_Delete(partial);

    /* A box that is not an object is malformed. */
    x = y = w = h = -1;
    cJSON *scalar = cJSON_Parse("{\"usable_area\":5}");
    TEST_ASSERT_NOT_NULL(scalar);
    TEST_ASSERT_FALSE(jsonc_parse_box(scalar, "usable_area", &x, &y, &w, &h));
    cJSON_Delete(scalar);
}

/*
 * A config number too large for int is UB to cast (C11 6.3.2.3p2), so it must
 * reach the fallback instead. cJSON parses 1e18 as a finite double and -1e400 /
 * 1e999 as +-inf; only in-memory code can produce a NaN number, so that case is
 * built by hand.
 */
static void test_int_rejects_out_of_range_and_nan_numbers(void) {
    cJSON *root = cJSON_Parse("{\"width\":1e18,\"x\":-1e400,\"big\":1e999}");
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_EQUAL_INT(-777, jsonc_int(root, "width", -777));
    TEST_ASSERT_EQUAL_INT(-777, jsonc_int(root, "x", -777));
    TEST_ASSERT_EQUAL_INT(-777, jsonc_int(root, "big", -777));
    cJSON_Delete(root);

    cJSON *nan_root = cJSON_CreateObject();
    TEST_ASSERT_NOT_NULL(nan_root);

    /* Not cJSON_CreateNumber(NAN): the vendor's own item->valueint = (int)num
     * overflows on NaN, which UBSan reports as a vendored bug on every run. The
     * node is assembled by hand so the NaN case stays covered and the
     * sanitizer stays silent. */
    cJSON *nan_node = calloc(1, sizeof(*nan_node));
    TEST_ASSERT_NOT_NULL(nan_node);
    nan_node->type = cJSON_Number;
    nan_node->valuedouble = NAN;
    nan_node->valueint = 0;

    /* Without these two the fallback could come from the node not being a
     * number at all, which would prove nothing about the range check. */
    TEST_ASSERT_TRUE(cJSON_IsNumber(nan_node));
    TEST_ASSERT_TRUE(isnan(nan_node->valuedouble));

    cJSON_AddItemToObject(nan_root, "n", nan_node);
    TEST_ASSERT_EQUAL_INT(-777, jsonc_int(nan_root, "n", -777));
    cJSON_Delete(nan_root);
}

/* A box coordinate outside int range makes the whole box malformed. */
static void test_parse_box_rejects_out_of_range_coordinate(void) {
    int x = -777, y = -777, w = -777, h = -777;

    cJSON *root = cJSON_Parse("{\"usable_area\":{\"x\":0,\"y\":20,\"width\":1e18,\"height\":1420}}");
    TEST_ASSERT_NOT_NULL(root);
    TEST_ASSERT_FALSE(jsonc_parse_box(root, "usable_area", &x, &y, &w, &h));
    TEST_ASSERT_EQUAL_INT(-777, x);
    TEST_ASSERT_EQUAL_INT(-777, y);
    TEST_ASSERT_EQUAL_INT(-777, w);
    TEST_ASSERT_EQUAL_INT(-777, h);
    cJSON_Delete(root);
}

/*
 * Callers reuse their four ints across windows, so a rejected box must leave
 * them exactly as found: no half-written box.
 */
static void test_parse_box_leaves_outputs_untouched_on_failure(void) {
    int x = -777, y = -777, w = -777, h = -777;

    /* The last coordinate is missing. */
    cJSON *missing = cJSON_Parse("{\"usable_area\":{\"x\":0,\"y\":20,\"width\":2560}}");
    TEST_ASSERT_NOT_NULL(missing);
    TEST_ASSERT_FALSE(jsonc_parse_box(missing, "usable_area", &x, &y, &w, &h));
    TEST_ASSERT_EQUAL_INT(-777, x);
    TEST_ASSERT_EQUAL_INT(-777, y);
    TEST_ASSERT_EQUAL_INT(-777, w);
    TEST_ASSERT_EQUAL_INT(-777, h);
    cJSON_Delete(missing);

    /* A coordinate is present but is not a number. */
    cJSON *wrong = cJSON_Parse("{\"usable_area\":{\"x\":0,\"y\":\"top\",\"width\":2560,\"height\":1420}}");
    TEST_ASSERT_NOT_NULL(wrong);
    TEST_ASSERT_FALSE(jsonc_parse_box(wrong, "usable_area", &x, &y, &w, &h));
    TEST_ASSERT_EQUAL_INT(-777, x);
    TEST_ASSERT_EQUAL_INT(-777, y);
    TEST_ASSERT_EQUAL_INT(-777, w);
    TEST_ASSERT_EQUAL_INT(-777, h);
    cJSON_Delete(wrong);
}

void test_jsonc_suite(void) {
    RUN_TEST(test_strip_line_comment_after_value);
    RUN_TEST(test_strip_block_comment_between_keys);
    RUN_TEST(test_double_slash_inside_string_is_data);
    RUN_TEST(test_escaped_quote_inside_string);
    RUN_TEST(test_unterminated_block_comment);
    RUN_TEST(test_getters_return_fallback_when_absent_or_wrong_type);
    RUN_TEST(test_parse_box_reads_the_umbriel_shape);
    RUN_TEST(test_int_rejects_out_of_range_and_nan_numbers);
    RUN_TEST(test_parse_box_rejects_out_of_range_coordinate);
    RUN_TEST(test_parse_box_leaves_outputs_untouched_on_failure);
}

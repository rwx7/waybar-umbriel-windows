/* Umbriel window-minimap module for Waybar — the log macros' observable behavior.
 *
 * This file is compiled WITHOUT -DDEBUG (make test never adds it), which is
 * exactly the condition under test: a release build must still report errors.
 * The capture itself lives in test/capture.c, because error paths in other
 * modules log rather than fail and their tests need the same thing.
 */
#include <string.h>

#include "capture.h"
#include "log.h"
#include "runner.h"

/* ERROR must reach the operator in a release build: inside the options object a
 * bad value is logged rather than fatal, so a release build that compiled the
 * call out would hide the one line explaining a wrong-looking bar. */
static void test_loge_writes_to_stderr_in_a_release_build(void) {
    CAPTURE(LOGE("invalid %s \"%s\"", "mode", "nope"));

    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "umbriel-windows: ERROR: invalid mode \"nope\""),
                                 captured_out);
}

/* The printf attribute on wnw_log is the format check; a test that passes a
 * conversion and an argument proves the call site still compiles as a real call
 * rather than the ((void)0) stub. */
static void test_loge_formats_its_arguments(void) {
    CAPTURE(LOGE("spacing %d", 42));

    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_out, "spacing 42"), captured_out);
}

/* DEBUG stays compiled out: the release .so must not carry debug format
 * strings, and Task 12's evidence asserts that. */
static void test_logd_writes_nothing_in_a_release_build(void) {
    CAPTURE(LOGD("chatter"));

    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_out, "LOGD wrote to stderr in a release build");
}

static void test_logt_writes_nothing_in_a_release_build(void) {
    CAPTURE(LOGT("chatter"));

    TEST_ASSERT_TRUE_MESSAGE(capture_ok, "stderr capture failed");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_out, "LOGT wrote to stderr in a release build");
}

void test_log_suite(void) {
    RUN_TEST(test_loge_writes_to_stderr_in_a_release_build);
    RUN_TEST(test_loge_formats_its_arguments);
    RUN_TEST(test_logd_writes_nothing_in_a_release_build);
    RUN_TEST(test_logt_writes_nothing_in_a_release_build);
}

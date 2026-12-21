/* Umbriel window-minimap module for Waybar — proves the harness links and runs. */
#include "runner.h"

static void test_smoke_harness_runs(void) {
    TEST_ASSERT(1);
}

void test_smoke_suite(void) {
    RUN_TEST(test_smoke_harness_runs);
}

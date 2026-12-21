/* Umbriel window-minimap module for Waybar — the single test binary. */
#include <stdio.h>

#include "runner.h"
#include "suites.h"

void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
    UnityBegin("test");

    test_smoke_suite();
    test_jsonc_suite();
    test_config_suite();
    test_log_suite();
    test_state_suite();
    test_umbriel_ipc_suite();
    test_payload_suite();
    test_select_suite();
    test_columns_suite();
    test_text_suite();
    test_visibility_suite();
    test_sizing_suite();

    UnityEnd();

    /*
     * Unity 2.6.1 has no UnityGetNumberOfTests()/UnityGetNumberOfFailures()
     * accessor; the counts are struct fields. UnityEnd() prints its own
     * "N Tests N Failures N Ignored" line, so this is the machine-readable one.
     */
    printf("%u tests %u failures %u ignored\n", (unsigned)Unity.NumberOfTests, (unsigned)Unity.TestFailures,
           (unsigned)Unity.TestIgnores);

    return Unity.TestFailures == 0 ? 0 : 1;
}

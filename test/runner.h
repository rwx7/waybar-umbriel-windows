/* Umbriel window-minimap module for Waybar — the one Unity binary's runner. */
#ifndef WNW_TEST_RUNNER_H
#define WNW_TEST_RUNNER_H

/* Unity calls these around every test; test/main.c defines them empty. */
void setUp(void);
void tearDown(void);

#include <unity.h>

/*
 * unity_internals.h defines RUN_TEST itself (twice, behind UNITY_USE_PTR_RUNNER
 * / UNITY_FIXTURES), so redefining it here is a macro-redefinition warning and
 * -Werror fails the build. Undefine first; do not "clean this up" away.
 */
#undef RUN_TEST
#define RUN_TEST(fn) UnityDefaultTestRun(fn, #fn, __LINE__)

#endif /* WNW_TEST_RUNNER_H */

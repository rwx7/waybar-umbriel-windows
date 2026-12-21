/* Umbriel window-minimap module for Waybar — capture what one statement writes
 * to stderr.
 *
 * The test binary is built without -DDEBUG, which is exactly the release
 * condition worth testing: LOGE must still speak and LOGD/LOGT must still be
 * silent. Error paths in the modules log rather than fail, so their tests have to
 * read stderr to assert anything at all.
 */
#ifndef WNW_TEST_CAPTURE_H
#define WNW_TEST_CAPTURE_H

#include <stdbool.h>

/* Long enough for any line this module writes; a longer one is truncated. */
#define CAPTURED_MAX 512

/* The template mkstemp fills in. Exactly one copy of this literal, because
 * CAPTURE below deduces the buffer's size from it and capture_end's caller
 * passes that buffer to capture_begin, which copies the same literal in: two
 * copies could fall out of step, and nothing but luck would stop the copy
 * running off the end of the stack. */
#define CAPTURE_TEMPLATE "/tmp/wnw_capture.XXXXXX"

/* What the captured statement wrote, and whether the capture itself worked. */
extern char captured_out[CAPTURED_MAX];
extern bool capture_ok;

/*
 * Run `call` with the process's stderr redirected to a temp file, then read back
 * what landed there. Fixed buffers, no malloc: an earlier malloc'd version leaked
 * under LeakSanitizer, and a static buffer cannot leak even when an assertion
 * aborts a test halfway.
 *
 * Do not put an assertion inside `call`: a failed Unity assertion leaves the test
 * by longjmp, which skips the stderr restore and leaves every later test writing
 * into a temp file. Store a result and assert after the CAPTURE.
 */
#define CAPTURE(call)                                                                                        \
    do {                                                                                                     \
        char capture_path[] = CAPTURE_TEMPLATE;                                                              \
        int capture_fd;                                                                                      \
        capture_ok = false;                                                                                  \
        captured_out[0] = '\0';                                                                              \
        capture_begin(&capture_fd, capture_path);                                                            \
        if (capture_fd >= 0) {                                                                               \
            call;                                                                                            \
            capture_end(capture_fd, capture_path);                                                           \
        }                                                                                                    \
    } while (0)

void capture_begin(int *saved_fd, char *path);
void capture_end(int saved_fd, const char *path);

#endif /* WNW_TEST_CAPTURE_H */

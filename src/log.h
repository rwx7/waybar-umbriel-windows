/* Umbriel window-minimap module for Waybar — logging and error reporting. */
#ifndef WNW_LOG_H
#define WNW_LOG_H

#include <stdbool.h>

/*
 * printf format checking is a compiler extension rather than ISO C17; the
 * standard spelling ([[format]]) only arrives in C23. It is guarded because
 * -Wpedantic rejects the bare attribute, and keeping the check is worth more
 * than a pedantically pure build: a wrong conversion in a log call is a crash
 * inside someone's bar, and it is exactly the bug -Wformat catches. A compiler
 * without the attribute still builds -- it just loses the checking. This is the
 * one extension the build accepts; see .cursor/rules/c17.mdc.
 */
#if defined(__GNUC__)
#define WNW_PRINTF_LIKE __attribute__((format(printf, 2, 3)))
#else
#define WNW_PRINTF_LIKE
#endif

/*
 * wnw_log is always compiled and always linked, so a release build can report
 * errors. That matters because inside the options object a bad value is logged
 * rather than fatal: "invalid mode \"nope\"" is the only trace a wrong-looking
 * bar leaves, and a release build that compiled the call out would hide it.
 *
 * LOGT and LOGD still expand to ((void)0) unless the translation unit is
 * compiled with -DDEBUG, which only the debug .so rule does, so debug format
 * strings stay out of the release .so.
 */

/* level is one of "TRACE", "DEBUG", "ERROR"; WNW_PRINTF_LIKE makes -Wformat
 * check every call site. */
void wnw_log(const char *level, const char *fmt, ...) WNW_PRINTF_LIKE;

#define LOGE(...) wnw_log("ERROR", __VA_ARGS__)

/*
 * The module's own error convention, in one place on purpose. A function that
 * refuses says why as a message the caller owns and returns false, so a refusal
 * reads as `return wnw_set_error(err, "...");`. err may be NULL for a caller that
 * has no use for the reason.
 *
 * There were two of these, one per file, both building the message with malloc --
 * and two callers freed that message with g_free, which is only safe while GLib's
 * default allocator happens to be malloc. monitor_identity then handed back a
 * GError while everything else handed back a string, so the same bar had two error
 * systems. One setter, one allocator, one free function: g_free.
 *
 * GLib's own APIs still report GError, and that is not this convention's business:
 * the socket calls in umbriel_ipc.c keep their GError, because GLib wrote them.
 *
 * On allocation failure GLib aborts rather than handing back NULL, which is the
 * library's policy and better here than the old behaviour of refusing silently.
 */
bool wnw_set_error(char **err, const char *fmt, ...) WNW_PRINTF_LIKE;

#ifdef DEBUG
#define LOGT(...) wnw_log("TRACE", __VA_ARGS__)
#define LOGD(...) wnw_log("DEBUG", __VA_ARGS__)
#else
#define LOGT(...) ((void)0)
#define LOGD(...) ((void)0)
#endif

#endif /* WNW_LOG_H */

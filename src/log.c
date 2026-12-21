/* Umbriel window-minimap module for Waybar — logging and error reporting. */
#include "log.h"

#include <stdarg.h>
#include <stdio.h>

#include <glib.h>

void wnw_log(const char *level, const char *fmt, ...) {
    va_list args;

    fprintf(stderr, "umbriel-windows: %s: ", level);
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

bool wnw_set_error(char **err, const char *fmt, ...) {
    va_list args;

    if (err == NULL) {
        return false;
    }
    va_start(args, fmt);
    *err = g_strdup_vprintf(fmt, args);
    va_end(args);
    return false;
}

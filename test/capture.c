/* Umbriel window-minimap module for Waybar — the stderr capture, see capture.h. */
#include "capture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char captured_out[CAPTURED_MAX];
bool capture_ok;

void capture_begin(int *saved_fd, char *path) {
    int fd;

    /* Exact size, from the same literal the destination was sized from. */
    memcpy(path, CAPTURE_TEMPLATE, sizeof(CAPTURE_TEMPLATE));
    fd = mkstemp(path);
    if (fd < 0) {
        *saved_fd = -1;
        return;
    }
    close(fd);

    *saved_fd = dup(STDERR_FILENO);
    if (*saved_fd < 0) {
        return;
    }
    if (freopen(path, "w", stderr) == NULL) {
        dup2(*saved_fd, STDERR_FILENO);
        close(*saved_fd);
        *saved_fd = -1;
    }
}

void capture_end(int saved_fd, const char *path) {
    size_t got;
    FILE *f;

    fflush(stderr);
    if (saved_fd < 0) {
        unlink(path);
        return;
    }
    dup2(saved_fd, STDERR_FILENO);
    close(saved_fd);

    f = fopen(path, "rb");
    if (f == NULL) {
        unlink(path);
        return;
    }
    got = fread(captured_out, 1, CAPTURED_MAX - 1, f);
    captured_out[got] = '\0';
    fclose(f);
    unlink(path);
    capture_ok = true;
}

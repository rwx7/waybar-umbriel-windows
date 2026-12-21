/* Umbriel window-minimap module for Waybar — the Umbriel IPC client. */
#include "umbriel_ipc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/un.h>

#include <gio/gio.h>

#include "cJSON.h"
#include "jsonc.h"
#include "log.h"
#include "payload.h"

/* The subscribe line is the whole protocol: it asks for the three snapshot
 * families and its reply IS the initial snapshot. */
#define SUBSCRIBE_LINE "{\"cmd\":\"subscribe\",\"events\":[\"windows\",\"workspaces\",\"outputs\"]}"

/* Redial delay after a hangup. Fixed rather than backed off: the compositor is
 * either running or the session is over, and a bar that stops drawing for a
 * minute is worse than one that retries. */
enum { REDIAL_SECONDS = 1 };

/* A stream with no newline in this many bytes is not a line, it is a compositor
 * misbehaving. Snapshots are tens of kilobytes; this is far above any real one
 * and far below what would hurt a long-running bar process. */
enum { MAX_READ_BUFFER = 1024 * 1024 };

enum { READ_CHUNK = 65536 };

/* The path is XDG_RUNTIME_DIR + "/umbriel-" + WAYLAND_DISPLAY + ".sock". These
 * two literals are what snprintf writes, and SOCK_FIXED is counted from them,
 * so the allocation size can never disagree with the format the way a
 * hand-counted "+ 32" could. Each literal brings its own terminator, and one of
 * those two spare bytes is the path's. */
static const char SOCK_PREFIX[] = "/umbriel-";
static const char SOCK_SUFFIX[] = ".sock";
enum { SOCK_FIXED = (int)(sizeof(SOCK_PREFIX) + sizeof(SOCK_SUFFIX)) };

/* snprintf sizes the buffer, so the ceiling is the kernel's: g_unix_socket_address_new
 * will not name a path past sockaddr_un.sun_path, and a bar whose path does not
 * fit draws nothing however correct the arithmetic above is. The path below is
 * the one an ordinary session builds, and the one test_umbriel_ipc.c pins. */
_Static_assert(sizeof("/run/user/1000/umbriel-wayland-0.sock") <= sizeof(((struct sockaddr_un *)0)->sun_path),
               "the socket path an ordinary session builds does not fit in sun_path");

struct WnwIpc {
    WnwState *state;
    GSocket *socket;
    GSource *source;
    guint reconnect_id;
    GByteArray *in;
    char *path;
};

char *wnw_ipc_socket_path(char **err) {
    const char *direct = g_getenv("UMBRIEL_SOCKET");
    const char *runtime;
    const char *display;
    size_t need;
    char *path;

    if (err != NULL) {
        *err = NULL;
    }
    if (direct != NULL && direct[0] != '\0') {
        return strdup(direct);
    }

    runtime = g_getenv("XDG_RUNTIME_DIR");
    if (runtime != NULL && runtime[0] != '\0') {
        display = g_getenv("WAYLAND_DISPLAY");
        if (display == NULL || display[0] == '\0') {
            display = "wayland-0";
        }
        need = strlen(runtime) + strlen(display) + (size_t)SOCK_FIXED;
        path = malloc(need);
        if (path != NULL) {
            snprintf(path, need, "%s%s%s%s", runtime, SOCK_PREFIX, display, SOCK_SUFFIX);
        }
        return path;
    }

    wnw_set_error(err, "cannot find the Umbriel socket: neither UMBRIEL_SOCKET nor XDG_RUNTIME_DIR is set");
    return NULL;
}

char *wnw_ipc_encode_action(const char *action, const char *window_id) {
    cJSON *obj = cJSON_CreateObject();
    char *printed;
    char *out;

    if (obj == NULL) {
        return NULL;
    }
    cJSON_AddStringToObject(obj, "cmd", "action");
    cJSON_AddStringToObject(obj, "action", action != NULL ? action : "");
    if (window_id != NULL) {
        cJSON_AddStringToObject(obj, "window", window_id);
    }
    /* cJSON escapes the values, so a config-supplied action name holding a quote
     * cannot end its own string and inject a second key. */
    printed = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if (printed == NULL) {
        return NULL;
    }
    /* Copied out of cJSON's allocator so the caller may free() it like every
     * other string this module hands back. */
    out = strdup(printed);
    cJSON_free(printed);
    return out;
}

/* ---- dispatch ---- */

/*
 * One per snapshot family: decode the data array, hand the result to the state
 * wholesale. Each takes the array rather than the whole document because every family
 * is the same shape -- an array of objects under "data" -- so the one refusal that
 * follows from that shape belongs to the dispatcher, which knows the family's name.
 */
static bool apply_windows(WnwState *state, const cJSON *data) {
    WnwWindowArray items = wnw_decode_windows(data);

    wnw_state_replace_windows(state, &items);
    return true;
}

static bool apply_workspaces(WnwState *state, const cJSON *data) {
    WnwWorkspaceArray items = wnw_decode_workspaces(data);

    wnw_state_replace_workspaces(state, &items);
    return true;
}

static bool apply_outputs(WnwState *state, const cJSON *data) {
    WnwOutputArray items = wnw_decode_outputs(data);

    wnw_state_replace_outputs(state, &items);
    return true;
}

/* The whole list of what this bar draws. Adding a snapshot family is an apply_
 * function and a row here, rather than another branch in the line handler that
 * has to stay in the same order as two other lists. */
static const struct {
    const char *event;
    bool (*apply)(WnwState *state, const cJSON *data);
} EVENTS[] = {
    { "windows", apply_windows },
    { "workspaces", apply_workspaces },
    { "outputs", apply_outputs },
};

static bool dispatch_event(const char *name, WnwState *state, const cJSON *root, char **err) {
    for (size_t i = 0; i < sizeof EVENTS / sizeof EVENTS[0]; i++) {
        const cJSON *data;

        if (strcmp(EVENTS[i].event, name) != 0) {
            continue;
        }
        data = cJSON_GetObjectItemCaseSensitive(root, "data");
        if (!cJSON_IsArray(data)) {
            wnw_set_error(err, "umbriel: %s snapshot has no data array", EVENTS[i].event);
            return false;
        }
        return EVENTS[i].apply(state, data);
    }
    /* Umbriel pushes events a window minimap has no use for. The operator who
     * wonders why nothing happens is reading this line. */
    LOGT("umbriel: ignoring %s event", name);
    return true;
}

bool wnw_ipc_handle_line(WnwIpc *ipc, const char *line, char **err) {
    char *clean;
    cJSON *root;
    const cJSON *event;
    const cJSON *reply;
    bool ok = true;

    if (err != NULL) {
        *err = NULL;
    }
    if (ipc == NULL || line == NULL) {
        wnw_set_error(err, "umbriel: no line to handle");
        return false;
    }

    clean = jsonc_strip_comments(line);
    if (clean != NULL && clean[strspn(clean, " \t\r\n")] == '\0') {
        /* A blank line -- or one that was only a comment -- carries no object.
         * Refusing it would log an error for every stray newline. */
        free(clean);
        return true;
    }
    root = clean != NULL ? cJSON_Parse(clean) : NULL;
    free(clean);
    if (root == NULL) {
        wnw_set_error(err, "umbriel: line is not a JSON object: %.120s", line);
        return false;
    }

    event = cJSON_GetObjectItemCaseSensitive(root, "event");
    if (cJSON_IsString(event)) {
        ok = dispatch_event(event->valuestring, ipc->state, root, err);
    } else {
        /* An action reply. err means a click we sent was refused, which is the
         * one thing on this socket an operator needs to see; ok is noise. */
        reply = cJSON_GetObjectItemCaseSensitive(root, "err");
        if (cJSON_IsString(reply)) {
            LOGE("umbriel refused an action: %s", reply->valuestring);
        } else {
            LOGT("umbriel: ignoring a reply line");
        }
    }

    cJSON_Delete(root);
    return ok;
}

/* ---- framing ---- */

size_t wnw_ipc_feed(WnwIpc *ipc, const char *buf, size_t len) {
    guint scan = 0;

    if (ipc == NULL || ipc->in == NULL || buf == NULL) {
        return 0;
    }
    g_byte_array_append(ipc->in, (const guint8 *)buf, (guint)len);

    while (scan < ipc->in->len) {
        const guint8 *nl = memchr(ipc->in->data + scan, '\n', ipc->in->len - scan);
        char *line;
        char *err = NULL;
        guint end;

        if (nl == NULL) {
            break;
        }
        end = (guint)(nl - ipc->in->data);
        /* From scan, not from 0: the buffer still holds the lines already
         * dispatched, and re-sending them to the decoder produces line1 + line2,
         * which cJSON reads as line1 alone and reports as success. */
        line = g_strndup((const char *)ipc->in->data + scan, end - scan);
        if (!wnw_ipc_handle_line(ipc, line, &err)) {
            LOGE("%s", err != NULL ? err : "umbriel: dropped a line");
        }
        g_free(err);
        g_free(line);
        scan = end + 1;
    }
    if (scan > 0) {
        g_byte_array_remove_range(ipc->in, 0, scan);
    }

    if (ipc->in->len > MAX_READ_BUFFER) {
        LOGE("umbriel: discarding %u bytes: no newline within %d bytes", (unsigned)ipc->in->len,
             MAX_READ_BUFFER);
        g_byte_array_set_size(ipc->in, 0);
    }
    return len;
}

/* ---- the socket ---- */

static gboolean ipc_on_redial(gpointer user);
static gboolean ipc_on_socket(GSocket *socket, GIOCondition condition, gpointer user);

/*
 * GLib has no typed setter for a GSocket source callback, so the callback has to
 * reach g_source_set_callback as a GSourceFunc -- which -Wcast-function-type is
 * right to distrust in general. A socket source really does invoke it as
 * GSocketSourceFunc, so the cast is sound here; the suppression is scoped to
 * these three lines so the warning keeps protecting the rest of the build.
 */
static void ipc_source_set_callback(GSource *source, gpointer user) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
    g_source_set_callback(source, (GSourceFunc)ipc_on_socket, user, NULL);
#pragma GCC diagnostic pop
}

static void ipc_drop_socket(WnwIpc *ipc) {
    if (ipc->source != NULL) {
        g_source_destroy(ipc->source);
        g_source_unref(ipc->source);
        ipc->source = NULL;
    }
    if (ipc->socket != NULL) {
        g_socket_close(ipc->socket, NULL);
        g_clear_object(&ipc->socket);
    }
}

static void ipc_schedule_redial(WnwIpc *ipc) {
    if (ipc->reconnect_id != 0) {
        return;
    }
    ipc->reconnect_id = g_timeout_add_seconds(REDIAL_SECONDS, ipc_on_redial, ipc);
}

/* Writes one complete line, newline included, waiting up to a second for the
 * socket to drain. Umbriel parses one object per line, so an unterminated object
 * is not a request: it is a stall that ends when the compositor times the
 * connection out a second later, which is exactly the silent dead bar this whole
 * module exists to avoid. Partial sends are handled for the same reason -- half a
 * line would poison every line after it. */
static bool ipc_write_line(WnwIpc *ipc, const char *line, char **err) {
    size_t len = strlen(line);
    char *full = malloc(len + 2);
    const char *p;
    size_t left;
    bool ok = false;

    if (full == NULL) {
        wnw_set_error(err, "umbriel: out of memory writing a line");
        return false;
    }
    memcpy(full, line, len);
    full[len] = '\n';
    full[len + 1] = '\0';

    if (ipc->socket == NULL) {
        wnw_set_error(err, "umbriel: not connected, so the action was not sent");
        goto cleanup;
    }
    p = full;
    left = len + 1;
    while (left > 0) {
        GError *gerr = NULL;
        gssize sent = g_socket_send(ipc->socket, p, left, NULL, &gerr);

        if (sent > 0) {
            p += sent;
            left -= (size_t)sent;
            continue;
        }
        if (sent < 0 && gerr != NULL && g_error_matches(gerr, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) {
            g_clear_error(&gerr);
            if (!g_socket_condition_timed_wait(ipc->socket, G_IO_OUT, G_TIME_SPAN_SECOND, NULL, &gerr)) {
                wnw_set_error(err, "umbriel: socket stayed unwritable: %s",
                              gerr != NULL ? gerr->message : "unknown");
                g_clear_error(&gerr);
                goto cleanup;
            }
            continue;
        }
        wnw_set_error(err, "umbriel: write failed: %s", gerr != NULL ? gerr->message : "unknown");
        g_clear_error(&gerr);
        goto cleanup;
    }
    ok = true;

cleanup:
    /* One exit, so a new failure path cannot forget the buffer it is holding. */
    free(full);
    return ok;
}

static gboolean ipc_on_socket(GSocket *socket, GIOCondition condition, gpointer user) {
    WnwIpc *ipc = user;
    guint8 chunk[READ_CHUNK];
    GError *gerr = NULL;
    gssize got;

    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
        LOGE("umbriel: connection closed by the compositor; redialing in %d s", REDIAL_SECONDS);
        ipc_drop_socket(ipc);
        ipc_schedule_redial(ipc);
        return G_SOURCE_REMOVE;
    }

    got = g_socket_receive(socket, (gchar *)chunk, sizeof(chunk), NULL, &gerr);
    if (got == 0) {
        LOGE("umbriel: connection closed by the compositor; redialing in %d s", REDIAL_SECONDS);
        ipc_drop_socket(ipc);
        ipc_schedule_redial(ipc);
        return G_SOURCE_REMOVE;
    }
    if (got < 0) {
        if (gerr != NULL && g_error_matches(gerr, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) {
            g_clear_error(&gerr);
            return G_SOURCE_CONTINUE;
        }
        LOGE("umbriel: read failed (%s); redialing in %d s", gerr != NULL ? gerr->message : "unknown",
             REDIAL_SECONDS);
        g_clear_error(&gerr);
        ipc_drop_socket(ipc);
        ipc_schedule_redial(ipc);
        return G_SOURCE_REMOVE;
    }

    wnw_ipc_feed(ipc, (const char *)chunk, (size_t)got);
    return G_SOURCE_CONTINUE;
}

/*
 * Connect, subscribe, and start watching. Called once by wnw_ipc_open and again
 * by the redial timer.
 *
 * One connection only, and it has to be the subscribed one: Umbriel arms a 1 s
 * deadline at accept and writeResponse() returns false for a connection whose
 * subscribedEvents is 0 (src/server/ipc.cpp:369-393), so a second socket opened
 * just to send actions would take exactly one reply and then never write again.
 * That is why actions go back out over this same connection rather than over a
 * private one.
 */
static bool ipc_connect_and_watch(WnwIpc *ipc, char **err) {
    GSocketAddress *addr = NULL;
    GSocket *sock = NULL;
    GError *gerr = NULL;
    bool ok = false;

    addr = g_unix_socket_address_new(ipc->path);
    if (addr == NULL) {
        wnw_set_error(err, "umbriel: cannot name the socket %s", ipc->path);
        goto cleanup;
    }
    sock = g_socket_new(G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, &gerr);
    if (sock == NULL) {
        wnw_set_error(err, "umbriel: cannot create a socket: %s", gerr != NULL ? gerr->message : "unknown");
        g_clear_error(&gerr);
        goto cleanup;
    }
    g_socket_set_blocking(sock, FALSE);
    if (!g_socket_connect(sock, addr, NULL, &gerr)) {
        bool pending = gerr != NULL && g_error_matches(gerr, G_IO_ERROR, G_IO_ERROR_PENDING);

        g_clear_error(&gerr);
        /* A unix connect completes in the kernel before this returns; PENDING is
         * the theoretical case, resolved without blocking the bar. */
        if (!pending || !g_socket_check_connect_result(sock, &gerr)) {
            wnw_set_error(err, "umbriel: cannot connect to %s: %s", ipc->path,
                          gerr != NULL ? gerr->message : "unknown");
            g_clear_error(&gerr);
            goto cleanup;
        }
    }

    ipc->socket = sock;
    /* The one exit below unrefs what the locals still hold, so the reference the
     * WnwIpc has taken is dropped from the local here. Without this line the
     * label would close a socket the caller believes is open. */
    sock = NULL;

    if (!ipc_write_line(ipc, SUBSCRIBE_LINE, err)) {
        ipc_drop_socket(ipc);
        goto cleanup;
    }

    ipc->source = g_socket_create_source(ipc->socket, G_IO_IN | G_IO_HUP | G_IO_ERR, NULL);
    ipc_source_set_callback(ipc->source, ipc);
    g_source_attach(ipc->source, NULL);
    LOGD("umbriel: subscribed on %s", ipc->path);
    ok = true;

cleanup:
    /* g_clear_object accepts NULL, so every path can come here with whatever it
     * managed to allocate. g_object_unref does not, and the success path arrives
     * here with sock NULL because the WnwIpc has taken that reference: it would
     * answer a clean connect with a GLib critical on stderr.
     */
    g_clear_object(&sock);
    g_clear_object(&addr);
    return ok;
}

static gboolean ipc_on_redial(gpointer user) {
    WnwIpc *ipc = user;
    char *err = NULL;

    ipc->reconnect_id = 0;
    if (ipc_connect_and_watch(ipc, &err)) {
        LOGD("umbriel: redialed");
        return G_SOURCE_REMOVE;
    }
    LOGE("%s", err != NULL ? err : "umbriel: redial failed");
    g_free(err);
    ipc->reconnect_id = g_timeout_add_seconds(REDIAL_SECONDS, ipc_on_redial, ipc);
    return G_SOURCE_REMOVE;
}

WnwIpc *wnw_ipc_new(WnwState *state) {
    WnwIpc *ipc = calloc(1, sizeof(*ipc));

    if (ipc == NULL) {
        return NULL;
    }
    ipc->state = state;
    ipc->in = g_byte_array_new();
    return ipc;
}

WnwIpc *wnw_ipc_open(const char *path, WnwState *state, char **err) {
    WnwIpc *ipc;

    if (err != NULL) {
        *err = NULL;
    }
    if (path == NULL) {
        wnw_set_error(err, "umbriel: no socket path given");
        return NULL;
    }
    ipc = wnw_ipc_new(state);
    if (ipc == NULL) {
        wnw_set_error(err, "umbriel: out of memory");
        return NULL;
    }
    ipc->path = strdup(path);
    if (ipc->path == NULL) {
        wnw_ipc_close(ipc);
        wnw_set_error(err, "umbriel: out of memory");
        return NULL;
    }
    if (!ipc_connect_and_watch(ipc, err)) {
        wnw_ipc_close(ipc);
        return NULL;
    }
    return ipc;
}

WnwIpc *wnw_ipc_open_deferred(const char *path, WnwState *state) {
    WnwIpc *ipc;
    char *err = NULL;

    if (path == NULL) {
        return NULL;
    }
    ipc = wnw_ipc_new(state);
    if (ipc == NULL) {
        return NULL;
    }
    ipc->path = strdup(path);
    if (ipc->path == NULL) {
        wnw_ipc_close(ipc);
        return NULL;
    }
    /*
     * Dial now, and fall back to the timer only if nothing is listening yet. This
     * is the ordinary login case, where Waybar comes up before Umbriel and a client
     * that gave up here would leave the bar empty until the session restarted -- but
     * the other ordinary case is a restarted bar whose compositor has been up for
     * hours, and a first attempt made on the timer makes that one wait a second for a
     * snapshot that was ready before the module finished loading. ipc_on_redial
     * re-arms itself, so one timer still covers "not there yet" and "went away
     * later".
     */
    if (ipc_connect_and_watch(ipc, &err)) {
        return ipc;
    }
    LOGD("umbriel: %s; dialling on the redial timer", err != NULL ? err : "cannot connect yet");
    g_free(err);
    ipc_schedule_redial(ipc);
    return ipc;
}

void wnw_ipc_close(WnwIpc *ipc) {
    if (ipc == NULL) {
        return;
    }
    if (ipc->reconnect_id != 0) {
        g_source_remove(ipc->reconnect_id);
    }
    ipc_drop_socket(ipc);
    if (ipc->in != NULL) {
        g_byte_array_free(ipc->in, TRUE);
    }
    free(ipc->path);
    free(ipc);
}

bool wnw_ipc_action(WnwIpc *ipc, const char *action, const char *window_id, char **err) {
    char *line;
    bool ok;

    if (err != NULL) {
        *err = NULL;
    }
    if (ipc == NULL || action == NULL || action[0] == '\0') {
        wnw_set_error(err, "umbriel: no action to send");
        return false;
    }
    if (window_id != NULL && window_id[0] == '\0') {
        /* Checked before any write: an empty id is a window Umbriel cannot name,
         * and a synthetic "#N" key is not a window id either, so nothing here
         * should ever reach the socket for it. */
        wnw_set_error(err, "umbriel: refusing to send %s with an empty window id", action);
        return false;
    }
    line = wnw_ipc_encode_action(action, window_id);
    if (line == NULL) {
        wnw_set_error(err, "umbriel: out of memory encoding %s", action);
        return false;
    }
    ok = ipc_write_line(ipc, line, err);
    free(line);
    return ok;
}

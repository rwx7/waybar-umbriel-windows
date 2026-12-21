/* Umbriel window-minimap module for Waybar — the Waybar CFFI surface.
 *
 * This file is the whole ABI: a version, five functions, and a registry. It holds
 * the one WnwState and the one Umbriel connection that every bar instance shares --
 * Umbriel arms a deadline at accept and only keeps writing to the connection that
 * subscribed, so a second connection per bar would be a dead socket -- plus the
 * instances keyed by the id that goes back to Waybar as a pointer.
 *
 * There is no logic here beyond that. Drawing is in module.c, the protocol is in
 * umbriel_ipc.c, and the only reason this file exists at all is that Waybar looks
 * these symbols up by name.
 */
#include <inttypes.h>
#include <stdint.h>
#include <stdlib.h>

#include <glib.h>

#include "log.h"
#include "module.h"
#include "state.h"
#include "umbriel_ipc.h"
#include "waybar_cffi_module.h"

/* Waybar's CFFI ABI. 2 means every config value arrives as JSON text. */
const size_t wbcffi_version = 2;

/* The whole module-level world, in one place: state and connection shared by
 * every bar instance, the instances themselves, and the counter that hands them
 * ids. Four file-scope variables were four things a new function could use
 * before ensure_registry had made them. */
static struct {
    WnwState *state;
    WnwIpc *ipc;
    GHashTable *instances;
    uint64_t next_id;
} reg = { NULL, NULL, NULL, 1 };

/*
 * The instance id is what Waybar hands back to every later call, so it is returned
 * as a pointer and read back as an integer -- never dereferenced. Waybar may call
 * wbcffi_init again for a second bar, and ids must not repeat while an instance is
 * alive, which a counter guarantees and a random number only promised.
 */
static uint64_t next_id(void) {
    return reg.next_id++;
}

static WnwModule *lookup(void *instance) {
    if (reg.instances == NULL) {
        return NULL;
    }
    return g_hash_table_lookup(reg.instances, GUINT_TO_POINTER((guintptr)(uintptr_t)instance));
}

/*
 * The shared state and connection, made on the first instance. The connection is
 * opened deferred: at login Waybar is usually up before Umbriel, and a module that
 * refused to load over a socket that does not exist yet would leave the bar empty
 * until the session restarted.
 */
static bool ensure_registry(void) {
    char *path;
    char *err = NULL;

    if (reg.instances == NULL) {
        reg.instances = g_hash_table_new(g_direct_hash, g_direct_equal);
    }
    if (reg.state == NULL) {
        reg.state = wnw_state_new();
        if (reg.state == NULL) {
            LOGE("out of memory building the shared state");
            return false;
        }
    }
    if (reg.ipc != NULL) {
        return true;
    }
    path = wnw_ipc_socket_path(&err);
    if (path == NULL) {
        LOGE("%s", err != NULL ? err : "umbriel: cannot find the socket");
        g_free(err);
        return false;
    }
    reg.ipc = wnw_ipc_open_deferred(path, reg.state);
    free(path);
    if (reg.ipc == NULL) {
        LOGE("umbriel: could not prepare the connection");
        return false;
    }
    return true;
}

void *wbcffi_init(const wbcffi_init_info *init_info, const wbcffi_config_entry *config_entries,
                  size_t config_entries_len) {
    GtkContainer *root;
    WnwModule *m;
    uint64_t id;

    if (init_info == NULL || init_info->get_root_widget == NULL) {
        LOGE("waybar gave this module no way to reach its widget");
        return NULL;
    }
    if (!ensure_registry()) {
        return NULL;
    }
    root = init_info->get_root_widget(init_info->obj);
    if (root == NULL) {
        LOGE("waybar gave this module no root widget");
        return NULL;
    }

    /*
     * Created, then registered, then configured: a module must not be reachable
     * through the registry before its widgets exist, and in C there is no object to
     * register before they are built. What matters is that
     * nothing runs between the two that could reach the registry: the socket watch
     * and the settle timer both fire on the main context, which is busy here.
     */
    id = next_id();
    m = wnw_module_new(root, init_info, id);
    if (m == NULL) {
        return NULL;
    }
    g_hash_table_insert(reg.instances, GUINT_TO_POINTER((guintptr)id), m);
    wnw_module_attach_state(m, reg.state);
    wnw_module_attach_ipc(m, reg.ipc);

    for (size_t i = 0; i < config_entries_len; i++) {
        char *err = NULL;
        const char *key = config_entries[i].key;
        const char *value = config_entries[i].value;

        if (wnw_module_configure(m, key, value, &err)) {
            continue;
        }
        /*
         * One refused key and the module does not load:
         * a bar drawing a half-read config is worse than no bar, and
         * Waybar logs the failure itself. Unregister before freeing, or a snapshot
         * arriving later would call into freed memory.
         */
        LOGE("%s config: %s", key != NULL ? key : "(null)", err != NULL ? err : "refused");
        g_free(err);
        g_hash_table_remove(reg.instances, GUINT_TO_POINTER((guintptr)id));
        wnw_module_free(m);
        return NULL;
    }
    return (void *)(uintptr_t)id;
}

void wbcffi_deinit(void *instance) {
    WnwModule *m = lookup(instance);
    uint64_t id = (uint64_t)(uintptr_t)instance;

    if (m == NULL) {
        LOGE("instance %" PRIx64 " not found", id);
        return;
    }
    g_hash_table_remove(reg.instances, GUINT_TO_POINTER((guintptr)id));
    wnw_module_free(m);
}

void wbcffi_update(void *instance) {
    WnwModule *m = lookup(instance);
    uint64_t id = (uint64_t)(uintptr_t)instance;

    if (m == NULL) {
        LOGE("instance %" PRIx64 " not found", id);
        return;
    }
    wnw_module_update(m);
}

/*
 * Waybar forwards every refresh signal here. Nothing is rebuilt in response: the
 * snapshot stream
 * is the only source of what to draw, so a signal has nothing to say. It is logged,
 * because a bar that does not redraw is often a bar that is being poked by something
 * unexpected.
 */
void wbcffi_refresh(void *instance, int signal) {
    uint64_t id = (uint64_t)(uintptr_t)instance;

    LOGT("refresh id=%" PRIx64 " signal=%d", id, signal);
    /* Only the debug build reads signal, through LOGT; the release object would
     * otherwise call this parameter unused under -Wextra. */
    (void)signal;
    if (lookup(instance) == NULL) {
        LOGE("instance %" PRIx64 " not found", id);
    }
}

void wbcffi_doaction(void *instance, const char *action_name) {
    uint64_t id = (uint64_t)(uintptr_t)instance;
    char *err = NULL;

    LOGT("doaction id=%" PRIx64 " action=%s", id, action_name != NULL ? action_name : "(null)");
    if (lookup(instance) == NULL) {
        LOGE("instance %" PRIx64 " not found", id);
        return;
    }
    if (action_name == NULL || action_name[0] == '\0') {
        return;
    }
    /* No window id: a Waybar action applies to the session, not to one tile. */
    if (!wnw_ipc_action(reg.ipc, action_name, NULL, &err)) {
        LOGE("action %s: %s", action_name, err != NULL ? err : "refused");
    }
    g_free(err);
}

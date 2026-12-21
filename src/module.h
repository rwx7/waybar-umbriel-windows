/* Umbriel window-minimap module for Waybar — one Waybar module instance.
 *
 * One of these per bar instance that loads the module, which is how Waybar runs
 * two bars on two monitors: each gets its own widgets and its own monitor name, and
 * they share the one Umbriel connection and the one snapshot. Everything here runs
 * on the GLib main context, because Waybar calls in from it and the socket watch
 * fires on it; there is no second thread to lock against.
 */
#ifndef WNW_MODULE_H
#define WNW_MODULE_H

#include <stdbool.h>
#include <stdint.h>

#include <gtk/gtk.h>

#include "state.h"
#include "umbriel_ipc.h"
#include "waybar_cffi_module.h"

typedef struct WnwModule WnwModule;

/*
 * The instance's widgets: root is Waybar's, and this takes it by name (the id in
 * hex), gives it the cffi-umbriel-windows style class, loads the default stylesheet
 * for its screen, and adds the horizontal box everything is drawn into. The realize
 * signal is connected here and its 100 ms settle timer started from it, because
 * Waybar has not mapped its window yet when this runs.
 *
 * The instance owns its WnwConfig, filled with the defaults so a config-less
 * instance still draws.
 */
WnwModule *wnw_module_new(GtkContainer *root, const wbcffi_init_info *info, uint64_t id);

/* One wbcffi_config_entry. "config" and "options" carry the whole options object. */
bool wnw_module_configure(WnwModule *m, const char *key, const char *value, char **err);

/*
 * Shares the snapshot with the instance and registers the update callback keyed by
 * the instance id, which is what turns a snapshot into info->queue_update and hence
 * a wbcffi_update call. The state is not owned; it outlives every instance.
 */
void wnw_module_attach_state(WnwModule *m, WnwState *s);

/*
 * Shares the connection with the instance so a tile click can send its action.
 * Not owned; like the state it outlives every instance. Without it the tiles still
 * draw, they just do nothing when clicked.
 */
void wnw_module_attach_ipc(WnwModule *m, WnwIpc *ipc);

/* Redraw. Safe to call before realize: nothing is drawn until the monitor is known. */
void wnw_module_update(WnwModule *m);

void wnw_module_free(WnwModule *m);

#endif /* WNW_MODULE_H */

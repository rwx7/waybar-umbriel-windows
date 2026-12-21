/* Umbriel window-minimap module for Waybar — one Waybar module instance. */
#include "module.h"

#include <gdk/gdk.h>
#include <glib.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>

#include "columns.h"
#include "config.h"
#include "geometry.h"
#include "log.h"
#include "select.h"
#include "text.h"
#include "umbriel_ipc.h"
#include "visibility.h"

/*
 * The module's stylesheet. Dark fill, light border, light icon
 * foreground -- the border is what makes a small tile read as a rectangle on a bar
 * of any colour, and the focused tile inverts to light-on-dark so focus is legible
 * without colour vision. Urgency keeps the red. A translucent fill of any colour is
 * invisible on a bar of that colour and leaves a 16 px tile reading as nothing at
 * all, which is why the fill is dark.
 *
 * No border-radius: the tiles are rectangles and rounding them was never in the
 * rules the bar ships with. Anyone who wants that look overrides .tile in their
 * own style.css; this file is loaded at APPLICATION priority for that reason.
 *
 * No transition on .tile, and the reason is a flicker bug worth keeping on the record.
 * GTK starts a brand-new widget's background at transparent, so while draw_columns
 * rebuilt the whole tiled row from every snapshot this rule animated every tile in from
 * invisible: measured 0.000 to 0.600 alpha over 89 ms, once per rebuild, and one focus
 * change is three Umbriel events. That fade was the flicker.
 *
 * Tiles are reused by window id now, so a transition here would ease only the tile that
 * just gained or lost focus -- which is what it was written for. It stays out because
 * that ease costs about five extra repaints of the module per focus change for no
 * information a minimap needs to carry. Anyone who wants it can put it on .tile in
 * their own style.css; the reuse is what makes it behave. To see any of this without a
 * screenshot, tools/probe.py.
 */
static const char DEFAULT_STYLESHEET[] =
    ".cffi-umbriel-windows .tile {\n"
    "  background-color: rgba(0, 0, 0, 0.600);\n"
    "  color: #f2f2f2;\n"
    "  border: 1px solid rgba(255, 255, 255, 0.450);\n"
    "}\n"
    "\n"
    ".cffi-umbriel-windows .tile:hover {\n"
    "  background-color: rgba(0, 0, 0, 0.350);\n"
    "}\n"
    "\n"
    ".cffi-umbriel-windows .tile:active {\n"
    "  background-color: rgba(255, 255, 255, 0.850);\n"
    "  border-color: rgba(255, 255, 255, 0.950);\n"
    "  color: #1a1a1a;\n"
    "}\n"
    "\n"
    /* The space between rects. It is a widget with a class rather than a colour
     * baked into the tiles, so a person's style.css can paint it or leave it alone;
     * by default it is the bar showing through. Its width is the spacing config key,
     * not CSS, because the widget's size is set from the layout. */
    ".cffi-umbriel-windows .tile.urgent {\n"
    "  background-color: rgba(251, 44, 54, 0.5);\n"
    "  border: 1px solid rgba(251, 44, 54, 0.8);\n"
    "}\n"
    "\n"
    ".cffi-umbriel-windows .tile.urgent:hover {\n"
    "  background-color: rgba(251, 44, 54, 0.625);\n"
    "}\n";

/* How long to wait after realize before asking GDK which monitor we landed on.
 * Waybar maps its window before it places it, and
 * asking too early gets whichever monitor the window was created on. */
enum { SETTLE_MS = 100 };

struct WnwModule {
    GtkWidget *root; /* Waybar's own widget, never destroyed here */
    GtkWidget *box;
    GtkWidget *label;    /* text mode only; NULL when there is nothing to draw */
    GtkWidget *canvas;   /* graphical mode only: the GtkFixed the tiles sit in */
    GtkWidget *floating; /* graphical mode only: the overlay, reused across snapshots */
    /* Graphical mode only: tiled tiles between snapshots, keyed by a copy of the
     * window id. See collect_tiled_tile. */
    GHashTable *tiled_pool;
    GtkCssProvider *provider;
    GdkScreen *screen; /* the screen the provider was added to; GTK owns it */
    /*
     * Copied out of wbcffi_init_info rather than stored, because the struct is
     * Waybar's and the header does not promise it outlives wbcffi_init -- the Go
     * module copied the same two fields into a closure for the same reason.
     */
    wbcffi_module *wb_obj;
    void (*queue_update)(wbcffi_module *);
    WnwState *state; /* not owned */
    WnwIpc *ipc;     /* not owned; a tile click sends its action through it */
    WnwConfig config;
    char *monitor;
    gulong realize_handler; /* id of the "realize" handler on root; 0 when none */
    guint realize_timeout;
    bool ready;
    bool scale_problem; /* so "I cannot draw" is said once, not per snapshot */
    /* The visibility gate's answer, kept so the reason is logged once per reason and
     * not once per event, and so coming back is a decision: gtk_widget_show_all at the
     * end of draw_graphical would show the box whatever the gate decided, and the text
     * path never calls it at all. */
    bool hidden;
    WnwDraw hidden_reason;
    int applied_spacing;
    int allocated_height; /* last non-zero height Waybar gave the box */
    uint64_t id;
};

static void queue_update(WnwModule *m) {
    if (m->queue_update != NULL) {
        m->queue_update(m->wb_obj);
    }
}

static void on_state_update(void *user) {
    WnwModule *m = user;

    /*
     * The snapshot can move before the widgets are ready -- a workspace event
     * arrives as soon as the socket subscribes -- and drawing into an unrealized
     * bar is how you get a widget with no monitor name.
     */
    if (m->ready) {
        queue_update(m);
    }
}

/*
 * GTK 3.24 has no gdk_monitor_get_connector -- that is a GTK 4 API -- so the
 * output name Umbriel keys on is only reachable through this deprecated GdkScreen
 * pair. The build defines GDK_DISABLE_DEPRECATION_WARNINGS for these two calls
 * and nothing else.
 *
 * Width and height deliberately do not come from gdk_screen_get_monitor_workarea:
 * Umbriel's usable_area is the box the tiles go in,
 * and a second source of truth for it disagrees with the compositor the moment a bar
 * or a layer surface takes space. Both numbers come from the snapshot.
 */
static bool monitor_identity(GtkWidget *root, char **out_name, char **err) {
    GtkWidget *toplevel = gtk_widget_get_toplevel(root);
    GdkWindow *gdk_window;
    GdkScreen *screen;
    const char *name;
    gint num;

    if (!GTK_IS_WINDOW(toplevel)) {
        return wnw_set_error(err, "the module's widget has no window above it (is a %s)",
                             G_OBJECT_TYPE_NAME(toplevel));
    }
    gdk_window = gtk_widget_get_window(toplevel);
    if (gdk_window == NULL) {
        return wnw_set_error(err, "the module's window has no GdkWindow: is it not realized yet?");
    }
    screen = gtk_widget_get_screen(toplevel);
    num = gdk_screen_get_monitor_at_window(screen, gdk_window);
    if (num < 0 || num >= gdk_screen_get_n_monitors(screen)) {
        return wnw_set_error(err, "GDK puts this window on monitor %d of %d", num,
                             gdk_screen_get_n_monitors(screen));
    }
    name = gdk_screen_get_monitor_plug_name(screen, num);
    if (name == NULL || name[0] == '\0') {
        return wnw_set_error(err,
                             "monitor %d has no connector name, so Umbriel cannot be asked "
                             "for its windows",
                             num);
    }
    *out_name = g_strdup(name);
    return true;
}

static gboolean on_settle(gpointer user) {
    WnwModule *m = user;
    char *name = NULL;
    char *err = NULL;

    m->realize_timeout = 0;
    if (!monitor_identity(m->root, &name, &err)) {
        LOGE("realize: %s", err != NULL ? err : "no monitor");
        g_free(err);
        return G_SOURCE_REMOVE;
    }
    g_free(m->monitor);
    m->monitor = name;
    m->ready = true;
    LOGD("got monitor! id=%" PRIx64 " name=%s", m->id, m->monitor);
    queue_update(m);
    return G_SOURCE_REMOVE;
}

static void on_realize(GtkWidget *widget, gpointer user) {
    WnwModule *m = user;

    (void)widget;
    if (m->realize_timeout != 0) {
        return;
    }
    m->realize_timeout = g_timeout_add(SETTLE_MS, on_settle, m);
}

WnwModule *wnw_module_new(GtkContainer *root, const wbcffi_init_info *info, uint64_t id) {
    WnwModule *m;
    GtkStyleContext *style;
    GError *err = NULL;
    char name[32];

    if (root == NULL || info == NULL || info->obj == NULL) {
        LOGE("module init needs a root widget and a waybar object");
        return NULL;
    }
    m = g_malloc0(sizeof(*m));
    m->root = GTK_WIDGET(root);
    m->wb_obj = info->obj;
    m->queue_update = info->queue_update;
    m->id = id;
    wnw_config_init(&m->config);

    /*
     * The name is what the CSS and any debugging selector hang off, and every bar
     * instance needs a different one, so it is the instance id in hex.
     */
    snprintf(name, sizeof(name), "%" PRIx64, id);
    gtk_widget_set_name(m->root, name);
    style = gtk_widget_get_style_context(m->root);
    gtk_style_context_add_class(style, "cffi-umbriel-windows");

    m->provider = gtk_css_provider_new();
    if (!gtk_css_provider_load_from_data(m->provider, DEFAULT_STYLESHEET, -1, &err)) {
        LOGE("could not load the default stylesheet: %s", err != NULL ? err->message : "unknown error");
        g_clear_error(&err);
        g_object_unref(m->provider);
        wnw_config_free(&m->config);
        g_free(m);
        return NULL;
    }
    m->screen = gtk_widget_get_screen(m->root);
    gtk_style_context_add_provider_for_screen(m->screen, GTK_STYLE_PROVIDER(m->provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    m->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, m->config.spacing);
    m->applied_spacing = m->config.spacing;
    gtk_container_add(root, m->box);
    /* Keys are the pool's own copies, not the tile's: prepare_tile replaces the
     * tile's id string, and a key aliasing it would be freed under the table. */
    m->tiled_pool = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    /*
     * The signal handler is disconnected in wnw_module_free: the root widget is
     * Waybar's and outlives the instance, so a handler left behind would run
     * against freed memory the next time the bar is realized. The id is kept so
     * the free can disconnect by id -- g_signal_handlers_disconnect_by_func
     * would have to cast this function pointer to gpointer, which ISO C forbids.
     */
    m->realize_handler = g_signal_connect(root, "realize", G_CALLBACK(on_realize), m);
    LOGD("init id=%" PRIx64, id);
    return m;
}

bool wnw_module_configure(WnwModule *m, const char *key, const char *value, char **err) {
    if (m == NULL) {
        return false;
    }
    return wnw_config_apply(&m->config, key, value, err);
}

void wnw_module_attach_state(WnwModule *m, WnwState *s) {
    if (m == NULL || s == NULL) {
        return;
    }
    m->state = s;
    /* Keyed by the instance id, so re-attaching replaces rather than duplicates. */
    wnw_state_on_update(s, m->id, on_state_update, m);
}

void wnw_module_attach_ipc(WnwModule *m, WnwIpc *ipc) {
    if (m != NULL) {
        m->ipc = ipc;
    }
}

/*
 * ============================ graphical mode ============================
 *
 * The bar is a canvas: each column sits at its real scaled x inside the output and
 * each tile at its real scaled y, so scrolling the workspace slides the drawn columns
 * left and a window that is off the workspace stays off the bar. Packing the columns
 * into a box instead would lose the y position and re-anchor the strip to the
 * leftmost window. The style-class contract is .column, .tile,
 * .tile.urgent, :active, :hover, .floating -- that is what a stylesheet paints.
 */

/* How the next snapshot finds the overlay to reuse instead of rebuilding it. */
#define FLOATING_NAME "umbriel-floating"

/* Object data keys. Both are freed with the widget, so a reused tile cannot keep a
 * previous window's id or tooltip. */
#define TILE_ID_KEY "wnw-window-id"
#define TILE_TIP_KEY "wnw-tooltip"

static void on_tile_realize(GtkWidget *tile, gpointer user) {
    GdkWindow *window = gtk_widget_get_window(tile);
    GdkCursor *cursor;

    (void)user;
    /* The hand, because a tile is clickable and nothing else says so. */
    cursor = gdk_cursor_new_from_name(gtk_widget_get_display(tile), "pointer");
    if (window != NULL && cursor != NULL) {
        gdk_window_set_cursor(window, cursor);
    }
    if (cursor != NULL) {
        g_object_unref(cursor);
    }
}

static gboolean on_tile_tooltip(GtkWidget *tile, gint x, gint y, gboolean keyboard_mode, GtkTooltip *tip,
                                gpointer user) {
    const char *text = g_object_get_data(G_OBJECT(tile), TILE_TIP_KEY);

    (void)x;
    (void)y;
    (void)keyboard_mode;
    (void)user;
    if (text == NULL || text[0] == '\0') {
        return FALSE;
    }
    gtk_tooltip_set_text(tip, text);
    return TRUE;
}

static gboolean on_tile_button(GtkWidget *tile, GdkEventButton *event, gpointer user) {
    WnwModule *m = user;
    const char *id = g_object_get_data(G_OBJECT(tile), TILE_ID_KEY);
    const char *action = NULL;
    char *err = NULL;

    switch (event->button) {
    case GDK_BUTTON_PRIMARY:
        action = m->config.on_tile_click;
        break;
    case GDK_BUTTON_MIDDLE:
        action = m->config.on_tile_middle_click;
        break;
    case GDK_BUTTON_SECONDARY:
        action = m->config.on_tile_right_click;
        break;
    }
    /* Nothing bound to this button is not a problem, and this fires on every click in
     * the bar, so it stays quiet. */
    if (action == NULL || action[0] == '\0') {
        return FALSE;
    }
    /*
     * A window Umbriel gave no id is drawn and inert by design: the tile is worth more
     * than an action that could only target the wrong window. The empty string is
     * exactly WnwWindow::has_id == false (src/state.c:143), and the id here is a copy
     * of that field. Saying which action was skipped is the whole point -- an operator
     * who clicks a tile that does nothing needs to know it was this window, not that
     * their config is wrong.
     */
    if (id == NULL || id[0] == '\0') {
        LOGD("id=%" PRIx64 ": not sending \"%s\"; this window has no id", m->id, action);
        return FALSE;
    }
    if (m->ipc == NULL) {
        LOGE("id=%" PRIx64 ": cannot send \"%s\"; this instance has no umbriel connection", m->id, action);
        return FALSE;
    }
    if (!wnw_ipc_action(m->ipc, action, id, &err)) {
        LOGE("tile action \"%s\" on window %s: %s", action, id, err != NULL ? err : "no detail");
    }
    g_free(err);
    return TRUE;
}

/* PRELIGHT is what the stylesheet's .tile:hover rule paints, and a GtkEventBox does
 * not take it on its own; FALSE so the event keeps travelling. */
static gboolean on_tile_enter(GtkWidget *tile, GdkEventCrossing *event, gpointer user) {
    (void)event;
    (void)user;
    gtk_widget_set_state_flags(tile, GTK_STATE_FLAG_PRELIGHT, FALSE);
    return FALSE;
}

static gboolean on_tile_leave(GtkWidget *tile, GdkEventCrossing *event, gpointer user) {
    (void)event;
    (void)user;
    gtk_widget_unset_state_flags(tile, GTK_STATE_FLAG_PRELIGHT);
    return FALSE;
}

/* A tile is created once and then reused by window id -- the tiled row through
 * tiled_pool, the overlay through its own table -- so the signals are connected only
 * on creation. */
static GtkWidget *new_tile(WnwModule *m) {
    GtkWidget *tile = gtk_event_box_new();

    g_signal_connect(tile, "realize", G_CALLBACK(on_tile_realize), NULL);
    g_signal_connect(tile, "query-tooltip", G_CALLBACK(on_tile_tooltip), NULL);
    g_signal_connect(tile, "button-press-event", G_CALLBACK(on_tile_button), m);
    g_signal_connect(tile, "enter-notify-event", G_CALLBACK(on_tile_enter), NULL);
    g_signal_connect(tile, "leave-notify-event", G_CALLBACK(on_tile_leave), NULL);
    gtk_widget_set_has_tooltip(tile, TRUE);
    gtk_widget_add_events(tile, GDK_BUTTON_PRESS_MASK | GDK_POINTER_MOTION_MASK | GDK_ENTER_NOTIFY_MASK |
                                    GDK_LEAVE_NOTIFY_MASK);
    return tile;
}

/*
 * One window rule set applied to a tile. The tile's children are dropped first: the
 * icon label belongs to whatever matched last time, and a rule that stopped matching
 * must not leave it behind. A rule matches when every field it names matches, and
 * stops the walk unless it asks to continue.
 */
static void destroy_child(GtkWidget *child, gpointer user) {
    (void)user;
    gtk_widget_destroy(child);
}

static void apply_window_rules(WnwModule *m, GtkWidget *tile, const WnwWindow *win, int w, int h,
                               bool show_icon) {
    GtkStyleContext *style = gtk_widget_get_style_context(tile);
    bool icon_added = false;
#ifdef DEBUG
    /* Only the TRACE line at the end of this function reads it, and this runs per
     * tile per snapshot, so a release build does not build the string at all -- the
     * same reason LOGT compiles out, and the reason it is guarded here rather than
     * left to expand to nothing. */
    GString *matched = g_string_new(NULL);
#endif

    gtk_container_foreach(GTK_CONTAINER(tile), destroy_child, NULL);
    /*
     * Every rule's class comes off before any goes on. The loop below stops at the
     * first rule that matches without asking to continue, so a class added by a rule
     * further down would still be on the widget when a later snapshot stops matching
     * it -- and a window's title changes constantly, which is exactly how a rule
     * stops matching. Only reused tiles can carry a class in from a previous window,
     * which is the floating overlay.
     */
    for (size_t i = 0; i < m->config.n_rules; i++) {
        if (m->config.rules[i].cls != NULL) {
            gtk_style_context_remove_class(style, m->config.rules[i].cls);
        }
    }

    for (size_t i = 0; i < m->config.n_rules; i++) {
        const WnwWindowRule *rule = &m->config.rules[i];

        if (!wnw_rule_matches(rule, win->app_id, win->title)) {
            continue;
        }
        if (rule->cls != NULL) {
            gtk_style_context_add_class(style, rule->cls);
#ifdef DEBUG
            if (matched->len != 0) {
                g_string_append_c(matched, ' ');
            }
            g_string_append(matched, rule->cls);
#endif
        }
        /* One icon per tile, and only on a tile big enough to hold it: an icon in a
         * 6 px tile pushes the tile's colour out of the bar. */
        if (!icon_added && show_icon && rule->icon != NULL && rule->icon[0] != '\0' &&
            w >= m->config.icon_min_size && h >= m->config.icon_min_size) {
            gtk_container_add(GTK_CONTAINER(tile), gtk_label_new(rule->icon));
            icon_added = true;
#ifdef DEBUG
            g_string_append_printf(matched, " icon=%s", rule->icon);
#endif
        }
        if (!rule->cont) {
            break;
        }
    }
#ifdef DEBUG
    /* Nothing is said when no rule matched, because that is the common case and this
     * runs per tile per snapshot. When a rule does match, this is the only way to see
     * it without a widget inspector: "my CSS is not working" is usually a rule that
     * never matched, and the classes it did add are the answer. */
    if (matched->len != 0) {
        LOGT("id=%" PRIx64 ": tile %s got %s", m->id, win->app_id != NULL ? win->app_id : "?", matched->str);
    }
    g_string_free(matched, TRUE);
#endif
}

/*
 * Bring a tile up to date with a window: its id and tooltip, its urgency, whether it
 * and its column are :active, and its rules. Called for new and reused tiles alike,
 * which is what makes reuse safe -- a floating tile that outlives a focus change gets
 * the new state rather than keeping the old one.
 */
static void prepare_tile(WnwModule *m, GtkWidget *tile, const WnwWindow *win, GtkWidget *column, int w, int h,
                         bool show_icon) {
    GtkStyleContext *style;

    g_object_set_data_full(G_OBJECT(tile), TILE_ID_KEY, g_strdup(win->id), g_free);
    g_object_set_data_full(G_OBJECT(tile), TILE_TIP_KEY,
                           g_strdup(win->title != NULL ? win->title : win->app_id), g_free);

    style = gtk_widget_get_style_context(tile);
    gtk_style_context_add_class(style, "tile");
    if (win->urgent) {
        gtk_style_context_add_class(style, "urgent");
    } else {
        gtk_style_context_remove_class(style, "urgent");
    }

    if (win->active) {
        gtk_widget_set_state_flags(tile, GTK_STATE_FLAG_ACTIVE, FALSE);
        if (column != NULL) {
            gtk_widget_set_state_flags(column, GTK_STATE_FLAG_ACTIVE, FALSE);
        }
    } else {
        gtk_widget_unset_state_flags(tile, GTK_STATE_FLAG_ACTIVE);
    }

    apply_window_rules(m, tile, win, w, h, show_icon);
}

static void destroy_if_not_floating(GtkWidget *child, gpointer user) {
    (void)user;
    if (g_strcmp0(gtk_widget_get_name(child), FLOATING_NAME) != 0) {
        gtk_widget_destroy(child);
    }
}

static void collect_floating_tile(GtkWidget *child, gpointer user) {
    GHashTable *have = user;
    const char *id = g_object_get_data(G_OBJECT(child), TILE_ID_KEY);

    if (id != NULL) {
        g_hash_table_replace(have, (gpointer)id, child);
    }
}

static void destroy_leftover_tile(gpointer key, gpointer value, gpointer user) {
    (void)key;
    (void)user;
    gtk_widget_destroy(GTK_WIDGET(value));
}

/*
 * Park one tiled tile of the previous snapshot in the pool so the next snapshot can
 * place it again instead of building a replacement. A tile is the part worth keeping:
 * its tooltip, its click target, its cursor, its rule classes and above all its style
 * context, which is what makes a state change animate instead of restarting.
 *
 * The column it sat in is not worth keeping -- it is a stateless GtkFixed whose job
 * is to carry the .column class and the column's x -- so the tiles have to be lifted
 * out before it dies. That is what the ref around the remove is for: the column holds
 * the only reference, so unlinking first would let the tile die on the spot, and
 * get_children hands back an unreferenced list whose later entries are still in it.
 */
static void collect_tiled_tile(GtkWidget *tile, gpointer user) {
    GHashTable *pool = user;
    const char *id = g_object_get_data(G_OBJECT(tile), TILE_ID_KEY);

    /* A gap widget: nothing here is worth keeping, and it goes with its column. */
    if (id == NULL) {
        return;
    }
    /* Two tiles with one id cannot happen -- state.c destroys the earlier window of a
     * duplicate id -- but parking a second would leak a reference on a widget nothing
     * can reach again, so refuse rather than trust it. */
    if (g_hash_table_contains(pool, id)) {
        return;
    }
    g_object_ref(tile);
    gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(tile)), tile);
    g_hash_table_replace(pool, g_strdup(id), tile);
}

static void collect_tiled_tiles(GtkWidget *column, gpointer user) {
    GList *kids, *l;

    /* The overlay runs its own reuse pass and keys it the same way; its tiles belong
     * to that table, not this one. */
    if (g_strcmp0(gtk_widget_get_name(column), FLOATING_NAME) == 0) {
        return;
    }
    kids = gtk_container_get_children(GTK_CONTAINER(column));
    for (l = kids; l != NULL; l = l->next) {
        collect_tiled_tile(l->data, user);
    }
    g_list_free(kids);
}

/* Drop every parked tile this snapshot did not ask for: a window that closed, scrolled
 * off the bar, or stopped being tiled. */
static void destroy_pooled_tile(gpointer key, gpointer value, gpointer user) {
    (void)key;
    (void)user;
    gtk_widget_destroy(GTK_WIDGET(value));
    g_object_unref(value); /* the reference that kept it parked */
}

static void clear_tiled_pool(WnwModule *m) {
    GHashTableIter it;
    gpointer key, value;

    /* foreach would leave the entries pointing at destroyed widgets, and this pool
     * outlives the call -- unlike the overlay's, which is thrown away after. */
    g_hash_table_iter_init(&it, m->tiled_pool);
    while (g_hash_table_iter_next(&it, &key, &value)) {
        g_hash_table_iter_remove(&it); /* frees the pool's copy of the id */
        destroy_pooled_tile(key, value, NULL);
    }
}

static void draw_columns(WnwModule *m, const WnwSelection *sel, double scale, int bar_w, int bar_h) {
    WnwColumn *cols;
    size_t n_cols = 0;
#ifdef DEBUG
    /* The TRACE line at the end is the only reader of all three, so a release build
     * neither counts them nor builds the x list nor carries the format string. */
    size_t drawn = 0, columns = 0;
    GString *xs = g_string_new(NULL);
#endif
    int tile_h = wnw_geometry_inner(bar_h, m->config.column_borders);
    /* Every tile of this snapshot is mapped through the same box, so the view is
     * built once here rather than eleven arguments at each call. */
    const WnwTileView view = {
        .scale = scale, .bar_w = bar_w, .bar_h = tile_h, .origin_x = sel->origin_x, .origin_y = sel->origin_y
    };

    /* Lift this snapshot's tiles into the pool, then drop the columns that held them.
     * Columns and gaps are rebuilt; the tiles are placed again below, by window id. */
    gtk_container_foreach(GTK_CONTAINER(m->canvas), collect_tiled_tiles, m->tiled_pool);
    gtk_container_foreach(GTK_CONTAINER(m->canvas), destroy_if_not_floating, NULL);

    cols = wnw_columns_group(&sel->tiled, &n_cols);
    int prev_right = -1;
    for (size_t c = 0; c < n_cols; c++) {
        GtkWidget *column;
        WnwTileBox col_box;
        int cx, cw;
        bool show_icon = cols[c].n == 1 || m->config.icon_min_size > 0;
        /* One call per column for its position: every tile in an Umbriel column shares
         * the column's x, so the first tile says where the column is. Its own width is
         * dropped in favour of the column helper below. */
        wnw_geometry_tile(cols[c].tiles[0], &m->config, &view, &col_box);
        cx = col_box.x;
        cw = wnw_geometry_column_width(&cols[c], scale);
        if (cw <= 0) {
            continue; /* scrolled off the bar */
        }
        /* The workspace's own gaps between columns round to nothing at a bar's scale,
         * which is what made the strip read as one block. */
        cx = wnw_geometry_column_x(cx, prev_right, m->config.spacing);
        prev_right = cx + cw;
        column = gtk_fixed_new();
#ifdef DEBUG
        columns++;
        if (xs->len != 0) {
            g_string_append_c(xs, ',');
        }
        g_string_append_printf(xs, "%d", cx);
#endif
        gtk_style_context_add_class(gtk_widget_get_style_context(column), "column");
        gtk_widget_set_size_request(column, cw, tile_h);
        gtk_fixed_put(GTK_FIXED(m->canvas), column, cx, 0);

        for (size_t t = 0; t < cols[c].n; t++) {
            const WnwWindow *win = cols[c].tiles[t];
            WnwTileBox box;
            GtkWidget *tile;
            int y, h;
            int gap_h = 0, natural = 0;
            gboolean reused;

            wnw_geometry_tile(win, &m->config, &view, &box);
            y = box.y;
            /* The tile's width is the column's, so box.w is not read here: a tile that
             * has nothing of it on the bar has nothing of it on the bar at any width. */
            h = box.h;
            if (h <= 0) {
                continue; /* nothing of this window is on the bar */
            }
            /* Only a tile with a follower pays for the gap, and the gap comes off the
             * tile rather than pushing the column taller: otherwise the last window in
             * a tall column would be pushed off the bottom of the bar by a line. The
             * follower is the next window in the column that is on the bar at all --
             * tiles are sorted top to bottom, but a short window can scale to nothing
             * and sit between two that are drawn -- because a gap carved towards a
             * window nobody draws shrinks a tile to separate it from nothing. */
            for (size_t f = t + 1; f < cols[c].n; f++) {
                WnwTileBox fb;

                wnw_geometry_tile(cols[c].tiles[f], &m->config, &view, &fb);
                if (fb.h <= 0) {
                    continue;
                }
                /* What the scaled geometry already leaves here before any spacing is
                 * carved; the gap makes this up to spacing rather than adding to it. */
                natural = fb.y - (y + h);
                wnw_geometry_gap(m->config.spacing, h, natural, &h, &gap_h);
                break;
            }
            /* Reuse by window id, exactly as the overlay does. prepare_tile re-derives
             * everything the snapshot decides -- id, tooltip, urgency, :active, rules --
             * which is what makes a surviving tile safe rather than stale. */
            tile = g_hash_table_lookup(m->tiled_pool, win->id);
            reused = tile != NULL;
            if (!reused) {
                tile = new_tile(m);
            }
            gtk_widget_set_size_request(tile, cw, h);
            /* The tile goes at the column's x, which is 0 inside the column's own box:
             * the column carries the horizontal position so .column can be styled. */
            gtk_fixed_put(GTK_FIXED(column), tile, 0, y);
            if (reused) {
                /* The column owns it from here, so the parking reference can go; take it
                 * out of the pool first, so nothing can hand the same tile out twice. */
                g_hash_table_remove(m->tiled_pool, win->id);
                g_object_unref(tile);
            }
            prepare_tile(m, tile, win, column, cw, h, show_icon);
            if (gap_h > 0) {
                /* A plain box, in the space the tile gave up. It has no window of its
                 * own, so it cannot take a click away from the tile above or below it.
                 * Its only job is to carry the .gap class the stylesheet paints. */
                GtkWidget *gap = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

                gtk_style_context_add_class(gtk_widget_get_style_context(gap), "gap");
                gtk_widget_set_size_request(gap, cw, gap_h);
                gtk_fixed_put(GTK_FIXED(column), gap, 0, y + h);
            }
#ifdef DEBUG
            drawn++;
#endif
        }
    }
    wnw_columns_free(cols, n_cols);
    /* Whatever the pool still holds belongs to a window this snapshot does not draw. */
    clear_tiled_pool(m);
#ifdef DEBUG
    /* The graphical twin of the text mode's draw line, and for the same reason: it
     * answers "is the bar drawing what the compositor says it has?" without a
     * screenshot. The x list is the part that shows the anchor doing its job -- scroll
     * the workspace and these numbers move the other way, and a column that was off
     * the bar arrives at a small x instead of snapping back onto it. The scale is here
     * because a bar that looks wrong is usually one that scaled wrong, and it is the
     * one number not visible in the widgets. */
    LOGT("id=%" PRIx64 ": drew %zu tiles in %zu columns at x %s, %zu floating, %zu tiled, "
         "anchor %d,%d extent %d area %dx%d, scale %.4f bar %dx%d on %s",
         m->id, drawn, columns, xs->len != 0 ? xs->str : "(none)", sel->floating.n, sel->tiled.n,
         sel->origin_x, sel->origin_y, sel->extent_w, sel->area_w, sel->area_h, scale, bar_w, bar_h,
         m->monitor);
    g_string_free(xs, TRUE);
#endif
}

/*
 * The floating overlay, reused across snapshots and keyed by window id: a floating
 * window that does not move keeps its widget, and with it its tooltip and click
 * target, which stops a drag from losing the
 * widget under the pointer. show-floating decides whether it exists at all.
 */
static void draw_floating(WnwModule *m, const WnwSelection *sel, double scale, int bar_w, int bar_h) {
    bool show = m->config.show_floating == WNW_FLOAT_ALWAYS ||
                (m->config.show_floating == WNW_FLOAT_AUTO && sel->floating.n > 0);
    /* Each of these pays its own CSS border and nothing else: the overlay is not a
     * column, so the column's border does not come off its height. */
    int fw = wnw_geometry_inner(bar_w, m->config.floating_borders);
    int fh = wnw_geometry_inner(bar_h, m->config.floating_borders);
    const WnwTileView view = {
        .scale = scale, .bar_w = fw, .bar_h = fh, .origin_x = sel->origin_x, .origin_y = sel->origin_y
    };
    GHashTable *leftover;
    bool any_active = false;

    if (!show) {
        if (m->floating != NULL) {
            gtk_widget_destroy(m->floating);
            m->floating = NULL;
        }
        return;
    }
    if (m->floating == NULL) {
        m->floating = gtk_fixed_new();
        gtk_widget_set_name(m->floating, FLOATING_NAME);
        gtk_style_context_add_class(gtk_widget_get_style_context(m->floating), "floating");
        gtk_widget_set_size_request(m->floating, fw, fh);
        gtk_fixed_put(GTK_FIXED(m->canvas), m->floating, 0, 0);
    } else {
        gtk_widget_set_size_request(m->floating, fw, fh);
    }

    /*
     * Keyed by the id's CONTENT, not its address. The keys are the strings each tile
     * owns (g_strdup'd in prepare_tile) and the lookups pass WnwWindow::id, so a
     * pointer-equal table -- g_direct_hash -- matches nothing and every floating tile
     * is rebuilt each snapshot, which is the one thing this function exists to avoid.
     * No key destroy function: the widget owns the string, so removing an entry cannot
     * pull it out from under the tile that still carries it.
     */
    leftover = g_hash_table_new(g_str_hash, g_str_equal);
    gtk_container_foreach(GTK_CONTAINER(m->floating), collect_floating_tile, leftover);

    for (size_t i = 0; i < sel->floating.n; i++) {
        const WnwWindow *win = sel->floating.items[i];
        WnwTileBox box;
        GtkWidget *tile;

        tile = g_hash_table_lookup(leftover, win->id);
        /* The key is the widget's own string, so removing it from the table cannot
         * free it under the widget that still carries it. */
        g_hash_table_remove(leftover, win->id);
        if (tile == NULL) {
            tile = new_tile(m);
        }
        wnw_geometry_tile(win, &m->config, &view, &box);
        if (box.w <= 0 || box.h <= 0) {
            /*
             * Nothing of this window is on the bar. A reused tile has to be destroyed
             * here rather than resized: gtk_widget_set_size_request reads a negative
             * as "use the natural size", so a scrolled-off floating window would come
             * back as a small rectangle instead of disappearing -- and a reused tile is
             * precisely the case where one exists.
             */
            if (tile != NULL) {
                gtk_widget_destroy(tile);
            }
            continue;
        }
        if (gtk_widget_get_parent(tile) == NULL) {
            gtk_fixed_put(GTK_FIXED(m->floating), tile, box.x, box.y);
        } else {
            gtk_fixed_move(GTK_FIXED(m->floating), tile, box.x, box.y);
        }
        gtk_widget_set_size_request(tile, box.w, box.h);
        prepare_tile(m, tile, win, NULL, box.w, box.h, m->config.icon_min_size > 0);
        if (win->active) {
            any_active = true;
        }
    }

    /* Whatever the snapshot no longer lists is a window that closed or stopped
     * floating. */
    g_hash_table_foreach(leftover, destroy_leftover_tile, NULL);
    g_hash_table_destroy(leftover);

    if (any_active) {
        gtk_widget_set_state_flags(m->floating, GTK_STATE_FLAG_ACTIVE, FALSE);
    } else {
        gtk_widget_unset_state_flags(m->floating, GTK_STATE_FLAG_ACTIVE);
    }
}

/*
 * The strip for the workspace in `sel`. The caller selected it and frees it: the
 * visibility gate has to decide on the same selection the drawing uses, so the
 * selection cannot be this function's private business any more.
 */
static void draw_graphical(WnwModule *m, const WnwSelection *sel) {
    int bar_h, bar_w;
    double scale;

    /*
     * Latched on the first non-zero allocation, not re-read every draw, and that is
     * load-bearing rather than timid. The bar's height here is content-sized, and the
     * tiles are children of the widget whose allocation feeds the scale, so re-reading
     * it closes a loop: an icon label inside a tile asks for more height than the tile
     * was given, the bar grows to fit it, the scale grows with it, and the next draw
     * asks for more still. Measured on a live bar with one icon per tile: 18 px, 28,
     * 34, 37, 39, 40 over twenty draws before it saturated.
     *
     * What that costs: a bar whose height changes at runtime keeps the scale it
     * started with until the bar restarts. Waybar restarts on a config change anyway,
     * and a wrong-but-stable minimap beats one that inflates the bar under itself.
     */
    if (m->allocated_height == 0 && gtk_widget_get_allocated_height(m->box) > 0) {
        m->allocated_height = gtk_widget_get_allocated_height(m->box);
    }
    bar_h = m->allocated_height;
    if (bar_h <= 0 || sel->area_h <= 0) {
        /* Said once, not per snapshot: a workspace event comes with every focus
         * change, and an operator watching a bar that cannot scale does not need the
         * same line eight times a second. */
        if (!m->scale_problem) {
            m->scale_problem = true;
            LOGE("id=%" PRIx64 ": cannot scale the workspace into the bar (bar height %d, output "
                 "usable_area height %d)",
                 m->id, bar_h, sel->area_h);
        }
        return;
    }
    /* "max-height": the operator's own ceiling on the minimap, so a deliberately tall bar can
     * still draw a small one. Capping the scaled height rather than the widget's allocation is
     * what makes it rescale instead of crop: everything below derives from this bar_h. */
    bar_h = wnw_geometry_strip_height(bar_h, m->config.max_height);
    if (m->scale_problem) {
        m->scale_problem = false;
        LOGD("id=%" PRIx64 ": drawing again after a scaling problem", m->id);
    }

    scale = (double)bar_h / (double)sel->area_h;
    /* As wide as the workspace needs and never narrower than one screen: a strip that
     * is only as wide as the viewport is what made the bar shrink when a column
     * scrolled off it. */
    bar_w = (int)lround((double)(sel->extent_w > sel->area_w ? sel->extent_w : sel->area_w) * scale);

    if (m->canvas == NULL) {
        m->canvas = gtk_fixed_new();
        gtk_widget_set_halign(m->canvas, GTK_ALIGN_START);
        /* A capped strip has to sit somewhere in the bar, and centred reads as deliberate
         * while a top edge reads as a bug. With no cap the canvas asks for the bar's whole
         * height, so this changes nothing until someone sets one. */
        gtk_widget_set_valign(m->canvas, GTK_ALIGN_CENTER);
        gtk_box_pack_start(GTK_BOX(m->box), m->canvas, FALSE, FALSE, 0);
    }
    gtk_widget_set_size_request(m->canvas, bar_w, bar_h);

    /* floating-position decides the overlay's order among the canvas's children, which
     * is what decides whether a floating tile covers a tiled one: left means it was
     * put in first and so sits underneath. Its old meaning -- which end of the box the
     * floating windows were stacked at -- has no meaning on a canvas that places them
     * where they really are. */
    if (m->config.floating_position == WNW_FLOAT_POS_LEFT) {
        draw_floating(m, sel, scale, bar_w, bar_h);
    }
    /* The bar's own height, not a border-adjusted one: draw_columns sizes the column
     * box and draw_floating sizes the overlay box, each with its own border. */
    draw_columns(m, sel, scale, bar_w, bar_h);
    if (m->config.floating_position == WNW_FLOAT_POS_RIGHT) {
        draw_floating(m, sel, scale, bar_w, bar_h);
    }

    gtk_widget_show_all(m->box);
}

/*
 * Take the module off screen, and with it everything it had drawn: the next draw
 * starts from nothing, so no widget survives a hide holding the snapshot from
 * before it. That is the difference between a module that comes back and one that
 * comes back wrong. The floating tiles remove themselves from their own bookkeeping
 * as their widgets die, so destroying the overlay is enough for them.
 */
static void hide_module(WnwModule *m) {
    if (m->label != NULL) {
        gtk_widget_destroy(m->label);
        m->label = NULL;
    }
    if (m->floating != NULL) {
        gtk_widget_destroy(m->floating);
        m->floating = NULL;
    }
    clear_tiled_pool(m);
    if (m->canvas != NULL) {
        gtk_widget_destroy(m->canvas);
        m->canvas = NULL;
    }
    m->hidden = true;
    gtk_widget_set_visible(m->box, FALSE);
}

void wnw_module_update(WnwModule *m) {
    WnwSelection sel = { 0 };
    char *text;

    if (m == NULL || !m->ready) {
        return;
    }
    /* A config change means a new spacing, and this is the one place that runs
     * after both the config and the widgets exist. */
    if (m->applied_spacing != m->config.spacing) {
        m->applied_spacing = m->config.spacing;
        gtk_box_set_spacing(GTK_BOX(m->box), m->applied_spacing);
    }

    /* Selected once, here, so the gate and the drawing both read the same windows: a
     * count of what exists rather than what would be drawn would hide a lone visible
     * window behind a minimized one nobody draws. A refusal has already logged its one
     * ERROR, and nothing here could have drawn anyway. */
    if (!wnw_select_monitor(m->state, m->monitor, &sel)) {
        wnw_selection_clear(&sel);
        return;
    }

    /*
     * The gate, before either mode draws. Both modes obey it: an operator who asked
     * for one window to be hidden does not mean "except in text mode".
     */
    const WnwWorkspace *ws = wnw_state_active_workspace(m->state, m->monitor);
    WnwDraw why =
        wnw_visibility_check(&m->config, ws != NULL ? ws->layout : NULL, wnw_selection_window_count(&sel),
                             wnw_selection_has_offscreen_window(&sel));
    if (why != WNW_DRAW) {
        /* Once per reason, the way scale_problem says "I cannot draw" once, and
         * naming the layout: an operator whose bar went blank because Umbriel learned
         * a fifth layout needs the word, not the fact that the list refused it. */
        if (!m->hidden || m->hidden_reason != why) {
            if (why == WNW_DRAW_NO_LAYOUT) {
                LOGD("id=%" PRIx64 ": not drawing (layout %s is not in \"layouts\")", m->id,
                     ws != NULL && ws->layout != NULL && ws->layout[0] != '\0' ? ws->layout : "(none)");
            } else if (why == WNW_DRAW_NO_WINDOWS) {
                LOGD("id=%" PRIx64 ": not drawing (no windows on the workspace)", m->id);
            } else if (why == WNW_DRAW_ALL_VISIBLE) {
                LOGD("id=%" PRIx64 ": not drawing (every window fits on the output, and "
                     "hide-when-all-visible is on)",
                     m->id);
            }
        }
        hide_module(m);
        m->hidden_reason = why;
        wnw_selection_clear(&sel);
        return;
    }
    if (m->hidden) {
        m->hidden = false;
        gtk_widget_set_visible(m->box, TRUE);
    }

    if (m->config.mode != WNW_MODE_TEXT) {
        draw_graphical(m, &sel);
        wnw_selection_clear(&sel);
        return;
    }
    /* The text renderer selects for itself, so the selection is done with here: one
     * extra walk over tens of pointers per event, which is what the gate's single
     * definition of "what would be drawn" costs in the mode that has no tiles. */
    wnw_selection_clear(&sel);

    /*
     * The label is created only while there is something to say and destroyed when
     * the workspace empties, because an empty label still
     * takes its padding in the bar, so an always-present widget is a visible gap.
     * gtk_widget_destroyed is GTK's own idiom for nulling a pointer when the widget
     * goes away, which covers the case where Waybar destroys the box under us.
     */
    text = wnw_text_render(m->state, m->monitor, &m->config.symbols);
    if (text == NULL) {
        return;
    }
    if (text[0] == '\0') {
        g_free(text);
        if (m->label != NULL) {
            gtk_widget_destroy(m->label);
            m->label = NULL;
        }
        return;
    }
    if (m->label == NULL) {
        m->label = gtk_label_new(NULL);
        g_signal_connect(m->label, "destroy", G_CALLBACK(gtk_widget_destroyed), &m->label);
        gtk_box_pack_start(GTK_BOX(m->box), m->label, FALSE, FALSE, 0);
        gtk_widget_show(m->label);
    }
    /* Markup, not text: the urgent column arrives wrapped in a span whose constants
     * this module owns, and the symbols inside it are already escaped.
     * gtk_label_set_text would print the span tags in the bar. */
    gtk_label_set_markup(GTK_LABEL(m->label), text);
    /* TRACE only, and only on the debug .so: it is the line that answers "is the
     * bar drawing what the compositor says it has?" without a screenshot. */
    LOGT("id=%" PRIx64 ": drew \"%s\" on %s", m->id, text, m->monitor);
    g_free(text);
}

void wnw_module_free(WnwModule *m) {
    if (m == NULL) {
        return;
    }
    if (m->state != NULL) {
        wnw_state_remove_update(m->state, m->id);
    }
    if (m->realize_timeout != 0) {
        g_source_remove(m->realize_timeout);
    }
    if (m->realize_handler != 0) {
        g_signal_handler_disconnect(m->root, m->realize_handler);
        m->realize_handler = 0;
    }
    /* Parked tiles have no parent, so destroying the box below cannot reach them. */
    if (m->tiled_pool != NULL) {
        clear_tiled_pool(m);
        g_hash_table_destroy(m->tiled_pool);
    }
    if (m->box != NULL) {
        gtk_widget_destroy(m->box);
    }
    if (m->provider != NULL) {
        gtk_style_context_remove_provider_for_screen(m->screen, GTK_STYLE_PROVIDER(m->provider));
        g_object_unref(m->provider);
    }
    wnw_config_free(&m->config);
    g_free(m->monitor);
    g_free(m);
}

#!/usr/bin/env python3
"""Insert the measurement probe into src/module.c.

Repeatable so the same instrumentation can be put on top of any variant of the
drawing code: probe.py insert writes src/module.c.probed over src/module.c, and the
--transition flag also puts the stylesheet transition back so the two variables can be
compared one at a time.
"""
import shutil
import sys

SRC = "src/module.c"
BAK = "/tmp/module.c.clean"

GLOBALS = """
/* ---- PROBE (temporary instrumentation; revert) ---- */
static int probe_paints;
static int probe_updates;
static int probe_reused;
static int probe_new;
static int64_t probe_t0;

static double probe_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t now = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;

    if (probe_t0 == 0) {
        probe_t0 = now;
    }
    return (double)(now - probe_t0);
}

/* The lowest and highest tile background alpha GTK resolved on THIS paint, plus how
 * many tiles and how many of them were reused from the previous snapshot. */
static gboolean probe_on_draw(GtkWidget *widget, cairo_t *cr, gpointer user)
{
    WnwModule *m = user;
    double min_alpha = 1.0, max_alpha = 0.0;
    int n = 0, parked = 0;
    GList *kids;

    (void)widget;
    (void)cr;
    probe_paints++;
    if (m->canvas != NULL) {
        kids = gtk_container_get_children(GTK_CONTAINER(m->canvas));
        for (GList *l = kids; l != NULL; l = l->next) {
            GList *tiles = gtk_container_get_children(GTK_CONTAINER(l->data));
            for (GList *t = tiles; t != NULL; t = t->next) {
                GtkWidget *tile = t->data;
                GtkStyleContext *ctx = gtk_widget_get_style_context(tile);
                GdkRGBA bg = { 0, 0, 0, 0 };

                if (!gtk_style_context_has_class(ctx, "tile")) {
                    continue; /* a gap widget carries no background of its own */
                }
                gtk_style_context_get_background_color(ctx, gtk_widget_get_state_flags(tile), &bg);
                if (bg.alpha < min_alpha) {
                    min_alpha = bg.alpha;
                }
                if (bg.alpha > max_alpha) {
                    max_alpha = bg.alpha;
                }
                n++;
            }
            g_list_free(tiles);
        }
        g_list_free(kids);
    }
    if (m->tiled_pool != NULL) {
        parked = (int)g_hash_table_size(m->tiled_pool);
    }
    LOGT("PROBE t=%.1f paint=%d update=%d tiles=%d alpha=%.3f..%.3f reused=%d new=%d parked=%d",
         probe_ms(), probe_paints, probe_updates, n, n ? min_alpha : 0.0, max_alpha, probe_reused,
         probe_new, parked);
    probe_reused = 0;
    probe_new = 0;
    return FALSE;
}
/* ---- END PROBE ---- */

"""

EDITS = [
    ("#include <stdio.h>", "#include <stdio.h>\n#include <time.h>"),
    (
        "    int allocated_height; /* last non-zero height Waybar gave the box */",
        "    int allocated_height; /* last non-zero height Waybar gave the box */\n"
        "    bool probe_connected; /* ---- PROBE ---- */",
    ),
    (
        "static void on_tile_realize(GtkWidget *tile, gpointer user)",
        GLOBALS + "static void on_tile_realize(GtkWidget *tile, gpointer user)",
    ),
    (
        "    if (id == NULL) {\n        return;\n    }\n    /* Two tiles with one id",
        "    if (id == NULL) {\n        return;\n    }\n    /* Two tiles with one id",
    ),
    (
        "    g_object_ref(tile);\n    gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(tile)), tile);",
        "    probe_reused++;\n    g_object_ref(tile);\n"
        "    gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(tile)), tile);",
    ),
    (
        "    gtk_container_foreach(GTK_CONTAINER(m->canvas), collect_tiled_tiles, m->tiled_pool);",
        '    LOGT("PROBE t=%.1f snapshot: %d tiles parked from last time", probe_ms(),\n'
        '         (int)g_hash_table_size(m->tiled_pool)); /* ---- PROBE ---- */\n'
        "    gtk_container_foreach(GTK_CONTAINER(m->canvas), collect_tiled_tiles, m->tiled_pool);",
    ),
    (
        "            if (!reused) {\n                tile = new_tile(m);\n            }",
        "            if (!reused) {\n                probe_new++;\n                tile = new_tile(m);\n            }",
    ),
    (
        "    clear_tiled_pool(m);",
        "    clear_tiled_pool(m);\n    LOGT(\"PROBE t=%.1f placed: reused=%d new=%d\", probe_ms(), probe_reused,\n"
        '         probe_new); /* ---- PROBE ---- */',
    ),
    (
        "    if (m == NULL || !m->ready) {\n        return;\n    }",
        "    if (m == NULL || !m->ready) {\n        return;\n    }\n"
        "    probe_updates++; /* ---- PROBE ---- */\n"
        "    if (!m->probe_connected && m->box != NULL) { /* ---- PROBE ---- */\n"
        '        m->probe_connected = true;\n'
        '        g_signal_connect_after(m->box, "draw", G_CALLBACK(probe_on_draw), m);\n'
        "    }",
    ),
]

TRANSITION = (
    '    "  border: 1px solid rgba(255, 255, 255, 0.450);\\n"\n',
    '    "  border: 1px solid rgba(255, 255, 255, 0.450);\\n"\n'
    '    "  transition: background-color 75ms ease-in-out;\\n"\n',
)


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "insert"
    src = open(SRC).read()

    if mode == "insert":
        shutil.copy(SRC, BAK)
        for old, new in EDITS:
            if old not in src:
                sys.exit(f"anchor not found: {old[:60]!r}")
            src = src.replace(old, new, 1)
        if "--transition" in sys.argv:
            old, new = TRANSITION
            if old not in src:
                sys.exit("transition anchor not found")
            src = src.replace(old, new, 1)
            print("transition restored")
        open(SRC, "w").write(src)
        print("probe inserted")
    elif mode == "restore":
        shutil.copy(BAK, SRC)
        print("probe removed")


main()

/* Umbriel window-minimap module for Waybar — real Umbriel IPC payloads.
 *
 * Captured from the running compositor, not written by hand, so a decoder bug
 * cannot hide behind a fixture that matches the decoder's assumptions.
 * Regenerate with:
 *   timeout 4 umbriel subscribe windows,workspaces,outputs > /tmp/snap.jsonl
 * and trim outputs[0].modes down to two entries.
 */
#ifndef WNW_TEST_FIXTURES_H
#define WNW_TEST_FIXTURES_H

/* One real "windows" snapshot line, captured with `umbriel subscribe windows` on the owner's
 * session on 2026-11-17: three windows, all on HDMI-A-1:1, the firefox one active. Every key
 * Umbriel sends is kept, including the ones the decoder must ignore (visible, pid, focused,
 * border_effect, window_effect, ...), so the tests prove tolerance rather than assume it. */
#define FIXTURE_WINDOWS_ACTIVE_WORKSPACE                                                                     \
    "{\"data\":[{\"active\":true,\"app_id\":\"firefox\",\"border_effect\":{\"name\":\"\",\"overlay\":\"\","  \
    "\"pool\":\"\",\"source\":\"default\","                                                                  \
    "\"suppressed\":false},\"column\":1,\"content_type\":\"none\",\"floating\":false,\"focused\":true,"      \
    "\"fullscreen\":false,"                                                                                  \
    "\"h\":766,\"id\":\"4194ab3563680bca5d5bdca52c67d13f\",\"maximized\":false,\"maximized_to_edges\":"      \
    "false,\"minimizable\":false,"                                                                           \
    "\"minimized\":false,\"output\":\"HDMI-A-1\",\"parent\":\"\",\"pid\":3011,\"pinned\":false,\"region\":"  \
    "null,\"row\":0,\"scratchpad\":\"\","                                                                    \
    "\"tab_hidden\":false,\"tab_index\":-1,\"tabbed\":false,\"title\":\"Are You the One "                    \
    "(\\u67f3\\u821f\\u8bb0) (Episode 22) - GoPlay \\u2014 Mozilla Firefox\","                               \
    "\"title_bar\":false,\"urgent\":false,\"visible\":true,\"w\":1235,\"window_effect\":{\"name\":\"\","     \
    "\"pool\":\"\",\"source\":\"default\","                                                                  \
    "\"suppressed\":false},\"workspace\":\"HDMI-A-1:1\",\"x\":1287,\"xdg_tag\":\"\",\"xwayland\":false,"     \
    "\"y\":32},{\"active\":false,"                                                                           \
    "\"app_id\":\"foot\",\"border_effect\":{\"name\":\"\",\"overlay\":\"\",\"pool\":\"\",\"source\":"        \
    "\"default\",\"suppressed\":false}"                                                                      \
    ",\"column\":0,\"content_type\":\"none\",\"floating\":false,\"focused\":false,\"fullscreen\":false,"     \
    "\"h\":1396,\"id\":\"d46b5649841220764667c7d3dead547d\","                                                \
    "\"maximized\":false,\"maximized_to_edges\":false,\"minimizable\":false,\"minimized\":false,\"output\":" \
    "\"HDMI-A-1\",\"parent\":\"\","                                                                          \
    "\"pid\":1481,\"pinned\":false,\"region\":null,\"row\":0,\"scratchpad\":\"\",\"tab_hidden\":false,"      \
    "\"tab_index\":-1,\"tabbed\":false,"                                                                     \
    "\"title\":\"\\u03c0 - "                                                                                 \
    "waybar-umbriel-windows\",\"title_bar\":false,\"urgent\":false,\"visible\":true,\"w\":1236,\"window_"    \
    "effect\":{\"name\":\"\","                                                                               \
    "\"pool\":\"\",\"source\":\"default\",\"suppressed\":false},\"workspace\":\"HDMI-A-1:1\",\"x\":37,"      \
    "\"xdg_tag\":\"\",\"xwayland\":false,"                                                                   \
    "\"y\":32},{\"active\":false,\"app_id\":\"foot\",\"border_effect\":{\"name\":\"\",\"overlay\":\"\","     \
    "\"pool\":\"\",\"source\":\"default\","                                                                  \
    "\"suppressed\":false},\"column\":1,\"content_type\":\"none\",\"floating\":false,\"focused\":false,"     \
    "\"fullscreen\":false,"                                                                                  \
    "\"h\":616,\"id\":\"6ded2e9e554bfd1646f612e47f2c0513\",\"maximized\":false,\"maximized_to_edges\":"      \
    "false,\"minimizable\":false,"                                                                           \
    "\"minimized\":false,\"output\":\"HDMI-A-1\",\"parent\":\"\",\"pid\":5715,\"pinned\":false,\"region\":"  \
    "null,\"row\":1,\"scratchpad\":\"\","                                                                    \
    "\"tab_hidden\":false,\"tab_index\":-1,\"tabbed\":false,\"title\":\"~: strata "                          \
    "launch\",\"title_bar\":false,\"urgent\":false,"                                                         \
    "\"visible\":true,\"w\":1235,\"window_effect\":{\"name\":\"\",\"pool\":\"\",\"source\":\"default\","     \
    "\"suppressed\":false},\"workspace\":\"HDMI-A-1:1\","                                                    \
    "\"x\":1287,\"xdg_tag\":\"\",\"xwayland\":false,\"y\":812}],\"event\":\"windows\"}"

/* One real "workspaces" snapshot line: three workspaces on HDMI-A-1, HDMI-A-1:1 active and
 * focused. Keys outside the spec table (layout, occupied, window_count, focused_window) stay. */
#define FIXTURE_WORKSPACES                                                                                   \
    "{\"data\":[{\"active\":false,\"focused\":false,\"focused_window\":\"\",\"id\":\"HDMI-A-1:3\","          \
    "\"index\":1,\"layout\":\"scrolling\","                                                                  \
    "\"layout_override\":false,\"name\":\"1\",\"named\":false,\"occupied\":false,\"output\":\"HDMI-A-1\","   \
    "\"urgent\":false,\"window_count\":0}"                                                                   \
    ",{\"active\":true,\"focused\":true,\"focused_window\":\"4194ab3563680bca5d5bdca52c67d13f\",\"id\":"     \
    "\"HDMI-A-1:1\",\"index\":2,"                                                                            \
    "\"layout\":\"scrolling\",\"layout_override\":false,\"name\":\"2\",\"named\":false,\"occupied\":true,"   \
    "\"output\":\"HDMI-A-1\","                                                                               \
    "\"urgent\":false,\"window_count\":3},{\"active\":false,\"focused\":false,\"focused_window\":\"\","      \
    "\"id\":\"HDMI-A-1:2\",\"index\":3,"                                                                     \
    "\"layout\":\"scrolling\",\"layout_override\":false,\"name\":\"3\",\"named\":false,\"occupied\":false,"  \
    "\"output\":\"HDMI-A-1\","                                                                               \
    "\"urgent\":false,\"window_count\":0}],\"event\":\"workspaces\"}"

/* One real "outputs" snapshot line: the live HDMI-A-1 entry, usable_area 2560x1420 at 0,20 under
 * a 20 px top Waybar. The only edit is modes, truncated from 25 entries to 2: at full size this
 * one line is about 4 KB of data no decoder reads. */
#define FIXTURE_OUTPUTS                                                                                      \
    "{\"data\":[{\"active_workspace\":\"HDMI-A-1:1\",\"adaptive_sync\":null,\"config_name\":\"Guangxi "      \
    "Century Innovation Display Electronics Co.,"                                                            \
    " Ltd 27D1Q 0000000000000\",\"description\":\"Guangxi Century Innovation Display Electronics Co., Ltd "  \
    "27D1Q 0000000000000 (HDMI-A-1)\","                                                                      \
    "\"direct_scanout\":{\"active\":false,\"commit_seq\":1563823,\"commits\":1563823,\"reason\":"            \
    "\"composited\",\"scanout_commits\":0,"                                                                  \
    "\"window\":null},\"enabled\":true,\"focused\":true,\"hdr_active\":false,\"logical_size\":{\"height\":"  \
    "1440,\"width\":2560}"                                                                                   \
    ",\"make\":\"Guangxi Century Innovation Display Electronics Co., "                                       \
    "Ltd\",\"model\":\"27D1Q\",\"modes\":[{\"current\":true,"                                                \
    "\"height\":1440,\"preferred\":true,\"refresh_mhz\":60000,\"width\":2560},{\"current\":false,"           \
    "\"height\":1440,\"preferred\":false,"                                                                   \
    "\"refresh_mhz\":99999,\"width\":2560}],\"name\":\"HDMI-A-1\",\"physical_size\":{\"height_mm\":340,"     \
    "\"width_mm\":600},\"position\":{\"x\":0,"                                                               \
    "\"y\":0},\"powered\":true,\"scale\":1.0,\"serial\":\"0000000000000\",\"transform\":\"normal\","         \
    "\"usable_area\":{\"height\":1420,"                                                                      \
    "\"width\":2560,\"x\":0,\"y\":20}}],\"event\":\"outputs\"}"

/* The real first window with "id" set to "": what Umbriel sends for a view with no ext-foreign
 * identifier (src/server/ipc_commands.cpp:682). Everything else is untouched. */
#define FIXTURE_WINDOW_NO_ID                                                                                 \
    "{\"data\":[{\"active\":true,\"app_id\":\"firefox\",\"border_effect\":{\"name\":\"\",\"overlay\":\"\","  \
    "\"pool\":\"\",\"source\":\"default\","                                                                  \
    "\"suppressed\":false},\"column\":1,\"content_type\":\"none\",\"floating\":false,\"focused\":true,"      \
    "\"fullscreen\":false,"                                                                                  \
    "\"h\":766,\"id\":\"\",\"maximized\":false,\"maximized_to_edges\":false,\"minimizable\":false,"          \
    "\"minimized\":false,\"output\":\"HDMI-A-1\","                                                           \
    "\"parent\":\"\",\"pid\":3011,\"pinned\":false,\"region\":null,\"row\":0,\"scratchpad\":\"\",\"tab_"     \
    "hidden\":false,\"tab_index\":-1,"                                                                       \
    "\"tabbed\":false,\"title\":\"Are You the One (\\u67f3\\u821f\\u8bb0) (Episode 22) - GoPlay \\u2014 "    \
    "Mozilla Firefox\","                                                                                     \
    "\"title_bar\":false,\"urgent\":false,\"visible\":true,\"w\":1235,\"window_effect\":{\"name\":\"\","     \
    "\"pool\":\"\",\"source\":\"default\","                                                                  \
    "\"suppressed\":false},\"workspace\":\"HDMI-A-1:1\",\"x\":1287,\"xdg_tag\":\"\",\"xwayland\":false,"     \
    "\"y\":32}],\"event\":\"windows\"}"                                                                      \
    ""

#endif /* WNW_TEST_FIXTURES_H */

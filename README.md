# umbriel-windows module for Waybar

A [Waybar](https://github.com/Alexays/Waybar) module that draws a window minimap of the current
[Umbriel](https://github.com/noctalia-dev/umbriel) workspace: every window as a rectangle where it
actually is, so you can see the shape of a scrolling layout at a glance and click a tile to focus it.

This project is based on [calico32/waybar-niri-windows](https://github.com/calico32/waybar-niri-windows),
the original niri version of this module and the source this port grew from.

![Image of the module](screenshot.png)
![Image of the module in text mode](screenshot-text.png)

> [!NOTE]
> These screenshots predate the C rewrite and its default colours. The shapes and layout are what the
> module draws today; for what the tiles look like by default, see [Styling](#styling).

> [!IMPORTANT]
> Needs a running Umbriel session and a Waybar built with CFFI module support. The module reads the
> socket from `$UMBRIEL_SOCKET`, else `$XDG_RUNTIME_DIR/umbriel-$WAYLAND_DISPLAY.sock`
> (`WAYLAND_DISPLAY` defaults to `wayland-0`). While the socket cannot be reached the bar stays empty
> and the log repeats the connection error once a second, which is the intended behaviour: Waybar and
> Umbriel start in whatever order the session manager likes, and the module keeps dialing until it
> gets through. If neither variable is set it says so directly — `cannot find the Umbriel socket:
> neither UMBRIEL_SOCKET nor XDG_RUNTIME_DIR is set`.

## Installation

If you're using an amd64 system, download `waybar-umbriel-windows.so` from the
[releases page](https://github.com/calico32/waybar-niri-windows/releases) and put it somewhere
permanent; `~/.config/waybar` is a good place.

### From source

1. Install a C compiler, `pkg-config`, and GTK 3 development headers (`apt install libgtk-3-dev`,
   `pacman -S gtk3`, etc.).
2. Clone this repository.
3. Run `make` to build, then install the optimized object:

   ```
   make waybar-umbriel-windows-release.so
   cp waybar-umbriel-windows-release.so ~/.config/waybar/waybar-umbriel-windows.so
   ```

   The plain `waybar-umbriel-windows.so` `make` builds is unoptimized on purpose —
   quick rebuilds while you are working. The `-release` one is `-O2` and is what
   belongs in your bar.

Move the library anywhere permanent, e.g. `~/.config/waybar`. `module_path` below is handed straight
to `dlopen`, which expands neither `~` nor `$HOME`, so it has to be an absolute path.

## Configuration

Add a CFFI module to your Waybar config:

```jsonc
{
  "modules-left": ["cffi/umbriel-windows"],
  "cffi/umbriel-windows": {
    // path where you placed the .so file; absolute, see above
    "module_path": "/home/you/.config/waybar/waybar-umbriel-windows.so",
    // configure the module's behavior
    "options": {
      // set the module mode
      // "graphical" (default): draw a minimap of windows in the current workspace
      // "text": draws one symbol per column, plus one per floating window
      "mode": "graphical",

      // ======= when the module draws at all (both modes) =======
      // which layouts to draw; the others arrange windows inside the output's viewport,
      // so there is nothing scrolled off to show. One of: scrolling, dwindling, master,
      // stacking. An empty list draws nothing.
      "layouts": ["scrolling"],
      // hide the module when every window it would draw already fits inside the output: with
      // nothing scrolled off to scroll to, the strip only repeats the screen (default: false)
      // an empty workspace keeps drawing text mode's "empty" symbol, whatever this is set to
      "hide-when-all-visible": false,

      // ======= graphical mode options =======
      //  when to show floating windows
      //   - "always": show them (identical to "auto" -- see the note below)
      //   - "auto" (default): show them when the workspace has any
      //   - "never": never show floating windows
      "show-floating": "auto",
      // pick where floating windows are drawn relative to the tiled columns
      //   - "left": under them, so a column covers a floating window
      //   - "right" (default): over them
      //   This is stacking order, not position: every window is drawn where Umbriel
      //   says it is, so there is no "side" to put the floating ones on.
      "floating-position": "right",
      // set minimum size of windows, in pixels (default: 1, minimum: 1)
      // if this value is too large to fit all windows (e.g. in a column with many windows),
      // it will be reduced
      "minimum-size": 1,
      // the gap in pixels between neighbouring rectangles, between stacked windows in a
      // column and between columns (default: 1, minimum: 0, 0 disables it)
      // if this value is too large, it will be reduced
      "spacing": 1,
      // set minimum size of windows, in pixels, to draw icons for (default: 0, minimum: 0)
      // if unset or 0, icons will only be drawn for tiled windows that are the only one in their column
      // if 1+, icons will be drawn for all windows where w >= icon-minimum-size and h >= icon-minimum-size
      // icons must be set in the "rules" section below for this to have any effect
      "icon-minimum-size": 0,
      // account for borders when calculating window sizes; see note below (default: 0, minimum: 0)
      "column-borders": 0, // border on .column
      "floating-borders": 0, // border on .floating
      // cap the height in pixels the minimap is scaled into (default: 0, minimum: 0 -- 0 means no cap)
      // a cap below the bar's height draws the whole minimap smaller and centres it in the bar;
      // it rescales, it never crops, and it never makes the bar taller -- for that, set the
      // strip's own "height". Graphical mode only: text mode's label sizes itself from the font.
      "max-height": 0,
      // trigger actions on tile click (run `umbriel msg --help` for the action list)
      // only actions that take a single window ID are supported
      // set to an empty string to disable
      "on-tile-click": "window-focus", // (default: window-focus)
      "on-tile-middle-click": "window-close", // (default: window-close)
      "on-tile-right-click": "", // (default: none)
      // add CSS classes/icons to windows based on their App ID/Title (`umbriel windows`)
      // patterns are POSIX extended regular expressions (regcomp with REG_EXTENDED), unanchored,
      // so "Term" matches any App ID containing Term
      // rules are checked in the order they are defined - first match wins and checking stops
      // set "continue" to true to also check and apply subsequent rules even if this rule matches
      // if multiple rules with icons are applied, the first one will be used
      // *icons are not drawn for floating windows by default*; set "icon-minimum-size" to enable (see above)
      "rules": [
        // .alacritty will be added to all windows with the App ID "Alacritty"
        // a keyboard glyph will be drawn in windows that match; any character your
        // bar's font has works, and a Nerd Font icon is what most people put here
        { "app-id": "Alacritty", "class": "alacritty", "icon": "⌨" },
        // .firefox will be added to all windows with the App ID "firefox"
        // subsequent rules are also checked and applied for firefox windows
        { "app-id": "firefox", "class": "firefox", "continue": true },
        // .youtube-music will be added to all windows that have "YouTube Music" at the end of their title
        { "title": "YouTube Music$", "class": "youtube-music", "icon": "♪" }
      ],

      // ======= text mode options =======
      // customize the symbols used to draw the columns/windows
      "symbols": {
        "unfocused": "⋅",
        "focused": "⊙",
        "unfocused-floating": "∗",
        "focused-floating": "⊛",
        // text to display when there are no windows on the current workspace
        // if this is an empty string (default), the module will be hidden when there are no windows
        "empty": ""
      }
    },
    "actions": {
      // Waybar sends these straight to Umbriel, so they must be Umbriel action names
      // (`umbriel msg --help`). Any action that takes no arguments works.
      "on-scroll-up": "layout-scroll-left",
      "on-scroll-down": "layout-scroll-right"
      // in graphical mode, don't configure click actions here—they're handled by the module above
    }
  }
}
```

`show-floating: "always"` and `"auto"` draw the same thing: with no floating windows on the
workspace there is nothing either setting could add.

## When the module draws nothing

Four ways the module takes itself off the bar, and which one you are looking at:

- `"layouts"` does not name the active workspace's layout. Default `["scrolling"]`, because a
  scrolling workspace scrolls columns off the screen and the minimap is the only way to see them;
  `dwindle`, `master` and `stacking` arrange windows inside the output's viewport, so the strip
  would only repeat what you can already see. An empty list draws nothing, not everything.
- `"hide-when-all-visible"` is `true` and every window the bar would draw already lies inside
  the output, on either axis. The strip earns its width showing what is scrolled off; when
  nothing is off, it draws a scaled copy of what you can already see. It reads the same windows
  the strip draws, so a minimized or hidden-tab window does not hold the strip up, and an empty
  workspace keeps drawing text mode's `"empty"`. Two cases over-report, both towards showing the
  strip: a fullscreen window reports the whole output box, which is bigger than the usable area by
  the bar's own height, so a workspace holding one keeps the strip up; and a floating window past
  an edge keeps it up even under `"show-floating": "never"`, because text mode draws a symbol for
  that window whatever the graphical mode does with it.
- graphical mode, and the workspace has no windows. This one is not an option: a strip the width
  of the workspace with no tiles on it is bar width spent on nothing. On update that empty strip
  disappears.
- text mode, `"empty": ""` and no windows. Text mode keeps drawing an empty workspace whatever
  else is set, because `"empty"` is how that mode says it.

Two things to know about `"layouts"`. The default `["scrolling"]` means a session in `dwindle`,
`master` or `stacking` draws nothing until you name that layout in the list. And `"scrolling"`
covers both horizontal and vertical scrolling, because Umbriel reports the direction nowhere a
module can read; a list that should hold one and not the other is not something this module can
offer.

The debug `.so` says which case you are in, at `debug` level: `not drawing (layout master is not
in "layouts")`, `not drawing (no windows on the workspace)`, or `not drawing (every window fits
on the output, and hide-when-all-visible is on)`, once per change of reason rather than once per
workspace event.

## Styling

Use these selectors in your CSS to style the module.

#### Graphical mode

**Windows:**

- `.cffi-umbriel-windows .tile`: any window, tiled or floating
- `.cffi-umbriel-windows .column .tile`: tiled window
- `.cffi-umbriel-windows .floating .tile`: floating window
- `.cffi-umbriel-windows .<custom-class>`: any window with a custom class (see `rules` in the config)
- Add `:hover` (mouse hover) or `:active` (focused) to any of the above selectors to style those states.
- Use `:first-child`, `:last-child`, and `:nth-child(n)` to style the first, last, or nth window in a column.
- Use `:only-child` to style the window when it is the only window in a column.
- Add `.urgent` to style windows marked as urgent.

**Containers:**

- `.cffi-umbriel-windows .column`: column of tiled windows
- `.cffi-umbriel-windows .floating`: floating window view
- `.cffi-umbriel-windows .gap`: the space between stacked windows in a column, topped up to
  `spacing`. It is a real widget, so you can give it a background; its thickness follows `spacing`,
  not CSS. It only exists where the layout needs the room made: when the scaled geometry already
  leaves `spacing` or more between two windows, the bar shows through and there is no `.gap` widget
  there to paint.
- Add `:active` to any of the above selectors to style that container when they contain the focused window.
- Use `:first-child`, `:last-child`, and `:nth-child(n)` to style the first, last, or nth container.
- Use `:only-child` to style the container when it is the only container.

For example:

```css
.cffi-umbriel-windows .tile {
  background-color: rgba(255, 255, 255, 0.5);
}
.cffi-umbriel-windows .tile:hover {
  background-color: rgba(255, 255, 255, 0.7);
}
.cffi-umbriel-windows .tile:active {
  background-color: rgb(255, 255, 255);
}
```

The module's own defaults are loaded at GTK's `APPLICATION` priority, so anything in your
`style.css` wins. `border-radius` on `.tile` is a supported knob and deliberately has no default:
tiles are rectangles unless you round them yourself.

> [!NOTE]
>
> Adding borders to containers may cause them to overflow the bar height. If
> this happens, set these config options to account for the borders:
>
> - Set `column-borders` to the total height (in pixels) of the top and bottom border on `.column`
> - Set `floating-borders` to the total height (in pixels) of the top and bottom border on `.floating`
>
> For example, for the following CSS:
>
> ```css
> .cffi-umbriel-windows .column {
>   border: 1px solid rgba(255, 255, 255, 0.85);
> }
>
> .cffi-umbriel-windows .floating {
>   border: 2px solid rgba(255, 255, 255, 0.85);
> }
> ```
>
> Set `column-borders` to `2` and `floating-borders` to `4`.

**Text mode** (be sure to specify a font that supports the symbols you're using):

- `.cffi-umbriel-windows label`

```css
.cffi-umbriel-windows label {
  font-family: Uiua386;
  font-size: 18px;
  margin-top: -2px;
}
```

## Development

```
make                      # dev and debug objects
make test                 # the unit suites, no GTK in the tested code
make test-asan            # the same suites under ASan and UBSan
make waybar               # run the bar against example/config.jsonc
```

Three objects, all the same code:

- `waybar-umbriel-windows.so` — compiler default, fastest rebuild, for iterating
- `waybar-umbriel-windows-release.so` — `-O2`, the one to install and to judge feel by
- `waybar-umbriel-windows-debug.so` — compiler default plus logging, for when the bar
  draws something you did not expect

Every object carries its version in `.note.umbriel.version`; read it with
`readelf -p .note.umbriel.version waybar-umbriel-windows-release.so` (or `strings`).
The default version is `v0.1.0`; a release workflow stamps the pushed tag, and
`make VERSION=...` overrides either.

If the repo has a `Runtfile`, `runt build-release` builds the `-O2` object and copies
it to `~/.config/waybar/waybar-umbriel-windows.so`; restart Waybar to load it.

`example/config.jsonc` is the dev-loop config; point its `module_path` at your build tree or install
the object first. The debug object, `waybar-umbriel-windows-debug.so`, is the same build with logging
on, and is the one to reach for when the bar draws something you did not expect.

For a drawing bug that logging cannot see, `tools/probe.py` is a development tool, not
part of the build. It inserts instrumentation into `src/module.c` that logs, per paint,
the tile background alpha GTK resolved, how many tiles were drawn and how many were
reused from the last snapshot: `python3 tools/probe.py insert` then build the debug
object, and `python3 tools/probe.py restore` to take it back out. It saves the clean
source to `/tmp/module.c.clean`, so run it once per investigation, and never build a
release object with the probe in.

## Contributing

Contributions are welcome! If you find a bug or have a feature request, please open an issue or PR.

## License

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file for details.

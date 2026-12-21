# `max-height`: a smaller minimap inside a tall bar

Date: 2026-11-20. Chosen from three approaches put to the owner in conversation; the
owner picked the config cap. Small change, so this is the short design.

## Intent and why

The strip's height is the bar's height: `draw_graphical` latches the module box's first
non-zero GTK allocation (`src/module.c:927`) and every tile size derives from it. Someone
with a deliberately tall bar cannot make the minimap small — the tiles fill the bar. They
want a 40 px bar with a 20 px minimap in it.

## Goals

- Cap the height the graphical minimap is scaled into, in pixels, from `options`.
- Scale, not crop: a capped strip draws the whole workspace, smaller.
- Never grow the bar. The cap only ever reduces.
- Vertically centred in the bar, since a short strip in a tall bar has to sit somewhere.

## Non-goals

- Setting the bar's height. That is the strip's own `"height"` in the Waybar config, and
  a module that requested more height than the strip allows would be clipped, not grown.
- Anything in text mode: the label sizes itself from the font, and CSS on
  `.cffi-umbriel-windows label` already moves it.
- A per-edge or percentage form. One integer.

## Constraints found in the code

- GTK CSS `max-height` cannot express this. It clamps a widget's *requested* size, not the
  allocation the bar hands down (the module root has the default `valign: FILL`), and tile
  geometry is computed in C from the latched allocation, so a clamp that bit would crop
  tiles rather than rescale them.
- CSS `padding` on the module root does work today, but only when the strip pins its own
  `height`: padding counts towards the root's size request, so a content-sized bar grows by
  the padding instead. It is also inherited by text mode's label.
- The latch is deliberate. Re-reading the allocation every draw closes a feedback loop
  through tile content (measured 18 → 40 px over 20 draws). The cap sits after the latch, so
  it cannot reopen it: `min(allocated, cap)` never feeds back into the request.

## Approaches considered

- **CSS padding plus a pinned strip `height`.** Zero code, works now. Rejected as the
  answer: needs the pinned height, affects text mode, and the number lives in CSS while the
  geometry lives in C.
- **`max-height` in `options` (chosen).** One integer key, rescales, centred, works however
  the bar got its height, cannot grow the bar.
- **`height-scale` as a fraction.** Same cost, survives bar-height changes, but cannot say
  "exactly 18 px", which is what the owner asked for.

## Design

- `WnwConfig.max_height`, `INT_KEY("max-height", max_height)`, default 0 meaning "no cap",
  floored to 0 by `clamp_floors` like `spacing`.
- `int wnw_geometry_strip_height(int bar_h, int max_h)` in `geometry.c`: returns `max_h`
  when `max_h > 0 && max_h < bar_h`, else `bar_h`. In `geometry.c` rather than inline in
  `module.c` because that is where this module's tested arithmetic lives; `module.c` has no
  GTK-free path to test.
- `draw_graphical`: cap the latched allocation, then `scale = capped / area_h` as before, so
  the canvas request, the column boxes and the tiles all take the capped height.
- `gtk_widget_set_valign(m->canvas, GTK_ALIGN_CENTER)` where the canvas is built. With the
  cap off the canvas request equals the allocation, so centring changes nothing until a cap
  is set.

## Left to the builder

Test names and the README wording. Nothing that changes what gets built.

# Menu style

The F1 menu (F1, or Minus and Plus together on a controller) takes the look of the game's own menus: square corners and
the game's dark slate, a slanted title tab, a tab band with the L and R buttons at its ends, rows as slate plates with
cut corners, and the cursor as a cyan rim around a teal fill. The layout, the tabs, the rows and the controls are the
same as before. **Menu style** is the first row of the F1 menu's Game tab and the `[game]` section of `xcx.ini`; the
menu's earlier rounded look stays one step away as *Classic*.

| Row | Key | Values | Default |
|---|---|---|---|
| Menu style | `menu_style` | `game` (*Game*), `classic` (*Classic*) | `game` (*Game*) |

![The F1 menu's Graphics tab in the Game style.](images/menu-style-game.webp)
*Game*

![The same tab in the Classic style.](images/menu-style-classic.webp)
*Classic*

A change takes effect at once, on the menu that is open. Any value other than `classic` draws the Game style.

## What changes with the style

- **The window**: the game's slate body (94 % opaque, so the field's HUD doesn't show through) with its top-left and
  bottom-right corners cut, the slanted *Settings* title tab and a cyan rule under it, and the version at the right of
  that line.
- **The tabs**: a band with the L and R buttons at its ends and the tabs spread evenly between them. The open tab is a
  slanted teal plate with a cyan underline; the controller cursor on a tab follows its slant. A name too long for its
  tab shrinks down to 75 % and is then cut.
- **The rows**: slate plates with cut corners; the cursor a cyan rim around a teal fill; group names in the game's label
  cyan after a small teal mark, with a thin line to the end of the row; rows that cannot change in the game's gray.
- **The footer**: a thin line, then the button hints on the left (*Change*, *Back*, *Switch tabs*) and Continue and Quit
  game on the right. The hints show the controller's buttons (A, B, L, R) or the keys (Enter, Esc, Q, E),
  whichever was used last: on opening, the device the game last saw, then the last button, key or mouse press.
- **The other pages**: the Mods page's sections and the Credits tab's headings take the same group heading; every other
  widget takes square corners and the game's colors. The Quit game prompt over the menu takes them too.

## How it works

The shapes are flat fills with straight edges, drawn with Dear ImGui's anti-aliased polygons, so no textures are
needed (`runtime/ui/menu_look.cpp`). The tab band is a row of our own nav buttons in place of ImGui's tab bar; each
carries its tab's name as its label, so test plans still find a tab by name. Each piece that changes with the style
asks `look::on()`, which reads the setting once and again only when the settings change. The Classic style is the
menu's earlier code, unchanged.

## Cost

Drawing happens only while the menu is open, and the Game style draws a handful of polygons more than Classic (a few per
row, a few for the frame and the tab band). With the menu closed, nothing runs beyond one check of the settings'
version on the frames the F10 overlay or another small window is shown.

## Limits

- The button hints are drawn letters and key names, not the game's own button pictures: the F1 menu has no way to draw
  images yet. They name the Xbox-style buttons (A, B, L, R), also on other pads and with the buttons rebound.
- The style is the F1 menu's own: the text entry window, the F10 overlay and the shader preparation box keep the
  earlier look in both styles.
- The Mods page keeps ImGui's own widgets (checkboxes, buttons, lists) in the Game style's colors; only its section
  headings take the game's shape.

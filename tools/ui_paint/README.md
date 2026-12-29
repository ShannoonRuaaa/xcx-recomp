# UI painter

Paints our own UI pieces in the style of the game's UI pictures, from spec files, into `assets/ui/`. Our own art:
every piece is described by numbers here, nothing is copied from the game. A piece that belongs to a mod of ours goes into
that mod's folder instead (`mod` below).

```
py tools/ui_paint/paint.py                 # paint every piece into assets/ui/ (and assets/ui/pieces.json)
py tools/ui_paint/paint.py spoils_ticks    # only some pieces
py tools/ui_paint/paint.py --density 1.3333 --out <folder>    # a 1440p-native variant, for testing
```

To try new pieces without a rebuild, paint them into a folder and start the game with the environment variable
`XCX_UI_PIECES` set to it: a file there is read instead of the built-in one of the same name.

Python 3.11 or newer with numpy and Pillow. The output is deterministic: the same spec gives the same bytes.

## How the game's pieces look (what the painter imitates)

- Frame and line pieces are clean anti-aliased vector art: hard shapes, one texel of anti-aliasing on each edge
  (exact area coverage), no blur, no glow and no grain. One flat color per piece; the shape is all in alpha.
- They are made for a 1920 x 1080 screen: one texel is one pixel at 1080p (the layouts work in half that, 960 x 540).
  Strokes are 2 texels; heavier accents 3.4 (a 45-degree stroke) or 8 (a band).
- Frames and emblems are stored dim (slate blue 79, 94, 114) and drawn additively: on screen the background gets the
  stored color times alpha added (measured gain 0.97 on the main menu). Some are stored opaque (alpha 255), some at
  about 35% (89/255). Bright lines are stored bright (143, 173, 205).
- Dark fills (cells, capsules, backdrops) are near black (14, 15, 23) with normal blending, alpha up to 64 (cells) or
  215 (backdrops), as smooth ramps without grain.
- Stretchable pieces come in three parts: left end, a narrow middle (8 texels) stretched to fill, right end.

## Pieces in this folder

- `spoils_*`: the Battle spoils panel's frame (ui/spoils_panel.cpp): the backing, bands, lines, row plates, tab, side
  edge and ticks. All of them are the mod's own (`mod = "battle-spoils"`).

## Spec format

One TOML file per piece in `pieces/`. Coordinates and lengths are in game texels (1080p pixels), x right, y down.

```toml
name = "spoils_row_on"        # output file name (default: the file name)
what = "one line about it"     # goes into pieces.json
size = [184, 80]               # the whole design, in texels
color = [79, 94, 114]          # the piece's one stored color
blend = "add"                  # how the overlay should draw it: "add" (lines, frames) or "alpha" (dark fills)
mod = "battle-spoils"          # the PNGs go to tools/data/builtin-mods/<id>/art/ (ui_pic_mod draws them); without it, assets/ui/
ship = true                    # without mod: build the PNGs into xcx.exe (runtime/ui/ui_pieces_builtin.inc; ui_pic_png draws them)
alpha = 0.349                  # whole-piece alpha (optional)
slices = { left = 88, middle = 8 }   # three-part piece: left end, middle; the right end is the rest (optional)

[[shape]]                      # shapes are filled in one color and joined before shrinking, so corners are clean
kind = "polyline"
points = [[0, 28], [21, 9], [184, 9]]
width = 2.0
```

Shape kinds:

| kind | keys |
|---|---|
| `polyline` | `points`, `width` (default 2), `cap_start` / `cap_end` (`butt` or `point:<length>`); miter joins |
| `polygon` | `points` (filled) |
| `rect` | `rect = [x, y, w, h]` |

Every shape also takes `repeat = { count = 4, step = [6, 0] }`: copies along a step (ticks).

## Output

`assets/ui/<name>.png`, or `<name>_l.png`, `<name>_m.png`, `<name>_r.png` for three-part pieces: RGBA, straight
alpha, at game density (1 texel = 1 pixel at 1080p, 1.5 texels per overlay unit of H / 720). `assets/ui/pieces.json`
lists every piece with its parts, sizes, size in overlay units and blend. A mod's pieces are in its folder,
`tools/data/builtin-mods/<id>/art/`, under the same names, and not in that list. `--out <folder>` puts everything there.

Why game density: the game ships its UI pictures at 1080p density and scales them (bilinear) to other resolutions,
so ours look the same when drawn the same way. If 1440p looks too soft in game, paint with `--density 1.3333`.

## Adding a piece

1. Copy the closest `pieces/*.toml`, rename it, set `size`, `color`, `blend`.
2. Describe the shapes; keep strokes at 2 texels and accents at 3-4 unless the design says otherwise.
3. `py tools/ui_paint/paint.py <name>` and look at the PNG it writes.
4. Commit the spec and the PNGs together.

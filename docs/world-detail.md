# World detail

These settings change how much of the game world is loaded and shown around the player, and how its grass behaves. They
are the **World detail** group of the F1 menu's Graphics tab, and keys in the `[graphics]` section of `xcx.ini`. Grass
bending takes effect after a restart; the others apply at once while playing. None of them changes a game file. They
work only on game version 2.0.0: on another version their patch sets or code checks are missing, and the menu shows
their rows greyed out.

| Row | Key | Values | Default |
|---|---|---|---|
| Grass distance | `grass_distance` | 1, 1.5, 2, 3 (times the game's ranges) | 1 (*Original*), the game's |
| Far grass | `grass_far` | `full`, `lighter` (above Grass distance 1) | `full` |
| Grass bending | `grass_bend` | `0` (*Off*), `1` (*On*) | `0` |
| Object detail range | `object_lod_range` | 0 to 1000 meters added; the menu steps are +10, +20, +30, +50, +75, +100, +150, +200, +300, +500, +750 and +1000 m | 0 (*Original*), the game's |
| Adjust range to frame rate | `object_lod_mode` | `auto`, `fixed` | `auto` |
| Crowd distance | `crowd_distance` | 1, 1.5, 2, 3, 4 (times the game's distances) | 1 (*Original*), the game's |

At the defaults the game runs its own code: the `grass` and `crowd` patch sets are off, Grass bending leaves the
game's shaders alone, Object detail range writes nothing, and the empty-area hooks below only check the grass scale or
their own state. Only `grasspool`, the larger grass heap below, is always on.

On a Steam Deck the distance rows can cost frames, Crowd distance most of all. Values that hold the Deck's 40 fps
limit, with the measurements, are in the Steam Deck guide: [step 4](steam-deck.md#recommended-setup) and
[Graphics rows](steam-deck.md#graphics-rows).

## Grass distance

Grass pops in close to the character because each grass layer loads only within a fixed range of the camera: 10 to
90 m depending on the layer, most of them 60 to 80 m (in Primordia's fields). Grass distance multiplies those ranges by 1.5, 2 or 3.

![Grass around the character at the game's own grass distance.](images/world-detail-grass-1.webp)
*Grass distance Original (1x)*

![The same view with grass loaded much farther out.](images/world-detail-grass-3.webp)
*Grass distance 3x*

How it works (`runtime/grass.c`, patch sets `grass` and `grasspool` in `recomp/patches-upd.txt`, which lists each
site and the registers it writes):

- Grass loads per layer from the game's layer table (+8 of each 12-byte entry is its range). Each frame the grass
  update (main + 0x9fd830) loads the cells within the range of the camera, and the instance builders cull each grass
  placement against rings at 1.7, 2.5 and 3.3 times a per-type distance. Set `grass` multiplies the two range loads and
  the two ring distances by a float on the patch page (+0x100). The loading range is what limits grass, so scaling the
  rings alone would change nothing.
- **The fine window:** the finest cells are kept within 30 m of the camera and rebuilt as it moves, so a second,
  denser layer would still pop in 30 m away at every setting. Those sites read the window from page +0x104.
- **The minimum range:** the shortest layer (10 m, the low grass right around the character) would still end 30 m out
  at 3x. The range loads raise every scaled range to at least page +0x108.
- The window and the minimum are both 30 m times the setting (45, 60 or 90 m), so 1 keeps the game's 30 m. Far grass
  Lighter keeps the window at 30 m (below).
- **Memory:** above 2x the cells no longer fit the grass system's cell heap. Set `grasspool` makes that heap 12 MiB
  larger (from 0x1c0000 to 0xdc0000 bytes). It is always on, because the heap is made once when the grass system starts
  and must already be large when the setting is raised later, so it costs 12 MiB of game memory also at 1x (the game
  keeps far more than that spare). At 3x the cells take about 5 MiB at the end of a long dense route (6.5 without the
  empty areas below), and the heap fragments as the player moves on, so it needs room well beyond the cells in use: a
  heap less than half this size fills along a dense route. Wherever the cells then no longer fit, frames take about
  three times as long, until the next load clears the heap.

**Empty areas** cost heap too: the fine loader leaves a 96-byte empty marker cell for every 10 m slot that no grass
polygon reaches, about two thirds of the cells at 3x. Above Original the runtime first tests a whole 40 m block with the
game's own polygon test and remembers blocks that no polygon reaches, so the slots of such a block skip their markers,
and all but the first the test too (`runtime/grass_empty.c`, `recomp/grass_empty.py`). A polygon that reaches no part of
a block can't reach a slot inside it, so the grass drawn stays the same. The blocks are forgotten when the game adds
grass polygons, when the ranges change and when a loader is set up. At 3x this takes about a quarter less heap: in the
busiest of 48 places measured across the map, 3.4 MiB instead of 4.6.

**Far grass** (`grass_far`, the row under Grass distance): Full, the default, scales the fine window with the distance
as above. Lighter keeps the window at the game's own 30 m, so past it the loader's own distance bands thin the grass
out as they do at Original, while grass still reaches as far. The far ring then looks sparser, and the denser band's
edge at 30 m, which the scaled window hides, shows again. At 3x the cells take about 40% less heap than with Full
(2.1 MiB at that busiest place). The row is greyed at Original, where both are the same.

![A grass field at Grass distance 3x with Far grass Full.](images/world-detail-far-grass-full.webp)
*Grass distance 3x, Far grass Full*

![The same view with Far grass Lighter: the grass past the near field is sparser.](images/world-detail-far-grass-lighter.webp)
*Grass distance 3x, Far grass Lighter*

`xcx.ini` takes any value from 1 to 3; under 1, text that isn't a number, and NaN count as 1, more than 3 as 3. The
setting stops at 3 because at 4x grass stops loading and the game then crashes in its cell list code
(main + 0x993ad0), even with a much larger heap, so some other fixed structure of the loader is the limit.

A change shows at once, also with the camera standing still. The game rebuilds a grass layer only when the camera
has moved far enough from where that layer was last built, so after a change the runtime makes every layer's next
pass a full one: the next grass update stores the grass object on our patch page (the `grassrescan` patch set, on
only while a rescan waits), and the runtime then sets each layer's last camera position far away. A pointer it reads
there that is not inside the game's memory leaves the grass as it is and logs why. `XCX_GRASS_RESCAN=0` (read at
start) turns this off; the change then shows once the camera moves.

## Grass bending

In the game, characters pass through grass as if it were not there. With Grass bending on, it leans away from your
party, Skells and enemies as they walk through it, and rises again behind them over 6 seconds:

- **Who bends it:** the character you play and the seven nearest party members, Skells and enemies within 50 m. A
  person bends the grass around their feet; a Skell or a large creature bends a ring around its body, up to
  5 m wide on each side.
- **How far:** up to 40 degrees next to the body, fading out over 1.1 m.
- **Trails:** the grass stays bent along the path of everyone within 30 m of you.
- **Height:** only grass within about 2 m above or below someone's feet bends, so a Skell flying over a field leaves
  it alone.

![The party after a run through tall grass, which stands as if nobody had passed.](images/world-detail-grass-bend-off.webp)
*Grass bending Off*

![The same moment with the grass pressed aside along the paths the party took.](images/world-detail-grass-bend-on.webp)
*Grass bending On*

How it works (`runtime/grass_bend.c`): the game draws its grass as flat cards, with three vertex shaders. When the
setting is on, the runtime replaces those three as they load (`runtime/shaders/grass_bend_*.vert`). Ours place each
card exactly where the game does and then lean it; lighting, colors and the game's own sway stay the game's.
Once a frame the runtime reads where the characters are and records their paths as straight pieces that stay within
0.2 m of where they walked, at most 96 of them, the oldest dropped first. Five characters running straight ahead use
about 20 pieces; circles and steep slopes take more.

The shaders are recognized by a hash of their translated code. With the setting on, the log has a line `grass bend:
the grass card ... shader is ours` for each of the three. If a later shader translator writes them differently, none
is replaced and the grass stays the game's; if only some still match, grass can go missing until the setting is off.

Limits:

- People outside your party, such as those in New Los Angeles, don't bend grass.
- Bushes and other plants that are models of their own don't bend, only the grass cards.
- All grass bends as if it were 0.9 m tall, the height of the common cards in Primordia.

Cost: too small to measure in an open field in Primordia, standing or running with the whole party, on an RTX 4090 at
1440p and on a Steam Deck OLED, which held 60 fps. The most paths the runtime keeps, 96 pieces, all fresh and around
the player, take 0.3 ms of GPU time per frame on the Deck at Grass distance 1 and 0.6 ms at 3 (of about 13 and 14 ms),
and 0.1 ms on the RTX 4090. Off costs nothing.

## Object detail range

Trees, bushes, rocks and other map objects switch from a low-detail to a detailed model at a distance set per model,
from under 5 m to about 50 m. Object detail range adds the same number of meters to every one of those distances, so
the detailed models show from further away. Added meters move every object by the same amount, where a multiplier
would leave the shortest ones short.

![Talon Rock with objects at the game's own detail range.](images/world-detail-objects-0.webp)
*Object detail range Original, Talon Rock*

![The same view of Talon Rock with detailed models showing from far away.](images/world-detail-objects-1000.webp)
*Object detail range +1000 m, same view*

How it works (`runtime/objlod.c`, no code patched):

- The map object renderer (main + 0x9ad0a0) walks a spatial tree (main + 0x9fa400) and picks each object's level of
  detail (main + 0x9fa5a0): the first of the model's LOD records whose switch distance covers the camera distance
  wins, and past the last one the object is hidden. The walk and the pick both add a margin to every distance, a float
  at +0x9ec of the map object settings (pointer at main + 0x27681e0). The game only ever sets it to 0.
  `objlod.c` writes the meters there at every present.
- Before it writes, it checks the four instructions it relies on. If one differs it logs which, the setting stays
  off, and the row is left out.
- `xcx.ini` takes any value from 0 to 1000, and the row shows one between two steps in its place; under 0, text and
  NaN count as 0, more than 1000 as 1000. Any `object_lod_mode` other than `fixed` counts as `auto`.
- It doesn't cover people, vehicles or Skells (they appear at their normal distance through another system), or a
  few plants that switch models elsewhere.

The cost is CPU time: more objects at their detailed level means more draws to record. Out on the continents
+1000 m costs little; in a busy part of New Los Angeles it can cost around 20 fps. GPU time and video memory stay
about the same.

**Adjust range to frame rate** is an indented row under it, shown while the range is above Original. **Auto** (the
default) treats the range as a ceiling and moves the range in effect between 0 and it so frames fit the frame budget: the frame limit, or
the display's refresh rate without one. The row then shows the range in effect ("now +N m"). **Fixed** always uses the
range as set. Auto takes each frame's busy time (its interval minus the time it waited for pacing, `perf.c`
`perf_last_frame`) as a median over half a second:

- Over 103% of the budget for a second, or over 125% for half a second: the range goes down by 8% plus one and a half
  times the overrun, at most 70% and at least 10 m. It doesn't go up again for a second, nor back up to the value that
  was too much for 5 seconds. The half second after a cut isn't judged, since its frames mostly came before the cut.
- Under 92% of the budget: up by 8% to 30% of the range in effect, at least 10 m, more the more time is spare. So it
  creeps near 0 and near the edge of the budget, and strides when there is plenty of room.
- Half seconds whose frames take 100 ms or more (loading, a pause) are skipped.

## Crowd distance

How far from the player the crowd people (the walkers in New Los Angeles) appear and fade out: 1.5, 2, 3 or 4 times
the game's distances, which are about 25 m in New Los Angeles.

![A Commercial District street with no walkers on it.](images/world-detail-crowd-1.webp)
*Crowd distance Original (1x): the Commercial District street, nobody walking*

![The same street with walkers on the sidewalk and down the street.](images/world-detail-crowd-4.webp)
*Crowd distance 4x: walkers on the sidewalk and down the street*

How it works (`runtime/crowd.c`, patch set `crowd`):

- The crowd people come in groups placed by the map. Each group spawns its people while the player is within its
  spawn distance and fades them out past its leave distance. A group stores both as halfwords when it is made, and
  every update a spawn check (main + 0x3982d8) and a fade check (main + 0x39773c) compare them with the player's
  distance. Set `crowd` multiplies the stored distance by a float on the patch page (+0x120) in both checks, just
  before the compare. Because it acts where the distances are compared, a change reaches every group at its next
  check, including groups made before it. A distance of 0 (no limit) stays unlimited.
- `xcx.ini` takes any value from 1 to 4; under 1, text and NaN count as 1, more than 4 as 4.

Crowds also get denser, quickly with the step. No group gets more people, but many more groups are active at once:
the area within the spawn distance grows with its square (16 times at 4x), and walkers stay until they pass the
larger leave distance.

The cost is CPU time for the extra people's draws, in busy places: in the Commercial District at 4x a frame-limited
90 fps dropped to about 66 fps with the replay on the game's thread. With **GPU frame prep on its own thread**
(Advanced tab, `replay_async = 1` in `[performance]`, applies after a restart) the same spot held 88 to 90 fps, so turn that on before raising Crowd distance.
With it, brief vertex explosions at the start of camera pans can show at the higher steps; **Snapshot GPU data at
submit**, a row that shows under it once it is on (`mirror_cow = 1`, also after a restart; see [architecture.md](architecture.md#4-graphics)) stops them.

The setting stops at 4x: at 6x and 8x the game crashed after a minute or so in the job that steps the characters'
physics bodies, where past some number of bodies the extra walkers don't get all their parts.

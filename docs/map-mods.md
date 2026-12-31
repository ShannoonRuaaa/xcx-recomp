# Map mods as pieces

All of Mira is one map: `map/ma9990.wismhd` (a header of tables) indexes `map/ma9990.wismda` (about 960 MB of
compressed chunks: terrain, prop groups, textures, lighting), and the enemy navmesh is the same kind of pair,
`map/ma9990.winvhe` + `map/ma9990.winvda` (about 140 MB). A mod that changes the world (new land, moved props, a texture
of its own, navmesh for new ground) changes some entries of those tables and brings the chunks they point at. New
ground also needs collision: each region's `map/mapcoli/<name>.wihkar`, to which such a mod adds static bodies (and
in which a mod that reshapes land changes the game's).

As whole files, such a mod is a 1 GB data file, and two map mods can't be on together: each brings its own whole
header, and the higher mod's whole collision file leaves the lower mod's ground without collision.

With map pieces a mod ships only what it changed, keyed by table and entry, and the game puts the map together from
its own files and every enabled mod's pieces **while it runs**. Nothing is built on disk, and map mods combine by
mod priority. Unlike other game-file mods, turning one on or off, or changing the order, applies at the next start
(the map is put together once per start; the bar at the top of F1 > **Mods** and of the Mod Catalog says when a restart
is due).

![The example mod's island seen in the game.](images/map-mods-island.webp)
*The example mod's island*

## What a map mod ships

A folder in the mod's `romfs/`, so it installs like any game-file mod ([installer.md](installer.md)):

```
<mod>/romfs/map/ma9990.pieces/pieces.txt
<mod>/romfs/map/ma9990.pieces/<the files pieces.txt names>
```

`pieces.txt` is lines of text (`#` starts a comment), written by `tools/map_pieces.py make`:

| Line | Means |
|---|---|
| `xcx-map-pieces 1` | the first line: the format's version |
| `made-from <hd> <size> <xxh64>` | the game header the pieces were made against; one for each header the mod changes |
| `add <hd> <table> <name>` | a new entry, numbered after the game's (and after higher mods' new entries) |
| `set <hd> <table> <entry> <at> <u8\|u16\|u32> <value> [<bias>]` | a field, `<at>` bytes into the entry; the value may be `@<table>:<entry>`, the number of an entry (plus a bias, 0 to 65535), but not of a navmesh cell |
| `chunk <hd> <table> <entry> <at> <file> <size>` | the (offset, size) pair at `<at>` points at `<file>`, served after the game's data |
| `fix <file> <at> <u16\|u32> <table> <entry> <recorded>` | inside `<file>` (an xbc1 chunk's unpacked bytes), the number of an entry, which the file holds as `<recorded>` |
| `place wismhd group <entry> <prop> <x> <y> <z> <yaw> <scale> <base\|origin> [coli <name>]` | one of the game's own models (prop `<prop>` of prop group `<entry>`) drawn at a spot, turned and scaled, with its collision from the game's collision file `<name>` when given (see [Game models by reference](#game-models-by-reference)) |
| `ground wismhd group <entry> <material> <file> <x> <y> <z>` | ground of the mod's own, the meshes of ground file `<file>`, drawn at a spot in a material of one of the game's prop groups (see [Drawn ground](#drawn-ground)) |
| `sea wismhd <x0> <z0> <x1> <z1>` | sea of the mod's own: a rectangle added to the game's sea (see [Sea](#sea)) |
| `grow winvhe grid 0 <cols> <rows>` | navmesh grid 0 as big as this, so navmesh tiles can sit past the game's grid (see [Navmesh grid](#navmesh-grid)) |
| `made-from mapcoli/<name> <size> <xxh64>` | the game's collision file `map/mapcoli/<name>.wihkar` the bodies were made against |
| `bodies mapcoli/<name> <file> <size>` | the collision bodies the mod adds to that file, and the game bodies it changes (see [Collision](#collision)) |

`<hd>` is `wismhd` (the map) or `winvhe` (the navmesh). `<entry>` is a decimal number, or `+<name>` for the mod's own
added entries (names of letters, digits, `_`, `.` and `-`). A file is one plain file name in the pieces folder (no
subfolders, `~`, device name such as `aux`, or name ending in a dot or space), found case-insensitively like every
mod file, as `pieces.txt` itself is. A
map chunk's `<size>` is its unpacked size, as its xbc1 header says; a navmesh tile's is its length.

The tables, by the name the lines use:

| Header | Table | Entry |
|---|---|---|
| wismhd | `terrain` | terrain sets (76 bytes; chunk at 52) |
| wismhd | `group` | prop model groups (64 bytes: box, streaming distance at 48, chunk at 52, flags at 60) |
| wismhd | `propvd`, `terrainvd` | prop and terrain vertex data (offset, size) |
| wismhd | `texture`, `texture2`, `texture3` | the three global texture tables (mid chunk, mid size, full chunk, full size, flags); an `add` to `texture` adds the entry to all three; the third differs from the first two in a few entries |
| wismhd | `placement` | prop placement chunks (offset, size) |
| wismhd | `light` | lighting areas (56 bytes; chunk at 24) |
| wismhd | `t12` | the environment model: the sky's bodies and the sea (60 bytes, one entry; chunk at 52) |
| wismhd | `t10`, `t25`, `t29`, `t36`, `t44`, `t46`, `t49` | tables whose contents are not known but for the box of `t10`'s entry 0 ([Land far from the middle](#land-far-from-the-middle)), named by the header words that hold their count |
| winvhe | `tile` | navmesh tiles (16 bytes: 3, data offset, length, offset of the second part) |
| winvhe | `grid`, `cells0`-`cells2` | the navmesh grids and their cells (u16, 1-based tile, 0 = no navmesh); grid 0 grows with a `grow` line |

Every chunk pointer in the game's map header (16,101 of them) lies in one of these tables: each (offset, size) pair of
the header was checked against the chunks of the data file.

## Making one

Edit a copy of the map with any tool that keeps the game's chunks where they are: append each new or changed chunk
after the game's data and point the header entries at it (that is how the game's own map file grows, so the game
reads it like any other). Then:

```
python tools/map_pieces.py make <mod>/romfs/map/ma9990.pieces --game <folder with the game's four map files>
    [--map <edited .wismhd> <edited .wismda>] [--nav <edited .winvhe> <edited .winvda>] [--coli <edited .wihkar>]...
python tools/map_pieces.py verify <the same arguments>
```

The edited data file may also be given as a folder of `chunk-<offset>.xbc1` / `.bin` files holding only what lies past
the game's end. `make` compares every table entry with the game's and writes a line per change, a file per new chunk,
and a `fix` line wherever a new chunk names an added entry by number: a prop group's texture list, its stream table's
lists and its model -> vertex data list name textures and vertex data, its links to placement chunks name placement
entries, and a terrain set's groups name terrain vertex data. It refuses an edit outside the known tables. `verify` puts
the map together the way the game will and checks each entry and each chunk against the edited files; it prints the
built headers' xxh64, which the game also logs. Each of `--map`, `--nav` and `--coli` is optional: a mod that only adds
collision gives `--coli` alone. Close the game (or turn the mod off and restart) before running `make` into an installed
mod: the game reads the map's pieces once per start, so a running game goes on with the old ones.

`python tools/map_pieces.py combine --game <folder> <pieces folder>...` shows what several mods give together (top
mod first): which entries each keeps and loses, which mods are left out and why, and the built files' xxh64.

## Navmesh grid

Enemies find their way, and a map jump (fast travel, a door's exit) finishes loading, only where a cell of a navmesh
grid names a tile. Grid 0 is 81 x 81 cells of 300 m from (-12 km, -12 km), so land much past x or z = 12 km has no
cells for its tiles. A mod with land there grows the grid east and south with `grow winvhe grid 0 <cols> <rows>` (up to
255 x 255, our own cap, which keeps every cell's number under 0xffff; 210 columns reach x = 51 km) and puts its tiles in the new cells
like any others.

The built grid has the most columns and the most rows any used mod asks for (5 x 3 and 3 x 4 make 5 x 4). Its cell
table is rebuilt at the header's end with each of the game's cells at its own column and row and the new cells empty,
and the grid's size and far corner follow (the corner moves by a tile per added column or row). The grid entry's
other table (the word at +48, not decoded) is left as it is. Grid 0's two long-range
tables (listed per grid at header words 6/7; what the game uses them for is not traced) hold a value per cell as well:
each is copied to the end with that array rebuilt the same way and the rest of the table as it is. In the game's grid a
cell has a long-range entry exactly when it has a tile; the new cells have none, so a mod's tile there is a pairing
the game's own data never has. A mod numbers its `cells0` entries `row * cols + col` in the grid its own `grow` line
names, or in the game's 81 x 81 grid without one, so mods that ask for different sizes still name the same cells, and
a cell two mods set belongs to the higher one.

Grid 0's size, tile, corners and cell table belong to one mod, as an entry does: the top used mod that grows the grid
or sets those fields (with `set` or `chunk` lines) has them, and the lower mods' lines over them are left out, line by
line, with one line for each such mod in the log and on the Load order tab; the rest of those mods stays. Under a mod that grows the grid,
the lines that set those fields are left out (a mod that does both keeps its grow). Under a mod that sets them, a
lower mod that grows the grid loses its grow line together with its `cells0` lines, which are numbered for a grid that isn't built;
its tiles, ground and other files stay. A mod left out for another reason never decides it. A cell's number is never a value: a value or `fix` line naming a
cell table (`@cells0:<n>`) leaves its mod out, grow or not.

The cost: the header grows by the long-range tables' size (1.6 MB in the game's header) and 6 bytes per cell; at
210 x 81 the grow alone makes it 3.4 MB instead of 1.7 MB (3.5 MB with a mod's 1685 tiles), built once at the start
with the rest of the map.

`make --nav` writes the `grow` line when the edited header's grid 0 is bigger than the game's. It accepts the edit only
when grid 0's size, far corner and long-range tables are exactly the game's grown that way.
A build that doesn't know the `grow` line leaves such a mod's pieces out (`unknown line "grow"` in the log and
in its list of mods); its other files, a whole navmesh pair among them, load as before.

## Game models by reference

A `place` line puts one of the game's own models somewhere else on the map: a building, a crate, a lamp, a wall
plate. The mod names the model by number (a prop of a prop group of the game's map header) and gives the spot; the
model, its textures and its LODs come from the player's own game files at run time, so the mod ships none of them.
A region mod builds its landmarks and outposts this way.

```
place wismhd group 2 80 -6250.0 -82.0 7630.0 0 1 base
place wismhd group 2 18 -6262.0 -80.0 7616.0 90 1.5 base
```

- `<entry>`: the prop group (an entry of the `group` table, or `+<name>` for one the mod adds); `<prop>`: a prop of
  that group's prop list. The prop needs an instance of its own in the group (the copy starts from the first one);
  for a prop the group draws only through placement chunks, the line is left out with a line in the log naming the
  mod and the line, and the mod's other lines stay.
- `<x> <y> <z>`: the spot in meters (map coordinates). `<yaw>`: degrees about the vertical, turned from the way the
  game's instance faces. `<scale>`: 0.01 to 100.
- `base`: `<y>` is where the bottom of the model goes (its lowest corner, as turned and scaled); `origin`: `<y>` is
  where the model's own origin goes.
- Needs a `made-from wismhd` line, like any line that changes the map.

`tools/map_pieces.py props --game <folder> [--group <n>]` lists, for each prop group, the props a `place` line can
name, with their instance count, the first instance's spot (what a copy starts from) and its bounding radius. Keep the
place lines in a text file of their own and pass it to `make --place <file>`: `make` writes `pieces.txt` anew each
time, with those lines in it (and a `made-from wismhd` line when it has no `--map`). `combine` builds the sites as the
game does and prints their lines.

What the game builds at the start, for the used mods' `place` lines together: placements of one source group within
3 km of a site's first placement (in x and z) form a site, and each site becomes one new group entry. Its chunk is
the source group's chunk as the player's game has it, with only the site's copies as instances (each a copy of the
source's first instance record, moved, turned and scaled), a render tree over them, and one stream box per source
box that holds a source instance, moved to cover every copy of it. A stream box names the vertex data and textures
the game streams in while the camera is inside it; each copy's box names only what the models of its placements use
(every LOD), not the whole district the source box covers. The game hides some props until a story step, through a
condition entry each instance names; a copy takes the source group's entry with the fewest conditions, the likeliest
to hold where the group's other props show, and carries no script id of its own.

The log and the Load order tab name each site: `<mods>: <n> models placed from group <g> at (<x>, <z>) as group <n>`, and
the chunk built for it (size and xxh64, the same as `tools/map_pieces.py combine` builds). A place line that can't be
made is left out on its own (`<mod>: pieces.txt line <n> left out: <why> (group <g>)`). A site none of whose lines
can be made, whose source group's chunk isn't a prop group chunk this build reads, or that would pass the size limits
below is left out with a line ending `group <n> draws nothing`: its entry points at a group with no instances, built
once from a source group that reads and shared by every such site.

A build that doesn't know the `place` line leaves such a mod's pieces out (`unknown line "place"` in the log and
in its list of mods); its other files load as before.

### Collision for placed models

A placed model is only drawn: without more, the player walks through it. `coli <name>` at the end of a place line
gives the copy the model's own collision, taken from the game's collision file `map/mapcoli/<name>.wihkar` (the
region file that holds the source group's area: `ma01a_grd` for New LA's groups, for example), so the leader stands
on a placed roof and can't walk through a placed wall:

```
place wismhd group 2 80 -6250.0 -82.0 7630.0 0 1 base coli ma01a_grd
made-from mapcoli/ma01a_grd 7823360 cb0a8aae7d62aa96
```

- The mod names only the file. The game finds the model's collision itself: the collision file's shapes are
  compounds of mesh instances, each sitting where one of the map's model instances sits, so the instances at the
  source instance's spot (within 5 cm) are the model's. Where several props share a spot (a building and the sign
  bolted to it), each instance goes to the prop whose bounds fit its box best. A prop with no collision of its own
  there (a sign whose collision is part of the building's) is placed without, with a line in the log naming the mod,
  the line and the prop.
- Needs a `made-from mapcoli/<name>` line for that file, as `bodies` lines do: the matching is made against the game
  version the mod was made for, and a game whose file differs leaves the placed models' collision out (the models are
  still placed). `make --place` writes the line for each file the place lines name, from the `--game` folder.
- Only for a game prop group (`<entry>` a number), not a group the mod adds.
- Every kind of body the model's collision has follows the copy (ground, wall, and the two others the game's region
  files hold, `lodNoDoll` and `lodNoInner`), each with the source body's collision filter.

What the game builds: for each copy, one compound shape per body kind holding the matched mesh instances, moved into
the copy's own space (turned and scaled, as the model is), and one body at the copy's spot turned by its yaw. Copies of
one prop at one scale share their compounds; each mesh is copied once per mod. The bodies go into the sea-wide
collision file `ma00a_grd`, right after the mod's own `bodies` line for that file (before lower mods' bodies), as if
the mod had shipped them, so the rules of [Collision](#collision) and [Combining](#combining) hold for them.
The log names what each mod got:
`<mod>: collision for <n> placed models: <b> bodies (<c> compounds, <m> meshes copied, <k> KB) in mapcoli/ma00a_grd`.
`tools/map_pieces.py props --game <folder> --coli <name>` adds to each prop the body kinds its collision has in that
file, and `combine` builds the same bytes and prints the same lines.

A build that knows the `place` line but not `coli` leaves such a mod's pieces out, with the place line's usage in the
log and in its list of mods.

## Drawn ground

A `ground` line draws ground of the mod's own: land the game doesn't have, or a shape of its own anywhere on the map.
The mod ships the mesh in a ground file, a format of ours with no game data in it. The look (the material, its
textures and its shaders) is one of the game's own, named by number and read from the player's game at run time.

```
ground wismhd group 38 1 ground.xgm 40000.0 -80.0 0.0
```

- `<entry>`: the prop group (an entry of the `group` table, or `+<name>` for one the mod adds) and `<material>`: a
  material of that group's chunk, counted from 0. At least one model of the group must use it, with vertices that hold a
  position and nothing beyond one set of texture coordinates, a normal, a tangent and a color; a material whose
  vertices hold more is refused. `tools/map_pieces.py props --game <folder> --materials` (with `--group <n>` for one
  group) lists the materials that suit ground; in group 38, 1 is mossy rock.
- `<x> <y> <z>`: the spot in meters that the file's tiles are placed from. The ground isn't turned or scaled.
- The ground is drawn, lit and shadowed like the game's own props, without the story conditions the
  source group's props may have. It is only drawn: what the party stands on is
  [collision](#collision), and what enemies walk on is navmesh. [`tools/ground_builder.py`](#ground-from-a-heightfield)
  makes all three from one heightfield, so they agree.
- Needs a `made-from wismhd` line, like any line that changes the map.

Land past about 10.5 km from the middle of the map, as in the example, also needs the map's first area made bigger, or
the party falls through its collision: the builder does that, and land made another way takes six lines more ([Land far
from the middle](#land-far-from-the-middle)).

Keep ground lines in the text file given to `make --place`, with their ground files (named `.xgm`) beside it: `make`
checks each file, copies it into the pieces folder and writes the line into `pieces.txt`. Keep that text file outside
the pieces folder: `make` deletes the pieces there that it no longer names.

A ground file is little-endian:

| Part | Holds |
|---|---|
| header, 16 bytes | `XGRD`, u32 version (1, or 2 with levels of detail, below), u32 tile count (up to 4,096), f32 distance in meters the ground is drawn to (100 to 60,000) |
| per tile, 24 bytes | f32 x, y, z of the tile's origin from the line's spot (each within 1,000,000 m), u32 vertex count, u32 index count (each 3 to 65,535, the indices a multiple of 3), u32 0 |
| every tile's vertices, 28 bytes each | f32 position x, y, z from the tile's origin, f32 texture u, v (each within 100,000), s8 normal x, y, z and a 0, s8 tangent x, y, z (along u) and its handedness (127 or -127) |
| every tile's triangles | u16 vertex numbers of the tile, counter-clockwise seen from above |

Version 2 is the same with levels of detail: coarser triangles over the same vertices, drawn for tiles far away.

| Part | Holds |
|---|---|
| after the header, 16 bytes | u32 number of levels past the full one (1 to 3), three f32: the distance in meters each is drawn from, rising and below the draw distance (0 past the number) |
| after the tile records | per tile, one u32 index count per level (0 to 65,535, a multiple of 3; 0: the tile hasn't got that level and goes on with the one before) |
| each tile's triangles | the full ones, then each level's |

Normals and tangents are unit vectors times 127. `write_ground` in `tools/map_pieces.py` writes a file from tiles in
this layout, version 1 when it has no levels; a build refuses a file of a newer version than it reads, and with it the
mod's pieces. `tools/ground_builder.py` writes version 2 unless `--levels none` is given: a build that reads only version
1 leaves such a mod's pieces out, collision and navmesh included (`ground format version 2; this build reads version 1`).

Vertices are local to their tile, so ground 40 km from the map's middle is as exact as ground at home; keep tiles to
about a kilometer, with the origin in the tile's middle: the game measures a tile's distance to its origin. Each tile is
drawn or skipped as a whole, by its distance and by whether it is in view.

Each tile picks its level on its own, by its distance, so two tiles side by side are often at different levels. They
meet without a crack only if every level of a tile has the same points along the tile's border;
`tools/ground_builder.py` sees to that, and a file from elsewhere must too. A level's distance counts from the tile's
nearest ground: the build adds the tile's farthest vertex to it, so no part of a tile closer than that is coarse. The
player's Object detail range setting (off by default) adds its meters to these distances and to the draw distance, as it
does for the game's own props.

How far land shows depends on its height more than on the draw distance: the game's haze looks to lie low. Seen at noon
in clear weather from 100 m above the sea, peaks of 400 m were gone at 6 km, peaks of 800 m were faint at 10 km, and
peaks of 2,500 m stood clear at 14 km. There is a limit farther out: a 2,500 m peak 15 km away had its top cut off flat,
and peaks 16 to 30 km away didn't show at all. Why is not traced, so don't count on land past about 14 km.

What the game builds at the start, for each ground line: one new group entry, whose chunk is the source group's chunk
with one prop and instance per tile, and one model and LOD per tile and level, in place of its own, and new `propvd`
entries with the tiles' vertices and triangles laid out as the material's own meshes are. Those are cut into chunks of
at most about 2.5 MB (the game's biggest is 2.8 MB), each with a stream box that reaches the draw distance past its
tiles, so the game loads and drops them one by one. The group entry's own distance, 500 to 1,500 m for most of the
game's groups, is raised to the draw distance. The log and the Load order tab name each ground: `<mod>: ground <file> (<n>
tiles) drawn at (<x>, <z>) with material <m> of group <g> as group <n>`. A ground that can't be built (a material the
group hasn't or whose vertices don't fit, a group chunk this build doesn't read, sites past 512 MB together) is left out
on its own with a line that ends `group <n> draws nothing`. A ground file that is missing, broken or too big, a group
the game doesn't have or more than 16 sites leave the mod's pieces out, like any bad piece.

A build that doesn't know the `ground` line leaves such a mod's pieces out (`unknown line "ground"` in the log and
in its list of mods), collision and navmesh included; its other files load as before.

## Sea

The game's sea is one flat sheet at y -80 that ends about 21.5 km from the middle of the map. A `sea` line adds a
rectangle to it, so land past that edge lies in water too:

```
sea wismhd 26000 -18600 56000 11400
```

- `<x0> <z0>` is the rectangle's low corner and `<x1> <z1>` its high one, in meters: sides of 100 m to 100 km, every
  corner within 200 km of the middle of the map in x and in z, at most 16 lines a mod.
- The water is the game's own: its height, waves, foam on the shore, color and light. The mod ships four numbers.
- It is only drawn. The water the party can swim in ends about 10.5 km from the middle of the map; past that they fall
  through the sea unless the mod adds [collision](#collision) for it. A body that points at the shape of the game's own sea
  can be swum in; a flat shape of the mod's own can't.
- A rectangle may not cover any of the game's own sea, an octagon: it ends about 21.5 km out in x and in z, and where x
  and z (without their signs) add up to about 30.8 km across its corners. It may not cover another sea line's either;
  sharing an edge is fine. A rectangle wholly past 21,720 m in x or in z, or past 30,820 m in the two together, is clear
  of the game's sea.
- Needs a `made-from wismhd` line, like any line that changes the map (`make` writes it).
- Reach 14 km or more past the spots the party can stand on: the game's haze hides an edge that far off, from the shore and
  from 1,200 m up.

Keep sea lines in the text file given to `make --place`, with the ground and place lines; `combine` says which are made
and why others are left out, and [`tools/ground_builder.py --sea`](#ground-from-a-heightfield) writes one round its
land.

What the game builds at the start, when an enabled mod has a sea line: the map has one environment model (entry 0 of
`t12`: the sky's bodies and the sea), and its chunk is taken from the player's own map data, or from the piece of the
mod whose change to that entry is used. The sheet's vertices and triangles are copied with the rectangles' grids (cells
of at most 2 km) after the game's own, which stay as they are, and the new chunk is served in place of the old. The Load
order tab names each:
`<mod>: sea drawn from (<x0>, <z0>) to (<x1>, <z1>)`.

A rectangle over the game's sea or over a line before it (the higher mod's, or the same mod's earlier line), or one past
the 65,535 vertices the sheet can have with every mod's rectangles, is left out on its own with a line that says why, as
are all of them when the environment model isn't one this build reads; the mod's other pieces stay. A line with a number
out of range, or a 17th line, leaves the mod's pieces out, like any bad line. A build that doesn't know the `sea` line
leaves such a mod's pieces out (`unknown line "sea"` in the log and in its list of mods), collision and navmesh included; its
other files load as before.

## Collision

A region's collision, `map/mapcoli/<name>.wihkar`, is a `1RAS` archive whose first entry is a Havok tagfile: the
physics scene as a memory image (`DATA`), its objects (`ITEM`: type, offset, count) and the places that hold object
numbers (`PTCH`). New ground is static bodies added to the scene's body array, each with its own shapes.

`make --coli <edited .wihkar>` (the game's copy of the same file in the `--game` folder, as `<name>.wihkar`,
`map__mapcoli__<name>.wihkar` or `mapcoli/<name>.wihkar`, in any case) finds the body array by its Havok type
(`hknpPhysicsSystemData::ExtendedBodyCinfo`), then the bodies the edit adds and the game bodies it changes, and writes
them as `bodies-<name>.bin` with its two lines. A changed game body's record is replaced as a whole at load (`make`
ships only the bytes the mod changes, see below): moved or turned (its position and
rotation), pointed at a new shape the mod brings, or moved out of the world to take that ground away. `make` accepts an
edit only when building the file back from the game's copy and the bodies gives exactly the edited file; an edit of the
game's own shapes (their triangles) can't be pieces, and `make` says so (ship that file whole).

The game builds the collision file with the map, at the first read of any map or collision file: the body array grows by
every used mod's bodies, top mod first, the game's data after it moves along (its objects and pointer fields follow),
each mod's shapes go to the end, and each changed game body takes the record of the highest mod that changes it. Added
bodies never clash, so two island mods on one collision file both keep their ground; a game body two mods change is the
higher mod's, and the lower mod's change to it is left out (the log and the Load order tab say so).

A bodies file: `XCXB`, then little-endian u32s: the version (2 or 3), the body array's item, its element size, the
number of added bodies, of new items, of pointer fields, the shapes' size, and the number of changed game bodies
(version 3: then the size of their runs); then the added body records, the changed game bodies' numbers and their
changes, the new items (type | flags << 24, region 0 or 1,
offset, count), the pointer fields (patch type, region, offset, item; bit 31 set for one of the file's own new items)
and the shapes. Region 0 is the added records, 1 the shapes, 2 the changed game bodies' records. The body array holds at
least one game body, the element size is a multiple of 16 (so the game's data after the array keeps its alignment) and
every pointer field is 8-aligned inside its region. A file changes at most as many game bodies as the array holds,
each once. A changed game body's pointer fields are the game's: a region 2
field is one the game's patch lists hold, of the same patch type, and every other pointer field of the record names one
of the game's objects. A changed game body's change is its whole record in version 2. In version 3, which `make`
writes whenever a game body changes, it is only the bytes the mod changes: per changed body a u32 count of runs, then
per run a u16 offset, a u16 length and the bytes, padded to 4. Runs are in order and inside the record. At load they
are written over the player's own record of that body, so the mod ships its new position, rotation or shape and
nothing of the game's record; region 2 offsets are offsets into those rebuilt records. A file with no changed game
body stays version 2. A build that reads only version 2 leaves out the pieces of a mod with a version 3 file ("a newer
bodies format"), and that mod's whole files still load. Type numbers (of the new items and
pointer fields) are taken as written: `make` takes them from
the edited file, whose type table must be the game's.

### Collision written from fields

A mod's new ground should carry only the mod's own numbers and triangles, so the tools write every Havok record from
its fields instead of copying a game record and changing it:

- `tools/havok_mesh.py`: `build(triangles, tag)` makes an `hknpMeshShape` (sections of up to 4 triangles, a bounding
  tree per section and a 4-wide top tree) with its 160-byte header written field by field (type 7, dispatch 2, flags 4,
  the shape key bits, no tag codec, a vertex scale of 512); `decode(data, offset)` reads one back.
- `tools/havok_tag.py`: `body_record(shape, name, position, filter_info, rotation)` writes a static body
  (`hknpBodyCinfo` plus the extended body's `attachedBody`) with every other field at "none" (no velocity, mass -1,
  no motion properties, any body index); `add_bodies` adds one body per shape to a collision file, which `make` then
  turns into a bodies file. The type and pointer numbers are looked up by name in the player's own file.

A rule such as "no run of 8 bytes that also occurs in the game's file" can't judge Havok records. They are mostly
format constants (mass -1.0, ids `0xffff`, `0x00ffffff` and `0x7fffffff`, a mesh's type and flags, scale 512.0), so a
record written from scratch shares many such runs with every game file, and slot-order lists such as (0, 1, 2, 2, 3,
4, ...) are common to any two meshes.

`map_pieces.py provenance OUT --game GAME` checks instead what matters: that no field came from a game record. Each
added body is decoded into the fields `body_record` sets and rebuilt from them; each mesh shape's header is rebuilt
from its key bits and its array references. Equal bytes prove the record holds nothing else (no game body's material,
quality, user data or other fields). A changed game body passes as version 3 runs, which hold only the mod's bytes;
a version 2 file's whole game records fail (make it again). Shapes of any other type fail, since the writer makes
mesh shapes only. What the check doesn't judge: the shapes' bytes other than the mesh headers (a mesh's triangles,
sections and trees: the mod's own geometry) and the bytes of version 3 runs. `make` prints the same line for each collision file it writes, judged on the written
file.

### Ground from a heightfield

`tools/ground_builder.py` makes walkable land from one heightfield of the mod's own: the collision the party stands on,
the navmesh tiles enemies walk and, with `--draw`, the ground the player sees. A heightfield is a `.npz` file with `h`
(float32, square, meters over the sea, rows along the field's y), `cell` (meters), `x0` and `y0` (the first texel's
corner) and optionally `anchors` (`[n, 4]`: x, y, radius, 0, named `a0`, `a1`, ...). Ground is where the height is above
0; heights are sampled bilinearly between texel centers.

```
python tools/ground_builder.py build OUT --field land.npz --game GAME --chart CX,CZ,C [options]
python tools/ground_builder.py check OUT
```

`GAME` holds the player's `ma9990.winvhe`, `ma9990.winvda` and the collision file the bodies go in (`--coli`, default
`ma00a_grd`), as for `map_pieces.py`. The field goes into the world with `--chart CX,CZ,C` (turned C degrees and
mirrored, its origin at CX, CZ) or, for a part of it, `--window FX0,FY0,FX1,FY1 --at X,Z` (that window's center at X, Z;
`--turn` sets C, 0 without it). `--chart` here is the field's placement, not the region chart of
[region-paint.md](region-paint.md#past-the-world-map), whose `origin` is a corner. `build` writes `OUT/ma9990.pieces`
through `map_pieces.py make`; copy it to `<mod>/romfs/map/ma9990.pieces`.

- **Collision:** a right-triangulated irregular network over the field's corners, within `--tol` meters of the field
  at each corner, cut into square blocks that each become one static body written by `havok_mesh.py` and
  `havok_tag.py`. Each body's mesh is local to the body, so land 40 km out keeps the same precision as land at home.
- **Navmesh:** 300 m tiles from a 4.69 m lattice shared by every tile, so neighboring tiles meet without gaps; flat
  parts merged into convex polygons of up to 6 vertices; slopes steeper than `--max-slope` left out as walls; both
  layers. Where the block meets the game's tiles (inside the world grid), `--zip` is required: it makes the outermost
  tiles plain sea squares, so the game's neighboring sea tiles link to them unchanged. Land past the world grid takes a
  bigger `--grid`: the header's grid 0 is grown to that size and the new cells get tile entries, so `make` writes the
  `grow` line ([Navmesh grid](#navmesh-grid)). For land past 10 km from the middle of the map the build also makes the
  map's first area bigger ([Land far from the middle](#land-far-from-the-middle)), and says so.
- **Drawn ground** (`--draw`): the collision's own triangles as a ground file and its `ground` line ([Drawn
  ground](#drawn-ground)), one tile per collision body (a body with too many triangles for one tile gives more), so
  what is seen is what is walked on. Its texture coordinates follow the game's x and z, so the texture runs on from
  tile to tile. The edge of the land goes at most 40 m under the sea. Far tiles are drawn in coarser levels
  (`--levels`), which on land use only points of the collision mesh (under the sea, at the coast, they may reach up to
  about 100 m farther out) and keep all of those along the tiles' borders. `GAME` needs `ma9990.wismhd` too.
- **Sea** (`--sea`): the `sea` line ([Sea](#sea)) of a rectangle round the land, for land past the edge of the game's own
  sea. `GAME` needs `ma9990.wismhd` too.
- **Changes at anchors:** door spots, pad heights and volumes, and each change's key points in game coordinates go in
  `OUT/report.json`.

| Option | Default | What it does |
|---|---|---|
| `--coli NAME` | `ma00a_grd` | the collision file the bodies go in |
| `--tol M`, `--fine-tol M` | 0.5, 0.15 | collision height error at the field's corners; the second within an anchor's radius + 150 m (and the navmesh's within its radius + 50 m) |
| `--body-cells N` | 128 | a body's block side in field cells (a power of 2) |
| `--max-leg-cells N` | 8 | the longest triangle hypotenuse, as \|dx\| + \|dy\| in field cells |
| `--nav-tol M` | 0.5 | navmesh height error |
| `--max-slope S` | 0.6 | the steepest walkable slope (rise over run) |
| `--min-piece-m2 A` | 2000 | navmesh pieces smaller than this are dropped (rock tops, slivers) |
| `--nav-margin N` | 2 | tiles added round the placed field's bounding box |
| `--sea-tiles N` | 1 | without `--zip`: tiles of sea kept beyond the ground |
| `--grid X0,Z0,COLS,ROWS` | `-12000,-12000,81,81` | grid 0, grown to COLS x ROWS (up to 255 x 255); the corner stays |
| `--zip` | off | answer the game's sea tiles round the block (required where the block meets them) |
| `--detail ANCHOR[:FACTOR,TOL,SQUARE]` | 8, 0.05, 32 | a SQUARE-cell square at the anchor as a body of its own, on a lattice FACTOR times finer, within TOL; the navmesh there at full detail (FACTOR and SQUARE powers of 2) |
| `--carve ANCHOR:LENGTH,WIDTH,DEPTH,CHAMBER[,BEARING]` | | a corridor falling DEPTH m into the ground to a square chamber at the anchor; BEARING (degrees, field plane) defaults to toward the field's origin |
| `--pad ANCHOR:RADIUS,RIM[,HEIGHT]` | | a level disk blended into the ground over RIM m, at HEIGHT or at the mean of the ground under it |
| `--ramp ANCHOR:BEARING,WIDTH,SLOPE[,SHOULDER]` | | a road from the pad at ANCHOR down or up to the ground, with SHOULDER m (8) of blend each side |
| `--draw GROUP:MATERIAL[,UV,DISTANCE]` | off; 100, 8000 | also draw the ground, in that material of the game's prop group: UV meters per repeat of the texture, drawn to DISTANCE m |
| `--levels TOL:DISTANCE,...` | `2:1200,12:4000,32:9000` | with `--draw`: up to 3 coarser levels of the drawn ground, each drawn from DISTANCE m on, with a height error (over the sea) of TOL m where a triangle could be split (by default those within the draw distance); one that starts within a tile's reach of the draw distance never shows; `none` draws every triangle at any distance |
| `--shelf WIDTH,DEPTH` | off | with `--draw`: also draw sea floor round the land, falling DEPTH m (1 to 1,000) over WIDTH m (up to 5,000), for a coast with water over it: the game's sea, or one of `--sea` |
| `--sea REACH` | off | also draw sea round the land, REACH m past it each way (up to 50,000); refused where that meets the game's own sea or comes too near it. The reach is the same on every side: for land too near the game's sea for that, write the line by hand |
| `--path NAME:FX,FY:FX,FY` | | a test path in field meters for `check` |

Pads come first, then ramps from their pads, then slots, whatever the order of the options. The options, the field and
the place of the land are checked before the build starts, except whether the `--draw` group has that material (`props
--materials` says; the game's log does too). A build then removes the last build's files from OUT (its pieces, `nav`,
`draw`, `mapcoli` and `report.json`), so one that stops leaves nothing to ship; one build at a time per OUT.

`check` (`tools/ground_check.py`) reads the build back and ends with exit code 1 on any problem: a shape that doesn't
decode with the game's slot orders, a tile that fails the navmesh tile checks (`tools/navmesh_tiles.py`: vertex counts,
winding, convexity, links answered inside and between tiles), no walkable ground or no navmesh on it, heights of the
walkable ground (slopes up to 1 in the collision) or the navmesh away from the field (more than 1 % of them off by over
four times the build's tolerance and 0.25 m, both from the field's height there and from the range of its heights at the
corners of the lattice cell), or a `--path` with no way between its ends. It prints each path's length beside the
straight line, for you to judge. It reads OUT's files, the field and the game's collision file the build named;
`map_pieces.py verify` checks the pieces themselves. `check` doesn't read the drawn ground.

The cost: the bodies go into `ma00a_grd` by default, the sea-wide collision file the game keeps loaded all over Mira, so
their shapes (about 80 bytes a triangle) are memory wherever the player is. Measured with a 20 km landmass of 196
bodies, 586,567 triangles (46 MB of shapes) and 1,685 tiles installed, the player 40 km away from it on Mira: 150 MB
more RAM, at most 0.3 ms more GPU time a frame (5.84-5.86 ms against 5.60-5.77), no change in frame rate or frame time
(1440p, RTX 4090, held at 60 fps), and the map pieces built in 0.17 s at the start. A tile is about 46 KB; tiles cost
what any mod's tiles cost to open (Cost below). A build holds the whole navmesh block in memory: a 20 km field, turned
so its block spans some 27 km, took about 3.5 minutes and 4.4 GB at its peak (collision 42 s and 1.1 GB of that); a
field of a few kilometers needs a few hundred megabytes.

### Land far from the middle

The game keeps collision only inside the map's first area: entry 0 of the header's `t10` table, whose first six floats
are its box (max x, y, z, then min), 10 km each way from the middle of the map. From about 10.5 km out the party stands
on a mod's ground for half a second and falls through it, and a map jump there never finishes loading. A mod with land
out there makes that box bigger with six `set` lines.

`ground_builder.py` writes them itself for land past 10 km, with the other lines of its `draw/lines.txt`; `GAME` then
needs `ma9990.wismhd` too. The box is always the same, 65 km each way (in x and z all the land a grown navmesh grid can
hold lies inside it), so however many mods with land from the builder are on, and in whatever order, each one's land is
inside. With two or more of them the Load order tab still says that the lower one's change to `t10 0` is left out: harmless,
as it asked for the same box.
Land made another way takes the same six lines, in the text file given to `make --place`:

```
set wismhd t10 0 0 u32 1199433728
set wismhd t10 0 4 u32 1199433728
set wismhd t10 0 8 u32 1199433728
set wismhd t10 0 12 u32 3346917376
set wismhd t10 0 16 u32 3346917376
set wismhd t10 0 20 u32 3346917376
```

The values are 65000.0 and -65000.0 as the bits of 32-bit floats. Use these and no smaller box: of two mods that set it
only the higher one's counts ([Combining](#combining)), and land outside that one's box can't be stood on. `--place`
takes all six or none, no box smaller than the game's, and no other `set` lines. `verify` with the same `--place` checks
the box.

A mod that adds more than the builder makes runs `make` once for all of it, with the builder's files:

```
python tools/map_pieces.py make <mod>/romfs/map/ma9990.pieces --game GAME --nav OUT/nav/ma9990.winvhe OUT/nav/chunks --coli OUT/mapcoli/ma00a_grd.wihkar --place OUT/draw/lines.txt
```

(`--place` only when the build wrote that file: with `--draw`, `--sea` or land past 10 km.) `--place` takes one file: a
mod with place lines of its own puts those lines in with them (the six area lines once) and `ground.xgm` beside the
file.

The world's region map ends 10 km from the middle too, and land past it counts as the region at the map's edge. A mod
gives its land regions of its own with a chart ([region-paint.md](region-paint.md#past-the-world-map)).

## Combining

- The mods are taken in priority order (the Mod Catalog's **Load order** tab, `romfs-enabled.txt`, top line first).
- An entry of the game's that two mods change belongs to the higher mod; the lower mod's lines for that entry are left
  out. Both the log and the Load order tab say so.
- Added entries never clash: each table's added entries are numbered after the game's, the top mod's first. When a
  mod's numbers move because a higher mod added entries too, its chunks that hold them are served with the numbers
  fixed (the chunk is unpacked, patched and stored again).
- Sea lines never clash on an entry: every used mod's rectangles go into the one sea, the top mod's first; one over
  another that is already in is left out on its own.
- Added collision bodies never clash: every used mod's bodies are in, the top mod's first. A game body two mods change
  is the higher mod's.
- Only used mods decide: a mod left out for any reason is out before the mods below it are judged (its collision
  file's body array, the file count and the size limits are judged by the used mods above each mod).
- A mod's pieces, map and collision, are used whole or not at all. A bad line, a newer format, a missing `made-from`
  or one for another game version, a file that is missing or doesn't match its line, an entry this game's header
  doesn't have, an entry number too big for its field, bodies that don't fit the game's collision file, or pieces that
  would pass a size limit (a 64 MB header, a 4 GB data file, a 256 MB collision file as built, 8 collision files in
  all) leave that mod's pieces out, with a line in the log and on the Load order tab, and the map is put together from the
  others. The mod's other files (its data tables, a whole collision file) still load. Out of memory while the map or
  a collision file is put together turns map pieces off for the run, so no mod is half in.
- While a file is served from pieces, a mod's whole copy of it (`romfs/map/ma9990.wismhd`,
  `romfs/map/mapcoli/<name>.wihkar` and so on) is not used, even from a mod higher in the priority list than every
  mod with pieces: a whole header can't be combined with pieces. The Load order tab names it. A collision file no used mod adds
  bodies to or changes (or places models with collision in: `ma00a_grd`) is not served from pieces, so a whole copy of
  it loads as before; likewise the map pair
  (`wismhd` and `wismda`) or the navmesh pair (`winvhe` and `winvda`) while no used mod changes it. Make whole files pieces with `tools/map_pieces.py make`. A mod can ship both its pieces
  and whole files: a build without map pieces ignores the `ma9990.pieces` folder and uses the whole files, and this
  build uses the pieces (the Load order tab says so, as a note, not a warning).
- A file patch (`<path>.xpatch`, [file-patches.md](file-patches.md)) of a file served from pieces is not used either:
  it is made against the game's copy, and the served file is built from that copy and every mod's pieces. The Load order tab
  names it: as a note when the mod also ships its own pieces of that file (the patch is for builds without map pieces),
  else as a warning; make the change pieces instead.
- The region map (`zone/zone0001.atr`) is not a piece: mods paint their cells of it with paint files, and two or more
  mods' whole copies are painted together ([region-paint.md](region-paint.md)), with the region numbers each mod was
  handed out ([mod-ids.md](mod-ids.md)).
- Pieces hold no region ids (a region's place on the map is its cells in the region map), so the numbers
  [mod-ids.md](mod-ids.md) hands out leave pieces alone.

## How it works

At the first read of any of the four map files or a collision file, `runtime/map_overlay.c` reads the enabled mods'
`pieces.txt`, takes the game's two headers (and each collision file a mod adds bodies to or changes) from its archive,
builds each collision file in memory (see [Collision](#collision)), and builds both headers in memory: tables that grow
are copied whole to the end of the header with their count and offset repointed. The data files are served as the game's
own bytes (read in place from its archive) up to the game's end, then each mod chunk the kept lines name, 4 KB aligned,
read from the mod's file or from memory when it was patched. Each mod's pieces folder is listed once to find its pieces,
and each piece's size and date are read without opening it. Map chunks, chunks with fix lines, bodies files and ground
files are opened and checked at start, as their bytes are looked at then; a navmesh tile is checked against its line by
its size and opened after the build, by a thread of its own in the background, or at the game's first read of it if that
comes first (on the game's loader thread). An opened file stays open for the run, in a way that still lets the mod be
updated or removed meanwhile (the run goes on reading the files it opened). Without any enabled mod that has map pieces
the game reads its own files (log line `map pieces: off`).

The map is put together once per start: the game keeps header offsets, so pieces that change while it runs apply at
the next start, and the Load order tab says so.

## Cost

- Start-up, once, at the first map or collision read (at the title): one look for a `ma9990.pieces` folder in each
  enabled mod. With pieces: reading the archive's index and the two packed headers (about 2 MB in all), one listing
  of each pieces folder and the size and date of each piece, the mods' `pieces.txt`, the first bytes of each map
  chunk, and unpacking the chunks whose numbers are fixed. The time grows with the number of lines in the mods'
  `pieces.txt` files, the number of pieces and the collision files built: 4 to 9 ms for a test area's map pieces alone
  and about 30 ms with two collision files on a quiet PC, up to 315 ms while four games start at once; a mod with
  1,685 navmesh tiles adds about 0.1 s, on a cold PC too (sizes are read without opening). Navmesh tiles are not
  opened in the build: an open can take up to ~100 ms on a PC whose file filter has gone cold.
- Navmesh tiles, after the build: one background thread opens each (well under a millisecond each on a warm PC: up
  to ~13 s in all for a mod with over a thousand tiles on a cold one, while the title and the save load go on) and
  logs how long it took. A tile the game reads before then is opened by the loader thread that asks; others asking for it wait for that
  open.
- Opens and reads: the game opens the map data file again for each streamed read. With map pieces on, each open
  and close takes the overlay's handle lock, and each read takes it shared, then reads the game's bytes from the
  archive as before, or a piece (a binary search over the pieces, then a read of the mod's file): well under a
  microsecond beside the copy itself. Without map pieces, every other file's open pays one prefix compare.
- The Load order tab, while it is open, once a second: the enabled-mods list, a look for each enabled mod's pieces folder
  (a folder listing when its name isn't found as written), and one listing of each pieces folder for its pieces' sizes
  and dates (about 3 ms for 1,686 pieces).
- Collision: the game's copy of each collision file a mod adds bodies to or changes, read once and built with the
  mods' bodies (the sea-wide file with two island mods: 5.6 MB); its reads are copies from memory.
- Placed models, at the start: each source group's chunk read and unpacked once for its sites, and each site's chunk built (the
  whole map pieces build took 35 ms with one 30-model site from a 10 MB group). In memory: each site's chunk, stored
  unpacked as served (the source chunk with its shaders and models, about 10 MB for a New LA building group), at most
  512 MB for all sites together, plus one group that draws nothing (a copy of a source chunk) when a site fails.
- Placed models, per frame: the copies draw as the game's own instances do. A 30-model outpost of New LA props, measured
  on a 1440p test PC at 60 fps with and without it in view: no change in frame rate, frame time or GPU time; the
  render thread's recording of each frame +0.25 ms (2.43 to 2.68 ms); VRAM +7 MB. Where the source chunk's model
  lists can't be read, a copy's stream boxes keep the source boxes' whole lists, and the copies stream as much as
  the source's district does (hundreds of MB).
- Drawn ground, at the start: the ground file read twice (when the mod is checked and when it is built), its source
  group's chunk and the material's vertex data read and unpacked, and its chunks built and packed. Measured for a
  landmass of 196 tiles and 587,000 triangles without levels of detail (a 13 MB file): about 8 ms to check and convert
  it, without the reads and the packing; the whole map pieces build took 82 and 135 ms without it, 111 and 127 ms with
  it. In memory: its vertex data as served (32 bytes a vertex and 6 a triangle of every level in the usual layout; 14.5
  MB for that landmass, 17.1 MB with the two default levels, whose file is 16 MB) and one copy of its source group's
  chunk, counted in the sites' 512 MB. While a ground is built, its file and up to two more copies of its vertex data
  are in memory too (about 0.5 GB for the biggest ground file).
- Drawn ground, per frame, without levels of detail: that landmass filling the lower half of the view at 1440p on an RTX
  4090, the game held at 60 fps: GPU time 1.9-2.0 ms without it and 2.5-2.7 ms with it (medians of two runs each; single
  readings 1.9-2.6 and 2.4-2.8). The render thread's recording did not change (1.0 to 1.1 ms).
- Drawn ground's levels of detail, per frame: the same landmass on a Steam Deck OLED, the game held at 40 fps, GPU time
  in three views (two runs each, at most 0.12 ms apart): 6.1, 6.6 and 6.0 ms without the ground, 7.7, 7.8 and 7.3 ms
  with every tile at full detail, 7.3, 7.5 and 6.7 ms with the default levels. So the levels save 0.3 to 0.5 ms, a
  quarter to two fifths of what the ground costs. Drawn to 14 km with the third level they save about the same. On an
  RTX 4090 at 1440p and 360 fps the whole ground costs 0.1 to 0.2 ms in the same views, and the levels save nothing
  that can be measured. The render thread and the game's memory showed no difference beyond the spread between runs.
  Levels save drawing, not memory: every level of a tile is loaded with it.
- Sea, at the start, when a used mod has a sea line: the environment model's chunk read and unpacked (1.8 MB to 4.5 MB,
  about 17 ms) and built again with the rectangles in it (about 2 ms, for one rectangle or sixteen); 4.5 MB in memory
  for the run.
- Sea, per frame: the rectangles are in the draw the game makes for its own sea anyway. Water over most of a 1440p view on
  an RTX 4090, the game held at 60 fps: GPU time 1.32-1.40 ms without it and 1.40-1.43 ms with it (two runs each).
- Placed models' collision, at the start: each named collision file read once (7.5 MB for New LA's), its instances
  matched and the copies' shapes built into `ma00a_grd` (the 30-model outpost: 28 bodies, 20 compounds, 24 meshes,
  118 KB): the whole map pieces build went from 38 to 44 ms on a quiet test PC. Per frame, with the outpost around the
  leader at 1440p and 60 fps: no change in frame rate, frame time or GPU time.
- Memory: the two headers (about 2.2 MB), the chunks whose numbers are fixed, the built collision files, the
  sites' chunks and the sea's.

## Limits

- Only the world map `ma9990` (Mira). Other maps are read as before.
- `make` writes `fix` lines only for the numbers it knows inside chunks (prop groups and terrain sets, listed under
  Making one). A chunk of another table that names an added entry by number keeps the number it was made with, which
  is right only while no higher mod adds entries to that table.
- Placed models' collision: only from the game's own collision files, for a game prop group, with the type table this
  build reads (every region file has the same one); at most 4,096 mesh instances per copy and body kind, 2,048 bodies
  and 64 MB of shapes per mod. A model whose collision is part of another prop's (a sign on a building)
  is placed without; so is one whose collision sits
  away from its own instance.
- A placement turns about the vertical only (yaw) and scales evenly: a model the game tilts keeps its tilt, and none
  can be tilted further.
- `base` puts the model's lowest corner at one height: on a slope it floats on one side or sinks on the other.
- What a condition entry tests is not traced: every entry of the game's groups has at least one condition, so a copy
  may stay hidden at some points of the story (it showed at the point tested).
- Only props with an instance of their own in their group can be placed (the copy starts from it); a line naming a
  prop the group draws only through placement chunks is left out.
- A site's chunk holds the source group's whole model and shader data, so each site costs its source group's chunk in
  memory, however few models it places. At most 16 sites, all mods together: a mod whose placements and grounds would
  make more is left out whole, its other pieces too (the log and the Load order tab say so). A site that would take the sites'
  chunks past 512 MB draws nothing (a ground's vertex data counts at 32 bytes a vertex there too).
- Drawn ground: each ground line is a site, counted in the 16; a ground file is at most 192 MB, as is the vertex data
  built from it (at 32 bytes a vertex). One material per ground line, and the texture's repeat shows from high
  up. Two ground lines in two materials meet in a hard edge.
- Drawn ground stays hidden in the material of some prop groups: those whose entry has an id at 36 or the flag 0x80000 at
  60 (groups 12, 28 and 30 tried; groups 2, 8, 21, 34, 37 and 38 showed it). Why is not traced; `props --materials`
  marks them.
- The game's own sea ends about 21.5 km from the middle of the map. Land past it needs a [sea line](#sea), or its drawn
  coast shows the part that lies under the sea. Sea lines are rectangles along x and z at the game's own height. No
  edge of the game's sea runs exactly along x or z, so a rectangle beside it leaves a gap. Where the coast shows under
  the sea, that part can change shape where a level of detail starts: the levels' height error counts over the sea only.
- Two mods that change the same entry: the lower one's change is left out whole (no record-by-record merge of one
  placement chunk).
- Collision as pieces covers added bodies and changed game bodies (moved, turned, pointed at a new shape or taken
  away), not edits of the game's own shape data: such an edit ships as a whole file, which then loads only while no used mod adds or changes bodies in that
  file.
- Collision ends about 10.5 km from the middle of the map until a mod makes the map's first area bigger ([Land far from
  the middle](#land-far-from-the-middle)), as the ground builder does. Two mods that set it to different sizes: the
  higher one's counts, so a hand-made mod with a smaller box than the builder's 65 km can take the ground from under a
  lower mod's land.
- Only navmesh grid 0 grows, east and south (its corner at (-12 km, -12 km) stays), up to 255 x 255 cells. The new
  cells have no long-range entries: the game's own grid never has a tile without one, and what those entries are for
  is not traced.
- A save made on far land whose mod is then left out, removed, or loses grid 0 or the first area to a higher mod can't
  load where it was made. The party starts at the save's last spot on the game's own land instead, with a line on
  screen ([mod-state.md](mod-state.md), "Leaving a mod's land"). Collision is not looked at: where a navmesh tile is
  left without its ground (a higher mod's whole collision file), the party falls, and a fast travel gets it out.
- Pieces are replaced, not rewritten in place, while the game runs (mod managers write a new file and rename it).
  On Windows an in-place write is refused while the game has the piece open. On Linux nothing refuses it: a piece
  that got shorter stops the game with a line saying so, and one rewritten at the same size or longer is read as it
  now is, which no longer matches the header it was placed by.
- A navmesh tile replaced after the start and before it is opened (seconds after the start) is read as it is now
  when it has the size the start found (a mod reinstalled, or the tile made again; a different tile of that size may
  not match the header it was placed by). At another size it reads as zeros until the next start. One that can't be
  opened (removed, or held by another program) reads as zeros and is tried again at a read a second or more later,
  three tries in all, then reads as zeros until the next start. Zeros are a tile with no navmesh: a map jump to a spot only that tile covers may not finish loading.
  Each case logs a line naming the file, the game is not stopped, and the Load order tab asks for a restart.
- The Load order tab notices a piece changed through its own folder. On Windows, a piece that is a hard link changed
  through another of its names shows no change in its folder's listing: the change applies at the next start
  without the tab asking for it.
- Each piece the game reads from stays open for the run once opened (bodies files, patched chunks and pieces lost to
  a higher mod are closed after the build). On Linux that counts against the open-file limit (`ulimit -n`, often
  1024 outside Steam): the used mods' pieces together (every piece counts, also those closed after the build), with
  256 more for the rest of the game, must fit within it, and a mod whose pieces would pass it is left out at start
  with "can't be opened (too many open files?)".

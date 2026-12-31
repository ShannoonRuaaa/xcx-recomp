# Map regions from mod data

The game knows its map regions by number: the five continents of Mira, New Los Angeles' districts and a few without
segments (Mira's region list, `FLD_FieldNameList`, has rows 0-23). Several places in the code list those regions by
hand: which ones have a segment (hexagon) table, which the Segments tab draws, which the survey panels show. So a game-
file mod could name a new region and paint it onto the world, but it would have no hexagons, no survey rate, no
rewards and no row in any panel.

With this feature data is enough. A region counts as a mod region when the game's data has a hexagon table for it,
`SEG_TerminalZone<id>` (for example `SEG_TerminalZone24`). Without such a table nothing changes: the game runs its own
code paths with its own data.

## Region ids

- **20 and 23**: rows of the game's region list without a hexagon table of their own. A mod can give one of them
  hexagons. Region 20 is also the Enemy Index's "Other" group (the story and add-on bosses), so naming row 20 renames
  that group in every enemy's info; prefer 23 or a far region. The code takes a `SEG_TerminalZone<id>` for any id below
  24 the game has no hexagon table for (0, 1, 8, 9, 11, 12 and 17-23), but only 20 and 23 have been tried; what
  hexagons on the others do is unknown.
- **24 to 255 ("far regions")**, apart from 80, 90 and 100, which the game's own field object rows use: ids past the
  game's list. Each gets a segment slot of its own past the game's 24, so every far region has its own hexagons, survey
  rate and survey rewards. The game's code treats a region past 24 as "not a field"; for a far region it counts as one,
  so its wrecks spawn. Collection points need a region set (below). A continent's enemies don't spawn while the party
  is on a far region's cells ([mod-enemies.md](mod-enemies.md), "Where it spawns").

## What the game must find

This section lists what the game reads for a region, not how a mod delivers it: the code looks tables up by name and
reads rows by id in the data the game loaded, whatever put them there ([installer.md](installer.md) and
[bdat-merge.md](bdat-merge.md) cover how mods reach that data).

- **Region map**: the region's id on its cells in the world's region map, `zone/zone0001.atr` (a mod paints its cells
  with a paint file: [region-paint.md](region-paint.md)). Land past that map, more than 10 km from Mira's origin, gets
  its cells from a mod's chart ([region-paint.md](region-paint.md#past-the-world-map)).
- **Region list rows**: a row for the region in `FLD_FieldNameList` (its name, a name condition, the field it lies in,
  and its discovery flag `flg`), and rows with its id in `MNU_ZoneNameConvert`, `FLD_WeatherRefer` and
  `FLD_ZoneEnvSe`. The region list is read by position (row = id - 1), so a far region needs the rows up to its id.
- **Map placement**: a `MNU_MapZoneInfo` row: where its name and label sit on the map, and the base of its hexagon grid.
- **Tables of the region's own**, found by name: `SEG_TerminalZone<id>` (its hexagons, in the layout of the game's
  `SEG_Terminal` tables, 128 rows at most: a region's slot holds 128 hexagons) and `MNU_SegMapInfoZone<id>` (its
  Segments tab markers).
- **Survey rewards**: rows in `SEG_ExploreReward` with the region's id. Their claimed marks are mod state: a
  `flag_index` of 0x8000 or more, named in the mod's `mod.json` ([mod-state.md](mod-state.md)).
- **Discovery flag**: a far region's is its `flg` (an integer column); a mod flag (0xC000 or more,
  [mod-state.md](mod-state.md)) is kept beside the save. A far region without one gets the mod flag 0xFE00 + id, never the
  game's own discovery flags (whose numbers, past the game's regions, belong to other flags). Ids 20 and 23 use the
  game's discovery flags 6168 and 6171. The mod state keeps that mod flag as `discovered/<region name>` of the mod whose
  `mod.json` names the region, so it stays the region's when its id changes; for a region no `mod.json` names, or with
  a name over 84 bytes, by number.
- **Probe links** (optional, far regions only): `SEG_ProbeListZone<id>`, rows in the layout of `SEG_ProbeList`
  (integer columns: the site in column 3, up to 6 hexagon ids after it) that name a data probe site and hexagons of this
  region to uncover when a probe is installed there, after the game's own list for that site. A site that lies in one
  region can uncover hexagons of a neighboring far region this way.
- **Missions** (optional): a mission counts for the region its point lies in on the region map, so missions on the
  region's cells count for it in the Map tab's Region Intel.
- **Field objects** (optional): a region set and its files, see "Region sets" below. Without it the
  region loads no collection points, treasure boxes, sounds or locations of its own.
- **Enemy Index** (optional): a `BTL_EnBookZone` row with the region's id as `ZoneID` gives the region a checkbox of its
  own in the filter's "Region Found" section; its enemies are those whose enemy row has that `ZoneID`. An enemy of the
  region's own is a row the mod adds to the enemy table, with its name and Enemy Index entry
  ([mod-enemies.md](mod-enemies.md)).

The panels need nothing of the region's own: their rows are made from the game's own menu layouts when the game opens
them (see "How it works").

## Region sets

The game loads its field objects (collection points, treasure boxes and so on) per region: entering a region loads the
files its row in `gimmick/world_info.bin` names, and a collection point appears only in the region it was loaded for. A
far region has no row there (80, 90 and 100 do, which is why they are not for mods). A mod region names a set instead,
which the objects' loading and lookups use in place of any row of the game's, and a mod needs no copy of that file:

- **Its name**: the region's entry in `mod.json` names the set, and the recomp gives the set a number no other mod has
  ([mod-ids.md](mod-ids.md)). Regions of a mod that name the same set share it, for example an island and the water
  around it: to the field objects they are one region. Two mods may both call a set `shoal`; each has its own.

```json
"regions": [ { "name": "shoal", "set": "shoal" }, { "name": "reef", "set": "shoal" } ]
```

  The region needs its hexagon table (`SEG_TerminalZone<id>`, above): without one it is no region of the mod's to the
  runtime, and the log says that its set is not used.

- **The files**, in the mod's `romfs/gimmick/@<set>/` (`romfs/gimmick/@shoal/`), each optional:
  `arrangement_itempopdata.gimk` (collection points), `arrangement_tboxpopdata.gimk` (treasure boxes),
  `arrangement_sepopdata.gimk` (sounds) and `arrangement_locationdata.gimk` (locations). A mod gives its records, as
  JSON in a folder named after the file (`gimmick/@<set>/arrangement_itempopdata/<any>.json`,
  [placement-files.md](placement-files.md)); a whole `.gimk` file there leaves the mod out ([mod-ids.md](mod-ids.md),
  "Only names for what a mod adds"). The records are put on an empty file of that kind, and the log says so when a set
  has none:

```json
{
  "records": [
    { "label": "shoal_a", "x": -6310.0, "y": 2.5, "z": 7840.0, "size": [1, 0.1, 0], "kind": 1, "type": 4 },
    { "label": "LI_A001", "zone": 1501, "x": -6298.0, "y": 51.2, "z": 7952.0, "size": [1, 0.1, 0], "kind": 1, "type": 4 }
  ]
}
```

- **The item list**: what a collection point gives is its label's row of `Litemlist<zone>` in `bdat/common.bdat`, with
  the zone beside the label, so it doesn't depend on the region. A record without `zone` has the set's own number there:
  its list is a new table of the mod's, `"table": "Litemlist@set:shoal"`, with the columns of the game's lists
  (`Litemlist1501`) and a row per label ([making-a-region-mod.md](making-a-region-mod.md), step 6, has one). A record
  with `zone` uses a row of that zone's list (`1501`: Primordia's).

A mod without a `mod.json` may also number its set itself, with an `FLD_RegionSet` table: a table
`FLD_RegionSet<id>` of one row with the number in column 1 (an integer, 20000 to 59999), and the files in
`romfs/gimmick/<number>/`, records as JSON or whole `.gimk` files, whose labels hold a zone number as they are. Two
mods that pick the same number share the set, and their records for it are combined. A number with no mod's files in
its folder may be given to another mod's named set; the table's region then has no set, and the log says why. A mod
with a `mod.json` that has an `FLD_RegionSet` table (`FLD_RegionSet<id>` or `FLD_RegionSet@region:<name>`) or a folder
`gimmick/<number>/` from 20000 to 59999 is left out whole, with a line that names the file and says to name the set
([mod-ids.md](mod-ids.md), "Only names for what a mod adds"). The game's own zone folders are below 20000 and stay fine.

## Placing a region in the lists

By default a mod region's row comes after the game's regions (before Mira on Region Intel, after Skell on Map
Shortcuts). Its entry in `mod.json` ([mod-ids.md](mod-ids.md)) may name a neighbor instead, with `"after"` or
`"before"`:

```json
"regions": [ { "name": "shoal", "after": "primordia" },
             { "name": "reef", "after": "shoal" } ]
```

- The neighbor is a game region: `primordia`, `noctilum`, `oblivia`, `sylvalum`, `cauldros`, `industrial-district`,
  `commercial-district`, `residential-district`, `undeveloped-area`, `administrative-district`, `armory-alley`
  (Map Shortcuts' NLA Armory Alley), `blade-barracks`; or a region of the same mod by its name; or another mod's
  region as `"<mod id>/<name>"`. A game region's name wins over a region of the mod with the same name, and a region
  whose name has a `/` is named with its mod id in front. The value is a string of at most 159 bytes, without quotes,
  backslashes or spaces at its ends; any other value is left out (the log says so) and the rest of `mod.json` is read
  as usual. With both keys the last usable one counts; `""` is the same as none.
- Regions that name the same neighbor go in the order of the Load order tab (highest first) and, within one mod, in
  `mod.json` order: `after` ones below the neighbor, `before` ones above it. A region placed next to a mod region goes
  right beside it, and the regions placed next to that one come along with it. So mods that know nothing of each other
  still get one order, the same on every start.
- A panel that doesn't show the neighbor (the FrontierNav tab shows the five continents only, Map Shortcuts has no
  districts) puts the region after the nearest game region before it in the list above that the panel does show, else
  before the nearest one after it.
- A region without a neighbor goes at the end in priority order, and so does one whose neighbor isn't found (no such
  region, or a mod that is off); the regions no `mod.json` names come after them, by region id. Regions placed
  next to each other in a circle, and the regions placed next to those, come last. The log says why for each.
- Each panel lists the game's regions in its own order (the Map tab's Region Intel has BLADE Barracks and the
  Administrative District before the other districts); a region goes beside its neighbor wherever that panel has it.
- The Survey Reward List's extra pages, the Segments tab's region list and the Enemy Index's "Region Found"
  checkboxes follow the same order.

## What the game then does

- **Field objects**: entering the region loads its set, wherever the party comes from, and its collection points appear;
  the neighboring regions' go once the party is far enough from them (250 m on the continents, 400 m over the open
  sea), as at any other border.
- **Segments tab**: the region's hexagons and markers, with its name and survey rate; the minimap outlines the
  current hexagon of the region as for the game's own.
- **Survey rate**: the region has its own rate, and Mira's total counts it like every other region with hexagons (the
  game's total is the plain mean of the regions' rates, so a small region weighs as much as a continent).
- **Survey Reward List**: a page per mod region with rewards, after the game's pages.
- **Region Intel** (hold ZL on the map; the Segments, Map and FrontierNav tabs) and **Map Shortcuts** (X on the map):
  a row or entry for each mod region, where "Placing a region in the lists" puts it (on the Segments tab before Mira's
  row); on the Map tab with the
  region's mission count.
- **Enemy Index**: a region with a `BTL_EnBookZone` row gets a checkbox in the filter's "Region Found" section,
  labeled with its `FLD_FieldNameList` name (the name its enemies show as "Region Found" in their info), before
  "Other", in the lists' order; "Other" no longer lists that region's enemies. The section scrolls, so there is no cap.
- **Region Discovered** banner, wrecks, data probes and the survey reward pop-up work in the region as in the game's
  own. Wrecks a mod adds to a continent's own files are there while that continent's objects are loaded (see Limits).
  A continent's enemies spawn only while the party is on that continent's cells; those already spawned stay when it
  walks into the region ([mod-enemies.md](mod-enemies.md), "Where it spawns").
- **Collectopedia** (By Region): a page per mod region whose collectibles `ITM_CollectList` holds (rows with the
  region's id in `zoneID`), after the five continents, in the order the table first names them. Its banner shows the
  region's name and percent, the banner list scrolls to it, and its rows, lucky panels and rewards (`collepediareward`
  rows with its `zoneID`: lucky panel, whole row, whole region) work as the continents'. Give the page at least one
  collectible in each of the ten categories: the game's page builder shows a stray cell in an empty category (the
  merge report has a caveat naming the categories a region's page misses, counting each mod's rows on their own). Name
  the rows in `mod.json` (`rows` of `ITM_CollectList` and `collepediareward`, [mod-state.md](mod-state.md),
  "Collectibles"): their registered and reward marks are kept by those names. By Category keeps the five continents.

![The Segments tab with the mod region's hexagons.](images/regions-segments.webp)
*The Segments tab with the mod region*

## The minimap's picture

The field minimap (on foot, in a Skell and in flight alike) draws 256 x 256 pixel tiles of 2 m from a fixed corner
at (-9984, -9984): the tile under a spot is column `floor((x + 9984) / 512)`, row `floor((z + 9984) / 512)` (north is
-z). The game's grid is 39 x 39 cells, so past its world map the minimap is an empty disc. A mod draws its land on the
minimap with tiles of its own, outside its RomFS:

    <mod>/minimap/<col>_<row>.dds      decimal column and row, e.g. minimap/99_12.dds

The folder's name is `minimap` in lowercase (Linux tells cases apart); the `.dds` may be in any case. Each is a 256 x
256 BC7 DDS (DX10 header, `BC7_UNORM` or `BC7_UNORM_SRGB`, or the `BC7U` FourCC) with all 9 mips; any other file named
`.dds` is left out with a log line saying why. The game's own tiles are one color (16, 88, 120) on transparency: the
land's fill faint, contour lines stronger, the coastline almost opaque.

While an enabled mod has tiles, the runtime serves `ui/seg/minimap01.seg` (the grid: a flag per cell that has a
picture) grown to the largest column and row a tile needs, the game's cells keeping their flags, and for each mod tile
`ui/image/minimap01_<col><row>.wilay`, made from a game tile's header with the mod's blocks as its texture, under
`<profile>/minimap-tiles/`. A tile over one of the game's cells replaces the game's picture there. A cell that two
mods ship belongs to the higher mod in `romfs-enabled.txt` (the log names the one left out). A tile wins over any mod's
whole copy of that cell's `.wilay`, a higher mod's too, as map pieces win over a whole map file: a whole copy can't be
combined with tiles. A mod that ships its own `minimap01.seg` has it grown instead of the game's, when it is a grid.
Without mod tiles nothing is served and the game reads its own files.

The game reads the grid when a field loads and keeps it. Tiles that change with the mods (a mod turned on or off
in the game) are sure to show from the next field load; until then a cell the old grid flagged and no mod has any
more gets a blank tile (the game tile's file with every block zero, which draws nothing), so the game never asks for a
file that isn't there (a flagged cell with no file stops it with a crash). A DDS edited while the game runs is read
again when the mods change or at the next start.

### The map screen

The field map screen (Y) draws the same kind of grid, `map01`: 256 x 256 pixel tiles of about 4.866 m (measured from the
player's mark at known spots; 1245.7 m a tile) from a fixed corner at (-14948, -13703), so the tile under a spot is
column `floor((x + 14948) / 1245.7)`, row `floor((z + 13703) / 1245.7)`. The game's grid is 24 x 22 cells, every one
with a picture, and the screen scrolls only as far as the grid's edge: past it the player's mark waits at the edge. A
mod's map tiles go in a folder of their own, in the same form as its minimap tiles:

    <mod>/mapscreen/<col>_<row>.dds    decimal column and row, e.g. mapscreen/44_7.dds

The folder's name is `mapscreen` in lowercase, as `minimap` is (not `map`, a folder of the game's own RomFS). The
runtime serves `ui/seg/map01.seg` grown and `ui/image/map01_<col><row>.wilay` for each tile, by the same rules as the
minimap's: the highest mod wins a cell, a tile wins over a whole copy, a flagged cell without a file gets the blank
tile, and nothing is served without tiles. A wider grid lets the screen scroll as far as its last column or row; a cell
inside it that no one draws shows the screen's empty background. The game's own tiles are painted land and sea, so a
mod's tiles that meet them are best painted in the same style.

The screen reads the grid the first time it opens and keeps it for the rest of the run, fast travel included. A change
of the mods' map tiles therefore shows from the next start; until then a cell the old grid flagged and no mod has any
more gets the blank tile.

## Collectopedia pictures

A region's Collectopedia banner and its collectibles' icons are pictures of the mod's own, in the format of the cells
of the game's own Collectopedia picture sheets: BC7 DDS files (DX10 header, `BC7_UNORM`) with every mip down to one
pixel, 624 x 136 for a region banner and 80 x 80 for a collectible icon. `tools/collectopedia_pictures.py` makes both
from ordinary pictures (it needs numpy and Pillow, as in `tools/requirements.txt`, and reads no game file). Where a
mod puts them and how the game shows them is in [collectopedia-pictures.md](collectopedia-pictures.md): a collectible's
icon as `mods/<id>/collectopedia/items/<collectible name>.dds`, a region's banner as
`mods/<id>/collectopedia/regions/<region name>.dds`.

    python tools/collectopedia_pictures.py icon   IN.png OUT.dds
    python tools/collectopedia_pictures.py banner IN.png OUT.dds [--y Y | --crop X,Y,W,H] [--no-grade] [--png LOOK.png]

- `icon` scales any picture, smaller or larger, to fit 80 x 80, keeping its shape: one that isn't square is centered on
  transparency. Draw the object on a transparent background, as the game's own icons are; soft edges keep their alpha.
- `banner` cuts a strip of the banner's shape from a screenshot (an in-game one is fine): the full width (the middle of
  a picture wider than the banner's shape), centered at height `--y` (0 top, 1 bottom; 0.5 when left out), or exactly
  the rectangle `--crop` gives in the input's pixels, scaled to 624 x 136 (a rectangle of another shape is stretched,
  with a note saying the height that keeps it). It then grades it into the ranges of the game's own five region banners:
  mean brightness 83 to 164 (of 255), contrast (its standard deviation) 28 to 56, mean saturation 0.23 to 0.52, each
  moved only as far as the range's nearer end, and darker by 5% toward the bottom, where the name and percent sit. A
  pixel made brighter has its color multiplied at most 4 times and the rest added as gray, so a dark screenshot's noise
  doesn't become colored specks. The three columns at each side are transparent and the next one half, as on the game's
  banners. `--no-grade` only cuts and scales.
- `--png` also writes the picture before it is encoded, to look at.
- Any picture Pillow reads will do: a camera photo is turned upright by its EXIF orientation first (`--crop` counts in
  the upright picture), and a 16-bit gray picture is brought to 8 bits. One it can't read, or an output folder that
  isn't there, stops it with a message (also for `--png`).

The encoder is the tool's own (BC7 mode 6: one subset, endpoints from each 4 x 4 block's principal axis, refined once).
It is made for pictures this size: a banner takes about a second, most of it starting Python and numpy. Mips are
box-filtered in premultiplied alpha; at an odd size the last pixel joins the last pair, so the edges reach every mip.

## Setting

`region_tables` in `xcx.ini`, or `XCX_REGION_TABLES`: `1` (default) on, `0` off. Off, a mod's `SEG_TerminalZone<id>`
is not looked for, the minimap's and the map screen's tiles aren't served, and the game runs as without this feature.
Read once a boot.

## How it works

The code generator (`recomp/regions.py`) adds hooks to the 2.0.0 build's main module, each site checked against the
instruction it expects when the code is generated; `runtime/regions.c` answers them. Which regions are the mods' own is
decided once a boot, when the game's data is loaded and the segment manager is made or the field objects get their first
region, whichever comes first: a table lookup by name for ids 0-23 without a game table and for every id 24-255. From
then on the hooks go by that decision; with no mod region every hook returns what the game had, without a call into the
game.

- The segment manager's init asks a fixed switch for each region's hexagon table; for a mod region the hook supplies
  `SEG_TerminalZone<id>`. The manager is allocated bigger when there are far regions, with one slot each after the
  game's 24, and its slot loops step over the manager's own fields to those slots. Where the code turns a region id
  into a slot, a far id becomes its slot; where it writes a slot number as a region, a far slot writes its id.
- The minimap's outline switch, the Segments tab's marker table and its layer lists (the continents, unrolled in the
  code) get the mod regions too.
- Survey panels: the Survey Reward List gets a row vector per far region past the panel's end and pages for them.
  Region Intel's lists and the Map Shortcuts list keep their row widgets in fixed arrays inside their panel; when mod
  regions exist the panel is allocated bigger (room for 48 mod regions in each list) and the lists' widget arrays move
  past its end, so the layout's extra rows get widgets. The Map tab's mission counts come from the tree the game
  builds of the current missions per region, read for the mod regions after the game read its own.
- Panel rows (`runtime/region_layout.c`): the panels build one row widget per row node `mc_List01`, `mc_List02`, ...
  of their menu layout (`ui/image/04010_parts05.wilay` for Region Intel on the Segments and Map tabs,
  `04010_parts04.wilay` for Map Shortcuts, `04030_frontiernet_parts08.wilay` for the FrontierNav tab). When the game
  opens one of them and mod regions exist, the copy it would read (a mod's, else its own from its archive; see Limits
  for a mod's copy that brings rows of its own) gets a row per mod region and is served from
  `<profile>/region-layouts/`: the last row and its child components copied one row step on, a special last row
  (Mira's, hidden in the Map tab's mission view by a track of its placement node) kept last, Region Intel's divider
  line above each row (`rect_LineNN`) added the same way, the window one row taller per row (Map Shortcuts': see its
  header band below); Map Shortcuts moves up a row per row (it reaches the screen's bottom) and its rows move down by
  what its window's header band (part of the window's picture) grows as the window stretches, the FrontierNav panel
  widens once for a longer name. A panel taller than the screen's band is scaled down as a whole, to half size at the
  least; Map Shortcuts' cursor box is drawn a fixed amount inside its rect whatever the scale, so when the panel is
  scaled down its cursor rects are grown to make up for it and the box stays on its row. With no mod region nothing
  is served.
- The Enemy Index filter is built from a list of records in the game's data (a code, a kind and a label each). When
  the filter first opens, every `BTL_EnBookZone` row whose `ZoneID` is a mod region other than 0 or 20 adds a checkbox
  record before "Other" in a copy of that list, with a code of its own. The filter's matcher sends codes it doesn't know
  to its default case, where the hook matches the new codes against the enemy's `ZoneID`; where it tests
  "Other", a zone with its own checkbox counts as a continent; and the label setter shows the region's name for the new
  labels. The game keeps the checks by position, as it does for its own boxes; whether it writes them to the save has
  not been traced.
- The Collectopedia (`runtime/collect_regions.c`) builds its pages from `ITM_CollectList`'s `zoneID` but keeps zones
  0-15 only, and fills the five continents' page entries (name, banner picture) by hand. Its nine `zoneID` reads go
  through a hook that gives a mod region a free page slot (8-12, in the order the page list build first meets them;
  By Category's two reads get a zone that view skips instead, so it keeps the game's pages),
  and one entry and one banner name per mod region page are added after the game's five, the name from the game's own
  region name. The banner list is the game's list control, whose count follows the entries, so it scrolls to the new
  pages with no layout change. With no mod region in the table nothing changes.
- The field-region test (`region > 24` means "no field") answers 0 for a far region; the discovery flag of a far
  region comes from its `flg`; a probe install also uncovers the hexagons its site names in `SEG_ProbeListZone<id>`.
- Region sets: the game's table of region rows holds 32, 31 of them its own, and the loader has no bounds check. A mod
  region's row is kept outside the table (`runtime/region_sets.c`). The functions that load and free a set are given
  it, and so are the three calls that ask for the row of an object's region; the field's script, its effects and the
  region-wide sound a row can name, which read the same table, keep the game's answer (the sound objects of a set's
  `sepopdata` file are loaded). A region that shares a set counts as the set's first region wherever the field objects'
  code reads the current region.

## Cost

- No mod region: one table lookup per possible id (about 245) at the segment manager's creation, once a boot, about
  0.05 ms in all on a desktop CPU; every hook is a comparison that returns the game's value, and each RomFS open and
  archive lookup asks one comparison more. With `region_tables = 0` not even the lookups run.
- With mod regions, every RomFS open and archive lookup compares its path with the three layouts' (a short copy and
  three string compares); each layout is made once a boot when the game first opens it (1-10 ms; the time is in its
  log line) and written to `<profile>/region-layouts/`, which is left there when the mods go (the next boot with mod
  regions writes it again); the Region Intel panel is allocated with 31 KB instead of 6.5 KB, Map Shortcuts
  with 5 KB more.
- With mod regions: the panels and the Segments tab do the game's own work for each extra region. The segment manager
  is 0x2510 bytes bigger per far region, plus one slot it skips (the 25th would overlap its own fields).
- Region sets: one more table lookup per mod region once a boot (none for a set by name), 1620 bytes per set, and four
  checks for a mod's file once a boot and whenever a set is about to be loaded. A check of a named set's file first asks
  whose number it is, a look through the sets the game started with; no file outside `gimmick/20000/` to
  `gimmick/32767/` asks. A collection point's update makes one or two short calls into the runtime, with or without
  sets.
- Minimap and map screen tiles: every RomFS open and archive lookup compares its path with the minimap's and the map
  screen's (a short lowercase copy and four compares). A minimap or map screen path also takes that grid's own lock;
  while the grid for the enabled mods isn't made yet it looks for a mod's copy of the grid first. With mod tiles, the
  first lookup of a grid after start-up or a change of the mods lists the mods' `minimap` or `mapscreen` folders and
  reads each tile's DDS header (on Windows tens of microseconds a file, so about 10 ms for 324 tiles and 0.25 s at the
  most, 8192 tiles) and makes the grid (2 to 7 ms in our runs with one to 324 tiles, the game's grid, a tile read from
  its archive and the blank tile included); a tile's file is made when the game first asks for it (a 90 KB read, the
  texture laid out, a write without a flush: 1 to 3 ms in our runs, once 33 ms). The map screen asks for the tiles in
  view about one a frame as it opens (70 over 112 frames with 324 mod tiles), so a frame holds one tile's build. Memory
  per grid with mod tiles: 200 KB for the cell index and 200 KB for the game's and the flagged cells, 1.1 KB per tile;
  none without. Files written: the grid (a few KB) and 92 KB per tile, each generation of the mods under names of its
  own (every change of the mods list makes the tiles asked for again), cleared at the next start.
- Enemy Index, with mod regions: when the filter first opens, one table lookup and a cell read per `BTL_EnBookZone`
  row, once a boot; while the list is filtered, a checked mod region box costs one cell read per enemy, as the game's
  own region boxes.

## Limits

- Only the 2.0.0 update's build gets the hooks.
- A mod that gives hexagons to id 20 or 23 uses the game's own discovery flag (6168 or 6171): entering the region sets
  it in the game's save itself, and it stays there after the mod is removed. That is harmless, as the game has no
  hexagons there.
- A set holds the four kinds of objects above. Enemies are not among them: they need tables of their own and memory the
  game sizes from its own rows.
- No enemy spawns while the party is on a far region's cells, the game's own included, with a set or without one
  ([mod-enemies.md](mod-enemies.md)).
- The game keeps two sets loaded: the region's and the last one before it. What a mod adds to a continent's own files
  inside its region is gone once that continent's set has been replaced; put it in the region's set.
- A mod region without a set (and without a row of the game's: 23 has an empty one) loads nothing and keeps the last
  two regions' objects loaded. Collection points among them don't appear there.
- Which regions are mod regions is decided once a boot: a mod with regions switched on or off while the game runs
  takes effect at the next start (as its data tables do). Their sets, and whose each set's number is, stay as they
  were too. So is their order in the lists: a change of the load order or of a `mod.json` takes effect at the
  next start.
- The minimap outlines a hexagon only while the player is in that hexagon's region (the region map decides, cell by
  cell), as for the game's regions; paint a region's cells to match its hexagons.
- The Segments tab's region list holds 24 entries (the five continents and 19 mod regions): it lives inside the map
  screen's object, whose fields after it are used throughout the map code. Mod regions past the 19th have no hexagons
  drawn there (their survey rate, rewards and panel rows are unaffected); the log says so once.
- Region Intel (Segments, Map and FrontierNav tabs) and Map Shortcuts have rows for as many mod regions as fit on the
  screen with the panel at half size or more (25 to 27 in each). One past that (the bottom of the list, see "Placing a
  region in the lists") is left out of the panel, and the log says so once.
- A mod's own copy of one of the three panel layouts that brings region rows of its own (more rows than the game's) is
  not used: the rows are made from the game's copy instead, so two region mods never clash on that file (only when
  no layout can be made from the game's copy does the game read the mod's copy as it is; the log says so). A copy
  with the game's row count (a mod that changes the panel itself) keeps its changes and gets the rows added.
- Regions 0 and 20 get no Enemy Index checkbox: 0 most likely means "no zone", and the story and add-on bosses share
  20, so their enemies stay under "Other". Only a mod region gets one: a `BTL_EnBookZone` row for a zone without
  hexagons changes nothing.
- The Collectopedia has pages for 5 mod regions (slots 8-12): the menu has room for 10 pages, and the five continents
  take the others. A sixth region's collectibles have no page (the log says so once for each such region), nor does a
  mod's row with a `zoneID` under 24 that none of the game's rows uses (a line once per zone). A category shows 8
  collectibles at most (the merge report names a region with more). Its banner is the mod's
  own or a plain one ([collectopedia-pictures.md](collectopedia-pictures.md)). With the mod state off (`mod_state = 0`)
  no mod region gets a page: a mod row's marks would be the game's own flags.
- Minimap tiles: rows stay below 100 and columns below 1000, since a tile's file name is its column and row written
  together and two cells would share one name past that: the grid reaches about 41 km south of Mira's center and about
  500 km east of it; the map screen's about 110 km south and 1200 km east. Nothing covers z below -9984 on the
  minimap or -13703 on the map screen (north of the game's map), or the land west of the game's map, where a row or
  column would be negative.
- The map screen's grid has four layers. The first says which cells have a picture; what the other three mean isn't
  known (each flags three of the game's cells). A grown grid keeps them as the game has them, with new cells unflagged,
  and a mod's own `map01.seg` keeps its own flags there (a cell it flags only in those layers gets no blank tile).
- The Mod Catalog lists a mod with a `romfs` folder, a `mod.json` or a `mod.ini`, so a mod of minimap tiles alone needs one of
  them (an empty `romfs` folder will do). Setup's Add archive and the catalog's **Install from a file** keep a mod's `minimap` and `mapscreen`
  folders from beside its `romfs` folder ([installer.md](installer.md)), but they refuse an archive with no game file and
  no `mod.json` in it: a mod of tiles alone without a `mod.json` is copied into the mods folder by hand. Releases up to 0.1.23
  keep only the RomFS files.
- A region whose hexagons the game can't find (no `SEG_TerminalZone<id>`) is not a mod region, even if other tables
  name it.

# Collectopedia pictures for mods

A mod that adds collectibles ([mod-state.md](mod-state.md), "Collectibles") can give each one a picture of its own.
The game draws every collectible's picture from one sheet of 80x80 cells, which its own 300 collectibles fill, so
without this a mod's collectible shows an empty cell in the Collectopedia's grid, and the item info window shows
whatever picture its row's `UI2` column names. A mod region's page in the By Region list ([regions.md](regions.md),
"Collectopedia") has a banner of its own the same way: the banners are one sheet of 624x136 cells, the five
continents'.

![The Collectopedia's By Region page with a mod region's banner and a collectible's own picture.](images/collectopedia-pictures-region.webp)
*By Region: the mod region's banner and a collectible's own picture*

## For mod authors

Ship one BC7 DDS file per collectible, 80x80 with its mips, outside the mod's RomFS (the game never reads it itself):

    mods/<id>/collectopedia/items/<collectible name>.dds

The name is the row's name in `mod.json`'s `rows` (`{"table": "ITM_CollectList", "name": "ember-melon"}` ->
`collectopedia/items/ember-melon.dds`), spelled exactly so: on Linux the case of the folders and the file matters.
A name that can't be a file name on every system (one with `/ \ : * ? " < > |`, or ending in a dot or a space) gets
no picture, with a line in the log. Any BC7 encoder makes the file, for example `texconv -f BC7_UNORM -m 0 -w 80 -h 80
ember-melon.png`. Both the Collectopedia's grid and the item info window (the Collectopedia's detail pane, also in the
item box) show it; the row's `UI2` column is not used for a collectible with a picture here, so a mod never needs rows
of the game's picture table.

Setup's **Add archive...** and the Mod Catalog's **Install from a file** install the `collectopedia/` folder
from beside the archive's `romfs/` folder, with `mod.json` ([installer.md](installer.md)). Versions of either that predate this folder leave it
out; with them, copy it into `mods/<id>/` by hand.

A collectible without a file shows what the game would show for its row; the log counts them in one line.

A mod region's banner is one 624x136 BC7 DDS file with its mips, named after the region in `mod.json`'s `regions`:

    mods/<id>/collectopedia/regions/<region name>.dds

The game's banners have transparent side edges and a muted, mid-bright picture; a strip of an in-game screenshot
graded that way fits in (`tools/collectopedia_pictures.py` makes both kinds of picture and grades a banner;
[regions.md](regions.md), "Collectopedia pictures"). A mod region without a file gets a plain banner (one flat dark
color); only when the banner sheet can't be made does it show a continent's (see Limits).
The region's name follows the same rule as a collectible's (no `/ \ : * ? " < > |`, no trailing dot or space).

## Setting

None of its own: the pictures' sheet grows only while an enabled mod has a picture for one of its named collectibles,
and the banners' sheet only while an enabled mod's `mod.json` names a mod region. Both follow the mod state: with
`mod_state` off ([mod-state.md](mod-state.md), "Setting") the game's sheets are used as they are, and mod regions get
no page.

## How it works

`runtime/collect_sheets.c`. The pictures are one texture, `ui/image/icon_collectionitem_img.wilay`, a grid of cells;
the grid shows cell *row* - 1 for a row of `ITM_CollectList`. The first time the game opens that file in a run (the
first load of a save), while an enabled mod has pictures, the runtime makes a copy with more rows of
cells: the game's blocks kept as they are in every mip, each mod picture's blocks put in cell *row* - 1, the cell
records and the header's texture offsets made for the new size. Nothing is encoded or decoded: BC7 blocks are copied.
The copy is written to `<profile>/collect-sheets/` and the game is served that file (`runtime/fs_host.c`, and the
lookup claim through `romfs_mods_claim_also` at boot) for the rest of the run. A mod's own copy of the sheet, when one
is enabled, is the base instead of the game's, if it is a sheet of whole BC7 blocks this can read; the pictures must
then have that copy's cell size.

The banners are `ui/image/icon_zone.wilay`, cells 0-4 the continents'. While mod regions exist, it is served grown
the same way, made once a run at the Collectopedia's first open: a mod region whose mod ships a banner gets cell
5 + *i* (the *i*-th such region, in the order of `mod-ids`), then one plain cell (BC7 blocks of one color) for every
other mod region. The page entry `runtime/collect_regions.c` adds for a mod region takes its picture index from that
plan (`collect_sheets_banner_cell`). A banner left out (another size or format) gets the plain cell.

The item info window finds a picture through the item row's `UI2` (a row of the picture table, `common.bdat`
`A8F92B3C`) and that row's `index`, and shows cell `index` - 1. The code generator (`recomp/regions.py`) hooks its
four reads (main+0x549f08, 0x591764, 0x591f40, 0x5934c8, and the index read after each): for a mod collectible whose
picture the grown sheet holds, the `UI2` read hands back a marker and the index read answers the row itself, so the
window shows the same cell as the grid. Every other item gets the table's answer.

## Cost

- The first time the game opens the sheet in a run, while a mod has pictures: one pass over the enabled mods' named
  collectibles, their files read, the sheet copied and grown, and the grown copy written to the profile, on the thread
  that opens it (about 23 ms for three pictures), at a load screen, not during play.
- Each file the game opens from its RomFS, and each lookup of a file no mod has: a lower-case copy of the path (up to
  63 characters) and two string compares.
- The banners' sheet, while mod regions exist: the same at the Collectopedia's first open of a run (a few
  milliseconds, on the thread that opens it).
- Each item info window picture: one compare for a game item; a bit test for an item row past 300; for a mod
  collectible with a picture, one lookup of the collectible table.
- With no mod pictures and no mod region nothing is built, served or written.

## Limits

- A picture must be BC7 at the cell's size (80x80 for the game's sheet) and at most 64 KB, a banner BC7 at 624x136
  and at most 256 KB; another one is left out. The first eight of each kind of trouble are named in the log, and a
  line counts them all.
- Of an 80x80 picture's mips the first three (80, 40 and 20 pixels) are used: from 10x10 pixels a cell no longer
  covers whole 4x4 blocks, so there the mods' cells stay empty and no picture spills into the cells beside it. A file
  with fewer of those three leaves the smaller sizes blank. Of a banner's the first two are used (624x136 and
  312x68), larger than the Collectopedia draws them.
- When the banner sheet can't be read, grown or written to the profile (the log says which), or when no `mod.json`
  names any mod region (older mods without one), a mod region's page shows the last continent's banner:
  the game draws its last cell for a picture past its five. A region left out of `mod.json` while others are named
  gets the plain banner.
- The sheet is made once a run, from the mods enabled when the game first opens it: a picture added, or a mod
  switched on or off, while the game runs shows after a restart (the game reads its tables at start-up too).
- At most 512 named collectibles are looked at (the log says how many more there are), and the sheet grows to 16384
  pixels tall at most (a picture whose cell lies past that is left out, with a line).
- The grown copy stays in `<profile>/collect-sheets/` when the mods are gone; it is only served while they are there.
- Only the 2.0.0 update's build gets the item info window hooks; on other builds that window shows the picture its
  `UI2` row names.

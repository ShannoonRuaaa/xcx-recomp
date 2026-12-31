# Facial hair head mod

`tools/beard_mod.py` builds a loose RomFS mod from your own game files. It rewrites the head models of the seven male creator faces so that every face carries the same list of mustache and beard styles: 4 mustaches and 8 beards. Without it, faces 0 to 2 have no (or only half) facial hair, and faces 3 to 6 have one shape of each.

The mod only adds the styles to the models. Something has to switch them: each style is a component of the head that the game draws only while the component is on, and the numbered ones start on. Builds of the 2.0.0 game control them and give the creator's Mustache and Beard rows one item per style ([character-creator-beards.md](character-creator-beards.md)) while the mod is on. The mod's `mod.json` asks for that by name (the feature `creator-facial-hair`) and requires it, so a build without the hooks leaves the whole mod out and the log says why ([character-creator-beards.md](character-creator-beards.md), "Turning it on").

The tool never switches the mod on. It writes the mod folder and stops; the mod stays inactive until you switch it on (see "Installing it").

The game also runs this tool itself, for the mod Facial Hair Styles that comes with it ([mod-builds.md](mod-builds.md)). You need this page only to build the mod by hand, with other options or styles.

The output holds parts of the game's models, so it stays on your machine. Don't commit it or share it.

## What you need

- The update's RomFS, extracted: the folder with `index.json` and `romfs.bin` that `tools/import_game.py` writes (see [building.md](building.md), step 3). Use the update's folder, not the base game's.
- Python 3.14 or newer. The game's archive is compressed with zstd, which Python 3.14 reads with `compression.zstd`. The tool says so and stops if your Python is older.
- numpy, in the same Python:

  ```
  python -m pip install numpy==2.5.4
  ```

  It's also in `tools/requirements-py314.txt`, so the `.venv-py314` environment from [building.md](building.md) has it.

## Building the mod

```
python tools/beard_mod.py --romfs build/extracted/<version>/romfs --out mods/beards
```

`--out` is the mod folder. Each head file pair comes to about 650 KB, so the seven take about 4.5 MB, and building all seven takes one to two minutes (measured on an i7-12700K, one thread), mostly in the placement of borrowed shapes. A CPU without AVX2 can place a few vertices differently (up to a few millimeters), because numpy's math library uses other code there. You'll see one line per head with the number of added draws, aliases, materials and textures.

To build only some heads, or fewer styles, while you're trying things:

```
python tools/beard_mod.py --romfs ... --out ... --heads fc111002,fc131003 --upper 2 --lower 4
```

`--upper` takes 0 to 4 and `--lower` 0 to 8. A value outside that range is limited to it, and the tool says so. They keep the first n styles of the list below, so style numbers never change. `--heads` takes some of `fc111002`, `fc121001`, `fc121002`, `fc121003`, `fc131001`, `fc131002`, `fc131003`. The list must include `fc111002`: the game finds the manifest beside `chr/fc/fc111002.wimdo` and sees no mod without that head. The manifest lists the heads of one run, so a run that writes only some heads is refused when `--out` already holds the model files of other heads; list all the heads of the mod in one run, delete those files, or use another folder.

To look at a finished mod:

```
python tools/beard_mod.py --check mods/beards
```

It reads the manifest, prints the counts, and reports a head file that is missing or a style that has no mesh. It needs no game files.

### Placement options

The defaults are the ones the styles were tuned with. `python tools/beard_mod.py --help` lists every option and the range of each number; a number outside its range, or NaN, is refused before any game file is read. These are the options that change how a borrowed style sits on a face:

| Option | Default | What it does |
|---|---|---|
| `--wrap` | 0.0012 | Lays a borrowed shape on the recipient's skin at the distance it had from the donor's skin plus this many meters (0 to 0.01). |
| `--smooth` | 1e-5 | Smoothing of the field that carries a shape to another face (0 to 1). 0 moves the vertices to their own places; borrowed beards can then come out stretched into streaks behind the jaw with cracks along their lower rim. |
| `--subdivide` | 2 | Cuts every borrowed triangle into 4 to the power n (0 to 3) so the shape follows the curve of the face. At 2 each head grows by about 600 KB. |
| `--beard-shrink` | 0.98 | Multiplies a beard's height above the chin (0.5 to 1.5). |
| `--end-trim` | 0.004 | Cuts this many meters off the rear end of every beard (0 to 0.05). |
| `--rear-rise` | 0.014 | Lifts the rear end of the strip beards (1, 2 and 6) up the jaw by up to this many meters (0 to 0.05). 0 turns it off. |
| `--wrap-clear`, `--smooth-fix`, `--beard-drop` | 0.0003, 0.006, 0 | The least distance a triangle keeps from the skin, the most a vertex moves along the skin's normal after the field, and an extra drop of every beard, all in meters. |
| `--no-stretch`, `--no-mouth` | off | Move a beard as a whole instead of stretching it from the chin, and skip the correction for the faces' different mouth heights. |

## Installing it

Put the folder in the `mods` folder beside `xcx.exe`, so that `mods/beards/romfs/chr/fc/` holds the head files, and switch it on in the game's Mod Catalog or add the folder's name as a line of `mods/romfs-enabled.txt`. Keep `mod.json` beside `romfs/`: it turns the rows on. The game reads that list twice a second, so the mod switches on and off while it runs. A model that is already loaded keeps what it has until the game loads it again. The game reads the manifest again when the list changes. Switched off, the game's own facial hair comes back and the picks are kept for the next time. See [installer.md](installer.md) for the mod manager and priorities.

## The style list

Item n of the Mustache or Beard grid is style n, on every face. A style is the donor head's own draw of that kind:

| Kind | Style | Donor |
|---|---|---|
| Mustache | 1 to 4 | the mustaches of faces 3 to 6 (`fc121003`, `fc131001`, `fc131002`, `fc131003`) |
| Beard | 1, 2 | the goatee of face 1 and the thin chin line of face 2 (`fc121001`, `fc121002`) |
| Beard | 3 to 6 | the beards of faces 3 to 6 |
| Beard | 7 | the NPC goatee (`fc181060`) |
| Beard | 8 | the NPC full beard (`fc181030`) |

On the donor's own head a style is exactly the game's own draw. On every other head it's the donor's shape, laid on that face, so it looks like the donor's beard but not always as clean as the original.

## mod.json

The tool writes `mod.json` beside `romfs/` each time it builds the mod, over any that is there:

```json
{ "version": "1", "features": ["creator-facial-hair"], "requires": ["creator-facial-hair"] }
```

The mod's id is its folder's name ([mod-state.md](mod-state.md)). Without the file the game shows no Mustache or Beard rows, and `--check` says so.

## The manifest

`facial-hair-styles.txt` sits next to `romfs/` in the mod folder. A game build reads it for the style counts and for the bones each style hangs on. It's plain text, one record per line. The version line comes first (blank lines and comments may stand before it); a file that doesn't start with it is not read:

```
xcx-facial-hair-styles 1
upper 4
lower 8
styles 6f9959d2fc1c5c69
mesh fc121001 U2 4096 16 3 40 <hex> <hex> 3-17,20,22-40
fit fc121001 U2 69 35 53 0 1612 83
# upper 1: fc121003
```

| Line | Meaning |
|---|---|
| `xcx-facial-hair-styles <version>` | The format version, currently 1. It must be the first line, and a reader refuses a version it doesn't know, including a file without it. |
| `upper <n>`, `lower <n>` | The number of mustache styles (0 to 4) and beard styles (0 to 8). A reader limits them to those ranges. |
| `styles <hash>` | Names the list of donor styles the mod was built with: 16 lowercase hex digits, the first 8 bytes of the SHA-256 of the donor head names joined with newlines (no newline after the last), the mustaches' names first and then the beards', both in the order of the creator's grids. The example's value is the tool's own list (`fc121003`, `fc131001`, `fc131002`, `fc131003`, then `fc121001`, `fc121002`, `fc121003`, `fc131001`, `fc131002`, `fc131003`, `fc181060`, `fc181030`); a mod without styles has the hash of the empty text, `e3b0c44298fc1c14`. Test vector: the names `fc121003`, `fc131001`, `fc121001` give `cdf26da00f3223d9`. The line is optional for a reader, and two mods with the same hash have the same donor at every style number. |
| `mesh <head> <U or D><n> <offset> <stride> <first> <last> <first vertex> <last vertex> <used vertices>` | One numbered style mesh of one head: the offset of its vertex buffer in the vertex stream, the vertex size in bytes (at most 48), the first and last used vertex number, the bytes of those two vertices in hex, and every used vertex number as ascending runs (`3-17,20`). `--check` compares these lines with the counts. |
| `fit <head> <U or D><n> <bones> <first> <last> <x> <y> <z>` | The bones one style of one head hangs on, for a player's own size, position and tilt ([character-creator-beards.md](character-creator-beards.md), "The player's own values"): how many skin bones the head model has, the first and last number of the copies its mustaches (U) or beards (D) use, and the point a size and a tilt go about, in millimetres of the head model: the middle of the style's width and height, at its front, so another size leaves the front near the skin. A mod built before this line has none: with a `mod.json` that names the feature its styles work, the game build says in its log that the mod needs building again, and `--check` says it too. |
| `# ...` | A comment: one line per style naming its donor head. |

Lines of any other kind are skipped, so a reader that knows only the counts keeps working when lines are added (a reader that knows only the counts skips the `styles` and `fit` lines, which is why the format version stays 1; the game build's reader takes it too, for the saved picks: [character-creator-beards.md](character-creator-beards.md), "The picks file"). `parse_manifest` in `tools/beard_manifest.py` reads the format with these limits, and `--check` uses it. Numbers are plain decimal digits of at most nine; a count may have a minus sign, which a reader limits to 0.

The tool changes the manifest in one step (it writes a temporary file in the folder and renames it over the old one), and a folder under construction always has one. Before the first head is written the manifest says `upper 0` and `lower 0` and lists no mesh, which the game reads as a mod without styles; the finished manifest replaces it after the last head. A run that stops half way leaves the heads it had written and that manifest without styles, never the manifest of an earlier run next to heads it doesn't describe.

## What changes in the head files

The head model is a pair of files, `chr/fc/<head>.wimdo` (the model) and `.wismt` (its vertex data and textures). The tool changes both, in these steps:

1. **Components.** A facial-hair draw is an ordinary mesh whose `flags1` has bit `0x100` and whose extended component names an entry of the model's extended component table. The game's own entries are `higeUA` to `higeUD` (mustaches, attached to `JU_head`) and `higeDA` to `higeDD` (beards, attached to `FC_jaw`). The tool adds `higeU<n>` and `higeD<n>` for each style. A head that has no native draw of a kind gets style 1 under the game's own name too, so the game's own switch still finds a component. NPC heads (`fc18xxxx`) keep their facial hair in a plain, always drawn mesh with a `hige` material and no component.
2. **Aliases and added draws.** On the donor's own head a style is an alias: the same draw once more, with the same material and a copy of its vertices. On any other head the donor's draw is added with new vertex and index buffers. Every mesh needs an index buffer of its own, and the model's index buffer count is raised to match. The donor's weights come along, with each bone found by name on the recipient.
   **Bone copies.** The styles do not hang on the head's own bones but on copies: the tool adds one skin bone for each of the 19 bones the mustaches hang on, then one for each of the 15 of the beards. A head of 35 bones then has 69 (`fc121002`: 34 and 68); the game's own models go up to 235. A copy has its bone's name, so the game gives it the same pose and the styles follow the face as before, and it is listed in the model's one bone group, so the game builds a matrix for it. A game build can then move a style without the face, and a mustache without the beard. The head's own draws stay on the head's own bones.
3. **Material.** The recipient gets one new material per donor material: a copy of its eyebrow material (`mayu*`, whose shader takes the hair color; face 6 has none and copies its beard material), with the donor's textures. The donor's small texture is appended to the recipient's low-resolution region and the three tables that list textures grow. The draw keeps the donor's texture coordinates and the donor's own color.
4. **Laying a shape on another face.** The faces differ, so each vertex goes through a smooth field (a thin-plate spline through the original places) to the same distance from the skin that it had on the donor, plus `--wrap`. It is then moved at most 6 mm along the skin's normal (`--smooth-fix`) to that exact distance, and triangles are cut first (`--subdivide`) so the shape follows the skin. Vertices whose triangle dips under the skin are lifted (`--wrap-clear`). Where a beard is moved in height, its vertices also move in depth with the front of the face; on nine borrowed beards of faces 2, 4 and 5 the rules that use that depth are left out under the chin, where they pushed vertices back to the neck as a dark flap.
5. **Height.** A mustache moves by the difference of the two faces' mouth heights. A beard hangs from the lower lip and ends on the chin, so it is stretched between the recipient's chin tip and lower lip, then scaled by `--beard-shrink`. The rear 4 mm of every beard is cut.
6. **Strip beards.** The rear end of beards 1, 2 and 6 would stand straight out behind the jaw, so it's lifted up the jaw by up to `--rear-rise` along a smooth ramp and put back on the skin.
7. **Goatee and full beard.** The NPC goatee loses the triangles on skin that faces straight down, and every piece but the largest. The NPC full beard's own texture is only the thin edge of a beard, with its body painted into that NPC's face texture, so its shape wears the beard material of face 5 and takes the texture coordinates of the nearest point of face 5's beard mesh, so the strands run along the jaw.
8. **Streaming block.** The model's streaming block is longer in the `.wimdo` than its copy in the `.wismt` header, so it stays where it is and only the tables that grow move to the end of the file. Both copies are patched.

The model container is the Xenoblade X Definitive Edition ("legacy", version 10040) MXMD layout, as written down in the MIT-licensed xc3_lib project (`xc3_lib/src/mxmd/legacy.rs` and `msrd.rs`). Only the layout is used, no code.

## How the tool reads the game's files

Almost all game data is in `sts.arh` and `sts.ard` inside the RomFS image. `romfs.bin` holds them as plain files, and `index.json` says where.

- `sts.arh` starts with the tag `arh2` and a 32-bit member count. From offset 16 come 16-byte records, one per member, in file order: the `xxh64` of the member's path (seed 0, with the leading slash), the member's size in `sts.ard`, and its unpacked size.
- A member starts in `sts.ard` where the previous one ended, rounded up to 16 bytes. The first starts at 0.
- An unpacked size of 0 means the member is stored as it is. Otherwise it starts with a `0x30` byte `xbc1` header and the zstd data follows.
- Names aren't stored, so the tool hashes `/chr/fc/<head>.wimdo` and `.wismt` to find them.

## When it stops

| Message | What to do |
|---|---|
| needs Python 3.14 or newer | Run it with a newer Python, for example the `.venv-py314` environment. |
| needs numpy | Install it as shown above. |
| is not an extracted RomFS folder | `--romfs` must hold `index.json` and `romfs.bin`. |
| is not in the game archive | The folder isn't the update's RomFS. Point `--romfs` at the update's. |
| ends inside `<member>` | `romfs.bin` is shorter than `sts.arh` says, so the extraction is cut short. Extract again. |
| `<head>.wismt` holds no xbc1 vertex block, or is not a version 10040 model | The file isn't a head model of the update. Use the update's RomFS. |
| `--heads takes some of` | A head name isn't one of the seven listed above. |
| `--heads must include fc111002` | The list lacks `fc111002`, the head the game looks for the manifest beside. |
| `already holds <heads>, which this run would not write` | `--out` has model files of heads that `--heads` leaves out. Name all the heads, delete those files or use another `--out`. |

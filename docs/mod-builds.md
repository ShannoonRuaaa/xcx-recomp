# Files the game makes for a mod

Some mods need files that hold parts of the game's own, such as a head model with more beards on it. Such files can't be shared, so the mod
doesn't bring them: it names a builder, and the game makes the files on the player's PC, from the player's own game files.

```json
{"id": "creator.facial-hair", "build": "facial-hair", "features": ["creator-facial-hair"], "requires": ["creator-facial-hair", "mod-builds"]}
```

- `"build"` names one of the builders below. They are part of the game and reviewed like the rest of its code. A mod can't bring one or give it
  arguments. A name the game doesn't know leaves the whole mod out: "needs a newer version of XCX Recomp".
- `"requires": ["mod-builds"]` keeps the mod off in a build that would skip the key.

| Builder | Makes | Time |
|---|---|---|
| `facial-hair` | the seven male heads with every mustache and beard style, and the list of the styles: `tools/beard_mod.py` ([facial-hair-mod.md](facial-hair-mod.md)), by WarpedEdge | about a minute, 7 parts |

## What the player sees

1. **Turned on:** the mod's page in the Mod Catalog says that the game is making the files, and how many parts are done. A question before that, for the mod
   alone, a collection or a profile, says that it waits for the next start, as long as
   the files aren't there. The game runs on. The mod is left out
   until the files are whole, as a mod with a `.wasm` is ([wasm-mods.md](wasm-mods.md#on-the-players-pc)).
2. **Done:** the page says that the mod is ready and is used from the next start. The safe start doesn't count this run as a good one for the mod: it hasn't
   run yet. (A run in which the files could not be made does count.)
3. **Failed:** the game leaves the mod out and its page says why, with a **Try again** button. A builder that ended with an error isn't started again by itself, at the
   next start either: the same files would most likely fail the same way. One that was ended with the game or by the system is tried again. What the player can put right, such as a full disk or XCX Setup's files that are
   gone, is tried again at each start.
4. **Turned off:** a builder at work stops, and what it had made so far goes. Files that are done are kept, so turning the mod on again takes no wait.
5. **Removed:** the files are deleted, unless another installed mod names the same builder. A mod that comes with the game can be turned off but not
   removed, so its files stay (about 5 MB for `facial-hair`); `mods-built/` can be deleted by hand while the game is closed.

![The mod's page while the game makes the files of Facial Hair Styles, 1 of 7 done.](images/mod-builds-making.webp)

## How it runs

The game carries the builder's scripts (`runtime/mod_make.c`) and takes only Python and numpy from XCX Setup, not the user's own Python packages, from the place Setup wrote into
`xcx-install.json` ([installer.md](installer.md)). On Linux, the Python in an `.AppImage` is unpacked first, without mounting anything, and removed afterwards.

One worker of low priority (`runtime/wasm_make.c`) makes `.wasm` mods ready and runs builders, one mod after another. A builder has 15 minutes and 1 GB of
memory. It has no window and nothing of the game's environment or open files (`runtime/platform/tool_run.c`), and works in a folder that is removed afterwards,
at the next start if the game was killed. The game's log has the time it took, or the end of what the builder printed.

## What it leaves

`mods-built/<builder>-<key>-<whose>/` beside the game:

| File | What it is |
|---|---|
| `romfs/` | the files, served like those in a mod's own `romfs/` and in the mod's place in the order. A file in the mod's folder wins over a made one. |
| the builder's own, such as `facial-hair-styles.txt` | read by the feature that uses the files |
| `made.json` | the builder, the key, and one SHA-256 of all files, signed with this PC's key as a library's note is |

- **The key** is a hash of the builder's scripts, the number of its format, and the size of the game's `romfs.bin`, which tells the versions of the game apart. When it changes, the files are made
  again. The mod goes on with the old ones in that run, and they are deleted, with the notes of old failures, once the new ones are in use. A changed format number says that the game can't use the old ones.
- **`<whose>`** is of this PC's key, so two users of one game folder each have their own.
- The game reads all files at each start and compares them with `made.json`. One that is missing or was changed, or a folder from another PC, isn't used: the files are made again.
- `<folder>.failed` holds the reason of the last failure until the player tries again.

## Adding a builder

A row in `builders[]` in `runtime/mod_make.c`: the scripts, how to see that a part is done, every file that is kept, and the time and memory it may take. The
first script is run with `--romfs <the game's romfs folder> --out <folder>`, needs nothing but Python and numpy, and ends with 0 only when all files are
there. Add its name to `"build"` in `tools/data/mod-check/mod-rules.json` and run `python tools/gen_mod_rules.py`. `tests/mod_make_test.py` has the rest.

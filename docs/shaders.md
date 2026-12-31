# Shaders prepared ahead of play

The game's shaders are Maxwell programs. Each one is translated to SPIR-V by the translator (`xcx_xlate.exe`, a
process of its own) and built into a Vulkan pipeline the first time a draw meets it. Until then the draw waits, so an
object whose shader is new appears a moment late. Preparing the shaders ahead of play translates them all before the
game needs them.

## The seed

`tools/prepare_shaders.py` writes the seed beside `xcx.exe` (XCX Setup runs it in its Prepare step, by the player's
choice: [installer.md](installer.md)): `seed-programs.bin` (each shader's control block and
code) and `seed-answers.bin` (what the translator asks about each one). It takes the shaders from the census,
`tools/shader_census.py`, which reads the game's data archive (`sts.arh` index, `sts.ard` data) and the add-on
content (`aoc/<index>/`, an archive pair or loose files):

- Archive entries are plain, or one or more xbc1 blocks back to back (map files); model streams nest more blocks.
- Shader containers are HCPS: a program table whose records point at a control block and the code. Compact records
  are skipped: every file that holds one also holds the full container, and play never uses them.
- On 2.0.0: 17,798 containers, 12,813 unique programs, about 15 s.

The seed holds each program's default variant, and with `--mvprev` and `--attr LOC=TYPE` the vertex variants play
meets besides the default (`--mvprev --attr 1=uint`: 25,704 records, 25,346 distinct variants). A block that does not
expand, or nests past the limit, is counted in the census line, so a game update that hides shaders shows there. Two
small programs embedded in the game's executable are not in the archive: they are translated on first use.

`xcx.exe --prepare-shaders` translates the seed and builds each variant into the GPU driver's cache, printing its
progress once a second (`prepare-shaders: progress <done> of <total>` while it translates, then
`prepare-shaders: warm <done> of <total>` while it fills the driver's cache), and writes `shader-prepared.bin` (what
was prepared) and `shader-prepared.id` (the translator identity and graphics card it was prepared for). Without
graphics pipeline libraries (`gpl = 0`, or a driver where they are off) it translates everything but builds only the
compute shaders, and says so; so does `--warm-shaders`, which rebuilds the driver's cache from that list, printing the
same warm lines, and refuses a list made for another card or translator (exit 2). A seed that differs from the one
already there removes `shader-prepared.bin` and `.id`, so with `--no-run` the game prepares the new seed at its next
start; writing the same seed again keeps them.

The shader cache is the folder `shader_cache` names in `xcx.ini` (or `XCX_SHADER_CACHE`; a relative path is taken
from the folder of `xcx.exe`), else `shader-cache` beside `xcx.exe`.

## The shader cache's files

| File | What it holds |
|---|---|
| `<key>.spv`, `<key>.res.json` | one translated variant: its SPIR-V and the translator's description of it |
| `shader-outputs.pack` | automatic snapshot of translated pairs for a single read on first use |
| `shader-masks.bin` | which texture slots, vertex inputs and outputs each shader uses (48-byte records) |
| `in/shader-inputs.bin`, `in/shader-inputs.idx` | what each variant was translated from, so it can be prepared again without the game's files; the index points into the data |
| `shader-cache.id` | a hash of the translator identity and cache key version the folder's shaders were made under |
| `shader-cache.sweep` | while it exists: the files of a previous identity still to delete |

The masks and the inputs are record files rather than a file per shader: Windows creates, renames and deletes files
about one at a time, so a few files per shader held a full preparation near 40 s whether it had 8 CPUs or 16.
Each record carries a check, so a record cut short by a crash or power loss is skipped and stored again when next
met. Appends take a lock on the file and go at its end as it is then, after reading what other processes
appended since, so two games on one folder, or `xcx.exe --prepare-shaders` run by hand while the game runs, lose no
records and rarely store one twice (a duplicate is harmless). A lock held for more than two seconds (a stopped
process) makes the others skip storing for a few seconds rather than wait; on a file system without locks, records
are appended without one. A record file written by another build's format is left as it is. The translator hands
each translation back over its pipe; the runtime writes the two files of a variant itself. Older caches' `in/*.in`
files are still read when a record is missing.

When `shader-cache.id` names another identity (a new translator, or a graphics card whose answers differ), or is
missing, the next start lists the folder's old variant files into `shader-cache.sweep`, deletes the masks and the
prepared list, writes the new identity, and deletes the listed files on a thread below the game's priority;
`--prepare-shaders` and `--warm-shaders` wait for it before they exit, and a start that finds the list left over
finishes it. Those files could never be read again, as every cache key includes the identity. The stored inputs stay,
so the seed is prepared again from them. A start without a translator, or whose identity is the hash of the
translator's exe (a build without `xcx_xlate.id`), deletes nothing.

## Packing translated shaders

Opening many small files can stall a first camera turn. The game reads a translated shader and its resource
list together from `shader-outputs.pack` when available. As in TotK Recomp (`runtime/gfx_shader.c`, `disk_load`),
a miss falls back to the loose files. XCX already packs the inputs and masks separately.

Command-line shader preparation builds the pack after successful translation. With in-game preparation
enabled, one idle-priority thread checks the cache 30 seconds after preparation finishes or the game finds
an already prepared cache. It builds a missing pack in small batches. An existing pack is replaced only
after at least 256 new complete pairs have accumulated across launches. The game checks once per launch.
Pairs added later remain available as loose files and count towards the next check.

Quitting never waits for packing. An interrupted write leaves the previous pack usable. The next check
removes the abandoned temporary file. The game keeps the loose files for recovery and reads them on a
miss or a failed checksum. The pack costs roughly another copy of the translated files on disk and 80 bytes
per pair for the index in memory. A refresh needs room for both packs until publication. Clearing the
shader cache removes both the pack and its temporary files.

## In the background while the game runs

At start, after the prewarm, when the seed is there (the setup's choice "Prepare while I play", or a preparation
that failed) and `shader-prepared.bin` is not current, the game prepares the seed on a few threads of its own while
it runs, and shows "Preparing shaders: N%" in the top left corner. Not current means: never prepared, the `.id` names another translator identity (another translator, or a graphics card
whose answers differ), or the cache's translations are gone (of up to 64 records sampled across the list, first and
last included, half or more without their stored inputs in the cache's `in/` folder).

![The game with the Preparing shaders percentage in the top left corner.](images/shaders-corner.webp)
*Preparing shaders while playing*

- The pass may run one translator process per thread on top of the ones play uses, so the game's own translations never
  wait behind it. On Linux those processes are the pass's own, at nice 4; on Windows, where they would run at the same
  priority anyway, play and the pass share all of them, so none is restarted to change hands. On Windows the threads run
  below the game's priority, and at normal priority while a translation is in flight (a draw may wait for it); on Linux
  the threads stay at normal priority unless the process may renice.
- The pass keeps its translations on disk only: they are not recorded as met in play and not held in memory.
- A pass stopped halfway (the game closed) finds what it already did on disk at the next start.
- Variants that fail to translate are left out of the list and translated in play when met. A pass with nothing
  prepared writes no list, and one with no working translator stops after 64 failures; both say so in `xcx.log`.
- Nothing starts without a seed, with `shader_prepare = 0`, or in `--shot` runs.

| Setting (`xcx.ini`, `[performance]`) | Default | Values |
|---|---|---|
| `shader_prepare` | 1 | 0 or 1, at the next start |
| `shader_prepare_threads` | an eighth of the CPU threads, 1 to 4 | 1 to 16, at the next start |

The F1 menu's Advanced tab, under Shaders and pipelines, has both settings and two buttons:

- **Prepare shaders now** starts the pass at once, also with `shader_prepare = 0`, and shows its progress; otherwise
  it says "Already prepared", "No shader list" or "Not available now" (the reason is in `xcx.log`).
- **Clear shader cache** asks first, then marks the caches (`shader-cache.clear` beside `xcx.exe`; a second press
  takes the mark back). At the next start, before anything reads them, or at the next `xcx.exe --prepare-shaders` or
  `--warm-shaders` (which then finds no list: exit 1), the shader cache, the pipeline cache
  and keys, the record of what play met and the prepared list are deleted. The seed stays, so with
  `shader_prepare = 1` the shaders are then prepared again. In the shader cache folder only the file kinds the cache
  writes are deleted, so other files there stay; a cache folder that is the game's own folder is left alone.

![The Advanced tab's Prepare shaders now button while the pass runs.](images/shaders-menu.webp)
*Prepare shaders now, running*

## Cost

`xcx.exe --prepare-shaders` with the full seed, from an empty cache: PC A (16 threads) 13 / 10.5 / 10 s on 4 / 8 /
16 CPUs; Steam Deck 17 s on 4 CPUs, 10 s on all 8. While the background pass ran on PC B (4 threads), the first
minute had a few more frames over 50 ms than a start without it, and none after; peak memory was within the noise
between starts.
Prepared, a fresh install translated 4 shaders during 133 s of play in the city instead of about 2,000, and 141 draws
waited instead of about 200,000.

## Limits

- The census reads the shader containers of the game's archive format; a game version that changes it needs the
  census updated (the counts in its line show it).
- The two programs in the executable, and vertex variants with other integer inputs than the seed's, are translated in
  play when met (5,529 of 5,533 recorded pairs were covered on PC B).
- The prepared shaders live in the translator's cache, so a new translator identity prepares them again and deletes
  the previous identity's files; going back to an older translator translates everything again.
- Builds with different translators, or two graphics cards, that share one cache folder (`XCX_SHADER_CACHE`) delete
  each other's shaders at every switch; give each its own folder.

# Steam Deck

## Recommended setup

1. **Install the Linux build**, not the Windows build through Proton. In Desktop Mode, download
   `XCX-Setup-<version>-linux.AppImage` from the [releases page](https://github.com/jmars125/xcx-recomp/releases),
   make it executable (its Properties > Permissions, or `chmod +x`), start it and pick your game files and an install
   folder ([installer.md](installer.md), "Linux release"). To play in Game Mode, add `xcx` from the install folder to
   Steam as a non-Steam game.

   **Desktop Mode controls.** Start the game from Steam there too (the non-Steam game, not `xcx` from the file
   manager). Started outside Steam, the game gets the Deck's buttons as keyboard and mouse from Steam's Desktop Layout,
   which sends Esc for B: B then opens the F1 menu instead of going back in the game's own screens. The first time in
   each such run, the game shows a tip saying so, in a card at the bottom left of the screen, until the menu closes
   (an overlay: the game has no screen for a message of ours, and that same B opened the menu). Under Steam, pick a
   gamepad layout in the game's controller settings (Gamepad, or Gamepad with Mouse Trackpad) if Steam offers a
   desktop one.
2. **Leave the rest to the Deck's device profile.** The game recognizes the Deck (LCD and OLED) and uses its profile
   for every setting `xcx.ini` does not set: fullscreen, game resolution 1280x720 letterboxed in the 1280x800 screen,
   the game's own 3D scale, vsync, a 40 fps limit, and two settings on the *Advanced* tab that the Deck needs for that
   limit: *GPU frame prep on its own thread* (`replay_async`) and *Recorder thread* (`vk_recorder`), measured below.
   To set them yourself (with `device_profile = desktop`, for example), use the menu or `xcx.ini` beside `xcx`:

   ```ini
   [performance]
   replay_async = 1
   vk_recorder = 1
   ```

3. **Turning one off.** Both apply after a restart (save first, then hold L1 + R1 + L2 + R2 (L + R + ZL + ZR) for a
   second and answer Yes: it closes without saving). *Recorder thread* has *Off*, *On* and *Automatic*, which is the
   Deck profile's value (on). *GPU frame prep on its own thread* is a switch: either position is written to `xcx.ini`,
   and removing its `replay_async` line, or *Reset all settings to defaults* (it resets every setting), returns it to
   the profile's value.
4. **Graphics rows, if you want more detail.** These values together still hold the 40 fps limit with step 2's
   settings on (measured below). All of them are on the *Graphics* tab and change while the game runs; all but
   Anisotropic filtering need game update 2.0.0 (the menu greys those out on other versions).

   | Row | Key | On the Deck | Why |
   |---|---|---|---|
   | Grass distance | `grass_distance` | 2x | 1.5x and 2x cost nothing measurable in the open field; 3x costs about 1.4 fps at 60 |
   | Object detail range | `object_lod_range` | +100 m, *Adjust range to frame rate* on *Auto* | +300 m ran New Los Angeles at 39.4 fps, just over the frame budget but under the point where Auto shortens the range |
   | Crowd distance | `crowd_distance` | Original | 1.5x already takes New Los Angeles from 47 to 40 fps at 60, so below the limit at 40 |
   | Ambient occlusion | `ao` | Medium | under 1 fps and 1 ms of GPU time; Strong adds 4.4 ms and 1.3 W |
   | Anisotropic filtering | `aniso` | 16x | 0.7 ms of GPU time, no frames |
   | Bloom | `bloom` | your taste | no measurable cost (Off, Strong and Intense measured) |
   | Depth of field | `bokeh` | your taste | about 1 ms of GPU time and under 1 fps, any mode |
   | Camera rain droplets | `rain_droplets` | On (the default) | not measured on the Deck (the runs are in clear weather); Off only leaves draws out |
   | Water reflections | `water_reflections` | your taste | measured on its own: holds the 40 fps limit at sea, at a lake and at a river; at that limit 0.4 to 0.9 ms of GPU time at the lake and the river, and *All water* about 1.5 ms at sea |

   ```ini
   [graphics]
   grass_distance = 2
   object_lod_range = 100
   ao = medium
   aniso = 16
   ```

With frame prep on its own thread the Deck holds its 40 fps limit in the open field and in New Los Angeles; the
recorder thread adds headroom above it. With neither the Deck runs at about 37 and 33 fps, unevenly against the
limit. By its design frame prep adds up to one frame of input latency (25 ms at 40 fps; not measured), and in the
measurements below it draws 0.5 to 1.1 W more APU power at the same limit.

To use less power, `fps_limit = 30` (*Frame rate limit* on the *Display* tab) holds 30 fps in both places with
frame prep off, at 10.3 to 10.4 W of APU power in the same measurements. That points to a longer battery, but battery
drain itself is not measured yet.

The row under *GPU frame prep on its own thread*, *Snapshot GPU data at submit* (`mirror_cow`), is greyed out: it does nothing on the
Deck: it snapshots the device-local mirrors a discrete GPU gets of the game's memory pools, and the Deck's integrated
GPU gets none.

## Mods on the Deck

- **In Game Mode**, press View and Menu together to open the F1 menu, then **Mods** > **Open the Mod Catalog**. Mods from the
  library install and turn on right there.
- **For a mod from another site**, switch to Desktop Mode to download it, then go back to Game Mode: the catalog finds the
  file in your Downloads folder.
- **To copy a mod in by hand, or your saves out**, use Desktop Mode. F1 > **Mods** shows where the folder is.

[Installing a mod](installing-a-mod.md) has every step.

## What we measured

On 2026-11-27 and 2026-11-28 on a Steam Deck OLED (SteamOS 3.9.5, build 20261023.100; Mesa 26.2 RADV) with commit
2fafc91 built as the release builds it, no mods and no `xcx.ini`: every setting is the device profile's except the
ones named, and `vk_recorder` off except in its own section. The game ran in gamescope's headless backend at
1280x800, with the screen off. The LCD model has [its own section](#the-lcd-model), and was measured for water
reflections at the end of [Graphics rows](#graphics-rows).

Two places in clear daylight: an open field in Primordia and New Los Angeles' commercial district. Each value is the
mean of three boots, over 1800 frames from about 40 s after the save loaded (45 s at 40 fps), after a warm-up boot for
the shader caches. p99 is the 99th percentile frame time, and power is the APU's package power (amdgpu's hwmon
`power1_average`, read outside the game).

### The LCD model

On 2026-12-27 on a Steam Deck LCD (SteamOS 3.9.5, build 20261023.100; Mesa 26.2 RADV) with the released 0.2.1, a clean
install with its shaders prepared, no mods and every setting the device profile's (which turns `replay_async` and
`vk_recorder` on), in gamescope's headless backend at 1280x800 as above, in clear daylight. Three boots in each place
after a warm-up boot, 45 s each from about a minute after the save loaded:

| Place | Frame rate, `fps_limit` 40 | Longest frame | GPU time |
|---|---|---|---|
| Field | 40.0 fps in all three | 28 ms | 11.3 ms |
| New Los Angeles, commercial district | 40.0 fps in all three | 29 ms | 11.6 ms |
| New Los Angeles, Administrative District | 40.0 fps in all three | 42 ms in one boot, 28 ms in the others | 13.3 ms |

So the LCD model holds the limit as the OLED does. Its headroom above 40 is not measured in these places.

### `replay_async`

`replay_async` moves the preparation of each frame for the GPU off the game's thread onto its own, at most one frame
behind. It is off by default except in the Steam Deck's profile.

| Place, `fps_limit` | Off | On |
|---|---|---|
| Field, 40 (the profile) | 37.6 fps, p99 34 ms, 11.1 W | 40.0 fps, p99 32 ms, 11.6 W |
| New Los Angeles, 40 | 33.3 fps, p99 38 ms, 10.8 W | 39.9 fps, p99 32 ms, 11.9 W |
| Field, 60 | 37.3 fps, p99 34 ms, 11.0 W | 51.7 fps, p99 26 ms, 13.0 W |
| New Los Angeles, 60 | 33.2 fps, p99 38 ms, 10.9 W | 45.2 fps, p99 29 ms, 12.5 W |

On was faster in all 12 pairs of boots. With the limit at 60 the table shows how much headroom it adds: 39% in the open
and 36% in the city. At 40 the limit caps the gain at 6% and 20%. With the cut in the replay thread's CPU time per draw
that came after 2fafc91, the same pairs with the setting on run 1.8% faster at 60 in the open and 3.3% in the city, and
unchanged at 40; the off column is not measured again since.

A long session with the setting on, at the profile's 40 fps limit: 25 minutes in each place with the party walking out
and back and the camera panning the whole time, which took it into a fight, through dusk into night and onto the city's
raised walkways. The frame rate stayed between 39.7 and 40.0 from the first minute to the last, p99 at 31 to 33 ms, and
APU power settled at about 10 W after the first minutes. In 50 minutes one frame took longer than 100 ms (206 ms, early
in the field while new ground streamed in), the log shows no device fault, crash or hang, and the frames captured
along the way show no stretched or missing geometry.

### `vk_recorder`

With `replay_async` on, the replay thread is what limits the Deck: in New Los Angeles at 60 it was busy about 96% of
the time. `vk_recorder` hands the Vulkan calls it makes to a thread of their own. It stays off by default on other AMD
GPUs, where another port saw device losses with it.

On 2026-12-04, a development build (master with open work merged) built as the release builds it, `replay_async = 1`,
`fps_limit` 60, the setting switched on and off every 8 s inside each boot, about 48 s each way in each boot (two boots in New Los Angeles, one in the field):

| Place, `fps_limit` 60 | Off | On |
|---|---|---|
| New Los Angeles | 46.2 fps, p99 26 to 28 ms, 12.8 W | 57.7 fps, p99 21 to 23 ms, 14.2 W |
| Field | 54.7 fps, p99 23 ms, 13.3 W | 59.9 fps (the limit), p99 18 ms, 13.8 W |

At the profile's 40 fps limit, 25 minutes in each place with the party walking and the camera panning held 40.0 fps
throughout (p99 32 ms). Six fights, and about 100 menu openings over three boots in two places (the main menu's
screens, Inventory, the Save screen, Ground Gear and the map), drew every screen whole. None of these runs logged a
device loss or Vulkan error.

### Graphics rows

**Together, on 2fafc91** (the build above, `replay_async = 1`, every other setting the profile's), three boots each in
New Los Angeles at +100 m and two everywhere else, alternating with the same build without the rows:

| Place, `fps_limit` | `replay_async` only | With step 4's rows |
|---|---|---|
| New Los Angeles, 40, object detail range +100 m | 40.0 fps, p99 32.3 ms, 12.0 W | 39.8 fps, p99 32.5 ms, 12.3 W |
| New Los Angeles, 40, +300 m | 40.0 fps, p99 32.1 ms, 12.0 W | 39.4 fps, p99 32.8 ms, 12.5 W |
| Field, 40, +300 m | 40.0 fps, p99 31.7 ms, 11.7 W | 39.9 fps, p99 32.3 ms, 12.3 W |
| New Los Angeles, 60, +300 m | 45.4 fps, p99 29.2 ms, 12.8 W | 44.5 fps, p99 30.9 ms, 12.8 W |
| Field, 60, +300 m | 51.7 fps, p99 25.1 ms, 13.1 W | 51.2 fps, p99 26.3 ms, 13.3 W |

At 60 the frames run over the budget, so *Auto* shortens the range to almost nothing (the same draws per frame as
without the rows) and the rows cost 0.5 to 0.9 fps. At 40 the whole range nearly fits, so Auto keeps it: New Los
Angeles drew about 3520 draws a frame at +300 m and 3300 at +100 m, against 3110 without. At +300 m the frame rate ran
about 1.6% under the limit, short of the 3% over the frame budget at which Auto shortens the range, so the city
stayed at 39.4 fps; at +100 m it ran 0.6% under (39.8 fps).

**One at a time**, to see what each costs: a later development build (master after v0.1.22 with open work merged; the
code of these rows is master's, except that grass distance also carried the grass fix of #200), `replay_async = 1`,
`fps_limit` 60 so a cost shows as frames, one boot per row that changes the value while the game runs (16 s per value,
the default measured first and last), *Adjust range to frame rate* on *Fixed*. Field, then New Los Angeles; GPU time
and power are against the default:

| Row | Values | Field fps | New Los Angeles fps | GPU time, power |
|---|---|---|---|---|
| (defaults) | | 54 | 47 | 11.7 ms, 12.7 W |
| Crowd distance | 1.5x / 2x / 3x / 4x | | 39.8 / 37.8 / 37.8 / 36.2 | +2 to +4 ms (more people drawn) |
| Object detail range | +100 / +300 / +1000 m | -0.6 / -1.4 / -2.8 | -1.8 / -4.4 / -3.4 | up to +2.7 ms |
| Grass distance | 1.5x / 2x / 3x | -0.2 / -0.2 / -1.4 | | up to +0.9 ms |
| Ambient occlusion | Light / Medium / Strong | -0.6 / -0.4 / -0.1 | -1.0 / -0.5 / -1.9 | +0.8 / +1.0 / +4.4 ms; Strong +1.3 W |
| Depth of field | Horizon / Vista / Portrait | -0.5 / -0.5 / -0.8 | | about +1 ms |
| Anisotropic filtering | 4x / 16x | -0.2 / -0.1 | | +0.5 / +0.7 ms |
| Bloom | Off / Strong / Intense | within 0.6 | | none |

**Water reflections** were measured at water instead, on 2026-12-23 on an OLED and an LCD Deck: the device profile's
settings (which now turn `replay_async` and `vk_recorder` on), clear weather at noon, a development build without the
profile-guided optimization, one boot per Deck and limit that switches the row while the game runs, three rounds of
10 s per value. With `fps_limit` 144, above what these views average, so that a cost shows as frames (OLED / LCD):

| View | Off | Lakes and rivers | All water |
|---|---|---|---|
| Open sea, camera nearly level | 125 / 116 fps | 121 / 114 fps | 114 / 108 fps |
| Open sea, camera pitched down | 136 / 128 fps | 135 / 126 fps | 119 / 114 fps |
| Biahno Lake | 89 / 84 fps | 87 / 81 fps | 87 / 82 fps |
| Biahno River | 81 / 77 fps | 80 / 75 fps | 79 / 77 fps |

At the lake and the river the rounds of one value differ by up to 5 fps, so the two steps can't be told apart there.

At the profile's 40 fps limit every view held 40.0 fps at every value on both Decks. There *All water* took about
1.5 ms more GPU time at sea, and either value 0.4 to 0.9 ms more at the lake and the river. APU power moved by less than
1 W.

### The device profile's settings, `replay_async` off

A separate run from the table above, so the same settings read 37.5 rather than 37.6 and 33.4 rather than 33.3.

| Setting | Field | New Los Angeles |
|---|---|---|
| `fps_limit` 30 | 30.0 fps, p99 41 ms, 10.3 W | 29.9 fps, p99 41 ms, 10.4 W |
| `fps_limit` 40 (the profile) | 37.5 fps, p99 34 ms, 11.1 W | 33.4 fps, p99 38 ms, 10.9 W |
| `fps_limit` 45 / 60 | 37.4 / 37.4 fps | 33.0 / 33.3 fps |
| `render_scale` 50 / 75 / 100, `fps_limit` 60 | 41.0 / 39.5 / 37.0 fps; 10.5 / 10.7 / 11.0 W | 34.4 / 34.2 / 33.2 fps; 10.3 / 10.6 / 10.8 W |
| `crowd_distance` 4, `fps_limit` 60 | | 26.8 fps, p99 47 ms |

### Graphics pipeline libraries

They are on by default on the Deck. `gpl = 0` in the `[performance]` section of `xcx.ini` (or *Graphics pipeline
library* on the Advanced tab; after a restart) makes the game build whole pipelines instead.

**A first visit.** Measured on 2026-12-02 with a later development build (master with open work merged):
`replay_async = 1`, `fps_limit` 40, the first 45 s in the world after loading a save, the caches reset before each boot.
"Prepared" means `--prepare-shaders` had run ([shaders.md](shaders.md)), with the libraries on or off as in the boot;
"nothing prepared" is an install without the shader seed, or before its preparation. The longest frame of those 45 s in
each boot:

| Place | Libraries off | On (the default) |
|---|---|---|
| Field, prepared | 1336, 1068, 1071 ms | 1892, 1286, 205 ms |
| New Los Angeles, prepared | 1108, 1108, 1095 ms | 297, 285, 291 ms |
| Field, nothing prepared | 614, 643 ms | 634, 619 ms |

It is one frame near the start of the visit. With the libraries off and the shaders prepared, 0.8 to 1.0 s of it goes
into building pipelines. With them on almost none does, and why the field's frame still varied from 0.2 to 1.9 s is not
known. The average was 37 to 39 fps in every boot, on and off alike; it is under the limit because these 45 s include
the arrival. Over the last 20 s of them every boot averaged 39.8 to 40.0 fps.

**Steady play** is 2 to 3% faster with them off where the limit is not reached; both run above the profile's 40.
Measured on 2026-12-01 with a development build of master (without the profile-guided optimization of the builds above),
`replay_async = 1`, `fps_limit` 60, two alternating boots of each after a warm-up:

| Place | Libraries off | On (the default) |
|---|---|---|
| Field | 53.2 fps, p99 26.3 ms, 13.25 W | 51.8 fps, p99 26.7 ms, 13.25 W |
| New Los Angeles | 47.0 fps, p99 29.5 ms, 12.90 W | 45.9 fps, p99 29.5 ms, 12.95 W |

With the libraries off, `--prepare-shaders` builds only the compute shaders into the driver's cache (3 of the 25,346
variants). If it ran that way, run `xcx --warm-shaders` once after turning them back on, with the same
`MESA_SHADER_CACHE_DIR` as the game if one is set.

### What this says about the Deck

- **The CPU's work per frame is the limit, not the GPU.** With `replay_async` off, no limit above 40 changes the frame
  rate. A lower `render_scale` gains a few frames in the open and about one in the city, and saves about 0.5 W.
- **Splitting that work over two threads is what helps.** With frame preparation on its own thread, the game's thread
  has time to spare at 40 fps in both places.
- **Crowds cost the most in the city.** `crowd_distance` 4 takes New Los Angeles from 33 to 27 fps with `replay_async`
  off. With it on, already 1.5 takes the city from 47 to 40 fps at a limit of 60, and 4 to 36: keep it at *Original*
  on the Deck.
- **The other graphics rows mostly cost GPU time, which the Deck has to spare.** Ambient occlusion Strong and depth of
  field show in GPU time and power, hardly in frames; object detail range and grass distance cost CPU time, so they
  show in frames, and object detail range most in the city.
- **30 fps holds in both places**, at about 10.4 W with `replay_async` off.
- **Proton does not reach the game.** The Windows build of the same commit, through Proton 10.0 and 11.0 in the Steam
  Linux Runtime, failed 8 boots out of 8 before the game world ([installer.md](installer.md), "Linux release"); the
  Linux build reached it every time.

## Reports that still help

1. The performance overlay (L3 + R3, both stick clicks) in full mode, with `replay_async` on: the frame rate, mean and
   longest frame time over a minute in other busy places (a big fight, Noctilum's forests, Oblivia), with the settings
   named.
2. A long session on battery in Game Mode: the frame rate and temperatures after half an hour, and the battery drain.
   The overlay's full panel shows the APU's power, temperature and graphics clock (from amdgpu's hwmon files).
3. LCD or OLED, the SteamOS version (Settings > System, or `/etc/os-release`), and the game update.
4. Anything that looks stretched or cut off: the game draws 16:9 only, so the profile keeps black bars above and
   below; `picture_fit = stretch` fills the screen instead.

`device_profile = desktop` in `xcx.ini` turns the profile off; `deck` turns it on elsewhere, to try the Deck's
settings on a PC.

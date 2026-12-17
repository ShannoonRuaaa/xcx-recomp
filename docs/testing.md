# Test hooks

The test hooks let a run drive the game with no controller and no person at the keyboard: a virtual gamepad, a test
plan that opens the menu, presses buttons and takes pictures, and a settings file of the test's own. They are for
checking a change in the real game, unattended, on your own machine (they need the game files and a GPU, so they do
not run in CI).

They are built into every build and cost nothing while no test key is set (see [Cost when off](#cost-when-off)).

## Turning them on

Every key in a `runtime/cfg_rows/test_*.inc` file is a test key. Setting any of them in the environment (or with
`--set`, which sets it there) to anything but empty or `0` turns the test hooks on for that run. Test keys are read
from the environment only, never from `xcx.ini`: the fake pad takes over the controls and the menu, so a line in a
player's `xcx.ini` must not be able to turn it on. The one value read through the settings is `XCX_TEST_GPU_NAME`,
once the hooks are on, so a plan's `set` line can change it. The log says when the hooks are on:

```
test hooks: on (XCX_FAKE_PAD XCX_MENU_TEST_CAL)
```

| Key | What it does |
|---|---|
| `XCX_INI=<file>` | Read and write that file instead of `xcx.ini` next to `xcx.exe`, so a test that changes settings leaves the player's file alone. Without it, a run with the test hooks on writes no settings file at all: whatever changes a setting (a plan line, a menu row, F11's window size), the change holds for that run only, and the log says so once. |
| `XCX_FAKE_PAD=1` | An SDL virtual gamepad stands in for a controller. Real controllers are ignored, and so are the keyboard and the mouse, by the game's controls and by the menu (F1, Esc, F10 and F2 do nothing), so a person at the machine does not steer the run. F11 still switches the window mode, typing still reaches the game's own text entry, and with `XCX_DUMP_HOTKEY` Ctrl+F12 still starts a capture. Its sticks rest until the plan moves them. |
| `XCX_FAKE_PAD=<file>` | The same, with stick positions from a file: lines `<frame> <lx> <ly> <rx> <ry>` (raw SDL axes, -32768..32767, y down), each from that presented frame on, in any order. |
| `XCX_MENU_TEST_CAL=<file>` | A test plan (below). |
| `XCX_MENU_TEST_CAL_AT=<frame>` | The presented frame the plan starts at (default 600). |
| `XCX_MENU_TEST_DIR=<folder>` | Where the plan's pictures go (default: the current folder). A diagnostics key, not a test key: it does not turn the hooks on by itself. |
| `XCX_MENU_GEOM=1` | Log each menu row's value column as drawn (`menu: row geom <key>: ...`); the plan's `click` needs it. |
| `XCX_TEST_GPU_NAME=<text>` | The first graphics card shows under this name, to see a long value in the menu. Read through the settings once the hooks are on, so a plan's `set` line can change it during the run. |
| `XCX_HIDE_UI=1` | Skip the game's UI draws (HUD, minimap, prompts) and the plan's box, for clean pictures. |
| `XCX_TIME_OF_DAY=HH:MM` | Set the game's clock (forward only: an earlier time is the next day's, as the game's own Change Time does). It is set once the clock can be used (the save loaded, the clock running and read as one: the same check as the Game tab's Day length), and only while the game's clock update runs (not on the title screen or during a load). `XCX_TIME_OF_DAY_AT=<s>` picks the moment on the run's clock, which starts at the first presented frame, the title screen included (default 2: as soon as the clock can be used), `XCX_TIME_OF_DAY_THEN=HH:MM@<s>,...` adds up to 8 jumps on the same clock (any order: the one due earliest is set first), `XCX_TIME_OF_DAY_LOG=<s>` logs the clock every that many seconds (from 0.5). Each set is logged once it holds (`tod: set 06:10 -> 18:30: clock reads 18:30`); one the game undoes is written again for up to 10 s, then logged `MISSED`. A save made afterwards keeps the new time: run on a copy of the profile. Game build 2.0.0 only; a clock the Game tab's Day length gives up on drops the sets still asked for (logged). |
| `XCX_WEATHER=<row>\|clear\|game` | Every weather roll the game makes applies that row (1..64) of the continent's weather table instead (`clear`: row 1, clear in Primordia; `game`: the game's own). Each row the table accepts is logged (`weather: applied row 1 (the game asked for row 4)`; the same row again within 5 s is counted). A roll the game's table checks skip (no table yet, or a row outside it, such as a pinned row the continent's table lacks) is never accepted: every 5 s the log says how many rolls were asked for and how many accepted, when fewer were accepted. One path in the game applies weather without the rolls (not traced): it is neither pinned nor logged. Game build 2.0.0 only (another build logs that it has no weather patch). |
| `XCX_CAM_LOG=<presents>`, `XCX_CAM_PROBE=1` | Log the camera (position, look, yaw, pitch, field of view) every that many presents (1 to 1000000); or capture it without the log. A plan with a `cam`, `warp`, `jump`, `turn`, `spot` or `spotsave` line turns the capture on itself. |
| `XCX_SPOT_DIR=<folder>` | Where test spots are kept (up to 511 characters; default `<profile>/test-spots`, so give a test that copies its profile a folder of its own): `spots.jsonl`, one line per spot, and a picture each. |
| `XCX_TEST_CREATOR_LAYOUT=1` | Serve the character creator's 8-row list layout although nothing wants it yet ([creator-layout.md](creator-layout.md)): the log says `creator layout: the 8-row list made <path>` the first time and `... uses <path> (checked)` when an earlier run's copy is the same, and every creator tab looks as without the key. |
| `XCX_START_JUMP=<id>` | The game's own fast travel to that jump (skip travel) id (1 to 65535), 8 s after the field is first ready (below), with no plan: for framing a view by hand. Like any test key, it turns the test hooks on by itself. |
| `XCX_DUMP_HOTKEY=1` | The frame dump (`XCX_DUMP`, `runtime/vk_dump.c`) captures on demand instead of at a fixed frame: Ctrl+F12 in the game window, or a plan's `framedump` line, captures a frame three presents later into `<XCX_DUMP_DIR>/capNN` (default `dump/cap01`, `dump/cap02`, ...), as often as asked, one capture at a time: a Ctrl+F12 while the last one is still being written is logged and ignored, a plan's `framedump` waits for it. The other `XCX_DUMP_*` keys apply to each capture; a capture of a whole frame can write a few GB of pictures, so `XCX_DUMP_ONLY` (one image size) keeps it small. A capture whose folder can't be written is logged and not made. The keys also reach the game: Left Ctrl is the left stick click in the default bindings, so use Right Ctrl, and F12 presses whatever is bound to it. See [What a draw is](#what-a-draw-is). |
| `XCX_MIRROR_COVERAGE=1` | Count distinct 64 KiB regions requested in live buffer mirrors. See [Mirror coverage](#mirror-coverage). |
| `XCX_DRAW_HIDE=<hash>[,<hash>...]` | Skip every draw whose vertex or fragment shader, or whose program's guest code, has one of these hashes (up to 64, hex), the ones the frame dump lists: see [What a draw is](#what-a-draw-is). Each shader or program found is logged (`draw hide: hiding the draws of ...`, up to 64 lines). |
| `XCX_DRAW_CALLERS=1\|2` | Tally the game's draw calls by the game code that made them, and log the table every 5 s (`draw callers: ...`). `1`: draws of more than one instance; `2`: every draw, indirect ones too. See [What a draw is](#what-a-draw-is). |
| `XCX_NAV_TRACE=1` | Log the Mods tab's focus around each pad or arrow press (see [Debug traces](#debug-traces)). |
| `XCX_ROMFS_TRACE=1`, `XCX_ROMFS_TRACE_STACK=<text>` | Write every distinct path the game looks up to `romfs-trace.txt` (see [Debug traces](#debug-traces)); with the second, the guest call chain for paths containing that text. |
| `XCX_DEV_GRANT=<file>`, `XCX_DEV_GRANT_LOADS=<n>` | Grants, most through the game's own functions, once the field is up after the first save load (or the n-th): a Skell, Skell flight, items, the event scripts' named settings, a ride in the Skell, fuel, gear, a story scene, a chapter title card ([Game state](#game-state)). |
| `XCX_SAVE_META=1` | Writes the game data object out with a JSON of its known fields (funds, Miranium, Division, the save's place and time, the zone and leader now): 10 s after the party leader is first in the field after a save loaded from the title (`XCX_SAVE_META_SETTLE=<s>`, 0 to 600), after each save the game writes, every `XCX_SAVE_META_EVERY=<s>` seconds (0 to 3600, default 0: none), and at a plan's `meta` line. Into `XCX_SAVE_META_DIR` (default `<profile>/save-meta`; `run_game.py` deletes its profile copy, so give the run a folder); `XCX_SAVE_META_BYTES=<n>` (4096 to 16777216, default 720896: the whole object) and `XCX_SAVE_META_FIELDS=<name:offset:type ...>` ([Game state](#game-state)). |
| `XCX_RENDER_LIST_WATCH=1` | The slot flip does not wait for the render job; the flips that meet a running job, and lists that close in another slot than they opened in, are logged ([architecture.md](architecture.md), "Threads and cores"). |
| `XCX_RENDER_LIST_DELAY_MS=<ms>` | Once the render thread has flipped, the first five closes of a command list on another thread wait this long (at most 1500). With `XCX_RENDER_LIST_WATCH=1` it brings out the start-up crash the flip's wait prevents. |
| `XCX_PERF_LOG=1` | One line a second in the log (`perflog: ...`): frame rate, average, 99th percentile and worst frame times (of the last second's frames, at most the newest 120: above 120 fps a little under a second), GPU, present and replay times, CPU and GPU load, video memory, and (`| set ...`) the settings that change what is measured; a change of those adds a `perflog: mark set ...` line at once. The overlay's full sampling (its sampling thread and GPU timings) runs while the log is on, whatever the overlay shows. |
| `XCX_PERF_STEP_SETTING=<key>`, `XCX_PERF_STEP_VALUES=<v1,v2,...>` | The perf stepper: once started (a plan's `perfstep start`, or `XCX_PERF_STEP_AUTOSTART=<s>`, 0 to 86400: that many seconds after the save loads; one run a process), sets one live setting to each of up to 32 values (each one the menu allows for it, up to 31 characters) in turn for `XCX_PERF_STEP_SECS` whole seconds (default 60, at least 5; a run of at most 4 hours), with the perf log on, then puts its own settings back (one changed during the run, by a plan's `set` or the menu, is left as it is, logged) and writes a report: a row per value, averages of its seconds and the median of their 99th percentiles (seconds within `XCX_PERF_STEP_SETTLE` whole seconds of the step, at most the step's length less 2, default 5 or that, and seconds with a frame over 250 ms left out; a hitch column counts the seconds with a frame over 20 ms), compared with the newest of the 8 newest earlier reports of the same setting run with the same values, seconds per value and settle time, to `perf-run-<time>-<setting>.txt` in `XCX_PERF_STEP_DIR` (up to 1000 characters; default `perf-runs` in the log folder); the table goes to the log too (`perfrun: ...`). A box at the top left shows the value in effect (hidden with `XCX_HIDE_UI` or the plan's `hideui`); it draws the overlay every frame of the run, so a run's numbers include that small cost (the same for every value). A setting that needs a restart, or one the environment sets, is refused, unless every value is the one in effect: such a run only measures and labels it. `object_lod_range` runs with `object_lod_mode` fixed (refused when the environment sets the mode to anything but `fixed`). A run the game's quit cuts short (a plan's end, `--seconds`) writes no report and puts nothing back; the settings file it ran on (`XCX_INI`; without it nothing is written) keeps the stepped value only if something saved the settings during the run. `XCX_PERF_STEP_QUIT=1` quits after the report (or at once when an autostarted run is refused), `XCX_PERF_STEP_SHOTS=1` saves the last frame of each value beside it (`perf-shot-<time>-<setting>-<i>-<value>.png`, characters other than letters, digits, `.`, `-` and `_` made `_`; the next value is set one frame later, so each picture shows its own value). |
| `XCX_SIM_JOINED=1` | Simulated online: in a squad as soon as the world loads, without Connect to Server; needs Online mode Simulated or Hybrid ([sim-online/README.md](sim-online/README.md)). |
| `XCX_SIM_LEAVE_AFTER=<s>` | Simulated online: leave the squad that many seconds after joining; needs Online mode Simulated or Hybrid. |
| `XCX_SIM_SEED=<hex>`, `XCX_SIM_DAYS=<days>`, `XCX_SIM_HOUR=<0-23>` | Simulated online: the squad pool's seed in place of the one `roster.txt` keeps (not saved), days added to the pool's age, and the local hour the squad's size follows ([sim-online/squad-and-pool.md](sim-online/squad-and-pool.md)). |
| `XCX_SQUAD_TASK=<row>[:<c1>,...,<c5>]`, `XCX_SQUAD_MINUTES=<m>`, `XCX_SQUAD_FAKE_KILLS=<slot>:<n>,...`, `XCX_SIM_RATE=<x>` | Simulated online: squad tasks with a forced mission row (and target counts), a forced time limit, the game's own slot counter called n times per slot from 20 s after the start (kills and pickups that never happened), and squad mates working x times faster ([sim-online/squad-tasks.md](sim-online/squad-tasks.md)). |
| `XCX_ONLINE_OWNERS=<option>:<owner>,...` | Simulated online: override single Online options' owners after the Online mode's routing, `game`, `sim` or `ext` (for example `friends:game,create:ext`; [sim-online/coop.md](sim-online/coop.md#the-routing-table)). |
| `XCX_CREDIT_SET=<KEY>:<value>=<names>` | A credit for one value of a setting, as an add-on gives it (`ONLINE_MODE:coop=m90403\|WarpedEdge`), so a test picture shows a value an add-on credits without the add-on ([runtime/cfg_rows/README.md](../runtime/cfg_rows/README.md), "Credits"). |

The menu's older test switches (`XCX_MENU_TEST`, `XCX_MENU_TEST_SET`, `XCX_BUG_REPORT_TEST`, `XCX_SWKBD_TEST`) and the
input script (`XCX_INPUT_SCRIPT`, [controls.md](controls.md#scripted-input)) work as before and do not turn the test
hooks on. With `XCX_FAKE_PAD`, an input script drives the virtual gamepad instead of being merged into the input the
game reads, from the next poll on: stick lines move its raw sticks, so they pass through the stick deadzone and
calibration like a controller's, and button lines press its buttons: the first physical button the gamepad layout and
the binds map to the named Switch button (as a plan's `button` line does). Like a controller's, those presses also
reach the F1 menu and its text entry when they are open. A button with nothing bound to it does nothing (logged once),
a press while the fake pad is unplugged reaches it only if still held when it is back, and the button prompts follow
it as they would a controller press. `tools/input/load_save_fast.txt` gets from the title into the first save as
fast as the title allows (a press `every` few ticks `until world`).

`XCX_HIDE_UI` (and a plan's `hideui on`) skips the draws into the presented window image, the game's interface (and the
[Target lines](target-lines.md), which go in with its first draw), except
the frame's first one when it brings the 3D scene in: the game's FXAA and scaling, or at `render_scale` 100 a
full-screen copy. Both are recognized by their programs (game version 2.0.0). On another version the hidden picture is
black, unless DLSS writes the window image (DLSS on, `render_scale` not 100, no supersampling).

## Test plans

A plan is a text file, one action per line. A `#` at the start of a line, or one with a blank on each side, starts a
comment; a `#` inside a name (`##reset`, `KEY#cell`) is part of it. It runs in one boot: from its start frame, each
line runs once the one before it is done. After the last line the test's `XCX_INI` is written (without `XCX_INI`, no
settings file is) and the game quits, unless the plan says `stay`. Each step shows in a box at the top left (title, step number, what it checks,
and the live values of the `show` keys), and the log says what each line did, so a test reads its result from the log
and its pictures. A plan needs no `step` line; without one nothing is shown.

```
title Stick calibration
show STICK_CENTER_L STICK_CENTER_R
step drift Calibrate with the left stick resting off center
pad 1200 -800 0 0
cal
probe after
shot result
```

| Line | Does |
|---|---|
| `step <name> <what>` | A new step: logged as `menu: test step <i>/<n> <name>: <what>`, shown in the box. Opens the menu on Controls unless the plan has `nomenu`. |
| `count <first> <total>`, `title <text>`, `show <KEY>...`, `boxscale <percent>`, `runpct <n>` | How the box numbers and titles the steps, which settings it lists (up to 8), its size (50 to 300 %), and how far a longer run is (0 to 100). |
| `nomenu`, `stay` | Steps leave the menu as it is; the game keeps running after the last line. |
| `set <KEY>=<value>` | Change a setting as the menu would (`XCX_` optional); `-` resets it. A key the environment sets keeps the environment's value. |
| `pad <lx> <ly> <rx> <ry>`, `wobble <axis> <amp>`, `unplug`, `plug` | The fake pad's sticks, an axis (0 to 3) that jitters every 3 frames, the pad unplugged and back (the plan goes on once the pad reads again). |
| `button <NAME>[+<NAME2>] [frames]` | Switch button(s) held on the fake pad for that many frames (default 6): A, B, X, Y, L, R, ZL, ZR, PLUS, MINUS, LEFT, UP, RIGHT, DOWN, LCLICK, RCLICK. |
| `padpress <label>[ @n]` | Press the menu button shown as `<label>` (the n-th from the top when several are) the way a player would: the fake pad's D-pad steers the cursor there, then A. It finds the buttons ImGui draws with that label, such as Continue and Quit game; the settings rows draw their own text, so `focus` reaches those. The cursor has to be able to get there with the D-pad: from the Controls tab's binding table it can't, so open another tab first. |
| `click <XCX_KEY> left\|right` | A mouse click on that row's arrow (needs `XCX_MENU_GEOM=1`). |
| `tab <name>\|off`, `focus <XCX_KEY>`, `close` | Open the menu on a tab (display, graphics, game, sound, controls, advanced, mods, credits, cheats; another name is logged and opens Controls), put the cursor on a row, close the menu. |
| `cal [nowait]`, `calwait`, `clear` | The Controls tab's Calibrate and Clear buttons; each calibration also saves `menu-cal-<step>-<name>-<n>.png`. |
| `world <seconds>`, `scriptdone <seconds>`, `wait <frames>` | Wait until that long after the game starts loading a save (the title first), until that long after the input script's last press, or a number of frames. |
| `probe <label>` | Log the pad's raw and shaped sticks. |
| `until <cond> [<frames>]` | Wait until the condition holds, at most that many frames (default 600), then go on either way; logged as `menu: test until <cond>: met after N frames` or `timed out after N frames`. |
| `press <BUTTON> <every> <cond> [<frames>]` | Press the fake pad button (as `button`, 6 frames) every `<every>` frames (8 at least) until the condition holds, at most that many frames (default 600); no press while the condition already holds and only waits out its `/<n>`, so a talk that just closed is not opened again. Logged as `until`, with the presses. |
| `skipif <cond> <label>`, `label <name>` | When the condition holds now (no `/<n>`), go on after the next `label <name>` further down (a step passed over still counts in the box, and the last one passed over is the step from there, its box shown first as its step line would); a label does nothing itself. Logged when it holds, with `no such label ahead` when the label is missing. |
| `shot <label>` | This frame as `menu-shot-<step>-<name>-<label>.png` in `XCX_MENU_TEST_DIR` (characters a file name can't hold become `_`). |
| `hideui on\|off` | As `XCX_HIDE_UI`, from this point (the plan waits 3 frames for it to reach the picture). |
| `cam <label>`, `pos <label>` | Log the camera, or the party leader's position, zone and facing. |
| `warp [<zone>:]<x>,<y>,<z> [@<degrees>]`, `warp +<dx>,<dy>,<dz> [@<degrees>]` | Move the party there with `runtime/dev_warp.c` (within 250 units at once, farther by the game's map jump with its load), facing as the leader faces now or the way given (0 is +z, 90 is +x). The plan waits until the leader stands within 2 units of x,z and the new place is drawn (up to 60 s), logging `arrived` or `NOT moved`, then half a second (a map jump: 1.5 s, its fade-in). A zone is needed only for a target in zones 6000 and 7000; each coordinate is at most 100000. A target the leader already stands on is no move, and its `@` facing is not applied. |
| `jump <id>` | The game's own fast travel to a jump (skip travel) id, 1 to 65535 (fade, load, the party placed as the game does it); the plan goes on at once. The id is not checked against the game's table: 60000, past its end, put the party below the ground at (0, 0, 0) of Sylvalum. |
| `spotsave <name> [note]`, `spot <name>` | Save the place and view as they are now, with a picture (`<name>`: letters, digits, `-` and `_`, up to 48, not a Windows device name such as `CON`; matched without regard to case; default `spot-<date>-<time>`; saved again, the last line wins); go back to a saved one (warp, 2.5 s for the world to stream in, zoom, then the camera turned to its yaw and pitch with the fake pad's right stick). |
| `turn <degrees>\|@<yaw> [pitch]`, `turn relearn` | Turn the camera by an angle or to a yaw (pitch -90 to 90) with the fake pad's right stick; learn its stick directions again. `turn` and `spot` need `XCX_FAKE_PAD`. |
| `time HH:MM` | Move the clock there (forward only, as `XCX_TIME_OF_DAY`). The plan goes on once the set holds and the light has followed (1.5 s after the write), or once it was logged `MISSED`, so a picture after it shows the new light; after 120 s without a usable clock the line is withdrawn (logged) and never applied later. |
| `weather <row>\|clear\|game` | The next weather change applies that row (needs `XCX_WEATHER` set, which arms the weather patch). |
| `perf <label> [frames]` | Log the frame times of the last frames (1 to 120, default 30): average, 99th percentile, worst. Needs frame times: `XCX_PERF_LOG=1`, a stepper run or the overlay on. |
| `perfstep start\|stop`, `perfstep wait [<seconds>]` | Start the perf stepper's run, or end the one that is on. The game acts at its next frame; the plan goes on once it has finished (the run on, or refused; the run ended, its settings back and the report written), at most 10 s later, and a request not taken by then is withdrawn. A `stop` before the game took a `start` withdraws the start, and one before an `XCX_PERF_STEP_AUTOSTART` run began withdraws that run. `wait` holds the plan until no run is on, asked for or still to start from `XCX_PERF_STEP_AUTOSTART`, at most that many seconds (0 to 101460; default 4 hours and a minute, plus the autostart's delay and 10 minutes when one is set). A line still waiting at its limit is logged and the plan goes on. |
| `framedump` | A frame dump capture, as Ctrl+F12 (needs `XCX_DUMP_HOTKEY=1`; without it the line is logged as not done). The plan goes on at once: the capture starts once the one before it is written and is itself written a few frames later, so a `wait` after it keeps the run going until it is. |
| `fnrec <label> start\|stop` | Count every lifted game function the game runs between the two lines, written at `stop` to `fnrec-<label>.txt` (see [Debug traces](#debug-traces)). |
| `watch <hex address>\|alias+<hex offset>\|main+<hex offset>` | Arm the `XCX_WATCH` write watchpoint on an address found while running (Windows; see [Debug traces](#debug-traces)). |
| `meta <label>` | A dump of the game data object now, as `XCX_SAVE_META`'s, named after the label (letters, digits, `-` and `_`, up to 32; needs `XCX_SAVE_META=1`). |

A condition (`until`, `press`, `skipif`) is one term or several joined by `|` (any of them holds), with an optional
`/<n>`: it has to hold n frames in a row (n from 1 to 10000000). A term is `flag:<bits>:<index><op><value>`, a flag
store value as `XCX_DEV_STATE` writes it (bits 1, 2, 4, 8, 16 or 32; a mission's state is `flag:2:<its index>`), or
`event<op><value>`, the game's event state (0 in normal play, 1 in a field talk, 2 or more in a cutscene); `<op>` is
`==` (or `=`), `!=`, `>=`, `<=`, `>` or `<`, and the value a whole number that fits the width. So
`press A 45 event==0/40 2700` presses A through a talk until it has been closed for 40 frames, and
`until flag:2:1234>=2 1800` waits for a mission step to be done. A value that cannot be read (another build than 2.0.0,
the store not there yet) counts as not holding; a line whose words do not fit these shapes (a frame count is 1 to
10000000) is refused when the plan is read, as any line not understood. Frames are the frames the game presents, so 600
is 10 s at 60 fps. The presses go to the game only while our menu is closed: use `nomenu`, or `tab off` after a `step`.

The party lines (`pos`, `warp`, `jump`, `spot`) work on the 2.0.0 game only, and the moves not together with
`XCX_DEV_WARP`, whose warp after every load would undo theirs. `warp`, `jump` and `spot` first wait, up to 60 s, until the field is ready:
the world loaded, the party leader there for a second, the camera (when captured) drawn near them, and a `jump` asked
for before has landed; the game drops a move asked for during a load. Moves and jumps discover landmarks as the
game's own travel does (experience, achievements), so run them on a test profile.

Other parts of the runtime add their own lines (`test_plan_op` in `runtime/test_hooks.h`); a line nobody knows is
logged as not understood and skipped. A plan holds up to 1024 lines of up to 510 characters (line end not counted) (159 after the line's
name); a longer line, or the lines past the 1024th, are logged and left out. A line that waits gives up with a log
line and goes on: a calibration or a settings write after 120 s, a pad plugged back in after 120 s, the save's load
and the input script after 900 s.

## Running a test

`tools/run_game.py` runs a plan on a copy of a profile (never the real one), with the virtual gamepad, a settings
file of the run's own and a run folder for the log and the pictures, then checks the log. The same command works on
Windows and Linux:

```
python tools/run_game.py build/upd --plan tools/input/plans/stick_probe.txt --fast-title --expect "probe rest: pad 1 raw 0,0,0,0 shaped 0,0,0,0" --reject "plan line not understood"
```

| Option | Does |
|---|---|
| `--plan <file>` | The plan. The run ends after its last line, so `--seconds` is not needed; with `--seconds` as well, the run also ends at that game time. |
| `--tag <name>` | Names the run folder and the profile copy (`<build>/prof-<tag>`, deleted after the run). Default: the plan's file name without `.txt`. Letters, digits, `.`, `_` and `-`, starting and ending with a letter or digit. A second run with the same tag on the same build, or the same run folder, is refused while the first runs. The runner keeps that lock in one small `run-<hash>.lock` file in `build/run-slots` per tag and run folder used; the files are harmless and can be deleted when no run is going. |
| `--out <dir>` | The run folder (default `build/test-runs/<tag>`): `xcx.log`, `plan.txt`, `xcx.ini`, `input.txt` (the input script), the pictures. Emptied first; a folder that is not empty and was not made by `run_game.py` is refused. `--log <file>` puts the log elsewhere. |
| `--fast-title`, `--script <file>` | The input script that gets from the title into the save: `tools/input/load_save_fast.txt` (as fast as the title allows), or another one. Default `tools/input/load_save.txt` (fixed times). |
| `--save <backup>`, `--profile <dir>` | A folder of `build/save-backup` to swap into the profile copy, and the profile to copy (default `build/profile`). |
| `--no-save` | Start from a profile copy without its saves (the account stays), so the title offers New Game only. Give it an input script or plan that starts New Game: the default script presses into a save slot that is not there. |
| `--keep-save <name>`, `--state-key <text>` | When the run passes, keep the save it leaves as the folder `build/save-backup/<name>` (an older one is replaced, but never a folder without the stamp below, such as a backup of your own; a failed run keeps nothing, and a passing run that leaves no save fails), so later runs can start there with `--save <name>`. `<name>.json` beside it records the exe's hash and the key, so a caller can tell what made it. Putting a state in place and copying it never overlap, whichever build folder each run is in. |
| `--stop-at <regex>`, `--stop-delay <s>` | End the run that many seconds (default 3) after a log line matches, for a run that waits for the game to do something (its autosave, say) rather than for its plan to end. A run ended this way counts as ended by its plan, unless the game ends by itself in the delay (a crash keeps its exit code); a plan that ends first fails the check. With `--plan`. |
| `--ini <file>` | The run's settings (default: a copy of the build's `xcx.ini`, or an empty one). The run writes only its copy. Test keys in it do nothing: they come from the environment (`--env`). |
| `--expect <regex>`, `--reject <regex>` | Log lines that must, or must not, appear (repeatable). Each prints ok or FAIL with the line it matched. |
| `--env KEY=VALUE` | More settings for the run, in its environment (repeatable): the way to give it test keys. |
| `--timeout <s>` | Stop a run that never ends: default 1200 s with `--plan` (longer than one of the plan's own 900 s waits, so the game's line saying what it waited for usually comes first), none without. |
| `--real-pad` | No virtual gamepad: the controllers, keyboard and mouse reach the run. |
| `--mods` | Load the build's mod packages (`<build>/mods`, `XCX_MOD_DIR`). Without it the run gets an empty mod package folder, so the result does not depend on which packages are installed. Game-file mods already in the build's romfs index still apply. A run with `--seconds` or `--shot` loads no mod packages either way. |
| `--show` | On Windows, open the window on top; by default it opens behind the other windows. On Linux it always opens in front. |

The exit code is 124 when `--timeout` stopped the run, else the game's own when it is not 0 (on Linux, a game ended
by signal n gives 128 + n, as in the shell), else 1 when a check failed, else 0. `--ini`, `--out`, `--real-pad` and
`--mods` work only with `--plan`; without it the runner starts a `--seconds` run as before (no input but the script).

To run without the runner (under a debugger, say), set what it sets: `XCX_MENU_TEST_CAL` (the plan),
`XCX_MENU_TEST_DIR` (the run folder), `XCX_INI` (the run's settings), `XCX_FAKE_PAD=1`, `XCX_INPUT_SCRIPT`,
`XCX_ASSUME_FOCUS=1`, `XCX_BACKGROUND_WINDOW=1` and `XCX_MOD_DIR` (an empty folder), with `XCX_INPUT` unset, then start
`xcx.exe --profile <a profile copy>` (`./xcx` on Linux) in the build folder.

## Suites

`tools/run_suite.py` runs suites: lists of test plans, each run through `run_game.py` and checked by its log, with
the start states they need made on the way. A suite is a Python file in `tools/suites/`, so it reads the same on
Windows and Linux, and the runner needs nothing but Python:

```
python tools/run_suite.py build/upd                                    # every suite's smoke and core units
python tools/run_suite.py build/upd smoke --tier smoke                 # one suite's cheap proofs
python tools/run_suite.py build/upd smoke/warp                         # one unit, whatever its tier
python tools/run_suite.py build/upd --changed origin/master --dry-run  # what a change needs, and why
python tools/run_suite.py --list
```

**Start states.** Each unit starts from a named state, so a suite gives the same result on every machine without
anyone sharing a save. `new-game` is a profile copy with no saves (the title then offers New Game only); any other
name is a folder of `build/save-backup` that a unit with `makes` produces, before the units that need it, when it is
missing, when another build or other inputs made it (`<state>.json` beside it holds the exe's hash and a hash of the
maker's suite file, plan, input script and settings file), or always with `--fresh`. A folder there without that
stamp is your own: it is used as it is and never made again or replaced (the runner says so; move it away to have it
made).
Otherwise the maker is left out and the state is used as it is, unless the maker is named on the command line. A
maker may start from a state another unit makes; the runner makes them in order and refuses states that go round in
a circle. The smoke suite's `new-game` unit plays a new game from the title to the first field with
`tools/input/new_game.txt` (it skips the opening and lets the scenes after character creation play, about four
minutes) and keeps its autosave as `fresh-prologue`, which the other units start from. A unit without a start state
takes the profile as it is (your own first save, as `run_game.py` does). Putting a state in place and copying it never
overlap, whichever build folder each run is in (a run copies the state that is there when it starts).

**Picking units.** `--tier smoke` runs the cheap proofs that a feature is alive, `core` (the default) adds the main
checks, `all` adds `matrix` units (the rest of a grid of cases). With `--changed <ref>` the runner looks at the change
since that commit (committed and not, new files included) and runs a unit when its `tags` match the changed lines or
file names, when it failed or never passed, or when its suite file or a plan, script or settings file it names changed
since its last pass; smoke units also run when shared code changed (`runtime/`, `recomp/`, the runners and their input
scripts). `--dry-run` prints the choice and the reason. A suite named on the command line runs its units by tier, a
unit named as `<suite>/<unit>` runs whatever its tier, and both can be given together.

**Results.** Each run writes `build/test-runs/suites/<time>/`: a folder per unit (`run_game.py`'s run folder: log,
plan, settings, pictures), the runner's output per unit, and `summary.txt`. Each unit's result is added to
`build/test-runs/suite-history.jsonl`, which `--changed` reads. `--jobs <n>` runs that many units at once (a unit
starts only once its start state is there); `run_game.py` still holds at most `XCX_MAX_RUNS` games at once. A unit's
test keys come from its own `env` alone: `XCX_` variables set in your shell do not reach it (except `XCX_MAX_RUNS`).
The exit code is 0 when every unit passed, 1 when one failed or was skipped (its start state was not made), 2 when a
suite file can't be read or two suites disagree (a state made twice, makers in a circle), or the command line is
wrong; `--list` lists what it can read and exits 1 then.

A unit is a dict in the suite's `UNITS` list:

| Field | Is |
|---|---|
| `name` | Letters, digits, `-` and `_`, starting and ending with a letter or digit, not a Windows device name (`con`, `aux`, ...); unique in its suite without regard to case. The run folder is `<suite>-<name>`. State and suite names follow the same rule. |
| `plan` | The plan's text (more than one line), or a plan file as a path from the repository's root. |
| `start`, `makes` | The start state (`new-game`, a state's name, or none) and the state the unit's save becomes when it passes (`run_game.py --keep-save`). |
| `tier`, `tags` | `smoke`, `core` (default) or `matrix`; a regex matched against the change for `--changed`. |
| `expect`, `reject` | Log lines that must, or must not, appear (`run_game.py --expect` / `--reject`). |
| `env` | Test keys for the run; `{run}` in a value is the unit's run folder (`XCX_SAVE_META_DIR` there, say). |
| `stop_at`, `timeout`, `script`, `mods` | As `run_game.py`'s `--stop-at`, `--timeout` (default 1200 s), `--script` (default: the fast title script into the first save, or `tools/input/new_game.txt` for `new-game`) and `--mods` (default off). A unit with `makes` whose run leaves no save fails. |
| `ini` | A settings file under the repository for the run. Default: an empty one, every setting at its default, so the build's own `xcx.ini` never changes a result. |
| `about` | One line for `--list`. |

A suite may also define `judge(runs)`, for checks the log patterns can't make: it gets `{unit name: run folder}` for
the units that passed and returns a list of failures, each starting `<unit name>: ` to fail that unit (one that names
no unit, or a judge that raises, fails one of the units it was given: name the unit).
These help: `run_suite.log_lines(run)`, `run_suite.step_lines(lines)` (the log cut by the plan's `step` lines),
`run_suite.picture_detail(png)` (a black or flat picture scores a handful, a scene well over 100),
`run_suite.picture_change(a, b)` (the mean change of brightness between two pictures shrunk to 160x90, 0 to 255,
leaving out the screen's top and bottom strips: a moving view gives about 10 and more, a still one a few) and the
readers under it, `run_suite.png_pixels(png)` and `run_suite.picture_luma(png)`. CI checks that every suite file
loads (`run_suite.py --list`) and tests the runner and the judges (`tests/run_suite_test.py`); the units themselves
need the game, so they run on your machine.

| Suite | Units | Checks |
|---|---|---|
| `smoke` | new-game, load (smoke); menu, warp | A new game to the first field, kept as `fresh-prologue`; it loads; the menu's tabs; a warp |
| `stick_cal` | drift (smoke), edges | A drifting stick moves the view and calibration or a deadzone stops it; the sticks as the game reads them; calibration's limits (smallest offset, wobble, unplugged pad, both sticks) |
| `menu_layout` | layout (smoke) | The rows each settings tab always draws (Display, Graphics, Game, Sound, Controls, Advanced) are on it, and `focus` finds a row from another tab |
| `menu_value_column` | column (smoke), r1080, r720, deck | At 1440p, 1080p, 720p and 1280x800: values in one column, arrows that line up and stay put under clicks, long values shrunk then cut at 75 % |
| `crash_report` | freeze (smoke) | A 25 s freeze writes `crash.txt` with the threads and the log tail, and the game recovers |

Every unit here starts from `fresh-prologue`, so the first run makes it (about four minutes) and later runs reuse it.

## Game state

A test often needs a state the save at hand does not have: a Skell, Skell flight, an item, a story step. Two files
put it into the loaded game, each through what the game itself reads or calls, and each logs what it did and what it
found afterwards; one key reads the game's state back. They change the running game only and write no file the game
reads: a grant reaches a save only when the game saves during the run (a plan's save through the game's menu, a
player, or the game's own autosave), which is how a test makes a save that has it. `run_game.py` runs on a copy of
the profile that it deletes afterwards, so the saves in `build/profile` and `build/save-backup` are never written
(`--keep-save` adds or replaces only the folder it names, its stamp and their temporary copies beside them).
The grants run again at every start with the key set: set these keys for a run (as `run_game.py --env` does), never
in a shell or a system setting that a game started by hand also sees, or that game's saves get them.

- `XCX_DEV_STATE=<file>` (`runtime/dev_state.c`, a development aid that is not a test key): the story's progress,
  flags, mission states and accepted missions, written at every load before the field reads them. Its
  `data:<hex offset>:u8|u16|u32=<value>` lines (and `|=`, which sets bits and keeps the others in one atomic step)
  write a field of the game data object itself, such as a character's level: the offset below 0xB0000 and a multiple
  of the width, the value decimal or `0x` hex and within the width. `data:zero:<hex offset>:<hex length>` zeroes a
  range of it (inside the same 0xB0000 bytes), such as a list the lines after it write again. `unaccept=<mission id>`
  takes a mission out of the accepted list (the game finishes a mission left in it again once its state goes back to
  taken), and `accepted=clear` empties the list so the `accept=` lines after it refill it in their order (all three
  2.0.0 only, as the `data:` lines). A file holds up to 16384 settings (comments and blank lines not counted), room for
  a whole save's non-zero values.
- `XCX_DEV_GRANT=<file>` (`runtime/dev_grant.c`): once per run, when the player has been in the field for 3 s after the
  first save load (the n-th time the field comes up with `XCX_DEV_GRANT_LOADS=<n>`, for a plan that saves and loads that
  save first; each earlier load is logged, and any time the field goes down counts, a map jump too; a value that is not
  a count from 1 to 100 is logged and taken as 1), up to 4096 grants run in order on the game thread (a long list over
  several frames, 256 of the game's calls a frame), each checked by the game's own result or state. Numbers are decimal
  or `0x` hex; a line with a value out of range or a word too many is refused, with its line number:

| Line | What it does | The check in the log |
|---|---|---|
| `skell <preset> [owner] [fill]` | A Skell built from a `DEF_DlList` row (1 to 65535) into the first free hangar slot, for the owner (0 Cross, else a party member's `pc_id`, up to 22), fuel filled unless fill is 0 (0 or 1): what the story's Skell grant calls. | `added` when the game says so and one more hangar record is in use, else `NOT added` |
| `item <type> <id> [count]` | The game's add-item call (type 0 to 255, id 1 to 65535), count times (1 to 999, default 1), without the pick-up notice. | `added` with how many the game took |
| `status <NAME> <id> <value>` | The event scripts' named setter (`MONEY`, `ITM_PRECIOUS`, `RELATE`, ...: capitals, digits and `_`, up to 23), with the id and value the scripts pass (`ITM_PRECIOUS 104 1` adds key item 104). | the setter's `done`, or `NOT done` when it asks to be called again; it says `done` for a name it does not have too, so check the state it sets with `XCX_SAVE_META` |
| `flight` | Skell flight, set as the story sets it (a flag, through the game's flag setter). | the flag read back |
| `skell <preset> <owner> <fill> 0` | As `skell`, then the copies of the preset's parts that the game's call also puts in the item box taken back out, so a save whose item box the file writes line by line gets no extras. | as `skell`, and how many part copies were taken out |
| `fuel full`, `fuel <amount>` | `full`: the field scripts' fuel top-up (`fld.dollFuelFull`'s call) for the four party slots. That call only queues an event for the Skell, so `<amount>` (0 or more, below 1e9) is a data write instead: that much fuel in every Skell in the hangar, not checked against the frame's maximum. | `full`, or how many Skells got the amount |
| `equip <who> <type> <id>` | A data write, not a game function: the newest item of that type and id in the item box (grant it first with `item`) goes into the character's slot for the type (who: 0 Cross, else a party member's `pc_id`, up to 22; ground gear only: types 1 to 5 armor, 6 and 7 weapons; id 1 to 8191), as the equipment menu leaves it. The class's own limits are not checked. | `equipped`, or `not in the item box` |
| `event <scene>` | A story or mission scene script (up to 23 characters) played the way a chapter's field script plays it, through the field's event requester; what it writes is the game's own doing. The lines after it wait until it ends and the field has been up for 3 s again (a scene may end in a load; when the field is not back within 30 s, the lines after it are left out); a scene still running after 4 minutes is ended by the grant, and one that changes nothing in the flag store for 60 s never started (its own conditions do not hold) and is given up. A scene runs as if its story point had come: played far from that point it can leave a state the story never reaches, and a few scenes played one after another from an earlier point crashed the game; play each from the point just before it. | `ended`, `NOT ended within the limit` or `given up`, with the time |
| `chaptertitle <text id> [frames]` | The chapter title card, as the story shows it (text ids 1000 + 10 × chapter + 1: 1001 the prologue up to 1121 chapter 12), held for that many 1/60 s (default 150, up to 36000: wall time, not counted frames); the lines after it wait. | `shown`, then `closed` |
| `ride <jump id> [mode]` | The map jump that lands the player seated in their Skell (1000: the Hangar; mode 1 to 255, default 1, as the script native passes). The lines after it wait for the field to be back (up to 30 s); when the game starts no load within 10 s, the ride is asked once more. | `landed in zone N`, or `NOT landed` and the rest left out |

A grant runs once per run: loading a save again does not repeat it, so a save made after the grants and loaded again
shows what the save kept. The list starts once no `warp` or `jump` is under way, and a plan's `warp`, `jump` or
`spot` waits until it is done (rides landed included), up to its own 60 s, so no move meets a grant (a list with a
long `event` or `chaptertitle` outlasts that: the plan line then logs the dev grant as still running and does not
move); with `XCX_DEV_WARP` set, whose warp
after the load would meet a ride, rides are left out (logged). The grants and the `data:` lines need the 2.0.0 game;
another build logs that and does nothing. The field counts as up when the party leader is there and the zone reads
non-zero, as for `XCX_DEV_WARP`: a save made in the open sea, where the zone reads 0, gets no grants.

- `XCX_SAVE_META=1` (`runtime/save_meta.c`) reads the state back: the whole game data object (the save as the game
  holds it in memory, which the encrypted save files are made from) and a JSON of the fields known so far, so a test
  checks numbers. `XCX_SAVE_META_FIELDS` adds fields without a rebuild: `name:offset:type` (up to 48 fields, spaces,
  commas or semicolons between them), offset in hex from the object's start (up to 0x1000000), type `u8`, `u16`,
  `u32`, `s32`, `f32`, `f32x3`, `dt8` (a packed local date) or `str<N>` (N up to 256). The object is copied at a
  present while the game runs on, so a `commit` dump is the state just after the save rather than a copy of the
  file. The files of a run are numbered and written in order by one thread (`latest.json` is the newest); with four
  dumps still being written a new one is left out (logged). The dumps are the player's own game data, as private as
  the save they come from.

`tools/input/plans/` has two to start from, each with its command line at the top: `menu_tour.txt` (each tab of the
menu pictured, all but Cheats, which shows only with cheats on) and `stick_probe.txt` (the virtual gamepad's sticks
through the deadzone).

## What a draw is

Three tools find out which of the game's draws makes something on screen, for a rendering bug or a setting that has
to recognize a draw.

1. **The frame dump lists them.** `XCX_DUMP=<frame>`, or `XCX_DUMP_HOTKEY=1` and Ctrl+F12 or a plan's `framedump`,
   writes `passes.txt`: per render pass, its targets (each also a picture) and each distinct pipeline and texture set
   drawn into it, as

   ```
   pipe 298 (draws 7): inst 13 idx 1560 ind 0 | vs 9b7b62ce2b167486 fs 57fd42b57f087851 prog 9493 prim 4
       guest vs b51541cacdecebc7/1536 fs ce6fd57d626ed358/2304
   ```

   `inst` and `idx` sum the instances and the vertex or index counts of its direct draws; `ind` counts its indirect
   draws, whose counts the GPU reads from a buffer and are not listed. `vs` and `fs` are the SPIR-V hashes of our
   translation of its shaders (each written once as `sh_<hash>.spv`): they change when the translation does, and one
   program can have more than one translation. The `guest` line has the FNV-1a hash and length of the program's game
   code per stage, the same in every build, the hashes the Effects rows recognize their draws by. The dump goes to
   `XCX_DUMP_DIR`, relative to the game's folder (default `dump`); captures on demand go to `capNN` folders in it,
   each with the first number not used there yet.
2. **`XCX_DRAW_HIDE` takes them out.** Set to one or more of those vertex or fragment hashes, SPIR-V or guest (with
   or without the guest line's `/<length>`), it skips the draws that have them, so a picture of the same view shows
   what they drew. A guest hash hides every translation of the program and still works after a rebuild; a SPIR-V hash
   hides one translation, in the build that wrote the dump. A skipped draw is missing everywhere: from a capture's
   `passes.txt`, and from an occlusion query it was part of, which can change what the game draws next.
3. **`XCX_DRAW_CALLERS` finds the code.** It tallies each draw call by its call site in the game (the return address
   and two more frames up the frame-pointer chain, named as `main+0x...`) and its vertex or index count, with the
   instances per call, so the code that builds a draw's instance list can be read. Every 5 s it logs one line per
   site, up to 1536 (in New Los Angeles about 450 with `1`, 600 with `2`), and how many draws were left
   out when the table was full; the frame that writes them is slower.

A plan for a dump, `dump.txt`:

```
world 10
wait 240
shot before
framedump
wait 120
```

```
python tools/run_game.py build/upd --plan dump.txt --env XCX_DUMP_HOTKEY=1 --env XCX_DUMP_ONLY=1920x1080 --env XCX_DUMP_DIR=../dumps
python tools/run_game.py build/upd --plan dump.txt --tag dump-hidden --env XCX_DRAW_HIDE=ce6fd57d626ed358,57fd42b57f087851
```

The first writes `build/dumps/cap01`; the second takes the same picture with those draws hidden.

## Mirror coverage

Set `XCX_MIRROR_COVERAGE=1` with `--set memory=mirror` or `--set memory=verify`. Every 600 frames,
`mem: coverage` gives the covered and allocated KiB of the live mirrors. Mirrors of at least 64 MiB also get
individual lines. Each number identifies a mirror only within that sample. The total omits mirrors whose
counter allocation failed and reports how many were omitted. Import mode has no mirrors to measure.

A region counts on its first binding, transfer, fill or dump read, up to the end of the aligned mirror.
The KiB from remainders are a subset of the total. They count regions first touched by an indirect index
draw (the count lives on the GPU) or a binding without a size. These ranges extend to the end of the pool
or the binding limit. Later explicit accesses do not change which range first covered a region.
A released pool leaves the total. A new pool at the same address starts empty. This measures declared
ranges. It cannot tell which bytes a shader read. Copies and allocation sizes stay the same.

With the hook on, `xcx.exe --probe-vkexec --set memory=mirror` also prints a frame 0 sample after the
mirror copy and fill checks. Run `python tests/mirror_coverage_test.py` to check region boundaries without a GPU.

## Debug traces

For finding out what the game does, rather than checking a result: which files it reads, which of its functions run,
who writes a value, where the menu's focus goes. They write a lot or slow the game down, so a run turns on only the one
it needs.

**Files the game reads.** `XCX_ROMFS_TRACE=1` writes `romfs-trace.txt` to `XCX_MENU_TEST_DIR` (default: the current
folder): each distinct path the game looks up in its archive, once, with the milliseconds since the first one, as the
archive keys it (lower case, `/` between folders). Lookups, whole-file reads and streamed reads all pass the same place
(`runtime/romfs_mods.c` `romfs_mod_declines`), so the list holds what the game asks for whether or not a mod has the
file: the files a mod would replace to change a place, a menu or a fight. Paths that are not plain ASCII are not
keyed, so not listed. Up to 65536 paths; past that the log says so and the rest are left out. Each line is written to
the file as it comes, so a run that crashes keeps the paths up to the crash. With `XCX_ROMFS_TRACE_STACK=<text>` (up
to 127 characters, matched in lower case with `/`), every path containing that text is followed by the guest call
chain that looked it up (the return address and up to 16 frames, as `main+0x...`), to find the game code that loads a
file. Without `XCX_ROMFS_TRACE`, `XCX_ROMFS_TRACE_STACK` only turns the test hooks on (the log says no trace).

```
       0 monolib/system_font.txt
    4636 map/mapcoli/ma01a_grd.wihkar
         lr main+0x13b8ed4
         frame  0 main+0x13b8ed4
```

**Functions the game runs.** A plan's `fnrec <label> start` and `fnrec <label> stop` count every lifted game function
entered between them, on every guest thread, and write `fnrec-<label>.txt` to `XCX_MENU_TEST_DIR` at `stop`: one line
per function, in the order they were first called, with its address as `<module>+0x...` (`main`, `subsdk0` or `sdk`),
the number of calls, the first caller (`lr`), the first `x0` and its place in that order (`seq`). Two windows compared,
one idle and one around an action (a button, a menu, a warp), show the functions the action ran. One window at a time;
a label is letters, digits, `-` and `_` (up to 48). A window with no `stop` stays on until the run ends.

```
fnrec idle start
wait 60
fnrec idle stop
button A
fnrec press start
wait 60
fnrec press stop
```

(`button` needs `XCX_FAKE_PAD`, which `tools/run_game.py` sets.) While a window is on, every function entry costs a
hash and an atomic add, which slows the game a lot: keep windows to a second or two. The first `start` allocates 36 MiB
(a table of 1048576 slots and the list of the slots in use), kept for the rest of the run; a function that finds no
free slot near its hash is counted, and the log line at `stop` says how many calls that was. `stop` writes the file on
the frame that presents (a few thousand lines: a hitch of some tens of milliseconds, after the window). It uses the
hook every lifted function has: `FN_ENTER` (`runtime/cpu.h`) calls `fnprof_hit` while the global `g_fnprof` is set,
and only a `fnrec` window sets it, so fnrec adds nothing to the lifted code (see [Cost when off](#cost-when-off)).

**Who writes a value (Windows).** `XCX_WATCH=<hex address>` (a diagnostics key, read from `xcx.ini` too, which does not
turn the test hooks on) watches 4 bytes: the first 16 writes that reach them are logged with the host instruction, the
lifted function and the guest call chain (`watch: write ...`), and each is let through. A write that starts on them
always counts; one that starts up to 31 bytes before them (a store of up to 32 bytes, as `memset` and `memcpy` make)
counts when it changed them, so such a write of the same value is not logged. `XCX_WATCH=alias+<hex offset>` names an
address in the alias region, whose base is chosen at start-up, by its offset. The 4 bytes must sit in one page. Once
that page is committed and writable (code, read-only data and no-access pages are never armed), it is made read-only;
a write to another variable on it is let through for that one instruction (the trap flag) and the page is read-only
again right after. When the runtime makes the page writable again (a frozen region thawed, a copy-on-write block saved, an alias view
mapped again), the watch puts the protection back within a millisecond. A plan's `watch <hex address>|alias+<hex
offset>|main+<hex offset>` line arms it on an address found while running, `main+` being an offset in the game's own
data, as fnrec and the romfs trace print addresses (one watchpoint per run, from either). On Linux the key and the line
log that the watchpoint is Windows only.

What it does not see, and what it costs: a write by another thread while one thread's write is let through goes
through unlogged, or, when that thread's write started up to 31 bytes before the 4 bytes, is logged as that thread's;
writes in the millisecond before the protection is put back go through unlogged. Until 16 writes are logged, every write
elsewhere on the page costs two exceptions. A file read into the page while it is armed fails (the system's write into
a read-only page is refused, not faulted), so watch the variable, not a buffer the game reads files into. While armed,
the page also reads as not writable to the rest of the runtime: its 2 MiB region is not frozen, its block gets no
copy-on-write copy, and a cheat that writes there finds it read-only. A write after the page was made no-access goes
on to the crash handler, as without the watch.

**The Mods tab's focus.** `XCX_NAV_TRACE=1` logs the menu's focus on the Mods tab at the start and end of each frame,
for 8 frames after arriving at the tab and after each D-pad, A, L/R or arrow key press (`nav start f<frame>
keys[...] nav=<id> win=<window> ... listf=<id>@<frame> want=<id>`): ImGui's focused item, window, layer and
rectangle, the move it is making, and the page's own list focus. For focus bugs a picture does not show, such as the
cursor skipping a row or a press that moves nothing.

## Cost when off

The hooks are compiled into every build. With no test key set they cost one predicted-not-taken branch at each place
they hook into a hot path, the same pattern as the function profiler's `FN_ENTER`. The weather pin's patch set
(`recomp/patches-upd.txt`, `weather`) is off unless `XCX_WEATHER` turns it on (or the set's own switch,
`XCX_WEATHER_PATCH`, an ordinary patch set switch and not a test key: with no row pinned the game's own row applies,
and the sites only store to the patch page); off, it is the patch sets' usual switch test at its two sites, in the
function that applies a weather change (a few times per area, not per frame):

| Where | How often | The check |
|---|---|---|
| `vk_exec_draw.c`, the draw setup | every replayed draw | `TEST_HOOKS_ON()` once before the draw-hide and hide-UI tests; the scene camera capture (`scene_camera.c`, which the world probe and Target lines ask for) has its own flag, one load per draw while nothing asks |
| `nvn_api_cmd.c`, the draw calls | every recorded draw | before the draw-caller tally |
| `nvn_api_obj.c`, `nvnQueuePresentTexture` | every present | before noting the presented image |
| `vk_memory.c`, mirror use and selection | each mirrored range | a null pointer check before counting, no map allocated when off |
| `vk_backend.c`, the present | every present | before the frame dump's capture key |
| `boot.c`, `rt_frame_presented` | every frame | one call for all of the hooks' per-frame work, and a hook's picture handed to the shot writer |
| `input.c`, the gamepad read | every input poll | before the fake pad's update |
| `ui/menu.cpp`, the overlay frame | every frame | before the test plan and the perf stepper's box |
| `ui/menu.cpp`, `ui/option_rows.cpp` | while the menu is open | before the plan's and the row log's work |
| `romfs_mods.c`, `romfs_mod_declines` | every file the game looks up | before the romfs trace |
| `ui/mods_page.cpp`, the Mods tab | twice per frame while the tab is open | before the focus trace |
| `boot.c`, start-up | once | before the time and weather pins, the world probe, the draw tools, the debug traces, the dev grant, the save metadata and the perf stepper start |
| `boot.c`, the run's end (`--seconds`, a plan's end) | once | before waiting for the save metadata's dumps |
| `dev_warp.c`, `rt_dev_warp_frame` (2.0.0 game only) | every game frame update | before the dev grant |
| `fs_host.c`, a save's commit | each save the game writes | before noting it for the save metadata |
| `ui/menu.cpp`, the overlay's update | every frame | before the perf log (and the stepper's run test that turns it on) |
| ImGui's item code (`IMGUI_ENABLE_TEST_ENGINE`) | each menu item, while the overlay is drawn | ImGui's own `TestEngineHookItems` flag, which only a plan with `padpress` lines sets |

The function recorder (`fnrec`) adds no site: `FN_ENTER`, at the entry of every lifted function, tests `g_fnprof`
(predicted not taken) and calls `fnprof_hit` when it is set. The recorder lives behind that call (`fnprof_hit` in
`runtime/main.c` hands it to `runtime/test_traces.c`), so the generated code does not depend on it, and only a plan's
`fnrec` window sets `g_fnprof`. The write watchpoint costs nothing unless `XCX_WATCH` or a `watch` line arms it: until then no
exception handler or thread exists.

`TEST_HOOKS_ON()` tests a global set once at start-up (`runtime/test_hooks.c`). `tests/test_hooks_gate_test.py` (run
by the content guard workflow) fails when hook code is reached without it, so a later hook cannot add a cost
unnoticed; ImGui's checks are its own and sit outside that test (they run only while the F1 menu or another overlay is
drawn). Our switch does not gate them (nor the weather pin's patch sites, below): ImGui's item hooks are a compile-time
choice, and `padpress` needs them in the same build players run, so the default build keeps them. Their cost is
ImGui's flag test per item while the menu or an overlay is drawn. The item hooks ImGui calls are
implemented in `runtime/ui/menu.cpp`; ImGui's separate test engine is not used.
`tools/build_game.py --no-test-hooks` makes the test the constant 0, so the compiler drops every `TEST_HOOKS_ON()`
site, builds ImGui without its hooks and leaves `XCX_INI` unread; the hook functions themselves are still compiled,
with nothing calling them but `fnprof_hit`, whose call into the function recorder is reached only once a `fnrec` line
sets `g_fnprof`, which such a build never registers. `XCX_WATCH` is not a test hook and works in every build. A run with a test key set then logs that the build has no test hooks. The weather pin's
patch set is not one of those sites: the generator writes it into every build, this one included, as its usual
switch test, and `XCX_WEATHER_PATCH` can still turn it on there (the game's own row then applies, since nothing pins
one).

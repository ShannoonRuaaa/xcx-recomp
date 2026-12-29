# Controls

In **F1 → Controls → Keyboard and mouse**, choose an unused **Walk key** and hold it while moving with the keyboard.
**Walking speed** scales left-stick movement from 0.20 to 0.90 (default 0.51). It leaves the camera,
gamepad and existing bindings alone. The modifier starts off. Choose Off to restore full speed.

Input comes from the first SDL3 gamepad that opens (with [two players on one screen](split-screen.md), the one each player chose), the keyboard and the mouse, merged into one Switch controller (`runtime/input_win.c`). Buttons are ORed; each stick takes the source with the larger deflection. Keys and mouse buttons count only while the game window is in the foreground. `XCX_INPUT=none` disables both (automated runs). `XCX_*` settings can also be set in `xcx.ini` next to `xcx.exe` (`input = none`, `motion = 0`, `rumble = 0`); the environment overrides the file. `XCX_RUMBLE_STRENGTH` is the rumble strength in percent (0 to 300, default 130; 0 is the same as `rumble = 0`). `XCX_RUMBLE_CURVE` is the exponent applied to the amplitude before the strength (0.2 to 1.5, default 0.6; lower makes weak pulses stronger, 1 is linear). `XCX_RUMBLE_TRIGGERS=1` also drives the impulse triggers of an Xbox pad.

`XCX_PAD_LAYOUT` (`pad_layout`, the *Confirm button* row on the Controls tab's Controller page, live; options Automatic, Right and Bottom) picks which face button is Switch A, the game's confirm button:

- `nintendo` (shown as *Right*): by position, as on a Switch, the original layout (the table below). Confirm is the right face button on every pad; on an Xbox pad that button is labelled B, and with Xbox button icons the prompts show B for confirm, as the XC3 recomp does.
- `xbox` (shown as *Bottom*; confirm and cancel swap places compared with the original): south A, east B, west X, north Y, as an Xbox pad labels them; on a PlayStation pad cross is A, circle B, square X, triangle Y.
- `auto` (default): `nintendo` for a pad whose east button SDL reports labelled A (Switch Pro Controller, Nintendo-layout pads), `xbox` for the others.

The log names the layout in effect (`input: gamepad layout ...`); the menu shows the button it picked under *Automatic* ("in use: Right"). The game's button prompts stay Switch letters by default. The experimental HUD style preference below is separate from this input layout.

| Switch | Gamepad (by position, Nintendo layout) | Keyboard and mouse | Classic keys | Action in the world |
|---|---|---|---|---|
| Left stick | left stick | W A S D | W A S D | move |
| Right stick | right stick | mouse; arrow keys as a second source | the same | camera |
| A | east | E, left mouse button | E | interact; in battle draw the weapon, use an Art |
| B | south | C, right mouse button | Left Shift | cancel, drop the target; in battle sheathe the weapon, Button Challenge |
| X | north | F, middle mouse button | Space | switch weapon |
| Y | west | V, M | left mouse button | map; in battle Quick Cooldown |
| L | left shoulder | Q | Q | target an enemy (cycle left) |
| R | right shoulder | R | R | target an enemy (cycle right) |
| ZL | left trigger (over 50%) | Left Ctrl, Z | right mouse button, Z | board the Skell, fly down |
| ZR | right trigger (over 50%) | Space, X | F, X | jump, fly up |
| Left stick click | left stick click | Left Shift | Left Ctrl | sprint, Skell boost |
| Right stick click | right stick click | G | C | navigation panel; in battle the target camera |
| D-pad left, up, right, down | D-pad | 1 2 3 4 | 1 2 3 4 | left, right: in battle the Art to that side, with the navigation panel open its tabs; up: camera behind the character, with R held the view from above; down: with R held zooms the minimap |
| Plus | Start | Tab | Tab | main menu; in battle the battle commands |
| Minus | Back | T | M | Overdrive guidance (during Overdrive) |

The rows on the *Controls* tab are named after what the button does ("Jump"), with the Switch button and its second use in small letters below ("ZR · Skell: fly up").

The keys come from `XCX_KEY_LAYOUT` (`key_layout`, the *Key layout* row on the Controls tab's Keyboard and mouse page, live): `xcx` (shown as *Xenoblade X*, the third column), `classic` (*Classic*, the fourth, the keys of 0.2 and earlier) or `auto` (*Automatic*, the default). Automatic is `xcx`, or `classic` when a `bind_` line of a game button or a stick direction names a key other than `key:default`, or leaves its keys out: such a line was written against the classic keys. The first binding you change or reset in the menu writes the layout in use next to the `bind_` lines, and *Reset all settings to defaults* keeps it while such lines remain. With `xcx`, a default key that a line binds to another button is taken from its own, unless that one has a line too.

Esc is unbound in the game; it opens the settings menu and releases the mouse cursor (see Mouse camera). Z and X duplicate ZL and ZR so menu pages turn with two neighbouring keys; the menu tabs (L, R) are Q and R. The mouse wheel is unbound. The bindings are the tables of `input_map` in `runtime/input_map.c`: one table of keys per key layout (platform-neutral key ids) and one gamepad table per layout (gamepad inputs by position); `runtime/input_win.c` translates Win32 virtual keys and SDL buttons.

## Window keys

| Key | Gamepad | Action |
|---|---|---|
| F1 or Esc | Minus and Plus together | open or close the settings menu; the game gets no input while it is open |
| F2 or F10 | L3 + R3 (both stick clicks; so also the two keys on them, Left Shift + G by default) | performance overlay: off, frame rate, full panel |
| F3 | | the Cheats tab of the settings menu; again closes the menu. While cheats are off, it opens on their switch on the Game tab |
| F5 | | next display mode: Window, Borderless, Fullscreen, saved to `xcx.ini`; nothing while [two play on one screen](split-screen.md) |
| F6 | | next *Presentation* mode: Mailbox, VSync, Immediate, saved to `xcx.ini` |
| F11 | | between the window and the last full mode (Borderless at first), saved to `xcx.ini`; nothing while [two play on one screen](split-screen.md) |
| F12 | no default | saves the picture in the window, the menu included while it is open, as `screenshots/xcx-<version>-<date>-<time>.png` beside the game; with [two players on one screen](split-screen.md), the half in front, or with a controller button that controller's half. The *Screenshot* row under [Remapping](#remapping) changes the key and gives it a controller button |
| | L + R + ZL + ZR held for a second | Quit Game prompt: No has the cursor first, B or Esc also answer No; Yes closes the game as the window's close button does, without saving. Not while a switched-on cheat uses the four buttons (Custom Augments) |

The display mode is the *Display mode* row of the Display tab (`fullscreen` in `xcx.ini`): Window (`0`), Borderless (`borderless`, a frameless window over the monitor that the desktop keeps composing, so the taskbar, Alt+Tab and notifications come up over it) or Fullscreen (`1`, the same window, and the Vulkan driver may take the monitor for the game at the desktop's resolution). The modes never change the display's resolution. On Windows the difference between the two full modes is the swapchain's `VK_EXT_full_screen_exclusive` request (disallowed or allowed); with SDL, Fullscreen is SDL's exclusive mode at the desktop's display mode.

The Minus+Plus combo never reaches the game. Nor do L, R, ZL and ZR once all four are down, until all four are released. In the menu the arrow keys, the D-pad or the left stick move, Enter or A selects, Q and E or L and R switch tabs, Esc or B goes back (Switch button names, as in the table above).

A screenshot (`runtime/screenshot.c`) is what the window shows, at its size, with the menu or the performance overlay when they are up and black bars where the window has them; only the note that F5, F6 or the last screenshot put up is left out. With HDR on, the picture is converted to SDR, so highlights brighter than the menu's white are clipped. A 2560x1440 picture takes about 10 MB out in the field and 5 to 6 MB with the menu open, a 4K one two to three times that. The file is written on a thread of its own; a press does nothing until it is done, while you type into a text entry or while a key is being bound, nor does F12 with Ctrl held. The first screenshot sets aside four bytes a pixel (15 MB at 2560x1440) until the game closes. Under Steam, F12 is also Steam's own screenshot key: both save a picture, unless you put the *Screenshot* row on another key.

A setting row with a list of values shows it as `< value >`: left and right step through the values, A or a click on the row takes the next one, and a click on an arrow steps that way. The value sits in a column of fixed width, the same on every row of a page (`value_column` in `runtime/ui/option_rows.cpp`: 32 % of the row, at least six font heights), so the arrows line up down the page and stay where they are while the value changes. On/off rows put On or Off in the same column, without arrows. A value or a label too long for its room is drawn smaller, down to 75 % of the font size, and is cut with "..." only if it still doesn't fit; the description pane then shows the whole text while the row is selected or under the mouse.

On Linux, Ctrl+V in the recomp's own text entry pastes the text of the system clipboard, up to 4095 bytes. The clipboard is read on the window thread; if that thread does not answer within a quarter of a second the paste is empty. Windows' text entries are native, so they use the system clipboard themselves.

## Remapping

The *Controls* tab of the settings menu opens on two panes, *Controller* and *Keyboard and mouse*, with the button icon rows under them. Each pane leads to a page with that device's settings and bindings only; B or Esc (or a click on *Controls* above the page) goes back to the panes. The tab opens on the panes when you come to it from another tab; closing the menu on a device's page keeps that page for the next time. The Controller page lists every Switch button with its controller button. The Keyboard and mouse page lists every Switch button and the eight stick directions the keys drive (movement and camera), each with two key cells. *Screenshot* is the last row on both pages: F12 on the keyboard, no button on the controller. *Reset controller buttons* and *Reset keys* put back one device's bindings and leave the other's alone; the keys go back to those of the *Key layout* row, which picks the default keys and is the first row above the bindings. As that can't be undone, the row asks for a second press, for five seconds or until you move off it. Without a controller connected the Controller page says so and its buttons are grayed out. Select a cell, press A or Enter, then press the new key, mouse button or controller button; Esc or five seconds without a press cancel, and a controller button cancels a key cell. Delete, Backspace or X clears the selected cell. A key another action has moves to the new one (the description names the action it left); a controller button swaps with the one it replaces, or is taken from its action when there is none to give back, as when *Screenshot* gets its first one; *Screenshot* never takes A, B, Plus or Minus that way, because the menu needs them. The gamepads that have them can also use Share (Capture on a Switch pad), the back paddles and the touchpad's click, which the game itself leaves free; when the system or Steam keeps such a button for itself, no press arrives. A remapped controller button is physical: from then on the face buttons (A B X Y) stay where they are in both layouts, until the buttons are put back as the layout in use has them or *Reset controller buttons* is chosen. F1, F8, F10, F11 and Esc cannot be bound (the menu, the flight recorder and the window keep them). F2, F3, F5 and F6 do what the table under Window keys says only while no button is bound to them; a bound one belongs to the game. Punctuation keys are named by their place on a US keyboard; the menu shows the character the keyboard layout in use puts there.

The tab writes `xcx.ini` lines, one per Switch button, stick direction or the screenshot: `bind_<button> = <entry>, <entry>, ...`. The button is `A B X Y L R ZL ZR PLUS MINUS LEFT UP RIGHT DOWN LCLICK RCLICK`, or a stick direction `LSTICK_LEFT LSTICK_UP LSTICK_RIGHT LSTICK_DOWN` (movement, W A S D by default) and `RSTICK_...` (camera, the arrow keys), or `SCREENSHOT`. An entry is `pad:<name>` or `key:<name>`:

- pad names: `south east west north l r zl zr start back lstick rstick dpad_left dpad_up dpad_right dpad_down share paddle_r1 paddle_l1 paddle_r2 paddle_l2 touchpad` (`zl`, `zr` are the triggers; paddle 1 is the upper one)
- key names: `a` to `z`, `0` to `9`, `f2` to `f7`, `f9`, `f12`, `num0` to `num9`, `space tab enter backspace lshift rshift lctrl rctrl lalt capslock insert delete home end pageup pagedown up down left right`, `num_add num_sub num_mul num_div num_decimal`, `minus equals lbracket rbracket semicolon apostrophe comma period slash backslash grave`, `mouse_l mouse_r mouse_m mouse_x1 mouse_x2`
- `key:default` and `pad:default` keep that part's defaults (`pad:default` is each layout's own button).
- `none` leaves the button unbound.

A line replaces every default of that button, pad and keyboard, so list the keys you still want or use `key:default`. Pad names are physical positions, so a line means the same in both layouts and replaces the layout's own button for that Switch button. Stick directions take keys only: the controller's sticks and the mouse camera always work. Buttons without a line keep their defaults, the keys being those of the key layout in use. In the `xcx` layout a default key goes to a button whose line names it; in the `classic` one only F12 does, and any other key then presses both buttons. The first key of a line is the one the button prompts show. Names are case-insensitive. An invalid entry logs one `input: bind ...` line and is skipped; a line without a valid entry changes nothing. The `XCX_BIND_<button>` environment variables work like any other setting. A changed line applies at once (`runtime/input.c` builds the tables again at its next poll).

A pad that reports its face buttons swapped (A/B and X/Y, as some GuliKit models do) is fixed with:

```
bind_A = pad:south, key:default
bind_B = pad:east, key:default
bind_X = pad:west, key:default
bind_Y = pad:north, key:default
```

## Mouse camera

Mouse motion (raw input) becomes right-stick deflection. Each presented frame takes the counts moved since the last frame, divides by the frame time and sets the deflection to `counts per second * XCX_MOUSE_SENS / 3000` of full, held for that frame, so the turn rate does not depend on the frame rate. This is not mouselook: the game's stick curve and dead zone still apply, so very slow movements do nothing and a fast flick saturates. The mouse deflection competes with the gamepad and arrow keys by the larger-deflection rule.

`XCX_MOUSE_SENS` (0 to 10, default 1; higher turns faster, 0 turns the mouse camera and the cursor capture off). A click inside the client area captures the cursor; that click does not reach the game. Until then, from the start of the game, the cursor stays free and the mouse moves no camera, so a player on a controller keeps the desktop's cursor. While captured and the window is the foreground window, the cursor is hidden and confined to the client area. It is released on focus loss, minimise, while F11 changes the window, during a size or move loop and while a text entry is open. Esc releases it by hand: the cursor shows, the mouse camera and mouse buttons stop, and the window can be moved, minimised or closed; closing the menu that Esc opened captures it again. Activating the window by a click on its title bar or border does not capture, so it can be dragged or closed right away. Alt+Tab back captures only when the cursor was captured when the window lost the focus. `XCX_INPUT=none` disables the capture too.

The stick direction bits (`StickLLeft` to `StickRDown`) are derived from the sticks at 50% deflection. A gamepad plugged in later is picked up within one second; with none connected the log says `input: no gamepad`.

## Stick deadzone and calibration

Each gamepad stick goes through `input_stick_shape` (`runtime/input_map.c`) before the game sees it. The resting offset `XCX_STICK_CENTER_L` / `_R` (`"x,y"` in raw SDL units, y down, -16384 to 16384 on each axis; unset is none) is taken off, and the deflection stretched so the edge still gives full deflection. Then the deadzone `XCX_STICK_DEADZONE_L` / `_R` (percent of full deflection, 0 to 50, default 7.63, which is 2500 of 32767; the menu steps in whole percents plus 7.63) applies in the shape `XCX_STICK_DEADZONE_SHAPE`:

- `axis` (default, *Per axis*): each axis reads 0 while it is under the deadzone and passes unchanged above it. This is how the runtime always handled the sticks: at the defaults, with no calibration, the game gets exactly what it got before these settings existed.
- `round` (*Round*): the stick reads center while its distance from the center is under the deadzone, in any direction, and the deflection past it is stretched to start from 0 and still reach full deflection at the edge. Diagonal drift is caught as well as drift along an axis, and a larger deadzone does not make the stick jump when it leaves it.

All of them are live. The game's own stick curve and dead zone apply after this.

The Controls tab's Controller page has a row for each deadzone, *Deadzone shape* (both sticks), *Calibrate stick centers* (let go of both sticks: after a short wait it averages each stick for a second and saves the result, at most 16384 off center on each axis, the most a center can hold; a stick that moves more than about 12% during that second cancels it, and a stick that rests inside the default deadzone, or inside its own deadzone when that is set lower, gets no center and loses an earlier one; with *Round*, inside means its distance from the center) and *Clear stick calibration* (grayed out while there is none to clear). Under them a view shows each stick: the grey dot is the raw position (orange while the game sees a deflection), the cyan dot what the game sees, the cross the calibrated center and the ring or square the deadzone. A drifting stick whose dot rests outside it keeps the character walking: calibrate, raise that stick's deadzone until the dot rests inside, or try *Round*.

## Scripted input

`XCX_INPUT_SCRIPT=<file>` replays presses. It is ORed with real input and still applies under `XCX_INPUT=none`; with
the test hooks' `XCX_FAKE_PAD` it presses the virtual gamepad instead ([testing.md](testing.md#turning-them-on)). One
event per line, `#` starts a comment:

```
<frame> <button> [hold_frames]            # A B X Y L R ZL ZR PLUS MINUS LEFT UP RIGHT DOWN LCLICK RCLICK; hold defaults to 4
<frame> LSTICK|RSTICK <x> <y> [hold_frames]   # -32767..32767, up is +y
@<ms> <button> [hold_ms]                  # timed on the world clock
@<ms> LSTICK|RSTICK <x> <y> [hold_ms]
<frame> <button> [hold_frames] every <ticks> [until world]   # the press again every <ticks>
```

A button line may end in `every <ticks>`: the press repeats every `<ticks>` from `<frame>` on, for the whole run, or
with `until world` until the game starts loading a save (`tools/input/load_save_fast.txt` gets into the first save
that way). `every` takes untimed lines only, and a period no longer than the hold is a single press. With the test
hooks' virtual gamepad (`XCX_FAKE_PAD`, [testing.md](testing.md)) the stick lines move its raw sticks instead of being
ORed in after the shaping, so they pass through the deadzone and calibration like a controller's.

`<frame>` counts 60 Hz ticks of game time since the first frame (presented frames at 60 fps), so the title menus get the presses at the same game time at any frame limit. `@<ms>` counts milliseconds of the world clock: display-interval game time stepped since the first present (capped per frame), so a timed event lands at the same game time at any frame rate. A long load, such as fast travel, still shifts what follows. In a script with timed lines the untimed ones stop once the world clock starts (on the first present). Each event logs once (`input: script frame N tick T: A`). `tools/input/load_save.txt` loads the first save from the title screen.

`XCX_INPUT_RECORD=<file>` (`input_record` in `xcx.ini`, or Input recording in the menu) writes the merged input in the same format, one line per button press and per stick segment: events before the world clock starts by tick, the rest timed; a button or stick held when the world clock starts is cut there and goes on as a timed event. The file replays as a script, which makes it the repro to attach to a bug report.

## RenderDoc capture (blocked)

`XCX_RDOC=<frame>[,...]` (`runtime/rdoc_win.c`; `XCX_RDOC_DIR`, `XCX_RDOC_DLL`) loads RenderDoc before `vkCreateInstance`. RenderDoc hides `VK_EXT_external_memory_host`, which the back end requires for guest pool imports (`runtime/vk_memory.c`), so device creation fails under it. A capture needs a copy-based pool fallback first.

## Experimental Appendage glyphs

In F1/Esc → Controls, **Button Icon Type** (Automatic, Nintendo Switch, PlayStation, Xbox, Steam Controller, Keyboard/Mouse; Automatic is the default and stores `auto`, Nintendo Switch stores `original`) changes selected button guides in verified XCX 2.0.0. Appendage, weapon-change X and NPC interaction prompts have passed Linux owner acceptance. Other shared field A-button captions, Target R and Board ZL are also adapted, but their visible acceptance remains pending. It offers Original (unchanged), Automatic, PlayStation, Xbox, Steam Controller and Keyboard / Mouse. Other HUD, menu and tutorial prompts remain unchanged; see the [coverage inventory](prompt-coverage.md). The guide still appears briefly on targeting/retargeting and hides normally.

Automatic follows fresh intentional keyboard/mouse or controller activity even with a controller connected. Held input and small stick drift do not take the display back. Mouse clicks count; sustained captured camera motion can count, while incidental movement, capture/focus motion and single spikes are filtered. These filters do not change gameplay dead zones or emitted inputs. Manual selection fixes artwork without changing bindings or the separate Button layout preference.

The guide represents virtual R held with Y or A for previous/next appendage. With the default Xbox input layout on a PlayStation pad, it shows R1 with Triangle / Cross; keyboard/mouse defaults show R with V / E. It uses the current bindings, not fixed artwork-to-physical-button assumptions. Keyboard letter/digit glyphs follow the current unshifted keyboard labels.

Coverage is deliberately bounded: standard face/shoulder/trigger buttons for the named controller families; letters, digits, Space and left/right mouse for keyboard/mouse. Of several keys on one button the first is shown. Several controller buttons on one, shared, unbound or unsupported bindings use the original virtual Switch labels for the whole chord, with a reason under the preference. Unknown controller families also use original labels. Steam Input virtual devices are identified only by the controller interface exposed to SDL; an exposed Xbox controller is treated as Xbox. Manual Steam Controller styling supports its exposed standard controls, not arbitrary paddles, touchpad regions or hidden physical hardware.

Original leaves game artwork unchanged. Automatic also keeps native virtual labels for intentional input from an exposed Nintendo controller. There is no separate Nintendo Switch style option. Native labels do not change to describe custom bindings. No Nintendo artwork is downloaded or installed.

**Button Appearance: Colored (default) / Standard** is separate from style and bindings. Colored face buttons uses licensed PlayStation, Xbox and Steam face-button variants. Other buttons, keyboard/mouse and native Nintendo retain Standard. Automatic honors the applicable appearance choice.

The existing **Confirm button** option changes physical mappings: which physical button emits A/B/X/Y. Glyph style and appearance only change displayed artwork. They do not replace that option or alter your rebinding settings.

The weapon guide uses the current X binding (F on the default keyboard map); field A, Target and Board guides use A, R and ZL respectively. Of several keys on one button the keyboard prompts show the first (Left Ctrl for Board on the default map); a button with several controller buttons keeps the native virtual artwork. Unsupported bindings keep the original virtual label for that guide.

The experimental renderer keeps a process-wide history of 192 successful button-node attachments shared between the Appendage and all registered shared-widget instances. Reusing a live shared guide, including a retained A/R/ZL selector change, does not consume it; reconstruction does, even while Original is selected. Once the budget is full, rebuilt guides keep original labels, and Controls explains that restarting the game restores styles. Changing styles does not reset the budget.

The preference persists as `glyph_style = auto|original|playstation|xbox|steam|keyboard` in `xcx.ini` (default `auto`), alongside the separate `glyph_appearance = colored|standard` (default `colored`), independently of `pad_layout` and `bind_*`. It is unavailable for unverified game builds. This is experimental coverage, not universal prompt replacement or a claim of Windows/other-controller runtime acceptance.

# Cheats

Turn on **Cheats** in the Game tab of the F1 menu and a **Cheats** tab appears. It lists the recomp's
built-in cheats, grouped as Adventure, Combat, Items, Item Drops, Weapon Type and Weather, and the cheats of every mod
folder. When there are both, the **Show** row at the top switches between the two lists (it opens on the cheat files);
cheats of both can be on at once. A cheat switched on applies at once and stays on after a restart. Turning **Cheats**
off stops every cheat and hides the tab; the ones chosen come back when it is turned on again (`cheats` in `xcx.ini`).

![The Cheats tab of the F1 menu: Turn all off with 2 on, then the cheats with their On and Off values.](images/cheats-tab.webp)
*The Cheats tab*

A cheat can also be on for this run of the game only: the controller button bound to X (left on an Xbox or
PlayStation pad in the Xbox layout, top on a Switch pad in the Nintendo layout; the cheat's description names it for
the pad connected) or a right-click on its row marks it **until restart** (shown under its On; on an Off cheat it
switches the cheat on as well), and the next start begins with it off. The same again takes the mark away, so it
stays on after restarts as before. On a row with several values (Movement Speed, EXP ...) the mark belongs to the
value that is on and stays when another value is picked; while the row is Off, the mark switches its first value on,
marked. Switching a marked cheat off and on again clears the mark. **Turn all off**, at the top of the tab, says how
many cheats are on in both lists and switches them all off when pressed twice within three seconds.

![The Infinite HP row, on, with until restart under it.](images/cheats-until-restart.webp)
*A cheat on until restart*

Cheats change the running game, and the game saves what it finds in memory. Back up your saves first.

## Built-in cheats

For the 2.0.0 update (build `EC4ED46BBC4A9EBB`) the recomp carries the community cheat list for 1.0.2, whose
addresses 2.0.0 keeps: codes by pspmaster, TomSwitch, ranma99vn, Nic87, zzpong and WiduraGoez, collected by Muezaa.
The names were cleaned up for the menu; the codes are unchanged, except four. Max Funds is the recomp's own: it sets
Funds to 99,999,999, the game's cap, once a save is loaded, and clears the register it used, so the cheats after it
write where they mean to (see Cheat files). Items Not Used Up in Battle or Upgrades also skips the two
stores after the count that empty the item's slot when the stack is no larger than the amount used, so a stack of one
(often the case with Skell battle items) stays as well. EXP x0.5, EXP x2 and EXP x3 are the recomp's own as well:
the EXP cheats' code with other multipliers. So is Hover in 0.5 m Steps: the code of Hover (on foot) with smaller steps
and a slow rise while the button is held. Bypass Ground Gear Level Requirement is new, and by Eaise. The list is `tools/data/cheats/EC4ED46BBC4A9EBB.txt`.
The runtime embeds it and every install builds its code cheats into the game, so they need no files and no extra
setup run. Values a cheat set stay where they are when it is switched off.

The other two, Silver Chests Always and Gold Chests Always, let the game roll the chest's color first. A gold or silver
chest draws its gear and key (precious) items from the enemy's row for that color, and a mission target can keep its
key item in one of those rows only. So a chest whose rolled row holds a key item keeps the rolled color, and every
other chest, a bronze one or no chest at all included, gets the cheat's color. The two share one row, so only one of
them is on; where `cheats-enabled.txt` names both (an older file), Silver Chests Always stays on.

Built-in cheats that set one thing to different values share one row, Off or one of them: Movement Speed, Hover, Soul
Voice Prompts, Affinity, Class Rank EXP, EXP, Damage Dealt, Enemy Stats, Chests Always, Drops Only and Ground Weapon
Type (Perfect Soul Voice changes other code and keeps its own row). Apart from the Hovers, only one cheat of a row can
act at a time, as they change the same game code. The row switches the cheats themselves, so `cheats-enabled.txt`
keeps naming them as before. Where it has more than one of a group on, the row shows the one that acts (see "Cheats
that change code" below for which one that is; of the Movement Speed cheats, the fastest), and picking a value
switches the others off. The Hovers can act together, which the row is there to prevent: they share the height they
hold, so with two of them on (an older file) each press moves by both steps, until a value is picked. A group whose
cheats are not all built in shows a row per cheat, each with its reason. The weather cheats keep a row each.

The button cheats act only while their buttons are held, and their names give the buttons their codes test:

- Hover: hold ZL to stay at the current height; while holding it, each press of B goes up a step and each press of X
  goes down one. Let go of ZL to drop. The row has two step sizes. The **20 m** values are the console cheats of the
  community list: one press moves 20 m, for crossing open country. **0.5 m Steps** (on foot) is for ledges, caves and
  rooms: one press moves half a meter, and keeping B or X held moves on at 2 m a second after about half a second, so
  a ledge 3 m up is six or seven presses or a hold of two seconds. Both move the same at every frame rate. The buttons
  are read 12 times a second, so press for about a tenth of a second: a shorter tap can be missed. The game goes on
  pulling the character down between frames, so they hang a little under the height that is held: 0.5 m at 30 fps,
  0.25 m at 60. It builds up over the first seconds off the ground, so the first press from the ground gains less than
  the ones after it. A Hover of a mod's cheat file shares the held height as well, so keep only one of them on.
- Moon Jump lifts while ZR is held, at the console's 90 m a second: a tenth of a second gains about 13 m, so indoors
  use Hover in 0.5 m Steps.
- Item cheats: open Intel > Inventory and put the cursor on the item (the code notes the item under the cursor).
  Change Item Quantity: hold ZL + ZR and push the right stick up (+1 about 12 times a second) or down; ZL + ZR + R3 + Y
  deletes the item. Augment slots: hold ZL + R3, then Y gives a weapon 6 slots and A gives armor 4; Y and A also do
  what they do on that screen. Custom Augments: hold ZL + ZR + L + R. The slot cheats also clear the item's current
  additional effects. The list shows the new count or slots once the cursor leaves the item and comes back.
- Skell Frame 4 Slots (ZL + L3 + Y) and Skell Model Excavator Lv60 (ZL + L3 + X) act on the Skell frame the cursor
  was last on.

## Cheat files

Cheats come in the Atmosphere text format, in the mods folder (`mods` next to `xcx.exe`, or `XCX_MOD_DIR`):

```
mods/
  My Cheats/
    cheats/
      EC4ED46BBC4A9EBB.txt   cheats for this build of the game
  cheats-enabled.txt         written by the menu: which cheats are on
```

`cheats-enabled.txt` holds one line per cheat that is on: the mod folder, a tab and the cheat name (`Built-in` is the
folder of the port's own cheats). A cheat marked until restart has a tab and `session` after its name; the game drops
those lines when it starts, before it reads the cheats (Reload cheats later keeps them). A build without the mark
reads such a line as a cheat it doesn't have, so the cheat is off there. A name that a cheat file repeats gets `#2`,
`#3` ... after it from its second cheat on, so each of them is switched on its own. To edit it by hand, close the game
first (or press **Reload cheats** afterward), keep the tab a tab and save it as UTF-8. A BOM at its start, CRLF line
ends and `#` lines are accepted. The menu rewrites the file when a cheat is switched, and then `#` lines are gone.

A file has a `[Name]` line per cheat, followed by lines of eight-digit hex words. All opcodes are supported. `{Name}`
marks a master code, which always runs. Sections without code, such as credits, are dropped.

A cheat file is named after the build of the game it is for: the first 16 hex digits of the build ID of `main`. For
the 2.0.0 update that is `EC4ED46BBC4A9EBB`, which the Cheats tab also shows. Files for other builds don't load,
because their addresses point at something else in this one. The 1.0.1 cheats that circulate for this game are in
that group, so their offsets have to be found again in 2.0.0.

Cheats run 12 times a second, as they do under Atmosphere. The cheats of one file share registers within each of those
runs: they start at 0, then the master codes run, then the switched-on cheats in file order. A register a cheat leaves
set is still set in the cheats after it, and an instruction or memory write (opcode 0) adds its offset register to the
address. Almost every cheat writes with offset register 0, so a cheat that leaves r0 set sends the writes of the later
cheats the interpreter runs (button cheats such as Hover and the item cheats) elsewhere, and they do nothing; the code
cheats the setup builds into the game don't go through registers. Clear such a register at the end of the cheat
(`400R0000 00000000 00000000`). `tests/cheats_registers_test.py` and `--probe-cheats` check the built-in list for
this. For a cheat file of a mod, `logs/xcx.log` says so once when a cheat's instruction write lands away from the
instruction it names (`an instruction write for main+0x... went to 0x... instead`), with the value the register held.
The static registers (opcode `C3`) keep their values from one run to the next and are shared by the cheats of one file
as well: the built-in Hover in 0.5 m Steps counts its runs in static register 0. Memory region 0 is `main`, and
pointers read from the game can be followed as they are. The pause and resume opcodes (`FF0`, `FF1`) do nothing. The
debug log opcode (`FFF`) writes to `logs/xcx.log` when its value changes.

A write to memory that can't be written is skipped and the game keeps running; the cheat's description then says so.

**Reload cheats** reads the files again, for adding or editing a cheat while the game runs.

### Cheats that change code

Most cheats for this game change its code (opcode `04000000` into `main`). On an emulator that works because it runs
the game's ARM code. Here that code was compiled to x86-64 during setup, so the setup builds such cheats into the game
instead: `tools/cheats.py` turns each one into a patch set that the Cheats tab switches on and off while the game runs.

- Put the cheat file in `mods/<name>/cheats/`, then run the setup again (Install or Update). It rebuilds the game with
  the cheats in; that takes a few minutes. A cheat added or edited later shows "needs the setup again" until then.
- Cheats that branch into a code cave (a "MUST BE ON" section that writes code past `main`) are supported: the cave's
  code is built in at the cheat's site, with its own branches (if/else, loops, more than one way back), `adrp`, and a
  call or a jump back out as its last instruction. A cave that ends by calling a function of the build it was written
  for, in place of the call it replaced, calls this build's function instead (Max Arts and Skills).
- A cheat may also write its cave into `main`'s data, past its code, together with the branch into it (the weapon
  editor of #681 puts its cave at `main+1744DA0`). The words its own branch jumps into, the written words that follow
  up to a `ret` or `b`, and the constants its literal loads read are built in as the cave; its other writes to the
  data stay data. A literal the cheat does not write reads the word `main`'s file has there. A branch past `main`'s code
  that the cheat writes no cave for is unavailable, with the address.
- A cave that loads a constant and adds it to a stored float it loaded from the same place (Moon Jump adds 3.0 to the
  leader's height) is taken to step once per frame, as written for the console's 30 fps. The setup scales that constant
  by 30 / the frame rate, so Moon Jump lifts as fast per second at 60 or 120 fps as on the console. The setup goes by
  the shape of the code alone, so a cave of that shape on code that runs once per event, not per frame, is scaled too.
  It costs seven instructions each time the cave runs. Hover is not affected: its steps up and down come from the cheat
  interpreter, which runs 12 times a second at any frame rate.
- Button cheats (`8` opcode around the code writes) act only while their buttons are held. A cheat that waits for
  L + R + ZL + ZR together (Custom Augments) gets them: while it is switched on, holding the four does not open the
  Quit Game prompt, which would keep them from the game and the cheats.
- Cheats that mix code changes with other opcodes (button conditions, data the cave and the cheat share, such as
  Hover or the item cheats) run in the interpreter, which keeps their code changes aside: each state of the
  code they can write is a patch set, and the one that matches what the cheat last wrote is on.
- A cheat the setup can't build in shows as unavailable, with the reason: a call in the middle of a cave, code changes
  with too many states, or a change to an instruction one of the port's own hooks needs. Only that cheat is
  left out.
- Two cheats of one file that change the same instruction, each with its own words (Infinite HP and Infinite TP both
  branch into one code cave and fill in their own store there), get a combination set too: while both are on, it runs
  the cave with both changes. Cheats of two different files never combine.
- Cheats that change the same instruction and can't act together are one choice in the menu: switching one on
  switches the others off, and each one's description names them. That covers changes that disagree on a word
  (Damage Dealt x4, Damage Dealt x16 and One-Hit Kill set one multiplier; the steps of EXP, Affinity, Enemy Stats,
  the weather and the forced weapon types) and cheats of different files on the same instruction. Where
  `cheats-enabled.txt` has more than one of them on (an older file, or one edited by hand), the one that already ran
  stays on and the others are switched off: the earliest in the cheat files (the built-in list first, then the mod
  folders by name). Of Damage Dealt x4, x16 and One-Hit Kill, Damage Dealt x4 stays. A cheat switched off this way
  wins no later pair: where A clashes with B and B with C, but A not with C, A and C stay on. A cheat is on or off as a
  whole, as the menu shows it, so one that changes more code than it shares stops acting there too: a cheat that acts
  in part is neither of the two. Of the built-in pairs, only Enemy Stats x3 changes code that x0.5 and x2 leave as
  the game has it: the low half of the stat multiplier. With x3 and one of them on, the game ran that one's multiplier
  0.4% too high; now it runs it exactly. Every other pair acts as before. A group row also names the cheats outside
  the group on its code (a mod's copy of one of them, say). Button cheats aren't counted: they act only while their
  buttons are held.
- The setup lists what it built in `build-cache/cheats.status` next to `xcx.exe`.

The 1.0.2 cheats work on 2.0.0: their addresses are the same. Rename the file to `EC4ED46BBC4A9EBB.txt`.

## Checks

`xcx.exe --probe-cheats` runs the format and the interpreter against a buffer and needs no game files.

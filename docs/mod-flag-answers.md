# Flags the runtime answers, and options for features

A feature built into the recomp and switched on by a mod ([mod-state.md](mod-state.md), "Features of the runtime that
mods switch on") often needs to talk with the mod's data: a mission offered only while the feature says so, a scene
the feature wants to hear about, a number the mod picks for the feature. The game already has one channel that every
table and script reaches: its flags. So the runtime can answer flags and hear them being set, and a mod can give the
features it names options in `mod.json`.

Code: `runtime/mod_state.c` and `runtime/mod_state.h` ("Answered and heard flags", `mod_state_option`). The game side
is the same flag test and set hook the mod state uses (`recomp/mod_state.py`).

## Answered flags in mod.json

A flag the mod declares with an `answer` is never stored. Every test of it gets the answer, and a set of it goes to
the feature behind the answer (or nowhere). The mod and the feature here are made up:

```json
{
  "id": "traveling-cook",
  "version": "1",
  "features": ["example.cook"],
  "requires": ["flag-answers"],
  "flags": [
    { "name": "never-shown", "type": 1, "answer": "never" },
    { "name": "hide-stall",  "type": 1, "answer": "example.cook.hide" }
  ]
}
```

- `"never"` always reads 0 and `"always"` always reads 1.
- `"<feature>.<name>"` reads what the runtime feature that registered that answer gives (`mod_state_answer`). An
  answer no feature of this build registered reads 0, logged.
- `"@setting:<field>"` or `"@setting:<field>=<option>"` reads the mod's own settings page at every test (say
  `"requires": ["setting-flags"]`; [mod-settings.md](mod-settings.md), "Conditions that follow a setting"). In a table,
  a cell holding the same `@setting:` text is this flag's number.
- Any other `answer` (a name this build can't use, a number, `null`) still makes the flag answered: it reads 0 and is
  never stored, with a log line. The rest of the `mod.json` is read as usual.
- A flag named like a region's discovery flag (`discovered/<region>`) gives its answer to the region's own discovery
  flag too, as the two share one value ([mod-state.md](mod-state.md)).
- The flag still gets its number from the mods' flags ([mod-ids.md](mod-ids.md)) and is used in tables by name
  (`"@flag:hide-stall"`), so the game's own flags stay untouched.

**Why an answered flag, not a flag that is just never set.** A flag the mod never sets reads 0 only as long as
nothing is stored at its name or number. Numbers are handed out per install and an off mod's numbers can go to
another mod ([mod-ids.md](mod-ids.md)), and the mod state keeps values by name, so an older version of the mod that set
the flag, or another mod that had the number, could leave a 1 there. An answered flag never reads what is stored at its
name or number.

**Say `"requires": ["flag-answers"]`.** A build without answered flags doesn't know the `answer` key, so it would keep
such a flag as a plain flag, with every set stored and read back. A mod that uses `answer` or `options` names the
capability `flag-answers` ([mod-state.md](mod-state.md), "Mods that need a capability"): a build without it, 0.2.0 and
0.2.1 among them, leaves the mod out and says why in its list of mods.

The game's conditions (`FLD_ConditionList_Flag`, checked through `FLD_GameCondition`) read flags at every check, so
a condition on an answered flag follows the answer at its next check, without a restart. A mission already taken
should not depend on a flag whose answer can change: use such a flag on the condition that offers the mission.

## Options for features

A mod can give a feature it names numbers of its own:

```json
"features": ["example.extra-rules"],
"options": { "example.extra-rules": { "pace": 0.5, "caps": [600, 800], "seed": null } }
```

- Each option is a number, a list of up to 16 numbers, or `null` (the mod turns that part of the feature off; `[]`
  reads the same), or `"@setting:<field>"`: a value the player picks on the mod's settings page
  ([mod-settings.md](mod-settings.md), "Feeding a feature"). Up to 32 options per mod, counted before the ones for features it doesn't name are left out. A key
  given twice counts once, with its last readable value.
- Only the options of the mod that owns the feature count (the highest in the priority list that names it), even for
  keys only a lower mod gives. An option for a feature the mod doesn't name is left out, logged.
- The feature reads them with `mod_state_option` and checks the values itself; one it can't use stays at the
  feature's default, logged.
- Options are only tuning, so one this build can't read is left out with a log line, and the rest of the file is read
  as usual: a value that is not a number, a list of numbers or `null` (a string, an object, a number too large or too
  long for it), a list longer than 16 numbers, options past 32, a feature id that breaks the mod id rule, a key longer
  than 31 bytes. Only text that isn't JSON makes the `mod.json` unreadable, as always.

## For runtime code

`runtime/mod_state.h`, "Answered and heard flags". Registrations are made at boot and never taken back; each call
returns 1 when registered, and one past its limit is refused with a log line.

| Call | What it does |
|---|---|
| `mod_state_answer(name, get, set)` | registers the answer `name` (`<feature>.<what>`) for mod.json's `answer`. `get` gives the value (0 from it, or none registered: the flag reads 0); `set` hears each set of such a flag, which is never stored. Up to 16. |
| `mod_state_flag_hook(get, set)` | hooks every mod flag without an answer by owner and name (the Collectopedia marks, `collect/<row>`, and `_undeclared` flags included): `get` may answer one, `set` may take a set (then it is not stored). The first hook that answers or takes it counts. A mod flag is a whole number whatever its type. Up to 4. |
| `mod_state_game_flag_hook(type, id, get, set)` | a game flag (below `0xC000`): `get` may answer the game's flag test in place of the stored value, cut to the flag's width for types 1 to 16 (the type is its bits); `set` hears every set before the game stores and notifies it as always. With several on one flag, the first `get` that answers counts and every `set` hears. Up to 16. Works with the mod state off. |
| `mod_state_option(feature, key, v, cap)` | an option of the mod that owns `feature`: how many numbers (0 for `null`), or -1 when it gives none. An `@setting:` option is looked up on the mod's settings page at each call. |

The callbacks run on the thread that tests or sets the flag, without the mod state's lock, so they may call the other
functions of `mod_state.h`. Keep them short: the game tests flags many times a frame. A `set` must not set the flag it
is hearing (that set would come back to it). A feature answering per save reads `mod_state_loads()` to know when the
save changed.

## Cost

- A test or set of a game flag no hook names: one bit test in a table of 8 KB (one load) after the one comparison
  from before.
- A game flag a hook names: a pass over the hooks (16 at most) and the hook's own work.
- A mod flag that is stored, with no flag hook registered: as before ([mod-state.md](mod-state.md), "Cost"), in one
  hold of the lock. With flag hooks, or for an answered flag: a second short hold of the lock and a pass over the
  hooks (4 at most) or the answers (16 at most).
- A flag answered by `@setting:`: a second short hold of the lock and a pass over the enabled mods (to find the mod's
  folder), then the settings pages' own lock, a pass over the mods they have looked at (512 at most) and over the
  page's fields. The page is read from disk when the mods are read, not at the first test.

## Limits

- Only reads and writes that go through the game's flag test and set (main+0xc96d0, main+0xc94a0) are answered and
  heard. The conditions and the event scripts' flag calls do.
- With the mod state off (`XCX_MOD_STATE=0`), mod flags reach the game's own storage, answered ones too; game flag
  hooks still work.
- An answered game flag's stored value stays the game's: the save keeps what the game set, and a build or a session
  without the hook reads that.
- mod.json can declare answers for mod flags only; a game flag is hooked from runtime code.

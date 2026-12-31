# Lua source mods

You can enable unpacked Lua packages that use the logging/lifecycle interface below. Each package runs in its own Lua state and has a page in the Mod Catalog (F1 > **Mods**), with its host-owned status and, on the **Settings** tab, its script-declared settings. Networking, direct game-state access and gameplay ticks remain unavailable; with `api=2` a package hears game events and asks for actions through the host (below). Releases 0.2.0 and 0.2.1 have only `api=1`: `api=2`, `mod.json` scripts and version 2 settings pages need 0.3.0 or newer. They also run at most 16 Lua mods, and a 17th ID in `enabled.txt` turns them all off there.

## Package and activation

Put packages in `mods/` beside the executable, or set `XCX_MOD_DIR` to an explicit absolute installation directory. Packages must remain separate from profiles, saved settings and logs. Only IDs listed in `enabled.txt` are executable. Optional `catalog.txt` uses the same bounded ID-list format to display installed but disabled packages; disabled source is never read. There is no directory scan.

```text
mods/
  enabled.txt
  example.status/
    mod.ini
    main.lua
```

`enabled.txt` contains one ID per line. Empty lines and lines starting with `#` are ignored; LF and CRLF are accepted. Whitespace is otherwise significant. Removing an ID disables that package on the next launch. Duplicate IDs are rejected. Limits: 32,768 activation-file bytes (the same for `catalog.txt`) and 64 distinct enabled IDs. Past 64, the first 64 in the file load and the rest stay off, each named in the log; the Mod Catalog and XCX Setup refuse to turn on a 65th and name the ones a hand-edited list leaves off. A `catalog.txt` entry that is off takes a row only while fewer than 64 packages are listed. Why 64: [mod-logic.md](mod-logic.md), "How many Lua mods". Invalid individual IDs do not prevent unrelated packages from loading.

IDs start with lowercase a–z and contain only lowercase a–z, digits, `.`, `_` or `-`, with at most 64 bytes. They are installation identities, not labels or paths. A package must have these files with exactly these names. Linux opens fixed components relative to directory handles, rejecting symlinks and non-regular files. The explicit installation root is trusted; do not update its contents while the process is running.

`mod.ini` is a strict UTF-8/ASCII key/value format, with no sections, escaping or whitespace trimming. Values shown below are required except `requires`, which may be absent or empty. Optional `name` is a display label of at most 96 bytes. Duplicate/unknown keys, NULs and incompatible values reject the package. Maximum manifest size is 4,096 bytes.

```ini
id=example.status
api=1
language=lua55-basic-v1
version=0.1.0
requires=
```

`id` must match the enabled ID/directory. `version` is three dot-separated numeric components, at most 31 bytes. `api` is `1`, or `2` for the game events and actions below; `language` is exactly `lua55-basic-v1`. Required packages are comma-separated IDs in `requires`, without spaces or duplicates, up to 16. V1 has no dependency version ranges: release/package compatibility beyond the host API/language must be documented explicitly by package authors. Required packages are not downloaded for the player, and there is no inter-mod service bus.

`main.lua` is at most 65,536 bytes and is loaded in text-only mode. Bytecode and native Lua modules are unavailable. The native host validates enabled packages and reads source into owned snapshots before executing any script. Parsing/execution use those bytes, not a later filesystem read. An update from the Mod Catalog starts the script again when its bytes changed, if it can switch in play (below); a script replaced by hand is read at the next start, or the next time any mod is turned on or off in the game.

## Lifecycle API

```lua
return {
  init = function()
    host.log('initialized ' .. host.id)
  end,
  events = {
    ['host.started'] = function(event)
      assert(event.api == 1 and event.phase == 'startup')
      host.log('host startup event received')
    end
  },
  shutdown = function()
    host.log('shutdown')
  end
}
```

All three callback fields and the `events` table shown above are required. Unknown event names are rejected. `host.id` is the package ID; `host.api` is the package's api, `1` or `2`. The host retains each callback in an owner-scoped registry reference. Changing the original descriptor later does not replace a registered callback. Shutdown is captured before other fields so partial discovery/init failures can still clean up when that function was captured successfully.

`host.started` is delivered once after mod initialization, before guest boot. Its API number and phase are copied into a fresh per-mod Lua table. Mutating it affects only that state. It means that the host mod layer started, not that the game world, renderer or a guest thread is ready. It is not a gameplay update callback.

`host.log(string)` accepts at most 256 bytes, with 16 printed messages per mod lifetime. The host adds identity/phase and sanitizes control characters. Oversized messages fault the caller; excess message count is suppressed. Errors are reported individually with bounded text. No arbitrary printf arguments or private engine objects cross this interface.

Initialization order is topological, with lexical ID tie-breaking. Missing/disabled/rejected dependencies and cycles quarantine affected packages, preserving unrelated valid ones. Failed initialization prevents dependent startup. A later event fault prevents that mod and its dependents from further event delivery. A fault in a game event (`api=2`: an error, or a handler past its step budget)
lasts until the next save load: the game's outcome was never changed by the mod, the mod's page shows why it stopped, and
from that load's `game.save.loaded` event on it hears game events again; events from before the load never reach it. What it registered at start stays off until
the next start, or until the mod is turned off and on if it can switch in play (below). Cleanup still runs in reverse initialization order, including captured cleanup after partial initialization. No callback retry or transactional rollback is promised.

## Game events and actions (api=2)

A package with `api=2` also hears the game's events and can ask for actions ([mod-logic.md](mod-logic.md)). `api=1` packages see none of this, and `game.` event names are rejected for them.

```lua
local visited, done = {}, false
return {
  init = function() end,
  events = {
    ['host.started'] = function() end,
    ['game.save.loaded'] = function(e) visited = {}; done = host.flag('wanderer') == 1 end,
    ['game.zone.entered'] = function(e)
      visited[e.zone] = true
      local n = 0
      for _ in pairs(visited) do n = n + 1 end
      if n == 5 and not done then
        done = true   -- host.flag shows the new value only once the action is applied
        host.action.flag('wanderer', 1)
        host.action.toast('Wanderer: five areas')
      end
    end,
  },
  shutdown = function() end,
}
```

- **Events** are the ones in [mod-logic.md](mod-logic.md) with `game.` in front (`game.enemy.defeated`, ...). The
  handler gets a fresh table with `name`, the event's fields, `seq` and `time`. The game thread copies each event into
  a bounded queue and wakes the mod thread only if that needs no wait; when the queue is full, new events are dropped
  and the log counts them. Each game event has its own step budget, shared by the mods that hear it ("Execution and
  lifetime").
- **`e.seq`** counts the events of that name since the game started, from 1, dropped ones included. A jump in it means
  the mod missed some: a full queue, or a time it was stopped. A handler cut short for the shared step pool did get its
  event (no jump); its **Settings** tab says how many it missed that way. **`e.time`** is when the event
  happened, in milliseconds on a steady clock (not the time of day, and not the save's play time); only differences
  between two events mean anything.
- **`game.save.loaded`** also carries `saved_version`: the package's version when that save was last written, or `nil`
  when the save has nothing of the package's (a New Game, or a save made without it).
- `host.action.flag(name, value)`, `host.action.give(type, id, count)` and `host.action.toast(text)` queue an action.
  `true` means the action was accepted, not that it is done: it is applied on the game thread at a later safe point,
  and may still be dropped there (a save load first; the log says so). `false` means it was refused at once (not
  declared, a bad value, queue full, a game build other than 2.0.0); the log says why.
- `host.action.tutorial()` asks for the package's tutorial (`"tutorial"` in its `mod.json`,
  [tutorials.md](https://github.com/jmars125/xcx-recomp/blob/master/docs/tutorials.md#from-any-mod)). It opens once in a save, when the field is free; asking again does nothing.
  `false` means no save is loaded or the package was refused.
- `host.answer.set(question, number)` answers a question the game asks mods, such as `chest-bonus` (the list is in
  [mod-logic.md](mod-logic.md), "Answers"). The answer stands until the next `set`, also across a save load, so set it
  again in `game.save.loaded`, not only in `init`: a mod that stopped with an error and runs again after a load has none,
  and in `init` at the game's start a package whose `mod.json` has `requires` is not let in yet (`false`). While the mod's data half is
  switched off its answer is left out. Switched on again, a script that started anew has none until its next `set`; for one
  that waits for the next start (under "Turned on or off while the game runs") the last one counts. A mod without a data half answers until the next start.
  `true` means it was taken; `false` that it wasn't (the mod's data half is switched off, or no room). A question this
  build doesn't ask is an error: check `host.has('answer.chest-bonus')` first. A handler runs a moment after its event,
  so a number that must count for that very defeat belongs in rules.
- `host.flag(name)` reads a flag the package's `mod.json` declares; `nil` when there is no such one. A mod's own
  `host.action.flag` shows in `host.flag` only once the action is applied, so keep what a handler just decided in a
  Lua variable too (as `done` above).
- `host.has(name)` says whether this build has a capability: `game.<event>`, `answer.<question>`, `host.<call>`
  (`host.action.give`, `host.log`) or a
  field added after the event first shipped (`event.seq`, `event.time`, `save.loaded.saved_version`, `enemy.defeated.own`). A mod written for
  a newer build asks before it uses what it needs.
- `host.limits` holds this build's limits as numbers: `mods`, `memory` (bytes per mod), `memory_total` (all mods), `steps_per_call`,
  `steps_per_event` (with one listener), `steps_floor` (added and kept back per listener), `event_queue`,
  `action_queue`, `actions_per_frame`, `toast_bytes`. They may change in any build; read them instead of copying the
  numbers in these docs.
- `host.value(name)` reads a value of the rules in the package's `mod.json` (`"logic"`, [mod-logic.md](mod-logic.md),
  "Rules"); `nil` when its rules have no such value or none loaded. It reads the value as it is when the handler runs,
  which may already count later events: the rules run on the game's thread as each event fires.
- Numbers are whole, 0 to 4294967295; anything else is an error.

### What a mod may rely on

These rules let the engine change how it runs handlers (more threads, batching, waiting out a load) without breaking
mods. Write against them, not against what one build happens to do:

- **Each mod hears its own events in the order they happened.** Nothing is promised about when (not the same frame,
  not before the next event), nor about the order between different mods. The order on the **Load order** tab decides only where two
  mods write the same thing (a setting, a file patch, an answer).
- **An event carries what a handler needs to judge it.** A read inside a handler (`host.flag`, a value) is the game as
  it is now, not as it was when the event happened.
- **Actions are requests.** They are checked, queued and applied by the game; a return value of `true` means accepted.
- **Lua state may restart at any save load.** Today a state lives until the mod is turned off or the game closes, but a later build may start
  a mod's script again at a save load (to recover it after a fault, or to free memory). Keep what must last in the
  mod's flags, and rebuild the rest on `game.save.loaded`.
- **What a mod listens for is fixed by the end of `init`.** The `events` table is read once, when the package starts.
- **A handler is a function today.** A later build may also accept a table in its place (a filter, a batch of events,
  how soon the mod needs it); a function keeps meaning what it means now. Return values from handlers are reserved.
- **Limits are current values.** The numbers in these docs and in `host.limits` may change in any build.
- **Logic that co-op shares uses closed inputs only:** event fields, host reads and the mod's own stored values. No
  wall clock and no `e.time` (each game has its own), and no randomness of its own; a later build adds a roll the
  deciding game makes.
- **Event names, fields and host calls are only ever added.** `api` changes only for a break. An `api=2` package that
  listens for a `game.` or `host.` event this build lacks still runs: the log and its **Settings** tab say it needs
  a newer build, and that handler never runs. Any other unknown event name rejects the package.
- **Reserved names:** IDs and names starting with `game.`, `host.`, `xcx.` or `_`, and `mod.<id>.` for a mod's own
  later use, are kept for the host.
- **Pick an ID as `author.mod`** (`example.status`, `techno.stamps`). The ID is the mod's folder and the key its
  saved values and region numbers are filed under, so two mods with the same ID can't both be installed and
  the second takes over the first one's saves. Plain IDs still work, and a published mod keeps its ID: renaming it
  cuts it off from what it saved.
- **Versions** are three numbers, `major.minor.patch`. A mod that changes what it stores compares `saved_version` on
  `game.save.loaded` and moves its values forward.

### Author mode

F1 > Advanced > Diagnostics > **Script mod author mode** (off by default, applies after a restart) runs script mods under
everything the rules above leave open, so a mod that leans on one build's habits shows it on the author's own PC first:

- **The order between mods is shuffled at every event.** Each mod still hears its own events in order.
- **Events are held back** a random while after the game fired them (up to a quarter of a second today, plus the mod
  thread's next wake-up), in order.
- **Each script starts again at every save load.** Its Lua state is closed, and the script runs again up to the end of
  `init` (not `host.started`) before `game.save.loaded` reaches it. What `init` registered the first time (settings,
  menu entries, online add-ons) stands; a second registration changes nothing, raises no error and, where a call
  answers, answers `true`. A script whose `init` fails when it starts again stays off until the game restarts, or the mod is turned off and on if it can switch in play. The
  restart comes with the save load event, so it happens while at least one mod has a game event handler.
- **A game event handler gets only the floor of steps** (`host.limits.steps_floor`; `host.limits.steps_per_event`
  says so in this mode), each its own, whatever the mods before it left. One that needs more stops, as past any
  budget, and is back at the next save load. Other handlers (`host.started`, `settings.changed`, `ui.action`,
  `provider.event`) keep their usual budget.
- **`e.seq` skips numbers** now and then, as when the game's queue was full and events were dropped.

F1 > **Mods** says when it is on, and the log says so at start (with the seed it used) and sums up what it did when
the game closes. Leave it off for play: it is meant to be harsh.

A package may also be described by the `mod.json` in its folder instead of `mod.ini`, so one folder holds the mod's
data and script:

```json
{"id": "wanderer", "version": "1.0.0", "name": "Wanderer", "script": "main.lua",
 "flags": [{"name": "wanderer", "type": 1}]}
```

The folder has no `mod.ini`. `script` names the Lua file (lower-case letters, digits, `_` and `-`, ending in `.lua`), or a WebAssembly module ending in `.wasm`
([wasm-mods.md](https://github.com/jmars125/xcx-recomp/blob/master/docs/wasm-mods.md)).
`id`, when given, must be the folder's ID; `version` is three numbers, or one (`"2"` reads as `2.0.0`); `name` is
the display label; `api` is `1` or `2` and defaults to `2`; `coop` is `"shared"` (the default), `"local"` or `"never"`. Only these
top-level members are read; strings with escapes are refused. The package is still enabled through `enabled.txt`; the Mod Catalog and XCX Setup list it as a Lua
mod (as a game-file mod when the folder also has a `romfs` folder), and turning it on or off there switches its script
(`enabled.txt`) and its data (`romfs-enabled.txt`) together. Actions are refused, and no game event is heard, while the
folder is left out as a data mod (its `requires`, `game_versions` or all or nothing; `docs/mod-state.md`), so a mod is
never half on. A mod with both a script and a `romfs` folder needs a `mod.json`: with a `mod.ini`, only its `romfs`
folder is switched on. A mod whose data needs its script puts `"requires": ["game-events"]` in its `mod.json`, so
a build without game events leaves its data out too.

**Turned on or off while the game runs**, the script of such a mod starts or stops at once, as its rules, drawing,
page and settings do. No other mod notices.

- On: its script runs from the first line, `init` and `host.started` as at a start. With a save loaded it then hears
  `game.save.loaded` for it, so a mod that sets itself up there needs nothing more.
- Off: `shutdown` runs, then its variables and settings page are gone. What it keeps in flags stays with the save, and
  its settings in `mod-settings`.
- On again, or updated in the mod catalog with another script: a new start, with nothing left from before. An update that
  adds a part for the start only stops the script until then, and a mod that was already on when the game started gets its
  update at the next start.

The script waits for the next start when a part of the mod can only be set up there:

- one of the folders `romfs`, `cheats`, `variants`, `minimap`, `mapscreen`, `collectopedia` and `native`, or a `provider.ini`;
- a `mod.json` key other than `id`, `name`, `version`, `author`, `description`, `scope`, `coop`, `requires`,
  `game_versions`, `all_or_nothing`, `flags`, `settings`, `was`, `logic`, `draw`, `menu`, `script`, `api`, `card`, `applies`,
  `depends`, `conflicts`, `tutorial`, `credits`, `saves_need` and `positions`: also one this build does not know;
- `"api": 1`, a `mod.ini`, or a mod that started with the game and needs this one;
- a script that calls `host.menu.register` or `host.online.register_addon`.

Started in play, those two answer `nil, "unavailable"` and the script stays off until then.
Turned off, such a mod keeps running until the next start, hearing no game event, and its actions are refused. The
mod's page in the [Mod Catalog](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-catalog.md) says which of the two it is.

`coop` says whether the mod changes what two games in co-op must agree on. `"shared"`: it does (flags, items, rules),
so both players need it. `"local"`: nobody else needs it (a toast, a log, a count only this player sees), so
co-op may leave it out of what the two games compare. `"never"`: the mod isn't for co-op, and while
it runs its game makes and joins no room ([mod-catalog-cards.md](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-catalog-cards.md#a-mod-that-isnt-for-co-op)). A `mod.ini` package says the same with
`coop=shared`, `coop=local` or `coop=never`. Any other value rejects the package.

### Feats

An `api=2` package can put records of its own on the Feats screen (`docs/mod-logic.md`, "Feats", which also says how
they are kept and what happens when the mod is removed). `host.feats.register` declares them, once, in `init`:

```lua
host.feats.register {
  title = 'Wanderer',
  records = {
    { id = 'warps', name = 'Fast travels', desc = { en = 'Times you took the quick way.', de = 'Schnellreisen.' },
      goals = { 10, 50, 200, 500 } },
  },
}
```

- `host.feats.add(id, n)` adds to a record; `host.feats.raise(id, value)` keeps the higher of the two, for a best.
  Both return `false` when the package declares no such feat (and for a data mod that is left out).
- `compact = true` beside `title` gives the section one-line cards.
- A text is a string (English) or a table of languages with `en` among them. A mistake in the registration, an unknown
  key included, fails the package as any other error in `init` does.
- A count reported while no save is loaded, or still waiting when another save loads, is dropped. Reset a running
  count on `game.save.loaded`.
- A package whose `mod.json` declares `"feats"` in its `"logic"` uses that declaration; the script's `add` and `raise`
  count toward the same ids.

[examples/mods/feats-example](../examples/mods/feats-example) is a whole mod with three: enemies defeated, fast travels and the longest
run without the party falling.

## Language profile

The game statically embeds Lua 5.5.1 with the recorded upstream fixes in `deps/lua/`. Compared with the tiny standalone PoC, this profile adds a reviewed subset of standard facilities:

| Group | Available names |
|---|---|
| Base | `assert`, `error`, `ipairs`, `next`, `pairs`, `select`, `tonumber`, `tostring`, `type`, `_VERSION`, `_G` |
| `string` | `byte`, `char`, `len`, `lower`, `reverse`, `sub`, `upper` |
| `table` | `concat`, `insert`, `pack`, `remove`, `unpack` |
| `math` | `abs`, `ceil`, `floor`, `max`, `min`, `sqrt`, `huge`, `maxinteger`, `mininteger`, `pi`, `tointeger`, `type` |

String method lookup uses the same restricted string table. Pattern operations, `dump`, `rep`, `table.move`, sorting and random facilities are not exposed. There is no `os`, `io`, `package`, `require`, `load`, `loadfile`, `dofile`, `debug`, `coroutine`, `collectgarbage`, `pcall`, `xpcall`, metatable API or native module loader.

The bootstrap opens libraries only inside a protected call and installs whitelisted tables before script execution. Lua's math bootstrap creates internal random-state userdata without a finalizer; no userdata or finalizer construction facility is exposed to scripts. String metatable setup is host-owned. The allocation-failure suite covers this larger bootstrap; adding libraries or user finalizers requires another protection/closure audit.

## Execution and lifetime

All Lua calls run on one dedicated host thread. The game/render/input threads do not enter Lua. Package snapshots are owned by the host until the worker has finished. Callback references remain owned by their state until close; a state is closed after its last event: when its mod is turned off, or once event delivery stops. No Lua call occurs while the coordinator lock is held.

Experimental limits for this initial interface (current values; scripts read them in `host.limits`):

- 1 MiB retained Lua payload per mod, including parser/bootstrap allocations, and 32 MiB for all mods together (an allocation past either fails the same way). Shrunk blocks remain charged. Native stacks, allocator headers, snapshots and logging buffers are outside that payload count.
- 20,000 Lua instructions per protected call, in 100-instruction hook intervals.
- Per event, a pool of 24,000 instructions plus 1,000 per mod that hears it, shared by those mods, including a 100-instruction reservation per callback for hook tails. The mods before a listener can't use the 1,000 kept for it and for the ones after it, so a handler that stays under 900 (the 1,000 less the 100 each call is charged) is never cut short however many mods hear it. Each event, settings action and provider call gets its own pool; a burst of game events doesn't share one. `host.started`: one pool a batch, and a mod starts only while a whole call's 20,000 are left; the rest wait for the next batch after a 1 ms sleep, so none is cut short. Game events: a recipient cut short is counted on its **Settings** tab.
- When what a mod may use runs out mid-callback, it is to blame only if it used more than its fair share (the pool divided by the mods that hear the event, less the 100 reservation): it faults. Within its share it is cut short without a fault, and its **Settings** tab says how many events it missed and which mod used the most; that mod's **Settings** tab says others missed events because of it. Partial effects of a cut or faulted callback are not rolled back. The settings queue holds 32 actions, coalesces by mod/field, and processes at most eight per batch. Queue overflow rejects the new action visibly. Unstarted actions defer.

The instruction hook cannot preempt parsing, garbage collection, native library work, allocation or blocking logging. The limits are not hard wall-clock/RSS limits, a complete security sandbox or crash recovery. Pure Lua source portability also depends on the supported language/API profile; it does not make native providers portable.

Ordinary interactive game launch starts this layer after early guest-address reservation and settings/log setup, before `rt_boot`. Selftest, explicit probe/boot modes, screenshot and timed-test launches do not load packages. With no valid enabled packages, no mod worker or Lua states are created.

Normal `plat_exit(0)` stops delivery, cancels unstarted delivery, wakes/joins the worker, runs bounded cleanup, closes states and releases snapshots. Concurrent shutdown callers are serialized. A stop request originating on the mod worker never waits for itself. The exposed Lua API cannot request process exit. Nonzero/fatal exit paths bypass mod cleanup so crash reporting never waits on the mod lock. Forced termination and arbitrary native crashes do not guarantee cleanup. A blocked native call can delay graceful shutdown.

## Update and platform boundaries

Close the process, replace only package files and restart. Supported script-only updates require no executable relinking, generation or native compilation. New host services require a native rebuild; new verified game hooks may additionally require regeneration. Nothing watches the files for changes. The Mod Catalog and XCX Setup install and update packages from the mod library; unpack a Lua mod from anywhere else into `mods/` by hand. A script changed by hand applies the next time a mod is turned on or off in the game (as above), or at the next start.

Keep profile/save/settings/log paths out of package update operations. Existing save-flow tools are unchanged. Python is used by development/build tests, not by the running mod loader.

## Settings interface v1

Each mod may call `host.settings.register` once during `init`. Registration validates and copies the page; later Lua-table mutation cannot change it. A page has `version=1`, stable `id`, `title`, and 1–8 `fields`. IDs follow the package-ID alphabet and 64-byte limit. Labels/titles are valid UTF-8, at most 96 bytes, without control characters. Duplicate field/option IDs are rejected.

```lua
host.settings.register {version=1,id='preferences',title='Preferences',fields={
  {id='hints',label='Show hints',type='bool',default=true},
  {id='amount',label='Amount',type='integer',min=0,max=100,default=25},
  {id='theme',label='Theme',type='enum',default='calm',options={
    {id='calm',label='Calm'}, {id='bright',label='Bright'}}}
}}
local hints = host.settings.get('hints')
```

Integers must be Lua integers within ±1,000,000, with valid min/max/default. Booleans require actual Lua booleans. Enums have 2–8 options and a default matching a stable option ID. `host.settings.get(field_id)` reads only the calling mod's current typed value; unknown fields fault the caller. No shared mutable table, engine pointer or widget object is returned.

The optional descriptor callback `events['settings.changed']` receives a fresh copied table `{page=page_id, field=field_id, value=typed_value}`. Enum values are symbolic IDs, never display labels or positions. This runs on the existing dispatch thread under the same instruction/memory limits. The host applies and attempts to save the validated value before the callback; callback failure does not roll it back. A fault quarantines the mod and dependents, retains the page layout and diagnostic, and disables its settings.

Rendering copies native snapshots and queues actions; it never enters Lua. Actions carry generation/session tokens and stable mod/field IDs. Leaving F1 > **Mods** for another tab of the menu, closing the overlay, entering text input, losing the renderer or shutting down cancels unstarted actions. An already executing action may finish. Wait for the save acknowledgement before leaving the page. Turning a script on or off in the Mod Catalog applies at once where it can (see "Turned on or off while the game runs"); a change made in XCX Setup while the game is open comes in when a mod is next turned on or off in the game, or at the next start.

Settings live beside the executable in `mod-settings/<mod-id>.ini`, independently of an overridden package root, profiles and account IDs. The bounded version-1 format uses typed values and stable enum IDs. A stored value of the wrong type, out of range or there twice returns only its own field to the declared default, with a visible note that counts them; a file that can't be read or isn't version 1 leaves every field at its default. Startup does not overwrite the file, and every save that would lose something of it first keeps the file as a copy: `<mod-id>.ini.bak`, then `.bak2` up to `.bak9`. Missing fields use current defaults, existing valid values survive default changes, and the lines of removed fields stay in the file while they fit in its 4 KB. Renaming a field creates a new identity, unless the package's `mod.json` [names the old one](mod-settings.md#renaming-a-setting), which works for a page registered here too. Enum reordering preserves the symbolic choice.

Each save writes a temporary file and atomically replaces the previous file. Failure preserves the previous file, retains the session value and displays a warning. Close the process and replace only package files when updating scripts: settings, profiles and logs remain outside that operation. See [compatibility and platform limits](mods/04-compatibility.md) for validation and platform limits.


## Settings interface v2

`host.settings.register{version=2, ...}` takes the version 2 page: everything version 1 has, plus descriptions,
sections, translations, `applies` and `shown_when`. It is the same page a game-file mod declares in its `mod.json`,
checked by the same rules, so its format is in [mod-settings.md](mod-settings.md); in Lua it is a table of the same
shape (`{version=2, id='options', title='Options', sections={...}, text={fr={...}}}`, keys with a dash written
`['x-note']=...`). Version 2 refuses keys it doesn't know, where version 1 ignores them. Pages may have actions, as in
version 1.

- A next-start field is saved when the player changes it, but `settings.changed` is not sent for it, and
  `host.settings.get` gives the value it had at this start until the next one.
- When the mod's folder also has a `mod.json` with a page, `register` is refused ("this mod's settings come from its
  mod.json") and `host.settings.get` reads that page.

## Settings failure recovery

Missing settings use defaults silently. Unreadable, unsafe or oversized files use defaults with a bounded warning; the host reads only validated regular disk files without following links. Rejected stored values are not overwritten at startup.

A failed save keeps the prior file and marks the current page unsaved. **Retry save** appears only for an unsaved page. It submits the current value to retry writing the whole page; success clears the unsaved state. Retrying an unchanged value does not deliver `settings.changed` again. Faulted pages retain the layout but cannot retry. Closing the page cancels an unstarted retry under the same rules as other settings actions.

If the native mod worker or runtime cannot start, eligible packages show Faulted with a restart diagnostic; disabled and incompatible package statuses remain unchanged.

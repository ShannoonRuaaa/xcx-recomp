# Party AI Positioning

Squad members walk to a foe's back or side before an art that does more from there. **Party AI Positioning** is a mod that comes with
XCX Recomp, off by default: turn it on in the [Mod Catalog](mod-catalog.md) (F1 > **Mods** > **Open the Mod Catalog**). It needs game
version 2.0.0: another version gets no hooks.

The code is `runtime/squad_position.c`; the mod, `positioning`, turns it on and lists the arts.

## What happens

- The squad script asks the engine for an art. A back or side art asked for from elsewhere is held: the request is dropped, the
  member walks, and the same request goes in again once they are there.
- It waits about 5 seconds at most, then the art is used from wherever the member stands. When the way is over 20 m, more than a member
  walks in that time, it isn't held at all.
- Nobody walks when the foe faces them (it would turn with them), or when the foe is too far off to be fighting: 20 m, or 10 m
  more than the distance the game itself keeps to a foe that big.
- In co-op the squad's companions belong to the owner of the room, so the owner's game decides: with the mod on there they walk, and
  everybody sees it. A joined game leaves them alone, whether it has the mod on or not.
- The leader and Skells are left alone. Overdrive and Revive are never held: when one is asked for while an art is held, the hold ends.
- About one held art in twenty never starts, because the foe moved away in the meantime; the member goes on after 4 seconds.

## The mod

A game-file mod with this in its `mod.json` ([mod-state.md](mod-state.md), "features"):

```json
"features": ["positioning"],
"positions": {"back": [6, 72, 76, 80, 139, 145], "side": [25, 74, 104]}
```

No table of the game marks a back or side art, so the mod lists them by their row in `BTL_ArtsList` (2.0.0). Any other mod that is on
can have a `"positions"` of its own, for arts it adds or changes; its rows go on top, and of two mods that name one art, the one with
the higher mod priority counts. Whether it is on, and the list, are read again when the enabled mods change, so the switch in
the mod catalog works at once.

"Back" is within 45 degrees of straight behind the foe, "side" is between 45 and 135 degrees from its front, as the game's own
move commands count it.

`XCX_POSITIONING=1` or `0` in the environment stands in for the mod's switch, for one run. `XCX_POSITIONING_TRACE=1` logs every walk, and
where each member stands as an art starts, also with the mod off.

Off, each of the three hooks (`recomp/squad_position.py`) is a check or two. On, a member on its way costs under a microsecond a frame.

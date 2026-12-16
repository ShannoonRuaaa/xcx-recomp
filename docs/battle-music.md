# Battle music

Xenoblade X switches to a battle track for every fight, even a few seconds against a small animal, and the field's
music starts again afterwards. **Battle music** lets the field's music play on through ordinary fights and keeps the
battle themes for the fights that earn them. It is a row on the F1 menu's Sound tab and the `[audio]` section of
`xcx.ini`. It needs game version 2.0.0: on another version the row stays in the menu, grayed out with "Needs game
version 2.0.0.".

| Row | Key | Values | Default |
|---|---|---|---|
| Battle music | `battle_music` | `original`, `big_fights` (*Big fights only*) | `original` (*Original*) |

![The Battle music row in the F1 menu's Sound tab.](images/battle-music-row.webp)
*Battle music row*

An unknown word means Original. A change takes effect the next time the music changes layers: when a fight starts,
when its rank rises, when its fight-start track times out (28 seconds in), or when an event's music comes and goes. So a
change in the first 28 seconds of an ordinary fight takes effect in that fight (to *Big fights only*, the field's music
comes back then); a later change waits for the next fight. Nothing is saved and no game file changes.

## What counts as a big fight

With *Big fights only*, a fight keeps the field's music only while all of these hold:

- the game ranks the fight as ordinary (the rank the battle music is chosen by: ordinary, Tyrant, boss, special);
- no track of the fight's own is set (a place or a script can set one);
- the enemy's battle track is one of the game's two common battle themes (the ones most ordinary enemies use);
- no scripted battle is running (the barrier a story or mission fight raises around the player).

So Tyrants, bosses, enemies with a theme of their own and story or mission fights play their music as before. In an
ordinary fight the whole battle layer is held back, so the fight-start track the game picks for a fight's first 28
seconds is held back as well. When a Tyrant joins an ordinary fight, the game raises the fight's rank and its theme
starts at that moment, as it would after any other battle track. When the fight ends, the field's music goes on from
where it was.

## How it works

The game's music manager has four layers (field, battle, events, and result and other special screens) and plays
the highest active one. The battle director activates the battle layer when a fight starts and again whenever the
fight's rank goes up. A hook on the function that picks the layer to play takes the battle layer's active flag off
while the fight is ordinary in the sense above; everything else is the game's own, including the rank going up.

The fight's rank, its own-track flag and the file name of the enemy's track are read from the battle director. A
scripted battle is a map object (the battle lock) that a script or a mission switches on and off. Two more hooks, on the
functions that switch one on and off, keep a count of the locks that are on; locks without an id are barriers that an
area raises when it loads, which no fight belongs to, and are not counted. The game keeps a count of its own, but only
the script commands change it, and a lock can end without them, so it isn't used. Every end, the lock object's own
teardown included, goes through the hooked function; as a safeguard the count also goes back to 0 at the title screen,
where no fight runs.

The hooks are at `recomp/battle_music.py` (sites checked against the 2.0.0 build's instructions; another build gets
none) and the code is `runtime/battle_music.c`.

## Cost

- The layer hook runs when the music changes layers, not every frame. At Original it reads one flag of ours and
  returns; at *Big fights only* it reads a few words of the battle director and compares the enemy's track name with up to
  four short names.
- The battle lock hooks run when a lock switches on or off, at every setting (so a change during a scripted fight is
  right too); they read two fields of the lock and change a counter of ours.
- Every frame, one compare of the settings' version number and one read of whether the game is at the title.

Nothing in game memory is written at Original.

## Limits

- An ordinary enemy far above the party's level is still an ordinary fight.
- Skell fights and Overdrive follow the same rule; they have no handling of their own.
- A fight whose enemy uses a battle theme other than the two common ones always plays it, even when the fight is small.

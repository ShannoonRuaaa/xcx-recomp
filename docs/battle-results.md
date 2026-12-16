# Battle results

At the end of a fight the game opens the Battle Spoils window almost at once, on top of the EXP and Class EXP shown by
the name cards. When the fight also brought Rank Up, Art Acquired or Skill Acquired notices, it waits for all of them to
finish first: 2.4 to 5.1 seconds in our runs, about 5 for three in a row, at any frame rate.

**Battle results** (the F1 menu's Game tab, **Battle** group; `battle_results` in the `[game]` section of `xcx.ini`):

| Value | What a fight's end shows |
|---|---|
| `original` (*Original*, the default) | the game's own order |
| `streamlined` (*Streamlined*) | the EXP for about a second, then the window, then the notices once it is closed |

Streamlined does two things:

- **You see what you earned.** The EXP and Class EXP play by the name cards for about a second before the window opens,
  instead of going under it at once.
- **The loot doesn't wait for the notices.** The window comes after that same second whether the fight brought notices or
  not.

![EXP and Class EXP shown beside the party's name cards just after a kill.](images/battle-results-streamlined.webp)
*Streamlined: EXP and Class EXP by the name cards, a second after the kill*

![The Battle Spoils window covering the name cards at the same moment.](images/battle-results-original.webp)
*Original: the Battle Spoils window over them at the same moment*

An unknown word means Original. The setting applies at once. It needs game version 2.0.0: on another version the row stays
in the menu, grayed out with "Needs game version 2.0.0.". Also with Streamlined:

- Rank Up, Art Acquired and Skill Acquired wait from the last kill on. What they announce is given by the game, not by
  the notice, so nothing is lost while they wait.
- A fight that leaves no spoils is the game's own throughout. Spoils still waiting from an earlier fight don't count:
  the chapter 5 boss leaves its spoils uncollected through the story scene that follows it.

With [Battle spoils](battle-spoils.md) at Streamlined there is no window, so a fight that leaves spoils does not wait
for the notices with either value: they play over the field as the fight ends. A fight without spoils stays as this
setting has it.

## Limits

- A notice already on screen when the last enemy falls (or when the setting is switched on during a battle's end) no
  longer follows its character and can run out under the window.
- What the name cards have not shown when the window opens (a Class Rank Up bar, a long EXP bar) plays under it. The
  Rank Up banner waits and plays after it.
- The "Base Experience" line and the achievement card don't wait for the window.
- The chapter 5 boss goes straight into a story scene, without a window in either setting. With Streamlined the scene comes
  after the second instead of after the notices, so it can cut off a notice of the last kill. What it announces is kept.

## How it works

`recomp/battle_results.py` puts four entry hooks in the 2.0.0 build; `runtime/battle_results.c` explains them. Two
answer the game's own question at the battle's end ("is a notice still up?") with yes for the first second and no after
it. Two skip the updates of the menu pieces that show those notices (the Rank Up banner, the Acquired notices) from the
last kill until the window is closed. The second is counted in game time.

At Original each hook reads one flag and returns (two, the second Battle spoils', when this one is at Original). With
either value the setting is read again only when the settings change. No game memory is written, so there is nothing to
undo when the setting goes back.

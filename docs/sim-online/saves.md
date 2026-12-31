# Simulated online and your saves

Turning simulated online off, or going back to a build without it, leaves a save that loads and plays normally:
simulated online writes nothing of its own into the game's save data. Paths are shown for a game in `E:\XCX\`;
`<profile>` is the game's profile folder.

## The rules

1. **Nothing of ours goes into the game's save data.** What simulated online needs to remember lives in files of its
   own in the profile. The game's flags and marks are never borrowed.
2. **What lands in the save, the game writes itself.** Squad task rewards (Material Tickets) go through the game's
   own calls, so the save holds them exactly as an online session would have left them.
3. **Missing or broken files of ours mean a fresh start, never a broken game.** Each file is read with checks; one
   that fails them is ignored and made again.
4. **Off means online as shipped.** With Online mode Off, no squad state is read or written and none of simulated
   online's patches is active, with two exceptions. The load's online prompt ([settings.md](settings.md)) is ours in
   every mode: its own small patch set and the text copy that holds its rows (made in every mode, so a switch in the
   run can show our wording). `XCX_ONLINE_PROMPT=0` keeps the game's own box. The squad screen's first card has its
   patch on too (`coop_card`, [hooks.md](hooks.md)): outside Co-op it stores the game's own 0.

In co-op your save stays your own: your quests, level and funds are not replaced by your friend's.
It does keep the place where you stand. The room's creator can take you far ahead of your own story, and a save made there, an
autosave too, starts there the next time. Fast travel to a landmark you have found brings you back.

## Per player: the profile

`<profile>\sim-online\`:

| File | Holds | Why per player |
|---|---|---|
| `roster.txt` | the pool's seed and when it was made | the same people in every save, as online |
| `<language>\common_ms.bdat` | the game's text in the language it runs in (`us`, `jp`, `fr`, ...) with our sentences in, made at every start from the player's own copy (in every Online mode: the prompt's rows) | rebuilt each start, never read by a build without simulated online |

Deleting the folder gives a new pool (new people) and nothing else.

## How the rules are checked

`tests/sim_online_saves_test.py` checks them without game files:

- A C check (`tests/sim_online_saves_check.c`) runs the text part, `runtime/sim_text.c`, with every
  file call recorded. It writes one file per language the game opens, `<profile>/sim-online/<language>/common_ms.bdat`,
  and nothing under the save data; on a game build without online play it is never asked for the text and writes
  nothing. It also switches the Online mode in the run and checks that our rows' cells follow it and that the game's
  own come back.
- A scan of simulated online's source files (`runtime/sim_*.c`, `runtime/online_route.c`) keeps file writes to the files
  the test lists, and refuses any call into the save file system or any path naming the save data. A later part that
  writes a file has to be listed there, so the new file shows up in review.

```text
python tests/sim_online_saves_test.py
```

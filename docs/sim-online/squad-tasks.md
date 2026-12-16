# Simulated online: squad tasks

While you are in a squad, squad tasks run back to back on the real clock, through the game's own task manager:

- The Navigation Panel's Squad Tasks tab shows the five targets and the time left; targets get their map marks.
- Your own kills and pickups count down; a cleared target ticks; all five cleared ends the task with the game's
  completion banner. When time runs out, the task ends.
- The first task starts ten seconds after you join. Each runs for its mission's time limit (an hour for the
  missions seen so far); the next starts when that time is up. A task finished early leaves the rest of its time free;
  one that ran out is followed at once.
- Leaving the squad ends the running task. Going back to the title or loading a save stops ours with the world,
  without a word to the game's task manager; the next join starts a new task. With Online mode Off none of this runs.

![The Navigation Panel's Squad Tasks tab with a task running.](../images/sim-online-task-underway.webp)
*Squad tasks underway*

![The Squad Tasks tab after all targets are cleared.](../images/sim-online-task-complete.webp)
*Squad tasks complete*

## Where the tasks come from

The targets, their counts and the time limit come from the game's squad mission tables, a row picked from the rows
with no story condition. `runtime/squad_local.c` builds the task document the server used to send and hands it to
the game's own apply function, which fills the task manager as it did online.

## Squad mates help

Online, the server's next document carried the whole squad's remaining counts. Here `runtime/squad_local.c` plays the
server: each time your own counts change it takes them off the document's counts and applies the document again, and
every half minute it does the same with what the squad mates did (`sim_roster_contribute`).

- Each online squad mate picks one target and sticks with it until it is done or they go offline. The pick is
  weighted by their division's focus (hunters on enemies, gatherers on collectibles) and by how tough the target is.
- A busier squad helps more ([settings.md](settings.md), Squad activity): Steady's average squad clears about half
  of a usual task within its hour.

## Rewards

- The game's own Material Tickets per count you make, through its own counter.
- On top, the per-target and all-five bonuses the server used to pay (the mission table's own amounts), through the
  game's ticket call.

## How the panel's clock works

The panel asks the online session for the server's time and uses 0 when there is none. So the task's start and end
are kept relative to now on every controller read, and with "now" at 0 the panel shows the real time left. The patch
sites that let the kill and pickup handlers count without a session are listed in [hooks.md](hooks.md).

## Limits

- Rows with a story condition are left out until the condition is checked.
- Squad missions at the Network Console (the online missions with other players) are not simulated.

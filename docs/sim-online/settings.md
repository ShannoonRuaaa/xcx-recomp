# Simulated online: settings

In the F1 menu, **Game** tab, **Online** group, and in `xcx.ini`, section `[game]`.

| Row | `xcx.ini` | Values | Default | Applies |
|---|---|---|---|---|
| Online mode | `online_mode` | `off`, `simulated`, `coop`, `hybrid` | `off` | at the next start |
| Squad activity | `sim_activity` | `quiet`, `steady`, `lively` | `steady` | within a few seconds |

![The Online mode row in the F1 menu's Game tab.](../images/sim-online-mode-row.webp)
*Online mode row*

## Online mode

- **Off** (default): online play as the game has it. Connect to Server says it can't connect, no simulated squad exists, and
  none of simulated online's files is read or written.
- **Simulated:** Connect to Server works and Quick Assignment puts you in a squad simulated on this computer. The
  other squad options (Play with Friends, the private squads) give the game's offline answers until the parts that
  fill them are in.
- **Co-op** and **Hybrid** are for a co-op add-on that plays with real people ([coop.md](coop.md)). All four values are
  listed; without an add-on, Co-op and Hybrid show "Coming soon" under the value and run as Simulated. Hybrid keeps the
  Quick Assignment squad simulated while friends and private squads go to the add-on. With an add-on, both open Connect
  to Server before the story does.
- The mode is read once at start: switching mid-session would leave the game's text and its online state half one way
  and half the other.

![The question shown at the first start about the online mode.](../images/sim-online-first-start.webp)
*The first-start question*

## Squad activity

How many squad mates are online, following this computer's clock: quietest overnight, busiest in the evenings and at
weekends, weekdays at about 80% of the weekend peak and Friday evening at 90%. A busier squad finishes squad tasks
faster. Grayed while Online mode is Off or Co-op.

| Value | Overnight | Weekend evening |
|---|---|---|
| Quiet | about 3 | about 14 |
| Steady | about 7 | about 24 |
| Lively | about 12 | the full 32 most evenings |

# Online settings

In the F1 menu, **Game** tab, **Online** group, and in `xcx.ini`, section `[game]`.

| Row | `xcx.ini` | Values | Default | Applies |
|---|---|---|---|---|
| Online mode | `online_mode` | `off`, `simulated`, `coop`, `hybrid` | `off` | at once from Off and at the title screen; else at the title screen, or at the next start (below) |
| Squad activity | `sim_activity` | `quiet`, `steady`, `lively` | `steady` | within a few seconds |
| Co-op players | `coop_players` | `2` to `4` | `2` | to the next room you create |
| Open to other computers | `coop_network` | `0`, `1` | `0` | to the next room you create |
| Port | `coop_port` | `0` to `65535` | unset | to the next room you create or join |
| Address | `coop_address` | up to three addresses | unset | to the next room you create or join |

The four co-op rows need Online mode Co-op or Hybrid. [Playing co-op with friends](../coop-with-friends.md) says what to set.
Two players on one PC have a group of their own below, **Split screen** ([split screen](../split-screen.md)).

![The Online mode row in the F1 menu's Game tab.](../images/sim-online-mode-row.webp)
*Online mode row*

## Online mode

- **Off** (default): online play as the game has it. Connect to Server says it can't connect and no simulated squad
  exists. The one file simulated online writes is the text copy for the load's online prompt (below).
- **Simulated:** Connect to Server works and Quick Assignment puts you in a squad simulated on this computer. The
  other squad options (Play with Friends, the private squads) give the game's offline answers.
- **Co-op** and **Hybrid** are for playing with real people ([playing co-op with friends](../coop-with-friends.md)), through
  the co-op add-on that comes with the game. Co-op is an alpha: the row reads "Co-op (alpha)", and for both modes the
  line under the value points to Make a bug report. With `coop_addon = 0` in `xcx.ini` the add-on stays out, and both
  run as Simulated. In both, the options the add-on doesn't serve ([coop.md](coop.md)) are simulated, so Connect to
  Server and Quick Assignment work. Hybrid keeps the Quick Assignment squad simulated even when the add-on serves it;
  Co-op hands it to the add-on. Both
  open Connect to Server before the story does.
- A change switches the owner table, the patch set and our rows in the game's text together. From Off, a change
  applies at once, in the world too, and at the title screen any change does (but for the case below). In the world in
  Simulated, Co-op or Hybrid the game holds itself logged in through that mode, squad or not, so a change waits for
  the title screen ("Applies at the title screen" under the row): a squad is never half one mode and half the other.
  The online prompt at a load comes before that load connects, so its choice applies there. Once the game has used one
  of simulated online's stand-in sessions, a change that turns simulated online off (to Off, or to Co-op with an
  add-on that serves all of its options) applies at the next start, from the prompt too: Offline then loads offline,
  and the row says "Applies at the next start".

## The online prompt at a save's load

Once a save has online play unlocked (mid Chapter 3), the game asks at each load how to play, unless its own Preferred
Play Style setting (System > Settings > Online) says otherwise. In every Online mode, Off included, the box offers
**Simulated Online (Solo)**, **Co-op (Play with Friends)** and **Play in Offline Mode**. The choice sets the Online
mode row (and `xcx.ini`) and applies at that load, but for the stand-in session case above. Simulated Online connects
into a simulated squad, Co-op hands what the co-op add-on serves to it (the connection too, when it serves that),
Offline loads offline. Co-op opens the squad screen on Create Private Squad, which makes
a room friends join with its passcode; Play in Private Squad joins one. With `coop_addon = 0`, Co-op is grayed. While a mod that isn't for
co-op runs ([coop.md](coop.md)), Co-op and Hybrid are grayed too, and the message gives that reason.

The game's next question, whether to show the box at every load, keeps its meaning: Hide after an online choice
connects at every load in the mode the row holds. Hybrid is set in the F1 menu; the box offers it (third, before
Offline) only when the row already says Hybrid, so a Hybrid player who keeps the box can stay in it. The box is in the
game's language, all nine of them; `XCX_ONLINE_PROMPT=0` keeps the game's two-choice box.

![The online prompt at a load with the row on Hybrid: Simulated Online, Co-op, Hybrid and Play in Offline Mode.](../images/sim-online-first-start.webp)
*The prompt at a load; the Hybrid row shows only while the Online mode is Hybrid*

## Squad activity

How many squad mates are online, following this computer's clock: quietest overnight, busiest in the evenings and at
weekends, weekdays at about 80% of the weekend peak and Friday evening at 90%. A busier squad finishes squad tasks
faster. Grayed while Online mode is Off, or Co-op with an add-on that serves Quick Assignment and squad tasks itself.

| Value | Overnight | Weekend evening |
|---|---|---|
| Quiet | about 3 | about 14 |
| Steady | about 7 | about 24 |
| Lively | about 12 | the full 32 most evenings |

# Split screen: add a player on this PC

Two players, one screen. Your game moves to the top half, a second game opens on the bottom half, and both join the same
co-op room. Each player has their own controller, their own character and their own save. Co-op is in alpha: when something
looks wrong or a game crashes, send us a report with **F1 > Advanced > Make a bug report**.

It runs on Windows for now, and it needs game version 2.0.0. The second game is a full copy of the game, so the PC runs
two at once.

![Two games on one screen: each player's own view, map and buttons, the top half and the bottom half.](images/split-screen-both-halves.webp)

## Starting it

1. Save your game. It restarts when the player is added.
2. Open **F1 → Game → Add a player on this PC**, in the **Split screen** group.
3. Press any button on the controller for the top half, then on the one for the bottom half. One of you can use the
   keyboard and mouse: press Enter for that half.
4. Press a button once more. Your game restarts on the top half, and the second one opens below it.
5. Each player loads their save. You see each other once both are in the world.

![The prompt once both halves are chosen: a controller for the top half, the keyboard and mouse for the bottom half.](images/split-screen-choose-controllers.webp)

The entry is gray when a player can't be added, with the reason below it: you are in a co-op room, or the second player is
there already.

Closing the top game closes the bottom one too. The next ordinary start is a normal game again, on the whole screen.

While two play, both games keep their place on the screen: F5, F11, the display mode and the window size do nothing in
either.

## When something ends

- **The room.** It closes when the top player goes back to the title screen. It comes back within a few seconds, and
  the second game joins it again by itself. A room that keeps ending right away is tried less often, up to 40 seconds
  apart.
- **The second player's game.** If it was closed, the entry in the top game's menu becomes **Bring the second player
  back**. It opens the second game again on the bottom half, and yours goes on.

## Changing controllers

**F1 → Game → Choose controllers**, in the top game, asks again and changes both games at once. The bottom game
goes on while the top one asks. A controller that is turned off comes back to the same half when it reconnects. Two
controllers of the same model can't be told apart after both were off: choose again if they come back swapped.

The keyboard and mouse belong to the half that chose them, also after a change; the half on a controller ignores them.
The player on the controller opens their own F1 menu with View and Menu (Minus and Plus) together.

## The second player's save

The first time, the second player gets a copy of your settings and your save. From then on both are theirs: nothing they
do changes your save, and nothing you do changes theirs. They are in the folder `player2`, beside your `profile` folder.
If the copy can't be made, nobody is added, your game does not restart, and the menu says so.
The folder is yours to back up: Setup's save backups cover only your own `profile`.
To start the second player over with a new copy of your save, close both games and move that folder away.

## What the two games share

Mods, cheats and the mods' own settings are the same files for both, so a change to them in one game reaches the other
at its next start. The game's updates come through the top game only.

## Settings

| `xcx.ini` key | Values | Default | What it does |
|---|---|---|---|
| `couch_player` | a folder | unset | the second player's folder; unset: `player2` beside the profile folder. A relative path starts at `xcx.exe`'s folder. Not the folder of your own save |

Each half is drawn at half the height set under **Game resolution**, in the shape of half the screen, so the two games together
draw about as many pixels as one did.

The room is for this computer only: nothing about the network needs setting up, and friends on other computers can't join
it. To play with them, see [playing co-op with friends](coop-with-friends.md). How it works inside:
`runtime/coop_couch.h`, and the [co-op add-on](sim-online/addon.md).

The split screen follows [Fainted93's launcher](https://github.com/m90403/xcx-coop-split-screen), which played the story
with two players on one PC first.

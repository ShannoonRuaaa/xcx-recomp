# When something goes wrong with a mod

Part of [the Mod Catalog's guide](../mod-catalog.md).

| What you see | Go to |
| --- | --- |
| A red or amber dot | [When a mod needs attention](#when-a-mod-needs-attention) |
| The game crashes after you changed your mods | [If the game crashes](#if-the-game-crashes-after-you-turn-on-a-mod) |
| The game hangs as it starts | [If the game stops responding](#if-the-game-stops-responding-as-it-starts) |
| You want to know whether a mod is the cause | [Starting without mods](#starting-without-mods) |
| An install or a download fails | [Installing mods](installing.md) |

## When a mod needs attention

**Needs attention** above the grid shows only the mods with an amber or red dot. Open one, and the panel on the right gives
the reason.

| It says | What to do |
| --- | --- |
| It needs a mod that is off or not installed | turn that mod on, or install it: the line says where it can be had |
| It needs another version of a mod | update that mod |
| It conflicts with another mod | keep one of the two on |
| Another mod sets the same thing differently and wins | if that's what you want, choose **I know: let … win** on its Settings tab; if not, move your mod up in [Load order](setups.md#load-order) |
| It was made for another game version | look for a newer version of the mod |
| Stored values no longer fit | nothing: after an update, some settings you had chosen don't exist any more. Those are back at their defaults, and the others are kept |
| Only so many mods can be on or run at once | turn off one you don't need. A mod that changes game files can also move up in Load order |
| Its rules are off, or its script stopped | the mod has an error: tell its author what the page says |
| It needs a newer XCX Recomp | update the game: no other mod can give it what it lacks |

## If the game crashes after you turn on a mod

When the game crashes before you have played for a minute, and you had changed your mods since it last ran well, the next
start goes back to the last setup that worked: which mods are on, updates, settings, the load order and cheats. The minute
starts again when you turn a mod on or off while you play. A box lists what it changed:

- **Keep it this way** leaves it so.
- **Put my changes back** undoes that. Mods with a script can start right away, and the rest takes effect at the next start.

If that start crashes as well, the next one leaves out every mod. **Restart with mods** brings them back when you're ready.

If the game crashes even without mods, they are probably not the cause, and the start after that has them again. Only a crash while a
save loads leaves that open, because a save can need its mods. A box tells you which it was.

Closing the game yourself never counts as a crash.

For a crash later on, which the game can't pin on a change, choose **Back to the last setup that worked** on F1 >
**Mods**. A setup counts as working after a minute of play.

## If the game stops responding as it starts

A mod can also make the game hang: no picture at all, or one that never moves. End the game (in Task Manager, for example)
and start it again. The game then asks, before it loads any mod:

- **Start as usual** starts with your mods, as always.
- **Start without mods** leaves out every mod for this one start.

It doesn't matter how you end the frozen game: Task Manager, the **X** of its window, or Steam's Stop. Nothing is turned off
by itself. After **Start without mods**, open F1 > **Mods** to turn off the mod you suspect, or choose **Back to the last
setup that worked** there.

Give the game a minute before you end it, because it has to notice that it hangs. It doesn't notice while its window is
minimized, a freeze while you're in another window, or a loading screen that never ends but still moves. Then it doesn't ask.

## Starting without mods

For one start, the game can leave out every mod, and with them the features of XCX Recomp that come as mods. Your mods, their
settings and their order stay as they are, and the next start has them again.

| How | Where it works |
| --- | --- |
| Choose **Restart without mods**, at the end of F1 > **Mods** | everywhere |
| Hold **L** and **R** on the controller as the game's window comes up. The game starts again, without mods | everywhere, also in Game Mode on the Steam Deck |
| Hold down the left **Shift** key as you start the game, until its window comes up | Windows only |
| Start the game with `--no-mods` ([command line](../command-line.md)) | everywhere |
| Choose **Start without mods** when the game asks after a start that hung | everywhere |

After two crashes in a row as it starts, the game does this by itself.

If a mod hangs the game before there is a window, L and R can't help: use one of the other ways.

A line in the catalog says that this start is without mods, with **Restart with mods**. What you turn on or off there counts from the
next start with mods.

You can play and save in such a start. Before the first save, the game copies all your saves to the folder
`save-before-no-mods` in your save folder.

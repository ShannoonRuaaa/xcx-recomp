# Battle spoils

After a fight that left chests, the Battle Spoils window waits for you to open them (X opens all, A one) and then to
choose Take All, Check Items or Sell All.

**Battle spoils** (the F1 menu's Game tab, **Battle** group; `battle_spoils` in the `[game]` section of `xcx.ini`):

| Value | After a fight with chests |
|---|---|
| `original` (*Original*, the default) | the window, as in the game |
| `streamlined` (*Streamlined*) | everything is taken without the window, and a short panel lists what was taken |

An unknown word means Original. The setting applies at once. It needs game version 2.0.0: on another version the row
stays in the menu, grayed out with "Needs game version 2.0.0.". It works with either value of
[Battle results](battle-results.md).

![The game's Battle Spoils window after a fight, at Original: the chests, their items and Take All.](images/battle-spoils-original.webp)

## The panel

With the window gone the game has no screen of its own that lists what a fight gave, so the list is drawn by the
port as an overlay.

![The panel after a fight at Streamlined: a key item in focus on its gold row, an Intergalactic item under it.](images/battle-spoils-panel.webp)

A panel low in the middle of the picture, over play: it takes no input and the game goes on under it. Its header says
how many items were taken and, when it applies, how many copies were sold and for how much, and how many key items there
were. Under it a reel of at most three rows steps through the loot one line at a time. Equal items share a line with a
count.

- **Rarity**: a bar before each name in the rarity's color, and the item's icon, as in the game's window.
- **Key items** come first, with a gold Important Item tag, then **Intergalactic items** (the top rarity) with a tag of
  their own. The reel holds on both twice as long.
- **Gear** has a card at the panel's right while it is in focus, a small form of the game's own item details: its
  kind, name, rarity, level, Attack or Defense, and its battle traits with their tier (I to XX) and what each gives
  (+150, +25%, -20%, or a plain 50% for a chance). It stays 1.2 to 2.4 seconds, longer with more traits. Equal pieces
  with different traits get a line each.
- **Copies sold** (an item already at 99) show Sold and the credits.

![A piece of gear in focus with its card: kind, name, rarity, level, Attack and three battle traits with what each gives.](images/battle-spoils-gear-card.webp)

A line is up for about 0.8 seconds, the whole list for at least 2.4 and at most 20. A fight won while the list is up
adds its loot at the bottom and its numbers to the header's; what is left to show then takes at most 20 seconds. While
others still fight, a fallen enemy's items count in the header at once, and their lines come when the battle ends. The
panel goes away for the map, the menus, a cutscene, a load, a fast travel or the full-inventory screen, and picks up
where it left off.

When gear doesn't fit its list any more, the game's own "Your inventory is full" screen opens right after the fight, as
with the window: you choose what to sell there. Nothing is lost.

The numbers are in the game's own numeral font and the icons are the game's own: both are read from the player's game
files when Battle spoils is set to Streamlined, and nothing of them ships with the port. If they can't be read, the
panel uses the overlay's font and leaves the icons out.

The panel's frame and its tags are pictures painted for the port in the game's style, built into it
(`tools/ui_paint`). For trying new ones without a rebuild, the environment variable `XCX_UI_PIECES` names a folder
whose PNG files are read instead of the built-in pieces of the same name.

The panel is in the game's language: its words are the game's own, read from its text, but for "Sold", which is ours
in the game's nine languages.

## How it works

The game opens the chests and hands the items over itself, so everything it does then still happens, such as selling the
copies over 99. `recomp/battle_spoils.py` puts entry hooks in the 2.0.0 build: on the window's steps, its layout's
opening and closing, and the HUD hide at its start. When the window reaches its second step, `runtime/battle_spoils.c`
calls the game's own functions for each chest ("next chest", "open it") and Take All's hand-over, and moves the window
to its closing step. Six frames later, once the items are in the bag, it runs the game's own check for a full one. The
layout never plays and the HUD stays up. The panel's lines come from the window's own item records, and what the item
box held just before the hand-over tells which copies went over 99.

A window keeps the setting it started with, so switching it in the menu while the game's window is up changes the next
fight (Battle results goes by the setting as it is, so its wait for the notices can change at once). At Original the
window's step hook reads the step and one flag, and the others one flag, and return.

With no window to wait for, a fight that leaves spoils does not wait for the Rank Up and Acquired notices either: they
play over the field, and the character can move ([Battle results](battle-results.md)).

## Cost

At Original, nothing is loaded and each hook returns at once. At Streamlined the port reads the game's chest list once
a frame (a few microseconds), and at a world load it reads the characters of the item names from the game's text for
the overlay's font (in Japanese, Korean and Chinese the font is made again then, behind the load). Switching to
Streamlined reads the game's numeral font and icon sheet once (about 10 and 2 ms). The panel is drawn only while it is
up.

## Limits

- It never stops for a gold chest or rare gear: everything is taken.
- The panel lists up to 64 different items a fight (past that, key items and the rarest are kept) and holds 96 lines
  at a time (lines past that are left out). The header still counts every item.
- The Japanese, Korean and Chinese letters of the items' names come from a system font (on Linux, Noto Sans CJK).
  Without one the names show as question marks and the panel's words are in English.

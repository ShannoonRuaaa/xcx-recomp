# Bigger Item Stacks

The game holds at most 99 of one item. Bigger Item Stacks is a mod that comes with XCX Recomp and raises that to 255, the
most a save has room for.

| Item | The game | With the mod |
|---|---|---|
| Materials, collectibles, data probes, precious resources and battle items | 99 | 255 |
| Important Items | 99 | 99 |
| Weapons, armor and augments | don't stack | don't stack |

- Pickups and battle loot go on filling a stack past 99. Copies of a material from battle loot are kept until the bigger
  stack is full, instead of being sold at 99.
- The Material Market trades for more until you hold 255.
- Shops buy big stacks, as many at a time as you hold.

![Trading for 112 of a material at once in the Material Market.](../tools/data/builtin-mods/stack-size/pictures/1.jpg)
*98 held, 112 more in one trade*

## Turning it on

Turn on **Bigger Item Stacks** in the [Mod Catalog](mod-catalog.md) (F1 > **Mods** > **Open the Mod Catalog**). It is off at first and has no settings. Turning it on or off
applies at once. It needs game version 2.0.0: on another version stacks stay at 99.

In the quantity box, up and down in the tens' place go on past 90: 100, 110, 120 and so on.

## Turning it off again

You keep everything you hold, stacks of more than 99 included, and can still use and sell them. An item you hold 99 or
more of takes no more until you are under 99, as in the game without the mod, and the Material Market refuses it.

## Saves

The mod stores nothing of its own. A bigger stack is the same entry in the save as before, with a higher number in the
game's own count, and the save's layout doesn't change. A save with stacks of more than 99 loads with the mod off, and the
stacks keep their size. Saving again with the mod off keeps them too.

## Limits

- 255 is the end: the save has 8 bits for the count of an item.
- The bag has as many slots as before. The mod changes how many of one item fit, not how many different items or how much
  gear.
- The quantity box has room for two digits. From 100 on, the first two share the tens' place and are drawn smaller: 112
  shows as a small 11 and a 2.

## How it works

`recomp/stack_size.py` lists the places in the 2.0.0 build that hold a 99 of their own and puts a hook after each;
`runtime/stack_size.c` answers them. The generator compares the instruction at every place with the one it expects and
stops when one differs. No hook is added for another build.

- **The bag** compares an item's count with 99 in two functions: is there room, and add one. The hooks give that compare a
  number on the same side of 99 as the real count is of 255. The add then gets the real count back and adds one to it.
  With the mod off, the compare gets the count itself.
- **The Material Market's list** reads the most from the bag list's own limit field, which is 99 for items that stack.
  The hook changes the value it read, not the field.
- **The quantity box** works out the room by itself, as 99 less what is held. The hooks put 255 there, or what is held when
  that is more, so the room is never below zero. The game changes one digit at a time and the box has no hundreds, so past
  99 a hook carries the tens on.
- **A trade** takes the tickets for the whole amount first, then adds the copies one at a time. While it adds them the bag
  takes up to 255 of the material whatever the switch says, so turning the mod off with the box open loses no tickets.
- **The battle item menu's text** stops at 99. The hook lets it write the real count.

`stack_size_of` in `runtime/stack_size.h` gives the most of one item of a type the bag takes now. Code that needs to know
when a stack is full asks it instead of comparing with 99.

The mod's folder is `tools/data/builtin-mods/stack-size/` ([mod-folders.md](mod-folders.md)). It has no data tables: its
`mod.json` names the feature `stack-size`, and that switches the code on.

For a test, `XCX_STACK_SIZE` in the environment (`255`, or `original` for the game's 99) overrides the mod's switch for that
run.

Bigger Item Stacks is by TechnoOerba.

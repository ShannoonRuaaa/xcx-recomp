# The Mod Catalog

The Mod Catalog shows every mod you have as a card with a picture. You can search and filter them, and turn them on and off
without leaving the game. It holds the mods that come with XCX Recomp and the ones you installed.

![The Mod Catalog: nine mods as cards with pictures, four of them with a tick because they are on, under the filters and the search box.](images/mod-catalog-grid.webp)

Some of the mods in the picture are examples made for it.

Open it with F1 > **Mods** > **Open the Mod Catalog**. On a controller, press - and + together (View and Menu on an Xbox
controller) to open the F1 menu. The catalog works with a controller, or with a mouse and keyboard.

The list of mods under that button is still there, with everything it does: installing, updating, removing and each mod's
settings. [Installing a mod](installing-a-mod.md) goes through it step by step.

## Controls

The letters are the ones on an Xbox or a Nintendo controller. On a PlayStation controller, A is Cross, B is Circle, X is
Square and Y is Triangle.

| Action | Controller | Keyboard and mouse |
| --- | --- | --- |
| Turn the mod under the cursor on or off | A or X | Enter, Space or click |
| Search | Y | Ctrl+F or /, or click the search box |
| Back | B | Esc |

The bottom of the window shows what the buttons do where you are.

## Finding a mod

**The buttons above the grid** narrow the list, and each shows how many mods it holds: **On**, **Off**, **Has settings**,
**Needs attention** and **New**. You can combine them, except **On** and **Off**: the one you picked last holds. **All**
clears them, and the catalog always opens without filters.

**The lists beside them** pick a category, an author or a source. A mod can be in more than one category. The source is
where a mod came from: **Included**, **Mod library**, **Nexus Mods**, **GameBanana**, or **Imported** for a mod you put in by
hand.

**Sort** sets the order of the cards. **Default** puts mods that can't run first, then new ones, then the ones that are on.

**Search** looks through names, descriptions, authors, categories and tags, and through every mod's settings. When a setting
matches, it is listed above the mods with the mod it belongs to, and picking it puts the cursor on that mod. The other filters count for these too. So you can search
for what you want to change without knowing which mod does it. In the **Default** order, mods with your words in their name
come first.

A card you turn on or off stays where it is, dimmed with **Not in this filter** when it no longer fits, until you change the
filter or the sort order.

### What a card tells you

| On the card | Meaning |
| --- | --- |
| A check mark at the top right | the mod is on. A card without one is off |
| **NEW** | you got it after your first visit to the catalog, and it wasn't in the mod library then either. It goes when you turn the mod on or off in the catalog |
| **UPDATED** | a newer version is installed than the one you saw last. It goes the same way |
| A category or two, and a name | what kind of mod it is, and who made it |
| **Next start** / **Next load** | your change is waiting for the next start of the game, or for the next time you load a save |
| **Needs** and a number | that many other mods it needs are missing, or are the wrong version |
| A dot in the corner | green: fine; amber: worth a look; red: it can't run |

A mod without a picture gets a drawn pattern in a color of its own. For a mod from the library that brings no card, the
catalog downloads the library's picture once, when its card is first shown, and keeps it in `catalog-cache` beside `xcx.exe`
(256 MB at most; you can delete the folder).

## Turning mods on and off

Press A or X on a card. Most of the time that is all. The catalog asks first when:

- **the mod needs other mods**: it lists what it would turn on along with it;
- **other mods need the one you turn off**: it lists what would go off too;
- **the mod clashes with one that is on**: it lists what it would turn off;
- **it can't run**: it tells you why.

When it can't be turned on, or one it needs can't, everything stays as it was, and a line over the cards says which mod refused
and why.

Mods that change the game's files or data tables wait for the next start of the game, and so do some that run a script;
the others with a script switch at once ([Lua mods](lua-mods.md) says which). The cards of those that wait say **Next start**
until then, and putting the change back takes that off again.

At most 64 script mods and 256 mods that change game files can be on at once. The catalog says so when one more doesn't fit.

If the catalog says that some of the mods that come with XCX Recomp are missing, run XCX Setup to put them back.

## Languages

The catalog is in the language of the F1 menu. A mod's own texts are in the languages its author wrote, and otherwise in
English.

## For mod authors

[The mod author guide](mods/README.md) shows how to make a mod, and [Mod catalog cards](mod-catalog-cards.md) how to give it a
card.

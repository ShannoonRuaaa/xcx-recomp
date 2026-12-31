# Collections, load order and profiles

Part of [the Mod Catalog's guide](../mod-catalog.md).

| | What it is | What it changes |
| --- | --- | --- |
| [Collection](#collections) | mods that go well together | adds to your setup |
| [Load order](#load-order) | which mod wins where two clash | nothing is turned on or off |
| [Profile](#profiles) | your own whole setup, to keep and switch to | replaces your setup |

## Collections

The **Collections** tab has sets of mods that go well together. A collection comes with a mod, or from the catalog itself.

![The Collections tab: Core Experience and Classic Xenoblade X, each with the mods in it.](../images/mod-catalog-collections.webp)

**Turning one on** (A) turns on the mods in it and leaves your other mods as they are. When the library has some that you don't,
the question lists them under **Installed first**, with their size:

- **Install and turn on** gets those too.
- **Turn on only what is here** leaves them out.

**Turning one off** is A when all of it is on, and X when only some of it is. Only the mods that the collection turned on go
off. The question says which ones stay on and why: they were on before, another collection has them, or a mod that is on needs
them. A mod that you turned off and on again yourself counts as yours, and stays on too. When the catalog has no note of what was
on before, it lists all of the collection's mods.

`xcx.exe --mod-catalog` opens this tab at the title screen, once ([Command line](../command-line.md)).

## Load order

The **Load order** tab lists the mods that change game files. Where two of them change the same thing, the one higher up wins.
Everything else they change is used from both. A mod you turn on goes last.

To move a mod, pick it up, carry it and put it down. The list is saved once, when you put it down.

| | Controller | Keyboard | Mouse |
|---|---|---|---|
| Pick it up, put it down | **A** | Enter | drag it, let go |
| Carry it | up / down, held to go on | arrow keys | move; near the edge of a long list it scrolls |
| Put it back where it was | **B** | Esc | Esc |
| Send it to the top / bottom | **LT** / **RT** | Home / End | **Top** / **Bottom** on its row |
| Turn it off | **X** | Space | **Turn off** on its row |
| Open its note, if it has one | right, then **A** | Right, then Enter | click the note |

Notes beside a mod say what became of its changes: how many weren't used, or that all of it is also in another mod.

A new order applies after a restart. **Revert to the start-up list** takes back every change since the game started.
[How data tables merge](../bdat-merge.md) has the rules.

## Profiles

A profile is a whole setup of yours: which mods are on, their settings and the load order. The **Profiles** tab starts out
empty, and fills with the setups you save.

![The Profiles tab: the mods in the profile Big fights on the left, and what applying it would change on the right.](../images/mod-catalog-profiles.webp)

| Button | What it does |
| --- | --- |
| **Apply** | switches to the selected profile. Mods it doesn't list are turned off |
| **Save current as...** | keeps the setup you have now under a name. There is room for 64 |
| **Rename**, **Delete** | for the selected profile. Deleting it removes no mods |
| **Turn all mods off** | lists what it would turn off, then does it. Their settings are kept |

Select a profile, or point at one with the mouse, to see on the left which mods are on in it, by name. A mod you no longer
have says **(not installed)**. On the right is what applying it would change: what goes on and off, which settings change,
the **New load order** if that would be different, and which mods you don't have. The right stick, **PgUp** and **PgDn**
scroll long lists. The buttons always act on the selected profile.

A mod that a listed one needs is turned on with it. A mod that you have at another major version than the profile does (2.x, not
1.x) stays as it is, on or off, since its settings may mean something else.

When the library has the missing mods, Apply offers **Install and turn on**, or **Turn on only what is here**.

**Going back.** Apply and **Turn all mods off** never delete a mod. They keep the setup you had as a profile named
**Before** and what you applied, such as **Before All mods off**. Apply that one to go back, and once more to return. There is
only one, so the next change replaces it, and it can't be renamed. When the setup can't be saved, the game says so and asks before it
applies anything.

When a profile turns off a mod that runs a script and also has settings for it, those are saved for when the mod is on again, and the
message names the mod.

When saves need a mod that a profile, a collection or **Turn all mods off** would turn off, the question says how many, and starts on
**Cancel**. [Saves that need a mod](../mod-state.md#saves-that-need-a-mod) has the rest.

A profile holds nothing from your saves. It keeps ids and settings, not the mods themselves.

## Checking that two setups match

The **set code** at the top right of the Profiles tab is short enough to read aloud. The same code means the same mods,
settings and load order, and the same major and minor versions. Compare it once nothing waits for a restart: until then a mod that
has yet to start can change it. It can't rebuild a setup.

# The Mod Catalog

The Mod Catalog shows every mod you have as a card with a picture. You can search and filter them, and turn them on and off
without leaving the game. Every card opens a page with more about the mod. It holds the mods that come with XCX Recomp, the ones you
installed, and the ones you can install from the community library.

![The Mod Catalog: the nine mods that come with the game as cards with pictures, four of them with a check mark because they are on, under the tabs, the filters and the search box.](images/mod-catalog-grid.webp)

Open it with F1 > **Mods** > **Open the Mod Catalog**. On a controller, press - and + together (View and Menu on an Xbox
controller) to open the F1 menu. The catalog works with a controller, or with a mouse and keyboard.

| I want to | Read |
| --- | --- |
| Install my first mod, step by step | [Installing a mod](installing-a-mod.md) |
| Download, update or remove a mod | [Installing mods](mod-catalog/installing.md) |
| Turn on several mods that go well together | [Collections](mod-catalog/setups.md#collections) |
| Choose which mod wins when two clash | [Load order](mod-catalog/setups.md#load-order) |
| Keep my setup, and switch between several | [Profiles](mod-catalog/setups.md#profiles) |
| Find out why a mod or the game doesn't work | [When something goes wrong with a mod](mod-catalog/problems.md) |

## The Mods page

F1 > **Mods** is where you start:

- **Open the Mod Catalog**, with how many mods you have and how many are on.
- A line when a mod **needs attention**. It opens the catalog with just those mods.
- **On now**: the mods that are on. A opens a mod's page, X turns it off. With more than twelve, the last row opens the catalog
  with all of them.
- **Mods folder**: where it is, and a button to look for mods you copied in.
- **Back to the last setup that worked** and **Restart without mods**, for when a mod causes
  [trouble](mod-catalog/problems.md).

Target Lines once had its setting on F1 > **Game**. A line in that place now says so, and opens the mod's page.

## Controls

The letters are the ones on an Xbox or a Nintendo controller. On a PlayStation controller, A is Cross, B is Circle, X is
Square and Y is Triangle.

| Action | Controller | Keyboard and mouse |
| --- | --- | --- |
| Open a mod's page | A | Enter or click |
| Turn a mod on or off, or install it, on its card or its page | X | Space, or click the switch on its page |
| Search | Y | Ctrl+F or /, or click the search box |
| In the grid: [Install from a file](mod-catalog/installing.md#install-from-a-file) | View or - | I |
| Change the tab of the catalog | LB / RB | Q / E |
| On a page: the mod before or after it | LB / RB | Q / E |
| On a page: change the tab | LT / RT | Z / C |
| On a page: from section to section of a long text | up / down on the D-pad | Up / Down |
| On a page: scroll the text | left stick | mouse wheel, PgUp / PgDn |
| On a page: the next picture, and the picture large | right stick, and press it | click it |
| On a page: Show me how | Y | H |
| On a page: remove the mod | hold Y | Del |
| On a page: more by the same author | View or - | M |
| Back | B | Esc |

The bottom of the window shows what the buttons do where you are.

## Finding a mod

**The buttons above the grid** narrow the list, and each shows how many mods it holds: **On**, **Off** (here and not on),
**Available** (in the library, not installed yet), **Updates**, **Has settings**, **Needs attention** and **New**. You can
combine them, but of **On**, **Off** and **Available** the one you picked last holds, as no mod is two of these. **All**
clears them, and the catalog always opens without filters.

**The lists beside them** pick a category, an author or a source. A mod can be in more than one category. The source is
where a mod came from: **Included**, **Mod library**, **Nexus Mods**, **GameBanana**, or **Imported** for a mod you put in by
hand.

**Sort** sets the order of the cards. **Default** puts mods that can't run first, then new ones, then the ones that are on.

**Search** looks through names, descriptions, authors, categories and tags, and through every mod's settings. When a setting
matches, it is listed above the mods with the mod it belongs to, and picking it opens that mod's page on the setting. The other filters count
for these too. So you can search for what you want to change without knowing which mod does it. In the **Default** order, mods with
your words in their name come first.

A card you turn on or off stays where it is, dimmed with **Not in this filter** when it no longer fits, until you change the
filter or the sort order.

### What a card tells you

| On the card | Meaning |
| --- | --- |
| A check mark at the top right | the mod is on. A card without one is off |
| **Install** | not installed yet |
| **Get it from** and a site | not installed yet, and only its own page has the download |
| **Installing**, **Updating** or **Removing** | what the library does with it now, and how far it is |
| **Update available** | there is a newer version than yours. It stays until you have that version, or until the version waits for the next start |
| **NEW** | you got it after your first visit to the catalog, and it wasn't in the mod library then either. It goes when you open the mod's page or turn the mod on or off in the catalog |
| **UPDATED** | a newer version is installed than the one you saw last. It goes the same way |
| A category or two, and a name | what kind of mod it is, and who made it |
| **Next start** / **Next load** | your change is waiting for the next start of the game, or for the next time you load a save |
| **Needs** and a number | that many other mods it needs are missing, or are the wrong version |
| A dot in the corner | green: fine; amber: worth a look; red: it can't run; gray: not checked yet, or the game is making it ready |

A mod without a picture gets a drawn pattern in a color of its own. For a mod from the library that brings no card, the
catalog downloads the library's picture once, when its card is first shown, and keeps it in `catalog-cache` beside `xcx.exe`
(256 MB at most; you can delete the folder).

## A mod's page

![Target Lines' page: the strip with the mods before and after it, its switch on, why its author made it and what it does, four pictures and the compatibility list.](images/mod-catalog-page.webp)

Open a card to see the mod's page. When there are other cards around it, a strip at the top names the mods before and after it, in
the order of the cards. A page opened from a link on another mod's page, from a setting that Search found or from What's new, has no strip. B goes
back to where you came from: in the grid, to the card of the mod you looked at last.

The line under **On** or **Off** at the top says what the switch does and what else to know, such as that a mod is included and can't
be removed. **Install**, **Update** and **Remove** are there too: [Installing mods](mod-catalog/installing.md) has the details. Below it are the tabs:

- **Overview**: what the mod does, in its author's words. For a mod without a README, its main points and what it adds to the game.
- **Settings**: everything you can change. Changes are saved as you make them. The settings are grayed while the mod is
  off: press X, or use the switch at the top of the page, to turn it on. Some mods have more buttons at the bottom: **Show me
  how** (below), and **Forget this save's data**, which drops what the mod kept in the save you have loaded.
- **Parts**, in the place of Settings when a mod from the library comes in parts: a switch for each part you have. While the
  cursor is on one, X switches that part; anywhere else X and the switch at the top are for the whole mod.
- **Versions**: what changed in each version, with the one you have marked **Active** (**Installed** while the mod is off). A dot on the tab
  says that the changes are new since you last looked. When an update kept the version before it, that one is listed at the top as
  **Downloaded**, with [**Use this version**](mod-catalog/installing.md#updates) to go back to it.
- **Credits**: who made it, who helped, and its links.

The panel on the right shows the mod's pictures, whether it is healthy, which mods it needs or clashes with, whether co-op partners
need it too, and when a change takes effect. A mod that has something to say about your loaded save says it there as well. Pick a
mod it needs to go to that mod's page.

**Show me how**, on Y or H when the mod has a tutorial, shows that tutorial page by page, whether the mod is on or
off and with or without a save loaded. **Save safe** on a page means that your saves keep working without the mod, as its author
says.

Some mods run a script. Their settings appear once it runs: turn the mod on, and restart the game if its card says **Next start**.

**Forget this save's data** can't be undone once you save the game. It never touches the game's own save, only what the mod
kept beside it. A FrontierNav site the mod added stays on the map until you load that save again.

When two mods that are on set the same thing to different values, one of them wins, and the Settings tab names it. If that is what you
want, the button there says so and the warning goes away. In **Settings**, left and right belong to the settings. To reach the
links on the right side of the page with a controller or the keys, go to one of the other tabs first.

## Turning mods on and off

Press X on a card or a page. Most of the time that is all. The catalog asks first when:

- **the mod needs other mods**: it lists what it would turn on along with it, and offers to
  [download those you don't have](mod-catalog/installing.md#mods-that-need-other-mods);
- **other mods need the one you turn off**: it lists what would go off too;
- **the mod clashes with one that is on**: it lists what it would turn off;
- **it can't run**: it tells you why.

When it can't be turned on, or one it needs can't, everything goes back to how it was, and a line over the cards, or beside the
switch on a page, says which mod refused and why. If a mod it clashes with couldn't be turned on again, the line names it.

Mods that change the game's files or data tables wait for the next start of the game, and so do some that run a script;
the others with a script switch at once ([Lua mods](lua-mods.md) says which), and so do mods without a script that draw a box,
have a page in the game's menu or have rules. The cards of those that wait say **Next start** until then, and putting the change back takes that off again.

Some mods have a part that the game first makes ready for your PC, after an install and after some updates of the game. Their cards say
**On, being made ready for this PC** meanwhile, with a gray dot. It takes a few seconds and there is nothing for you to do. For some,
such as Facial Hair Styles, the game makes the mod's files: that takes about a minute, the mod's page says how far it is, and the mod is used from
the next start ([mod-builds.md](mod-builds.md)). If it can't be done, the mod's page says why and what to do, such as opening XCX Setup once, and has **Try again**.

When something waits for a restart, a bar at the top names it and offers **Restart now**. It counts settings that are
read when the game starts, and mods that wait for a start after you turned them on or off or updated them. A script mod that
switches at once isn't among them. The same bar is at the top of
F1 > **Mods**. At the title screen the game restarts at once. With a save loaded, you choose:

- **Restart after the next save**: keep playing, and the game restarts as soon as you save or it autosaves. The bar then
  offers **Don't restart** in case you change your mind.
- **Restart without saving**: anything since your last save is lost.

At most 64 script mods and 256 mods that change game files can be on at once. The catalog says so when one more doesn't fit.

If the catalog says that some of the mods that come with XCX Recomp are missing, run XCX Setup to put them back.

## Load order and profiles

The **Load order** tab says which mod wins where two change the same thing: [Load order](mod-catalog/setups.md#load-order).

The **Profiles** tab keeps whole setups of yours, mods, settings and load order, and switches between them. It shows what would
change before it does, and keeps the setup you had so you can go back: [Profiles](mod-catalog/setups.md#profiles).

## Coming from 0.2

- **Mods** are managed in the catalog now, instead of in a list on the F1 menu's Mods tab. The mods in your `mods` folder show
  there as cards.
- **Target Lines** was a setting on F1 > **Game** and is a mod now. If you had it on, the mod is on, with the same choice.
- **Updates:** 0.2 can't update itself. Get 0.3.0 with its XCX Setup and pick the folder you already have; your saves and
  settings are kept. From then on [the game does it](in-game-updates.md).

## Languages

The catalog is in English and Simplified Chinese for now. With the F1 menu in another language, the catalog shows English. A mod's own texts are in the languages its author wrote, and otherwise in
English.

## For mod authors

[The mod author guide](mods/README.md) shows how to make a mod, and [Mod catalog cards](mod-catalog-cards.md) how to give it a
card. [A mod's page](mod-page.md) shows everything its README and changelog can use.

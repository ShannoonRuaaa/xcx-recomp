# Installing, updating and removing mods

Part of [the Mod Catalog's guide](../mod-catalog.md).

| Where the mod is | What to do |
| --- | --- |
| In the community library | [Install it from its card](#from-the-library) |
| On a site such as GameBanana, listed in the catalog | [Download it there, then add the file in XCX Setup](#from-another-site) |
| A zip or RAR file that isn't listed | add it in [XCX Setup's Mods tab](../installer.md#mods) |
| A folder | [Copy it in by hand](#copying-a-mod-in-by-hand) |

## From the library

Mods marked **Install** come from the [community library](https://github.com/jmars125/xcx-recomp-mods). Press X on the card,
or **Install** on the mod's page. The game checks each download against the library's list before it uses it. A mod you install
this way arrives turned off, so you can look at its settings first.

You can go on installing while a download runs: the next card says **Waiting** until its turn comes. A strip at the top of
the catalog shows what is being installed, with **Cancel**. Installs go on when you close the menu, but not when you close the
game. When one fails, the catalog says why and offers **Try again**.

The game reads the library's list once each time you play. Without a connection everything you already installed keeps
working, and a line over the cards says the library couldn't be reached, with **Retry**. If the library's list needs a newer
XCX Recomp than yours, the line says that instead.

A mod that needs something this version of the game doesn't have can't be installed: its card says what is missing. Most of the
time a newer XCX Recomp has it.

### Mods that need other mods

When a mod needs others you don't have, the catalog lists them with their sizes and asks once:

- **Install and turn on** downloads all of them and turns them on.
- **Install only** downloads them and leaves them off.
- **Cancel** changes nothing.

Nothing is installed until all of them are downloaded. If one download fails, the catalog says why and offers **Try again**; nothing has changed
until then. When a needed mod can't be had from the library, the question says so, and names the site that has it.

You get the same offer when you turn on a mod you already have and something it needs is missing.

## From another site

Some mods in the list are downloaded from their author's own page. Their card says **Get it from** and the site.

1. Press X on the card. **Open page** opens the page in your browser, and **Copy link** copies its address.
2. Download the file.
3. Close the game, open XCX Setup's [Mods tab](../installer.md#mods) and add the file there. The mod then has its own card in
   the catalog.

Once it is installed, the button beside the author's name (**Open its GameBanana page**, say) takes you back there, for the
full description, its versions and its comments. With a controller or the keyboard: Up from the tabs and the switch.

## Copying a mod in by hand

1. Unpack the mod into its own folder inside `mods`, next to `xcx.exe`. In that folder is a `romfs` folder, a `mod.json` or a
   `mod.ini`, with no other folder in between. **Mods folder** on F1 > **Mods** shows where that is, and **Open the mods
   folder** opens it.
2. When the copy is done, choose **Look for new mods in the folder** there.

The mod shows up in the catalog, turned off. When something in the folder can't be used, such as a zip that isn't unpacked or a
folder without a mod in it, the same page says why. So does the catalog: a line over the cards, **Notes about your mods
folder**, opens the list.

On a Steam Deck in Game Mode the folder can't be opened: switch to Desktop Mode and go to the path shown.

## Updates

**Updates** above the grid lists every mod with a newer version, and what is new in it. X updates the mod under the cursor, and
**Update all** takes all of them. A mod's own page has **Update** too.

- **A mod that was on when the game started** gets its new version at the next start. Until then the version from before
  runs, and the **Versions** tab of its page has **Stay on** with that version, if you don't want the new one.
- **A mod from another site** says that a newer version is on its own page, and **Open page** takes you there.
- **Your settings stay.**

**Going back.** The version before an update is kept. The **Versions** tab of the mod's page lists it as **Downloaded**,
with **Use this version**; with a controller, press Down on the D-pad to get to that button, then A. It keeps the mod's settings, and leaves the mod on or off as it is. The kept versions may take 2 GB together; the oldest
goes first.

## When your own files are in the way

The catalog asks before it replaces a folder that may be the only copy: a mod you changed after installing it, one you copied in
by hand, or another mod that uses the same id. The question names the mod that would go. **Cancel** changes nothing.
**Replace** puts the new one in and moves the old folder to `mods/.previous`. Nothing deletes it from there, so you can empty
that folder yourself. A mod that a very old version of XCX Recomp installed is asked about too, since those versions didn't
write down what they put there.

## Removing

Hold Y on the mod's page, or press Del or click **Remove**. The catalog asks first, and names the mods that need this one.
Removing deletes the mod's files. Its settings stay, in case you install it again.

A mod of the library stays in the catalog as **Available**. One that isn't in the library, such as one you put in by hand,
leaves the catalog with its files, since there is nothing to install it from again. The question says so first.

To remove one part of a mod that comes in parts, open the **Parts** tab, choose the part under **Remove a part** and
confirm. The other parts stay as they are. Removing the last part removes the mod.

Mods that come with XCX Recomp can't be removed, only turned off.

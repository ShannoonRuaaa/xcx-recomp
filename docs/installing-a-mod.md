# Installing a mod

A mod changes the game or adds something to it. This page takes you from starting the game to playing with a mod, one small
step at a time. You don't need to have done this before, and you do almost everything in the game itself.

The steps are the same on Windows, Linux and Steam Deck. You need XCX Recomp 0.3.0 or newer. The letters are the buttons on an
Xbox or a Nintendo controller; on a PlayStation controller, A is Cross, B is Circle, X is Square and Y is Triangle. With a mouse,
click what the step names. Where it says to press **X** on a card, right-click the card, or press **Space** on the keyboard.

## Step by step

1. **Start the game** and wait for the title screen.
2. **Open the menu:** press **F1** on the keyboard, or **View and Menu together** on the controller (**-** and **+** on a
   Nintendo controller).
3. **Open the Mods tab**, then choose **Open the Mod Catalog**.

   ![The Mods tab of the F1 menu, with Open the Mod Catalog at the top.](images/installing-a-mod-open.webp)

   Every mod has a card here.

   ![The Mod Catalog: a grid of mod cards with filters and a search box above it.](images/mod-catalog-grid.webp)

4. **Find a mod.** Move around the cards, or press **Y** (or click the search box) and type a word. Open a card to read what
   the mod does.
5. **Install it.** What you do depends on what the card says:
   - **Install:** press **X**, or open the card and click **Install**. Wait until the card no longer says
     **Waiting** or **Installing**. If it says why the mod can't be installed instead, update XCX Recomp or choose another mod.
   - **Get it from** and where: follow [A mod from another site](#a-mod-from-another-site), then come back.
   - **Neither of the two:** the mod is already installed. Go to step 6.
   - **The mod has no card**, but you downloaded its file: follow [A file you downloaded](#a-file-you-downloaded), then come
     back.
6. **Turn it on.** Look at the top right of the card. A check mark there means the mod is on already, so go to step 8. If there is
   none, press **X** on the card, or open it and use the switch at the top of its page.
7. **If the catalog asks you something, read it and answer.** It may want to install or turn on another mod that this one needs,
   or tell you that your saves will need the mod from now on ([make a copy of them first](#keeping-your-saves-safe)).
   **Cancel** changes nothing.
8. **If a bar at the top says that a change applies at the next start, choose Restart now.** The game closes and starts again with
   the mod on. If you have a save loaded, choose **Restart after the next save**, then save. No bar means you don't have to
   restart.

   ![A bar with Restart now above the cards, and a check mark on the card of the mod that was turned on.](images/installing-a-mod-restart.webp)
   *Some of these mods are made up, for illustration.*

That's it: the card has its check mark, and the mod is on.

## A mod from another site

Some mods can only be downloaded from their author's own page.

1. Press **X** on the card, then choose **Open page**. The page opens in your browser. If it doesn't, press **X**
   on the card again, choose **Copy link** and paste the link into a browser yourself.
2. Download the file into your **Downloads** folder. You don't need to unpack or rename it.
3. Go back to the game, and press **X** on the card again if its box is closed. The catalog finds the file by itself. Choose
   **Install**, then **Install and turn on**, or **Install only** to leave the mod off for now. If the box says that your saves
   will need the mod, choose **Install only** and [make a copy of them first](#keeping-your-saves-safe).

If the mod comes in parts, its **Parts** tab says what each part does and which file it is. Download only the parts you want.

On a Steam Deck, switch to Desktop Mode for the download, then go back to Game Mode.

## A file you downloaded

This is for a zip, RAR or 7z file of a mod that has no card. Only install files from people you trust.

1. Leave the file in your **Downloads** folder. You don't need to unpack it.
2. In the catalog, choose **Install from a file** at the bottom right (**View** or **-** on the controller, **I** on the
   keyboard).
3. Choose your file. If it isn't in the list, move it into your Downloads folder and choose **Look again**.

   ![Install from a file: a list of archives from the Downloads folder.](images/mod-catalog-from-file.webp)
   *Made-up mods, for illustration.*

4. The catalog shows what is in the file and asks before it installs anything. Choose **Install and turn on**, or **Install
   only** to leave the mod off for now. If the catalog says that your saves will need the mod, before or after the install,
   [make a copy of them](#keeping-your-saves-safe) before you turn it on in step 6.

### A mod with a script

Some mods are small programs, with a file in them whose name ends in `.lua` or `.wasm`. **Install from a file** refuses such a
mod: it says that the mod runs code of its own. Only take one from someone you trust, and copy it in yourself:

1. Unpack the file you downloaded.
2. Find the folder that has a `mod.ini` or a `mod.json` right inside it.
3. Give that folder the mod's id as its name. Open `mod.ini` with a text editor: the id is what comes after `id=`. If there is
   only a `mod.json`, it is what comes after the first `"id":`, without the quotation marks. If neither has an id, keep the name
   if it has only lowercase letters, numbers and dashes and starts with a letter. Rename it to one like that if not.
4. In the game, press F1, open **Mods** and choose **Open the mods folder**. Move the mod's folder in there.
5. Back in the game, choose **Look for new mods in the folder**. The mod now has a card in the catalog. Go on with step 6 of
   [Step by step](#step-by-step).

## Keeping your saves safe

Most mods don't touch your saves. Some add things such as missions, items or new land, and a save you make with one of those can
need the mod from then on. The catalog tells you before it turns on such a mod, if the mod's author has said so. If a mod adds
things to the game and its page doesn't say **Save safe**, make a copy anyway.

For a copy you can always go back to, before you turn on such a mod:

1. Press F1, open **Mods** and choose **Open the mods folder**. Then close the game.
2. Go up one folder. You see `mods` and `profile` beside each other. Your saves are in `profile`.
3. Copy the folder `profile` and paste the copy somewhere safe, such as your Documents folder. Name it something you'll
   recognize, such as `profile before mods`.

To go back to it later, turn the mod off and close the game. Rename `profile` to `profile-old` (or another name, if you have one
already), copy your saved folder back to where `profile` was, and name it `profile`. You lose what you played after making the
copy, but it's still in `profile-old`.

On a Steam Deck, do this in Desktop Mode. The **Mods** tab shows the path of the folder.

## Turning a mod off or removing it

- **Turn it off:** press **X** on its card again. The mod stays installed, and keeps its settings for the next time.
  If the bar from step 8 appears, restart as described there.
- **Remove it:** open its card, hold **Y** (**Del** on the keyboard) or click **Remove**, and choose **Remove** once more when
  it asks. This deletes the installed mod, not the file you downloaded. Mods that come with XCX Recomp can only be turned off.

The catalog says so first when some of your saves need the mod.

## If something doesn't work

| What you see | What to do |
|---|---|
| The mod library couldn't be reached | Check your internet connection and choose **Retry**. Mods you already have keep working. |
| The mod is on, but nothing changed | Look for a bar at the top of the catalog: the mod may be waiting for a restart. Then read the mod's page: some mods only show in one game language. |
| A red or amber dot on the card | Open the card. The panel on the right says what is wrong, and [this table](mod-catalog/problems.md#when-a-mod-needs-attention) says what to do about it. |
| The catalog can't find the file you downloaded | Check that the download is finished and is in your Downloads folder. |
| Your file "can't be installed" | Choose the file to see the reason. [What each one means](mod-catalog/installing.md#install-from-a-file). |
| A mod you copied in has no card | Choose **Look for new mods in the folder** on F1 > **Mods**. If it still has none, a line there says what is wrong with the folder. |
| Two mods change the same thing and the wrong one wins | Open **Load order** in the catalog and [move the one you want up](mod-catalog/setups.md#load-order). |
| The mod has cheats, and you can't find them | They are in a tab of their own: press F1, open **Game** and turn on **Cheats**. [More about cheats](cheats.md). |
| A cheat says "needs the setup again" | It has to be built into the game. Close the game and open the XCX Setup of the same version. On its **Play** tab, click **Open** beside **Update / Reinstall**, then **Start**. This takes a few minutes. |
| "This save needs" a mod, when you load a save | The mod was on when you made that save. **Turn it on and restart** brings it back; then load the save again. If the mod isn't installed any more, choose **Cancel** and install it first. **Load anyway** can lose what the mod kept in the save. |
| The game crashes as it starts | Start it again. If you had just changed your mods, it goes back to the last setup that worked and tells you what it changed. |
| The game hangs as it starts | Wait a minute, close it and start it again. When it asks, choose **Start without mods**. Then turn the mod off. |

If a mod keeps breaking the game, turn it off and tell its author.

Still stuck? [Ask us](https://github.com/jmars125/xcx-recomp/issues). Say which mod it is, which step you were on and what
you saw. A screenshot helps.

---

Want to know everything the catalog can do? [The Mod Catalog](mod-catalog.md). Want to make your own?
[Making mods](mods/README.md).

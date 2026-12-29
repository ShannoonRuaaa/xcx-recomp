# Installing a mod

A mod changes the game or adds something to it. This page takes you from a downloaded mod to playing with it, one small
step at a time. You don't need to have done this before.

The steps are for Windows, Linux and Steam Deck. You need the game already installed with XCX Setup and working.

The pictures show the XCX Setup that comes after version 0.2.1. In 0.2.1 there are no tabs at the top: open your game's
folder yourself for step 3, click **Mods** at the bottom for step 5, and start the game the way you usually do for step 10.
When it asks you something, the buttons are **OK** or **Yes** to go on, and **Cancel** or **No** to stop.
**Update / reinstall** is a button at the bottom too.

## Step by step

1. **Close the game.** On a Steam Deck, also switch to Desktop Mode.
2. **Open XCX Setup.** It's the same program you installed the game with. If **Play** and **Mods** at the top are
   gray, click **Browse...** beside **Install Folder** and choose the folder your game is in.
3. Click **Play** at the top, then **Open Folder**. The folder with your game opens.

   ![The Play tab of XCX Setup, with the Open Folder button beside Install Folder.](images/installing-a-mod-play.webp)

4. **Copy the folder named `profile`** and paste the copy somewhere safe, such as your Documents folder. Give the copy a
   name you'll recognize, such as `profile before mods`. Your saves are in it. If anything goes wrong, this copy brings
   them back.
5. Go back to XCX Setup and click **Mods** at the top.
6. **Add the mod.** There are two ways:
   - **The mod is in the list:** click its name, then click **Install** (**Install parts...** if it comes in parts).
   - **You downloaded the mod as a zip or RAR file:** click **Add archive...** at the bottom and pick that file. You don't
     need to unpack it.
7. **If Setup asks you something, read it and answer.** It may ask before it downloads a mod, or show you which files it
   is about to install. When it looks right, click **Download** or **Install**. Some mods can only be downloaded from
   their own page: click **Open the download page** and download the file there. Then come back and click
   **Choose the downloaded file...** (or **files...**).
8. **Click the mod's name in the list.** A mod you added from a file is near the bottom, named after the file. It says
   **Off**, because a new mod always starts turned off.

   ![The Mods tab of XCX Setup: a mod that is off is selected, with the Turn on button on the right.](images/installing-a-mod-setup.webp)
   *"Example mod" is made up, for illustration.*

9. **Click Turn on.** The mod now says **On**. If the mod comes in parts, click the small arrow beside its name first,
   then turn on each part you want.
10. **Start the game:** click **Play** at the top, then **Play** at the bottom. On a Steam Deck, close XCX Setup instead,
    go back to Game Mode and start the game from Steam as usual.

That's it. You don't have to build the game again.

## Check it in the game

Press **F1** on the keyboard, or **Minus and Plus together** on a controller (View and Menu on an Xbox
controller or a Steam Deck), and open the **Mods** tab. Your mod is
listed under **On now**. Click it to open its page in the Mod Catalog.

[The Mod Catalog](mod-catalog.md) can turn mods on and off too, without leaving the game. It also installs, updates and removes
the mods of the library: [Installing mods in the catalog](mod-catalog/installing.md). Files you downloaded yourself are added
in XCX Setup.

The catalog asks before it replaces a mod you put in the `mods` folder yourself or changed after it was installed. If you
click **Replace**, your old copy is kept in `mods/.previous` in your game's folder. Nothing deletes it, so you can
empty that folder yourself. A mod that an older version of XCX Recomp installed is asked about too, since
those didn't write down what they put there.

## When to restart the game

**After you turn a mod on or off, close the game and start it again.** That always works. Save first.

Some mods, such as a new look for a character, change without a restart the next time the game loads that character or
area.

## Turning a mod off or removing it

- **Turn it off:** open the **Mods** tab in XCX Setup, click the mod, then **Turn off**. The mod stays installed, so you
  can turn it on again later.
- **Remove it:** click **Remove** instead. This deletes the installed mod, not the file you downloaded. Mods that
  come with XCX Recomp can only be turned off.

If the mod added missions or items, a save you made with it can lose them when the mod is gone. To go back to how things
were before the mod:

1. Close the game, then turn the mod off in XCX Setup.
2. In the game's folder, rename `profile` to `profile-old`. If that name is taken, use `profile-old-2`.
3. Copy your saved folder back into the game's folder and name it `profile`.

You lose what you played after making the copy. It's still in the folder you renamed if you change your mind.

## If something doesn't work

| What you see | What to do |
|---|---|
| **Mods** at the top can't be opened | Setup doesn't know where your game is. Click **Setup** at the top and choose your game's folder: **Browse...** beside **Install Folder**. |
| **Play** at the top can't be opened, but **Mods** can | This XCX Setup is a different version from your game, for example because you updated from inside the game, or its last run didn't finish. If it didn't finish, click **Setup** at the top, then **Start**. With a different version you can still add mods. Open your game's folder yourself for step 3, and start the game the way you usually do. Don't click **Start** in an older Setup: it would build the older version again. |
| "The mod library could not be reached" | Check your internet connection and click **Refresh**. You can still add mods you downloaded. |
| Your file ends in `.7z`, and you can't pick it or Setup says "7z archives are not read yet" | Unpack it (with 7-Zip on Windows, Ark on a Steam Deck), pack what was inside into a zip, and add the zip. |
| "The archive holds no game files XCX Recomp can use" | Look inside the file. If there's another zip in it, unpack the outer one and add the inner one. If there's only an `exefs` folder, the mod is code for the Switch and can't work here. If there's only a `cheats` folder, make a folder for the mod inside `mods` in your game's folder, put `cheats` in it (the folder's name must be all lowercase), and see [Mods with cheats](#mods-with-cheats). If there's a `mod.json` but no game files, no `main.lua` and no file ending in `.wasm`, the mod is made of rules or data only. This needs a version after 0.2.1, and its XCX Setup adds such a file as it is, so update first and add the file again. If you still see this message, something in the file besides the mod stops it, so put the mod in by hand: unpack the file. The folder that has `mod.json` right inside it needs a name that starts with a lowercase letter and has only lowercase letters, numbers and dashes. If there's no such folder, make one and put `mod.json` in it. Then follow steps 3 to 5 of [Lua mods](#lua-mods). |
| Setup says "This mod has a script" | Nothing was installed. Follow the steps in [Lua mods](#lua-mods); they are the same for a file ending in `.wasm`. |
| Setup says its choice of files is a guess, or names `main.lua` or a file ending in `.wasm` | If it names `main.lua`, click **Cancel** and see [Lua mods](#lua-mods). If it names a file ending in `.wasm`, click **Cancel** too: Setup can't add a mod like that from an archive, and the steps in [Lua mods](#lua-mods) are the same for it. If it names neither, read the mod's own instructions before you go on. |
| The mod isn't in the list | In XCX Setup, click **Refresh**. If a line about the mod appears, it says what's wrong. |
| The mod says **Off** | Click it, then **Turn on**. |
| "On, not loaded" or "On, not applied" | The rest of the line says why. If it "needs" something, update XCX Recomp. If it was made for another version of the game, look for a newer one on the mod's page. |
| The mod is on, but nothing changed | Close the game and start it again. Then check the mod's page: some mods only work in one game language. To change it, press F1, open the **Game** tab, set **Game language**, then restart the game. |
| Two mods change the same thing and the wrong one wins | Press F1, open **Mods**, then the Mod Catalog and its **Load order** tab. Drag the mod you want to win above the other, then restart the game. |
| "On, not loaded: at most 256 mods of game files are on at once" | Turn off a mod you don't need, or move this one up in the catalog's **Load order** tab. |
| A cheat from the mod says "needs the setup again" | See [Mods with cheats](#mods-with-cheats). |
| The game no longer starts, or crashes | Turn the mod off in XCX Setup and try again. If that fixes it, tell the mod's author. |

Still stuck? [Ask us](https://github.com/jmars125/xcx-recomp/issues). Say which mod it is, which step you were on and what
you saw. A screenshot helps.

## Two special kinds of mods

### Mods with cheats

Some mods bring cheats. Press F1, open the **Game** tab and turn on **Cheats**. A **Cheats** tab appears, with the mod's
cheats in it. Turning the mod off doesn't turn its cheats off: do that in the **Cheats** tab.

If a cheat says "needs the setup again", it has to be built into the game:

1. Close the game and open XCX Setup. Use the Setup of the same version as your game.
2. On the **Play** tab, click **Open** beside **Update / Reinstall**.
3. Click **Start** and wait. This takes a few minutes.

### Lua mods

A Lua mod has a file named `main.lua` in it. It is a small program, so only install one from someone you trust. When it's
in Setup's list, install it like any other. **Add archive...** can't install one you downloaded yourself, so do this
instead:

1. Unpack the download. If you added this mod to XCX Setup before, click it in the list and then **Remove**.
2. Find the folder that has `main.lua` (or the script Setup named) right inside it. Open the file `mod.ini` beside it with a text editor and look for
   the line that starts with `id=`. The folder's name must be exactly what comes after `id=`. Rename it if it isn't. If
   there's no `mod.ini`, look for `"id"` in `mod.json` instead (such a mod needs a version after 0.2.1). If there's no
   `id` there either, use a name that starts with a lowercase letter and has only lowercase letters, numbers and dashes.
3. Open the `mods` folder in your game's folder. If there isn't one yet, make it. If an older copy of the mod is in it,
   delete that copy.
4. Move the mod's folder into `mods`.
5. In XCX Setup, open **Mods**, click **Refresh**, click the mod and then **Turn on**.

A mod with a file named `main.wasm` is a small program too, so the same goes for it: only install one from someone you
trust. Follow the same steps, looking for `main.wasm` in place of `main.lua`. The game first makes such a mod ready on your
PC, and some need one more start before they're used; the mod's line under F1, **Mods** says so. This needs a version after 0.2.1.

---

Want more detail? [How XCX Setup handles mods](installer.md#mods). Want to make your own? [Making mods](README.md#making-mods).

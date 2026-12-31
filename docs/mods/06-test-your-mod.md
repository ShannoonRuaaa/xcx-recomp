# 06 · Test your mod

Test in a copy of the game folder with a save you can lose, not in the one you play. Mod settings and the lists of mods that
are on live beside `xcx.exe`, so each copy has its own.

## Check the files

This checks one mod's folder without starting the game. The command is typed into a terminal that is open in the game's folder:

- **Windows:** open the folder with `xcx.exe` in Explorer, type `powershell` into the address bar and press Enter. Then:

  ```text
  .\xcx.exe --check-mod mods/my-mod
  ```

- **Linux:** open a terminal in the folder with `xcx` (most file managers have it in the folder's right-click menu). Then:

  ```text
  ./xcx --check-mod mods/my-mod
  ```

The mod's folder can be anywhere on your computer. This is what comes back:

```text
mods/my-mod/mod.json:13:17: warning: card.category: "explore" isn't one of the words this takes. The usual value is used. [unknown-word]
mods/my-mod/mod.json:37:38: error: logic.rules[0].do[0]: "ad" isn't one of the words this takes: set, add, sub, flag, give, toast, tutorial. All of the mod's rules are left out. [unknown-word]
mods/my-mod: 1 error, 1 warning, 0 info
```

Each line has the file, the line and the column, and says what the game does about it. An **error** costs your mod a part, a **warning**
a detail. One mistake can hide the next, so fix what it lists and run it again.

It reads `mod.json` and `mod.ini`: the card, settings, old names of settings, rules, what `draw` and `menu` name, and whether the 2.0.0 game has what `requires` names.
It doesn't find everything. These it doesn't tell you about:

- pictures, the README, data files, and what a script does (of a `.wasm` file it checks the form, not the code in it);
- `variants` whose `when` names no setting of the mod, or whose folder isn't there: the game leaves out the whole mod;
- `@setting:` with a setting the mod doesn't have;
- a [page](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-screens.md) that gets no row because two mods above it have one: the Intel list has room for two;
- a `version` in `depends` or `conflicts` that can't be used;
- a mistake inside `tutorial`: the game's log says why there is no tutorial, or which page it left out.

So go on to the checks below.

A mod with a script has to be in `mods` itself. The game doesn't start a script through a link, whether the folder is the link or
a file in it. The same goes when `mods` itself is a link, and the check doesn't tell you about that one.

## A round of checks

| Check | How |
| --- | --- |
| The check finds nothing | [Check the files](#check-the-files). |
| It is listed | Find it in the Mod Catalog (F1 > **Mods** > **Open the Mod Catalog**). Not there? The folder has to be right inside `mods`, with a name of `a-z`, `0-9`, `.`, `_` and `-` that starts with a letter, and `mod.json` or `mod.ini` right inside it. For a mod with a script, see also [04 · Compatibility and troubleshooting](04-compatibility.md#troubleshoot). |
| It runs | Turn it on, restart the game if its card says **Next start**, and look at its page. A mod that isn't loaded or applied has the reason there, under **Compatibility**. |
| It does what you say it does | Play it. Try each setting at both ends. |
| It survives a save | Save, quit, load, and look again. |
| It can be turned off | Turn it off, restart if its card says **Next start**, and load a save made with it. |
| It lives with others | Turn on another mod that changes the same thing, and swap the two on the **Load order** tab. |

## Where to look when something is wrong

- **The mod's page** in the Mod Catalog gives the reason in a sentence, under **Compatibility**.
- **`logs/xcx.log`** has everything, with the mod's id in the line. Older runs are `xcx.1.log` to `xcx.4.log`. Search for
  your mod's id first.
- **`mods/mod-status.txt`** lists the mods that aren't applied, and why.
- **The merge report**, for mods that change data tables, says which cells your mod set and which another mod won:
  [Merging data tables](https://github.com/jmars125/xcx-recomp/blob/master/docs/bdat-merge.md).

For a mod with `all_or_nothing` or `game_versions` in its `mod.json`, or with a `.wasm` file, this checks it without playing:

```text
xcx.exe --check-mods
```

It prints a line for each such mod that is on, and compares it with your game's files. A mod that only has a `.wasm` file (a script, a drawing or a page)
gets a line when the game hasn't made it ready yet or can't use it. It doesn't look at rules, Lua scripts or cards.

For a Lua mod, turn on F1 > **Advanced** > **Diagnostics** > **Script mod author mode** while you test. It runs your script under
the harshest conditions the game allows, so what survives there survives on other people's computers.

When it all holds, [publish your mod](07-publish-your-mod.md).

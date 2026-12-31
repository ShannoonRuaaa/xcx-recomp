# 07 · Publish your mod

The [community library](https://github.com/jmars125/xcx-recomp-mods) is the list players see in the Mod Catalog. They install
and update your mod from there, and see its page with the cover and pictures before they install it. You add a mod with a
pull request on GitHub.

[Test your mod](06-test-your-mod.md) first. The library checks a mod's files, not whether it works.

## Which way fits your mod

| Your mod | How it is listed |
| --- | --- |
| A Lua mod or a `mod.json`, with nothing beside it but its page and pictures | **Hosted**: its files go in the library itself. [Do this](#a-hosted-mod). |
| Has a `romfs` folder, or others the game reads, such as `cheats` or `variants`, and no script or `.wasm` file | **Linked**: the download stays on your own page, such as GameBanana, and the library holds a link to it. [Do this](#a-linked-mod). |
| Has a `.wasm` file, or both a Lua script and one of those folders | The library can't take these yet. [Share the folder](#without-the-library). |
| Has a DLL or SO | The library doesn't take compiled code. [Share the folder](#without-the-library). |

Publish only what you made, or what its author lets you share. Never put the game's own files in a mod: a change to a large
game file can be shipped as a [patch](https://github.com/jmars125/xcx-recomp/blob/master/docs/file-patches.md) that holds
just your part.

## A hosted mod

You need a GitHub account, [Git](https://git-scm.com) and [Python 3](https://www.python.org). The
[starter mod](01-start-here.md#start-from-the-starter-mod) is laid out this way, so you can compare yours with it.

1. Fork [the library](https://github.com/jmars125/xcx-recomp-mods) and clone your fork.
2. Copy your mod's folder to `mods/<id>/`. The folder's name is the mod's id, the same one as in your `mod.json` or `mod.ini`.
3. Add an `info.ini` to that folder, or change the one from the starter mod. `license` says what others may do with your mod:

   ```ini
   description=Counts your fast travels, and says so.
   author=Your name
   license=MIT
   ```

4. Open a terminal in the library's folder and run its check. If `python` isn't found, try `py` on Windows or `python3` on
   Linux:

   ```text
   python tools/build_index.py
   ```

   It names the file and the problem when something doesn't fit. When everything does, it also writes the library's lists:

   ```text
   only in index-4.json, as they need a game that reads it: my-mod
   5 mods checked, the lists are written
   ```

   The first line is there for a mod that needs XCX Recomp 0.3.0 or newer ([more below](#players-on-an-older-version)).
5. Commit your folder together with the lists, push to your fork, and open a pull request. The same check runs there.

If the lists conflict with somebody else's pull request, get the library's newest state, run the check again, and commit the lists
it writes. Don't edit them yourself. Get the newest state before a later update too:

```text
git pull --no-rebase https://github.com/jmars125/xcx-recomp-mods main
```

### What the check is strict about

| What | The rule |
| --- | --- |
| Cover | At most 300 KB and 1280 x 720, 16:9. |
| Other pictures | At most 500 KB and 1920 x 1080 each; the gallery's are 16:9. |
| All pictures | `.jpg` or `.png`, names in lower case, 4 MB together. |
| Pictures in a README or changelog | Each on a line of its own, and from your mod's folder, not from another site. |
| Extra files | Only the ones the library knows. A picture that nothing shows is refused too. |
| Text files | LF line endings, and UTF-8 without a byte-order mark. Most editors show both at the bottom of the window. Git doesn't change the files you copied in, so save them with LF yourself. |
| Names of files and folders | None that Windows keeps for itself, such as `aux`, `con` or `nul`. |
| `version` | Three numbers, like `1.0.0`. |
| `requires` in `mod.ini` | Only mods with a script that are in the library. |
| `text/` and `tutorial/` | Not taken yet in a hosted mod. |
| Rules, flags or `requires` in `mod.json` | Only without a `mod.ini`. [Name the script in `mod.json`](#a-modjson-instead-of-a-modini) instead. |
| `description` in `info.ini` | At most 399 bytes. |

The library can be behind the game. For now it refuses some newer parts of a `mod.json`, such as `feats`, `tables` and
`answers` in the rules, and it knows fewer names for `requires`. If it refuses something that `--check-mod` finds nothing wrong
with, [open an issue there](https://github.com/jmars125/xcx-recomp-mods/issues).

### A mod.json instead of a mod.ini

A Lua mod can do without `mod.ini`. Move what it says into `mod.json`: `"version"`, `"name"` and `"script": "main.lua"`. If `mod.ini` had
`api=1`, add `"api": 1` too, because a script named in `mod.json` runs as `api` 2 otherwise. A `coop` line
becomes `"coop"`, and the author goes in `info.ini`. Two things change:

- **A mod that yours needs** goes in `"depends"` instead of `requires`, at most 8 of them in the library. The Mod Catalog offers it to the
  player, but the game doesn't start it first, and starts your mod without it too. If yours can't run without the other mod, keep `mod.ini`.
- **Players before 0.3.0** can't install the mod after that ([more below](#players-on-an-older-version)).

## A linked mod

1. Pack your mod as a zip, with `mod.json` and the files of its page beside `romfs`:

   ```text
   romfs/           the files your mod changes
   mod.json
   README.md
   CHANGELOG.md
   card/
   pictures/
   ```

   A folder with a name the game doesn't know is left behind when a player installs the zip, so keep your pictures in `card`
   and `pictures`. In a zip without `romfs`, such a folder makes the game refuse the whole zip.
   [Which files and folders are taken along](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-json.md#other-files-and-folders).
   A linked mod can't bring a script, a drawing or a page in the game's menu. Leave them out of the zip: the library's check
   doesn't notice them.
2. Upload the zip to your page. Then download it from there, install that file with
   [Install from a file](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-catalog/installing.md#install-from-a-file) in
   a copy of the game, and [go through the checks](06-test-your-mod.md#a-round-of-checks) once more. This tests the
   file players will get. The catalog's own download is stricter about one thing: the game's files have to be in a folder named
   `romfs`, as above. **Install from a file** also takes a zip without it.
3. Fork [the library](https://github.com/jmars125/xcx-recomp-mods), clone your fork, and add `links/<id>.ini`:

   ```ini
   name=Moonlit Streets
   version=1.0
   description=Softer light in the city at night.
   author=Your name
   homepage=https://example.com/moonlit-streets
   url=https://example.com/moonlit-streets/download.zip
   sha256=the SHA-256 of the zip
   size=the size of the zip in bytes
   ```

   This mod is made up. `url` is the address of the file itself, not of the page with the download button. On GameBanana it looks
   like `https://gamebanana.com/dl/1234567`. The file is a zip of at most 1 GB, which is as much as the game downloads by itself.
   List a larger one with `download=manual`, for players to fetch from your page.

   For the last two lines, open a terminal in the folder with the zip you downloaded in step 2:

   - **Windows**, in PowerShell:

     ```powershell
     (Get-FileHash -LiteralPath 'moonlit-streets.zip').Hash.ToLower()
     (Get-Item -LiteralPath 'moonlit-streets.zip').Length
     ```

   - **Linux:**

     ```text
     sha256sum 'moonlit-streets.zip'
     stat -c %s 'moonlit-streets.zip'
     ```

4. If your `mod.json` has rules, settings, answered flags or `variants`, its `requires` list has to name what they need, such as
   `mod-rules`, `settings-pages`, `flag-answers` or `setting-variants`. Otherwise players before 0.3.0 get the mod without those
   parts. Repeat the list here, as in `needs=mod-rules,row-keys`. The catalog then says so before a player downloads a mod their
   game can't run. If the check refuses a name that `--check-mod` accepts, the library doesn't know it yet:
   [open an issue there](https://github.com/jmars125/xcx-recomp-mods/issues) before you publish.

   A zip without a `romfs` folder needs the line `gamefiles=no`.
5. For pictures in the catalog, add a folder `links/<id>/` with `cover.jpg` and `1.jpg` to `8.jpg`, and a `pictures_from=`
   line that says whose they are and where they allow their use.
6. Run the check and open a pull request, as for [a hosted mod](#a-hosted-mod).

Link someone else's mod only if they allow it, and credit them as on their page.

[The library's README](https://github.com/jmars125/xcx-recomp-mods#readme) has every field and limit. It also covers RAR files, mods
that come in several parts, and sites such as Nexus Mods, where the download works only from the mod's own page.

## Without the library

Anyone can install a zip, RAR or 7z file with **Install from a file** in the Mod Catalog, except when the mod runs code of its
own. For a mod with a `.lua` or `.wasm` file, share the folder as a zip, and tell players to
[copy it into `mods`](https://github.com/jmars125/xcx-recomp/blob/master/docs/installing-a-mod.md#a-mod-with-a-script). If it also has a
`romfs` folder, or others such as `variants` or `minimap`, [name the script in `mod.json`](#a-modjson-instead-of-a-modini) and leave out
`mod.ini`. With a `mod.ini`, the game uses either the script or those files, not both. A mod with compiled code needs [more than that](../native-providers.md).

The catalog marks a mod that isn't in the library as **Not checked by the mod library**, and players get no updates for it.

## Updates

1. Raise the version in every file that has it: `mod.json`, `mod.ini`, and `version=` of a linked mod.
2. Write what changed in `CHANGELOG.md`. Players read it on the **Versions** tab.
3. Keep the id, and the names of settings, values and flags. Saves and settings remember them by name.
4. In the library, change the files, or the link's `url`, `sha256` and `size`. Run the check and open a pull request.

For a linked mod, upload the new zip beside the old one, under an address of its own, and leave the old file up until a day or so
after the pull request is merged: until then the library, or a game that is still open, points to it. If your page can only replace
the file under the same `url`, the game refuses the download from that moment until the library has the new `sha256`.

Once the pull request is merged, players see the new version when they next start the game and open the Mod Catalog. Most mods
the game can download also update by themselves: the game looks once a day while it is played, and uses the new version from the
next start. Others wait until the player presses **Update**, for example when the update could matter to a save. That is
so for many scripts that change something in the game. A mod that can only
be downloaded from its own page waits for the player to fetch the new file.
[What decides that](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-catalog/installing.md#updates).
Settings and saves are kept.

## Players on an older version

The library keeps older lists for XCX Recomp before 0.3.0, and leaves out of them what those versions can't install. They still get:

- Lua mods with `api=1` and no `coop=` line in their `mod.ini`, whose `mod.json`, if there is one, only describes the mod: no
  settings, rules, flags, `depends`, `conflicts` or `saves_need`. Each mod it `requires` must be one of these too;
- linked mods without a `needs=` or `gamefiles=no` line.

They get your mod without its page and pictures.

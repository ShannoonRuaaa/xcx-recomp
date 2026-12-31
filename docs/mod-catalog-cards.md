# Mod catalog cards

A few optional keys in a mod's `mod.json` say what the mod is: a one-line pitch, what it does, its pictures, its author,
which other mods it needs, and when a change to it takes effect. This page is the reference for them.
[mod.json, field by field](mod-json.md) lists every other key.

> **Status.** The [Mod Catalog](mod-catalog.md) shows a mod's name, tagline, cover, categories and author on its card, searches
> its texts, tags and settings, and goes by `depends` and `conflicts` when a mod is turned on or off there. The page behind the card
> shows the rest, such as the points, the gallery, the links and the credits. No screen draws the `icon` yet. To see how the game reads yours, start it with
> `XCX_CATALOG_DUMP=1`: the log then has a line for every mod, with what is wrong in its card ([Testing](testing.md)).

## A minimal card

Three lines of card are enough to look like you meant it:

```json
{
  "id": "quiet-nights",
  "name": "Quiet Nights",
  "version": "1.0.0",
  "card": {
    "author": "Mira Modder",
    "tagline": "Nights in NLA that sound like nights: softer music, louder crickets.",
    "category": "visuals"
  }
}
```

This file is `mods/quiet-nights/mod.json`. The name sits at the top, not in the card. Its translations go in the card's
`text` ([Translations](#translations)).

Save `mod.json` as UTF-8 without a byte order mark. Write letters such as Cyrillic or Chinese directly, not as `\u`
escapes (see [What the game does with these keys now](#what-the-game-does-with-these-keys-now)).
[`xcx.exe --check-mod`](mods/06-test-your-mod.md#check-the-files) finds the mistakes in a card, with their lines.

## A full example

```json
{
  "id": "weather-front",
  "name": "Weather Front",
  "version": "1.4.0",
  "scope": "all",
  "coop": "local",
  "applies": "area",
  "depends": [{"id": "weather-core", "version": ">=1.2, <2"}],
  "conflicts": [{"id": "old-weather"}],
  "card": {
    "author": "Mira Modder",
    "tagline": "Storms that roll in over Primordia, with time to find cover.",
    "points": [
      "Weather that builds up instead of switching on",
      "A forecast for each continent",
      "How often it rains is yours to set"
    ],
    "category": "exploration",
    "tags": ["weather", "rain", "atmosphere"],
    "cover": "card/cover.jpg",
    "icon": "card/icon.png",
    "gallery": [
      {"file": "card/storm.jpg", "caption": "A storm front over the plains", "text": {"fr": "Un front orageux sur les plaines"}},
      "card/forecast.jpg"
    ],
    "video": "https://example.com/weather-front/trailer",
    "hue": 210,
    "links": {
      "docs": "https://example.com/weather-front",
      "source": "https://example.com/weather-front/source",
      "support": "https://example.com/weather-front/help"
    },
    "text": {
      "fr": {
        "tagline": "Des orages sur Primordia, avec le temps de se mettre à l'abri.",
        "points": [
          "Une météo qui monte peu à peu",
          "Des prévisions pour chaque continent",
          "La fréquence des pluies se règle"
        ]
      }
    }
  },
  "settings": {
    "version": 2,
    "id": "options",
    "title": "Weather front",
    "fields": [
      {
        "id": "rain",
        "type": "enum",
        "label": "Rain",
        "description": "How often a storm rolls in.",
        "default": "normal",
        "options": [
          {"id": "rare", "label": "Rare"},
          {"id": "normal", "label": "Normal"},
          {"id": "often", "label": "Often"}
        ]
      }
    ]
  }
}
```

## The card

Everything here is optional and lives in the `card` object. Lengths are in bytes of UTF-8: an English letter is one
byte, a Cyrillic letter two, most Chinese characters three.

| Key | Limits | What it is | If you leave it out |
|---|---|---|---|
| `author` | 1 to 64 bytes | Who made the mod. Write it the same way in every mod you make. | None. |
| `tagline` | one line, 160 bytes | The pitch. Put the point first. | None. |
| `points` | up to 6, 160 bytes each | What the mod does, a bullet each. | No bullets. |
| `category` | one id below, or a list of them | What kind of mod it is. The first one is the primary category. Name one or two; a mod that fits half the list fits none. | Other. |
| `tags` | up to 8 ids, `a-z`, `0-9` and `-`, 32 bytes each | More words to find the mod by. | None. |
| `library` | `true` or `false` | `true` for shared code other mods build on. | `false` |
| `cover` | a picture path | The mod's main picture. | A drawn pattern. |
| `icon` | a picture path | A small square picture. | None. |
| `gallery` | up to 8 pictures: a path, or `{"file", "caption", "text"}` | More pictures, each with a caption if you like. | None. |
| `video` | an `https` address, 256 bytes | A link to a video. | None. |
| `hue` | whole number, 0 to 359 | The color of the drawn pattern. | A color picked from your mod's id. |
| `links` | `docs`, `source`, `support`: `https` addresses, 256 bytes each | Where to read more, find the source and get help. | None. |
| `text` | translations, below | | English everywhere. |

A text that is too long is cut. Any other value that breaks its rule is left out on its own, and the rest of the card stays.
So is a text that isn't UTF-8 or has a `\u0000` in it. Characters that don't show or turn the writing direction are taken out of
texts; an address, a mod version or a version range with one is left out as a value that breaks its rule.

A mod that does two things can list two categories: `"category": ["gear", "quality-of-life"]`. The ids:

| id | Name | For |
|---|---|---|
| `battle` | Battle | combat, enemies, the squad in a fight |
| `exploration` | Exploration | the world, travel, new places and content |
| `story` | Missions & Story | missions, quests, the story's progress |
| `characters` | Characters & Looks | models, outfits, faces |
| `gear` | Gear & Skells | weapons, armor, Skells |
| `visuals` | Visuals | graphics, lighting, effects |
| `audio` | Audio | music, voices, sound effects |
| `interface` | Interface | menus, HUD, screens |
| `quality-of-life` | Quality of life | small conveniences |
| `cheats` | Cheats | changes that skip the game's challenge; achievements count as Casual while such a mod runs (below) |
| `online` | Online | the online and squad side |
| `classic` | Classic | the older game's behavior |
| `other` | Other | anything else |

The list is fixed; an id that isn't on it counts as Other. `progress` is read as `story` and `content` as `exploration`.

**Cheats and achievements.** While a mod with `cheats` among its categories, first or not, runs, the achievements you
earn count as Casual in RecompLauncher, as with a cheat code on ([achievements.md](achievements.md)). The mod's page
says so ("Achievements count as Casual while this is on"). It counts even
with all of the mod's settings at the game's own values. It counts what runs: not a mod that waits for the next start,
and not one the game left out (another game version, something it needs is missing, too many Lua mods). A game-file mod
turned off during play counts until the game closes, because its data tables stay loaded. For a mod in parts, only the
parts that are in Cheats count. One turned on during play counts from then on if part of it works at once, such as its
rules. The category is what the mod's author declares; the game doesn't check it. If your mod makes the game easier in
a way a cheat would, list `cheats`.

## Pictures

A mod brings its own pictures, in its own folder: one cover and up to 8 gallery pictures, as PNG or JPEG. Keep to these sizes:

| Picture | Shape and size | File size |
|---|---|---|
| `cover` | 16:9, 1280 x 720 at most | 300 KB at most |
| `gallery` | 16:9, 1920 x 1080 at most | 500 KB each at most |
| a collection's `cover` | 16:9, 1920 x 1080 at most | 500 KB at most |
| `icon` | square, 256 x 256 | |
| all pictures of a mod together | | 4 MB at most |

A KB is 1024 bytes and an MB 1024 KB. A JPEG of quality 75 usually fits.

A gallery entry is a path, or an object with the path in `file`, a one-line `caption` (160 bytes) and the caption's
translations in `text` (`{"fr": "...", "zh-Hans": "..."}`). The key `shots` is read the same way as `gallery`.

A path is relative to your mod's folder, such as `card/cover.jpg` for `mods/weather-front/card/cover.jpg`:

- forward slashes, lower case, only `a-z`, `0-9`, `_`, `.`, `/` and `-`, at most 128 bytes;
- no leading `/` and no `..`;
- no file or folder named as Windows names a device: `con`, `prn`, `aux`, `nul`, `com0` to `com9`, `lpt0` to `lpt9`, with or without
  something after a dot;
- `.png` or `.jpg`. WebP and GIF are not read (there is no decoder for them in the game).

Show your mod in the game. A cover is small on screen, so one clear subject beats a wide view with everything in it,
and words in the picture don't translate: put them in a caption. Leave controller buttons out of the pictures, since a
player's controller and bindings may differ.

**Installing from a zip:** the game and XCX Setup take `mod.json`, `README.md`, `CHANGELOG.md`
and their translations, `card/`, `pictures/`, `collections/` and
[a few more folders](mod-json.md#other-files-and-folders) from beside the zip's `romfs/` folder. A picture in a folder
with a name of your own is lost.

## The mod's page

Opening a card shows the mod's page. Its Overview comes from your `README.md`, its Versions tab from `CHANGELOG.md` and its
Credits from `"credits"` in `mod.json`:
[A mod's page in the catalog](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-page.md) has the Markdown it
reads, the blocks of its own and the credits.

## Translations

The card's `text` holds `name`, `tagline`, `points` and `saves_need` (the sentence of "Saves that need your mod" below)
for each language of the menu (`fr`, `zh-Hans`, ...). `name` is the
name of the whole mod. English is the card itself, so there is no `en` entry. Anything you don't translate stays
English. A settings page has its own `text` map ([mod-settings.md](mod-settings.md)).

## Where the mod lives, who needs it, when it applies

These three keys go at the top of `mod.json`, beside `id`, not inside `card`.

| Key | Values | What it means for the player |
|---|---|---|
| `scope` | `all` (the default), `save` | Where your mod keeps its state: every save, or only this one. |
| `coop` | `shared`, `local`, `never` | `shared`: everyone in a co-op session needs the same version. `local`: nobody else in the session needs it (camera, visuals, menus, your avatar's looks), and it never blocks a session. Left out, it is unknown and counts as `shared`. `never`: the mod isn't for co-op at all (below). |
| `applies` | `live` (the default), `area`, `load`, `restart` | When turning the mod on or off takes effect: at once, at the next area, at the next load of a save, or at the next start of the game. |

For a mod with a script, say `live` when its script starts and stops while the game runs, and `restart` when it waits for
the next start: [Lua mods](lua-mods.md) says which. The same holds for a mod without a script that
draws, has a page or has rules. The game goes by the mod's files, not by this key. This `applies` is not the one on a
settings field, which takes `live` or `next-start`.

### A mod that isn't for co-op

While a mod with `"coop": "never"` runs, this game neither makes nor joins a co-op room, and no player can be added on the same PC. The mod's page says "Not for
co-op: turn it off and restart to play with others", without the restart when it switches in play; **Co-op** and **Hybrid** are gray in F1 > Game > Online mode and in the question at a load, and an attempt to
make or join a room is answered with the reason. Simulated Online is not touched. Use it when your mod would break a shared game, or when you don't want it used in one.

It counts what runs: a game-file mod turned off during play counts until the game closes, one that switches in play counts while it is on, and one that waits for the next start doesn't count yet. **Add a player on this PC**
restarts the game, so it counts those too.

- A `mod.ini` package says `coop=never`. A mod whose files can't be changed says `coop = never` in its `library.ini`; an install from the library writes that line
  when the library's entry has `"coop": "never"` in its `about`.
- The game keeps a short list of mods that aren't for co-op and whose own files don't say so (`runtime/mod_catalog_known.c`). It knows them by the library's id, by the page they came
  from, and by their files, so a copy placed by hand counts too.
- A merged mod counts as `never`: its files don't say which mods are in it.
- A version of XCX Recomp from before this word doesn't start a script mod that has it, and plays a game-file mod in co-op as one with an unknown `coop`.

In a room, or while one is made or joined, such a mod doesn't start either:

- Its switch is refused, in the catalog and on its page, also when something else would turn it on: the switch stays off, with "It isn't for co-op. Turn it on after you leave the co-op room."
- An update that brings the word to a mod that is on, or going back to a version that has it, waits for the next start of the game.
- One that is turned on around the switch, in a file on disk or with **Revert to the start-up list**, waits until the room is over and then starts by itself, or with the
  next start of the game if it needs a restart. Its page says which.

All of them ask `runtime/mod_room.h`. The switch is `modlib_set_enabled` (`runtime/mod_library.c`), and its answer `MODLIB_WHY_COOP_ROOM`: code that turns mods on goes
through it, and `mod_room_keeps_out(id)` says beforehand what it would answer.

## Saves that need your mod

Most mods can be turned off at any time, and their saves keep working. If you know that yours is one of them, say so, at the
top of `mod.json` beside `id`:

```json
"saves_need": { "which": "none" }
```

The mod's page then carries a green **Save safe** badge. Say it only when you have
tried it: make a save with the mod on, turn the mod off, restart, load the save, and play on. Your mod may stop
working, and what it kept beside the save may wait until it is back, but the save itself loses nothing. It isn't true of a mod that adds
weapons, for one: a save with one of them equipped can't be loaded without it. If you aren't sure, leave the key out: the catalog then
shows no badge, and never guesses one. A game from before the badge ignores it.

If a save made with your mod breaks or makes no sense without it (one with camps the mod added, say), tell the game which ones:

```json
"flags": [ { "name": "own-camp", "type": 1 } ],
"saves_need": {
  "which": "marked",
  "flag": "own-camp",
  "text": "Saves with a camp of your own will need it. Your other saves aren't affected."
}
```

| Value of `which` | The saves that need your mod |
|---|---|
| `"every"` | Every save written while your mod runs, the autosave included. A save the player loads and saves again counts from then on. |
| `"new"` | The saves of a New Game started while your mod runs. Older saves never do. |
| `"marked"` | The saves written while the flag named by `flag` is set. |
| `"none"` | None: the **Save safe** badge, as above. It takes no `flag` and no `text`. |

Pick the narrowest one that is true. With `every`, trying your mod for ten minutes on a long save ties that save to it.

What the player sees:

- Turning your mod on asks first and shows `text`. Without one, the catalog has a sentence of its own for each `which`.
  XCX Setup asks the same.
- Turning it off, or removing it, asks only when saves need it, and says how many.
- While it isn't running, the Save and Load screens name your mod beside those saves. Continue and Load Game ask before
  they load one: turn your mod on and restart, load anyway, or cancel. Nothing is hidden or deleted.

The limits:

- `text` is at most 399 bytes, plain, in a sentence or two. A longer one is left out whole. Translate it as
  `card.text.<lang>.saves_need`.
- `flag` goes with `marked` only. It is one of your own `flags`, a stored one: a flag with an `answer` marks nothing,
  because no save keeps it.
- A Lua mod with a `mod.ini` can use `every` and `new`, not `marked`: the flags of such a mod are not kept. Describe the mod in
  `mod.json` with a `script` instead.
- Once a save needs your mod it goes on needing it, also after the flag is cleared or the mod's data is forgotten.
- A declaration the game can't use is left out, with a line in the log and a note on your mod's page.

**When to set the mark.** Set the flag when the run that needs your mod really begins, not at the title screen: a New Game
empties the flags about two seconds after its world loads. From the runtime, wait until `mod_state_save_loads()` has moved
since the New Game; from a mod's rules, use an event of the new world. Set it again whenever that save is played if you can't tell, since
setting it twice changes nothing. Then save, and look in `mods/state-<slot>.json` for your mod's id under `needs`.
More on how it is kept: [mod-state.md](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-state.md), "Saves that need a mod".

## Needing and clashing with other mods

```json
{
  "depends": [{"id": "weather-core", "version": ">=1.2"}, "pose-kit"],
  "conflicts": [{"id": "old-weather", "version": "<2"}]
}
```

`depends` lists mods yours needs. `conflicts` lists mods it can't run beside. Each entry is `{"id", "version"}`, or a
bare id for any version. The id is the name of the other mod's folder in `mods`, whatever the `id` in its `mod.json` says. A list
holds up to 16; the ones past that are left out, with a line in the log.

> **`requires` is for capabilities, not mods.** It names things a build of the recomp has, such as `settings-pages`
> ([mod-state.md](mod-state.md), "Mods that need a capability"). A mod id written there is a capability no build has,
> and your mod is never loaded. Other mods go in `depends`.

A version range is written against `x.y.z`. A missing part is 0, so `2` means `2.0.0`.

| Range | Matches |
|---|---|
| `1.2.0` | exactly 1.2.0 |
| `>=1.2`, `>1.2`, `<=1.2`, `<2` | from there up or down |
| `1.x` | any 1 |
| `1.2.x` | any 1.2 |
| `^1.2` | 1.2 or newer, below 2 |
| `^0.3` | 0.3 or newer, below 0.4: below 1.0, a new minor version may break things |
| `>=1.2, <2` | every condition joined by `,` must hold |
| left out or `""` | any version |

A range is at most 31 bytes. A `version` that is there but can't be used never means "any version", whether it is a number instead
of text, too long or not a range: in `depends` the entry stays and counts as not met, in `conflicts` it matches every
version. The log says so. An entry without a usable `id` is left out, and so is a conflict with the mod itself.

Ranges need a plain `x.y.z` to compare with. A mod whose own version is missing or something else, such as `1.2.0-beta`, meets
no range in `depends`, and counts as a conflict for every range in `conflicts`.

A Lua mod's `requires=` in `mod.ini` counts as `depends` with any version, within the same 16, and the game doesn't start that mod
while a mod it names is off.

## Collections

A collection is a set of mods that go well together: your own, or anybody's. It is a file in your mod's folder,
`collections/<id>.json`, and shows on the catalog's **Collections** tab. A mod has up to 4, and each lists up to 64 mods:

```json
{
  "format": 1,
  "id": "mira-skies",
  "name": "Mira skies",
  "author": "Mira Modder",
  "pitch": "Weather, nights and clouds that work well together.",
  "cover": "card/collection.jpg",
  "hue": 210,
  "mods": [{"id": "weather-front", "version": ">=1.4"}, "quiet-nights"],
  "text": {"fr": {"name": "Le ciel de Mira", "pitch": "Une météo, des nuits et des nuages qui vont bien ensemble."}}
}
```

Write `id` as you would a mod's id. The entries of `mods` are written as in `depends`, but each names a whole mod, not one
part of a mod in parts. `cover` follows the
[picture rules](#pictures). The card shows two lines of the pitch and ends a longer one with `...`, so put the point first.

Turning a collection on turns on the listed mods that are off, with what they need, after one question. It never turns
anything off and never changes a setting. Listed mods that aren't installed can be downloaded in the same step when the library
has them, or the player turns on only what is there. When two collections share an id, the one from the first mod by id wins,
and the log names the other. The ids `technooerba-core` and `classic-xenoblade-x` are the catalog's own.

A mod can be nothing but collections: a `mod.json` with its `id`, `name` and card, and the `collections/` folder beside it.

Two collections come with the catalog: Core Experience and Classic Xenoblade X. A mod in the category `classic` joins the
Classic one by itself, and so does one whose id starts with `classic.`.

## What the game does with these keys now

Every key on this page is optional, and none of them stops a mod from loading, except a wrong `coop` in a mod with a
script. Three things to know:

- **`depends` and `conflicts` count in the catalog only.** XCX Setup and the start of the game don't look
  at them. If your mod can't work without another, make it fail softly, or for a Lua mod name it in `mod.ini`'s `requires=`.
- **A mod with a `script`** takes only `shared`, `local` or `never` for `coop`: with anything else it isn't started. Its `name` is
  not read when it has a backslash in it, and its whole `mod.json` must stay within 64 KiB, card included.
- **Pictures and collections** are files the rest of the game ignores.

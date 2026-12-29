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
and their translations, `card/`, `pictures/` and
[a few more folders](mod-json.md#other-files-and-folders) from beside the zip's `romfs/` folder. A picture in a folder
with a name of your own is lost.

## The mod's page

Opening a card shows the mod's page. Its Overview comes from your `README.md`, its Versions tab from `CHANGELOG.md` and its
Credits from `"credits"` in `mod.json`:
[A mod's page in the catalog](https://github.com/jmars125/xcx-recomp/blob/master/docs/mod-page.md) has the Markdown it
reads, the blocks of its own and the credits.

## Translations

The card's `text` holds `name`, `tagline` and `points` for each language of the menu (`fr`, `zh-Hans`, ...). `name` is the
name of the whole mod. English is the card itself, so there is no `en` entry. Anything you don't translate stays
English. A settings page has its own `text` map ([mod-settings.md](mod-settings.md)).

## Where the mod lives, who needs it, when it applies

These three keys go at the top of `mod.json`, beside `id`, not inside `card`.

| Key | Values | What it means for the player |
|---|---|---|
| `scope` | `all` (the default), `save` | Where your mod keeps its state: every save, or only this one. |
| `coop` | `shared`, `local`, `never` | `shared`: everyone in a co-op session needs the same version. `local`: only changes your own screen (camera, visuals, menus) and never blocks a session. Left out, it is unknown and counts as `shared`. `never`: the mod isn't for co-op at all (below). Co-op is still in the works. |
| `applies` | `live` (the default), `area`, `load`, `restart` | When turning the mod on or off takes effect: at once, at the next area, at the next load of a save, or at the next start of the game. |

For a mod with a script, say `live` when its script starts and stops while the game runs, and `restart` when it waits for
the next start: [Lua mods](lua-mods.md) says which. The game goes by the mod's files, not by this key. This `applies` is not the one on a
settings field, which takes `live` or `next-start`.

### A mod that isn't for co-op

While a mod with `"coop": "never"` runs, this game neither makes nor joins a co-op room, and no player can be added on the same PC. The mod's page says "Not for
co-op: turn it off and restart to play with others"; **Co-op** and **Hybrid** are gray in F1 > Game > Online mode and in the question at a load, and an attempt to
make or join a room is answered with the reason. Simulated Online is not touched. Use it when your mod would break a shared game, or when you don't want it used in one.

It counts what runs: a game-file mod turned off during play counts until the game closes, and one that waits for the next start doesn't count yet. **Add a player on this PC**
restarts the game, so it counts those too.

- A `mod.ini` package says `coop=never`. A mod whose files can't be changed says `coop = never` in its `library.ini`; an install from the library writes that line
  when the library's entry has `"coop": "never"` in its `about`.
- The game keeps a short list of mods that aren't for co-op and whose own files don't say so (`runtime/mod_catalog_known.c`). It knows them by the library's id, by the page they came
  from, and by their files, so a copy placed by hand counts too.
- A merged mod counts as `never`: its files don't say which mods are in it.
- A version of XCX Recomp from before this word doesn't start a script mod that has it, and plays a game-file mod in co-op as one with an unknown `coop`.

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

## What the game does with these keys now

Every key on this page is optional, and none of them stops a mod from loading, except a wrong `coop` in a mod with a
script. Three things to know:

- **`depends` and `conflicts` count in the catalog only.** The list in F1 > Mods, XCX Setup and the start of the game don't look
  at them. If your mod can't work without another, make it fail softly, or for a Lua mod name it in `mod.ini`'s `requires=`.
- **A mod with a `script`** takes only `shared`, `local` or `never` for `coop`: with anything else it isn't started. Its `name` is
  not read when it has a backslash in it, and its whole `mod.json` must stay within 64 KiB, card included.
- **Pictures** are files the game ignores.

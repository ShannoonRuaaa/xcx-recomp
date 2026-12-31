# Pages of mods in the game's menu

A mod can have a full page that opens from the game's own menu: a book of records, a planner, a list of goals. The mod is WebAssembly
([wasm-mods.md](wasm-mods.md) says how to write, compile and build one); it draws the page from the game's pieces and hears the controller. The game does the
rest: the row in the menu, the backdrop, windows and cursor in the look of its own pages, the bar of buttons, fonts, and
closing a page that goes wrong.

```json
{
  "id": "my-page",
  "requires": ["wasm-mods", "mod-screens"],
  "menu": {"list": "intel", "label": "{title}", "screen": "main.wasm"}
}
```

| Key | |
|---|---|
| `list` | the list the row goes at the end of: `"intel"`, which has room for two rows of mods |
| `label` | what the row says, `{name}` for a text of the mod's folder. At most 95 bytes, without a backslash (write `é` as it is, not as `\u00e9`); the menu shows the first 63, without the button icons |
| `screen` | the `.wasm` with the page; it may be the one of `"script"` or `"draw"` |

Pages need game version 2.0.0. `"mod-screens"` in `"requires"` is needed: a game without pages would show the mod as on, and no row. The rows go to the first mods on the **Load order** tab that
want one; the others say so on their page in the Mod Catalog.

## The module

Three functions, all or none of them:

```c
#include "mod_api.h"
static int at;

void MOD_EXPORT(screen_open)(void) { at = 0; }

void MOD_EXPORT(screen_input)(uint32_t down, uint32_t held) {
    (void)held;
    if (down & PAD_B) screen_close();
    if (down & PAD_DOWN) at = (at + 1) % 3;
    if (down & PAD_UP) at = (at + 2) % 3;
}

void MOD_EXPORT(screen_draw)(uint32_t ms) {
    (void)ms;
    crumb("{title}");
    piece(PIECE_WINDOW, "{list}", 40, 60, 400, 200);
    for (int i = 0; i < 3; i++) {
        if (i == at) piece(PIECE_CURSOR, "", 52, 96 + 40 * (float)i, 376, 36);
        text_fit(i == 1 ? "{second|20}" : "{other}", 64, 104 + 40 * (float)i, 18, 350, 0xf0f4f8ff, 0);
    }
    hint(BUTTON_B, "{back}");
}
```

- **`screen_open`** when the page opens. The module is a fresh one each time: its memory is as in the file, so what is to last goes into the save with
  `store_set`, and what the script counts is there with `store_get` ([wasm-mods.md](wasm-mods.md), "Keeping numbers and sharing bytes").
- **`screen_input(down, held)`** once for each press, in their order, before the frame is drawn. `down` is the button pressed (`PAD_A` ... `PAD_DOWN`), `held`
  all that are down. The left stick counts as the arrows. A held arrow comes again after 0.35 s and then every 0.08 s; other buttons come once. A press is a call
  of its own, up to 32 while a frame is slow; buttons that went down at the same moment come in one. The sticks' clicks, ZL and ZR are not heard.
- **`screen_draw(ms)`** for every frame, with a clock in milliseconds. It draws the whole page: nothing stays from the frame before.

The page is up until `screen_close()`. While it is up the game hears no button. **Holding B for a second and a half always closes it**, whatever the page does. It also closes when
its mod is turned off.

## Drawing

All numbers are pixels of a 1280 x 720 page, which the game puts in the middle of any picture as large as fits. Colors are `0xRRGGBBAA`. What is drawn later is on top.

| Call | |
|---|---|
| `piece(PIECE_..., title, x, y, w, h)` | a part of the game's look: `WINDOW`, `POPUP`, `CURSOR`, `GRAB` (the cursor while something is moved), `BOX`, `CHECKED`, `TICK`, `PADLOCK`, `BUTTON` (the title names it: `"{button.l}"`) |
| `text(s, x, y, size, angle, color, flags)` | one line; `CENTER`, `RIGHT` and `MIDDLE` say what `x` and `y` are. `NUMERALS` is for a box alone: a page leaves such a text out |
| `text_fit(s, x, y, size, w, color, flags)` | one line, cut with dots where it is wider than `w`; gives the width it took |
| `para(s, x, y, size, w, line, color)` | lines broken at `w`, `line` pixels apart; gives the height |
| `text_width(s, size)` | how wide a text is |
| `rect`, `line`, `circle`, `quad`, `panel`, `bar` | plain shapes; a `quad` with one corner given twice is a triangle |
| `clip(x, y, w, h)` | what follows is cut to that part; with a width of 0 to the whole page again |
| `crumb(s)` | where the page is, at the top left |
| `hint(BUTTON_..., word)` | a button and what it does in the bar at the foot, from the right; `BUTTON_MINUS` on the left, `BUTTON_SIDES` is left and right |
| `note(s)` | a band across the middle: a word to the player over the whole page |

`value`, `setting` and `now` read the mod's [rule values](mod-logic.md) and [settings](mod-settings.md). Actions and the other calls marked "script" in
`mod_api.h` stop the page.

## Texts

The texts are in the mod's folder ([mod-folders.md](mod-folders.md)), `text/en.json` (`{"format": 1, "texts": {"title": "My Page"}}`) and one file for each other language, and the page names them in braces. The mod never
handles a player's language: the game fills the text in, measures it and picks the font.

- `{name}` is the text of that name, in the language of the game. One without a translation is in English.
- `{name|20|{hero}}` gives it parts: they stand for the `%d` and `%s` of the text in their order, and a part may be a name itself, four deep.
  A percent sign in a text with parts is written `%%`.
- `{button.a}` (`b`, `x`, `y`, `l`, `r`, `plus`, `minus`) is that button as the player's controller shows it.
- Keep every word a player reads in these files. In Japanese, Korean and Chinese the game's font has the characters of the files, and may lack one that is only in the module.
- Changed files are read again when a mod is turned on or off or updated, and at the next start.
- A name nobody has stays as it is written, braces and all, so a slip of the pen shows.

[examples/mods/field-goals](../examples/mods/field-goals) is a whole page in one file with the script that counts for it: a list with bars, a popup, and texts in English and German.

## Limits

| | |
|---|---|
| steps | 100,000 for a frame: `screen_open`, all presses and `screen_draw` together |
| shapes and texts | 1,024 shapes and 32 KB of text a frame |
| one text | 512 bytes, 1,023 with its names filled in |
| filled in | 128 KB of text a frame with its names filled in; measured texts have as much again |
| paint | a frame's shapes cover at most 24 pages |
| the module | as every module ([wasm-mods.md](wasm-mods.md#on-the-players-pc)) |
| folder texts | 1,024 names a mod, 16 mods |

A page past the first two, or one that traps, is **closed in the same frame**: the menu under it answers again, a notice on the field and the mod's page in the Mod Catalog
say that it stopped, and the log has the reason. The row stays, and choosing it starts the page anew. A single shape with a number that is not one, an unknown
piece, a text that is too long or not printable, and what comes past the paint or the filled-in text of a frame is left out alone, with a line in the log. A text that can't be measured is 0 wide.

A mod without a page costs nothing, and one with a page nothing while it is closed: the module is only loaded when its row is chosen.

## In the code

- `runtime/mod_screen_row.h`: `"menu"` in mod.json, for the game and for `--check-mod`.
- `runtime/mod_screen.c`: the rows, the page that is up. The game's thread reads the controller and queues presses, the overlay's thread runs the module. The
  menu's update never waits for a mod.
- `runtime/mod_menu_adapter.c` puts the rows into the game's list ([menu-rows.md](menu-rows.md)).
- `runtime/wasm_page.c`: what a page may hold, and the names in its texts. `runtime/mod_texts.c`: a folder's texts by name.
- `runtime/ui/screen_page.cpp` draws it.
- Tests: `tests/wasm_page_test.py`, `tests/mod_screen_test.py`, `tests/screen_page_test.py`, `tests/mod_check_test.py` (the notes on `"menu"`), `tests/folder_text_test.py` (with `mod_texts.c`), `tests/menu` and `tests/wasm_mod_build_test.py`.

// Pages mods open from the game's menu (docs/mod-screens.md). A mod whose mod.json has
//     "menu": {"list": "intel", "label": "{title}", "screen": "main.wasm"}      (and "requires": ["mod-screens"])
// has a row in that list of the main menu; choosing it opens a full page the mod draws and the pad steers.
//
// Two threads. The game's asks once a frame while the menu waits (mod_screen_tick): it reads the pad, makes presses and key repeats of
// it and puts them in a queue. The overlay's (mod_screen_frame) loads the mod's module, hands it the presses and asks it for its shapes.
// So a mod that is slow or never ends costs the overlay its limit of steps and never holds the game's thread, and the page is gone
// in the same frame.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "wasm_mod.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_LIST_INTEL, MOD_LISTS };
enum { MOD_ROWS_INTEL = 2 };   // rows a list has room for (nine show at once)

// ---- the rows, on the menu's thread
// Reads the enabled mods' mod.json again when they changed; else two loads. Called before the menu's lists are built.
void mod_screen_rows_update(void);
// Once a frame, on the overlay's thread: tells on the Mods tab which mods get no row. Three loads while nothing changed.
void mod_screen_watch(void);
int mod_screen_rows(int list);                          // how many a list has, in load order
// Row i's label in the game's language, "" when it is gone.
const char *mod_screen_label(int list, int i);
// The answer to the menu's question about row i (ops: docs/menu-rows.md): 0 shown, 1 enabled, 4 has what it opened ended, 6 chosen.
int mod_screen_answer(int list, int i, uint32_t op);

// ---- the page
void mod_screen_open(int list, int i);
int mod_screen_tick(void);            // once a frame while the menu waits: 1 while the page is up
void mod_screen_close(void);          // any thread
void mod_screen_no_overlay(void);     // the overlay could not be set up: no rows and no page from now on
int mod_screen_up(void);              // any thread: one load

// ---- the overlay's thread
int mod_screen_live(void);            // there is something to draw or to let go of: two loads
typedef struct { const WasmPage *page; float alpha; } ModScreenFrame;   // alpha: fading in
// The page's shapes for this frame, good until the next call; 0 when there is none.
int mod_screen_frame(WasmPageMeasure measure, ModScreenFrame *out);
void mod_screen_painted(uint64_t ns);                   // what painting this frame's shapes took
void mod_screen_left_out(const char *why);              // a shape was left out: logged once a reason
const char *mod_screen_text(const char *name, void *);  // a name in one of its texts (wasm_page.h's WasmPageName)

#ifdef __cplusplus
}
#endif

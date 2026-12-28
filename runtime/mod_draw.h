// Mods that draw (runtime/mod_draw.c). A mod whose mod.json has "draw": "main.wasm" (and "requires": ["wasm-draw"]) has a
// box on the field: every frame it is up, the game copies the mod's rules values, its settings and the player's target, calls the module's draw(ms)
// and draws the shapes it gave (wasm_draw.h checks them, ui/mod_box.cpp draws them). The rules count, the module only looks.
//
// All of it is for the overlay's thread alone, but for mod_draw_boxes.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "wasm_mod.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_DRAW_MAX = 16 };   // mods that draw at once; more are left out with a log line

// Once a frame before the others: the enabled mods' modules, read again when the mods change; one that was stopped starts again after a save load.
// 1 when a mod wants to be asked this frame. A mod whose last draw returned 0 is asleep until one of its values or settings
// changes, its script shows or shares something else or a save loads, so a mod with nothing to show costs one comparison.
int mod_draw_wants(void);
int mod_draw_boxes(void);   // any thread: 1 while a mod wants a box, so that the field's state is kept for it (game_field.c)
int mod_draw_count(void);   // the mods there are, in the order of the Mods tab's list: the order their boxes stack in
// A shape of mod i's box was left out: logged once a reason.
void mod_draw_left_out(int i, const char *why);
// Mod i's box and shapes this frame, which are good until the next call for the same mod. 0: nothing to draw.
int mod_draw_frame(int i, uint64_t now_ms, const WasmBox **box, const WasmShape **shapes, int *n);
// The mod's text of that name in the game's language ("texts" in its rules): a WasmDrawName, its user a pointer to i.
const char *mod_draw_text(const char *name, void *i);

// Where a box goes: *top is the next free place under the mini-map, in 720p pixels, and moves down past this one. 0 when the
// screen has no room left for it.
enum { MOD_DRAW_TOP = 302, MOD_DRAW_GAP = 10, MOD_DRAW_BOTTOM = 560 };
int mod_draw_place(float *top, float h);

#ifdef __cplusplus
}
#endif

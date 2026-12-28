// The game's checks on what a mod draws (wasm_mod.h). A mod's numbers, texts and names come from a stranger, so
// nothing reaches the overlay (ui/mod_box.cpp) before these said yes. No state, no game, no lock: tests/wasm_draw_check.c.
#pragma once
#include <stddef.h>
#include "wasm_mod.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { WASM_BOX_W = 320, WASM_BOX_H = 180 };   // the largest box
enum { WASM_BLEED = 32 };       // how far a shape may be drawn outside its box; the overlay cuts there
enum { WASM_REACH = 1000 };     // how far from the box's corner a number may be: beyond the cut, but no wild values
enum { WASM_AREA = 8 };         // all shapes of a frame paint at most this many times the largest box
enum { WASM_SIZE_MIN = 6, WASM_SIZE_MAX = 60, WASM_LINE_MAX = 8 };
enum { WASM_TEXT_OUT = 256 };   // a text with its names filled in

// A name in {braces} in a text, or NULL when there is none of that name (the text then keeps the braces).
typedef const char *(*WasmDrawName)(const char *name, void *user);

typedef struct { float area; } WasmDrawFrame;   // what the frame has painted; {0} at its start

// Bytes of the UTF-8 character at s, 0 when it is none that a mod may show.
size_t wasm_draw_character(const char *s, size_t n);
// NULL when it can be drawn, else why not (a constant).
const char *wasm_draw_box(const WasmBox *b);
// The same for a shape. A text comes out in `text`, always a whole UTF-8 string of printable characters.
const char *wasm_draw_shape(WasmDrawFrame *f, const WasmShape *s, WasmDrawName name, void *user, char text[WASM_TEXT_OUT]);

#ifdef __cplusplus
}
#endif

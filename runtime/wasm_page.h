// The game's checks on a mod's page (wasm_mod.h's WasmPageShape), as wasm_draw.h's are for a box. Everything on a page comes from a
// stranger, so nothing reaches the overlay (ui/screen_page.cpp) before these said yes. No state, no game, no lock: tests/wasm_page_check.c.
//
// A name in {braces} in a text is one of the mod's own texts. It may be given parts, which stand for the %s and %d of that
// text in their order: {of|12|50}, {who-did|{hero}|{deed}}. {button.a} is the player's own button.
#pragma once
#include <stddef.h>
#include "wasm_mod.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { WASM_PAGE_W = 1280, WASM_PAGE_H = 720, WASM_PAGE_REACH = 4000 };   // how far off the page a number may be: beyond the cut, no wild values
enum { WASM_PAGE_AREA = 24 };       // all shapes of a frame paint at most this many times the page
enum { WASM_PAGE_SIZE_MIN = 6, WASM_PAGE_SIZE_MAX = 120, WASM_PAGE_LINE_MAX = 40 };
enum { WASM_PAGE_OUT = 1024 };      // a text with its names filled in
enum { WASM_PAGE_FILLED = 128 << 10 };   // all of a frame, the drawn ones and the measured ones each: a short name can stand for a long text
// The bytes a button is in a filled text, which the drawing turns into the player's icon. The first four are folder_text.h's.
enum { WASM_CHAR_A = 1, WASM_CHAR_Y, WASM_CHAR_PLUS, WASM_CHAR_MINUS, WASM_CHAR_B, WASM_CHAR_X, WASM_CHAR_L, WASM_CHAR_R, WASM_CHARS };

// The text of a name; NULL when there is none, and the text then keeps the braces. Good until the next call.
typedef const char *(*WasmPageName)(const char *name, void *user);

typedef struct { float area; uint32_t bytes; } WasmPageFrame;   // what the frame has painted, and its texts with their names filled in; {0} at its start

// The text with its names filled in: always whole UTF-8, with no control character but a line's end and the buttons above. NULL when
// done, else why not (a constant) and an empty text.
const char *wasm_page_text(const char *s, size_t n, WasmPageName name, void *user, char out[WASM_PAGE_OUT]);
// NULL when the shape can be drawn, its text in out; else why not (a constant).
const char *wasm_page_shape(WasmPageFrame *f, const WasmPageShape *s, const char *text, WasmPageName name, void *user, char out[WASM_PAGE_OUT]);

#ifdef __cplusplus
}
#endif

// What the game and a compiled WebAssembly mod (a library made from its .wasm) say to each other. The library's side is the shim
// it is built with, tools/wasm_mod/shim.c; the game checks abi and size before it uses one.
#pragma once
#include <stdint.h>

enum { WASM_MOD_ABI = 3, WASM_MOD_TEXT = 64, WASM_MOD_STATE = 256, WASM_MOD_SHAPES = 64 };

// Why a call did not return on its own. Below 100: wasm2c's own traps (out of bounds, deep recursion, division...).
enum { WASM_MOD_OK = 0, WASM_MOD_OUT_OF_STEPS = 100, WASM_MOD_BAD_POINTER, WASM_MOD_NO_STACK, WASM_MOD_NOT_LIVE,
       WASM_MOD_REFUSED /* the game said no, with a reason */, WASM_MOD_NO_MEMORY, WASM_MOD_WRONG_PLACE /* a drawing call in the script, or the
       other way round */, WASM_MOD_TOO_MANY_SHAPES, WASM_MOD_SHOWS_TOO_MUCH };

// A mod has up to two instances, each with its own memory and limits, so that the game's frames never wait for the mod thread: the script,
// which hears the game's events on the mod thread, and the drawing, on the overlay's. All the drawing knows of the script is the state it
// gave with show(). Each side is for one thread at a time; the two may run at once.
enum { WASM_MOD_SCRIPT, WASM_MOD_DRAWS, WASM_MOD_SIDES };

// One draw. Sizes and places are pixels of a 1280 x 720 picture, from the box's top left corner. Everything is as the mod gave it:
// wasm_draw.h checks it.
typedef struct WasmBox { uint32_t anchor; float w, h; } WasmBox;
enum { WASM_ANCHOR_MINIMAP };   // under the mini-map, right aligned
enum { WASM_SHAPE_PANEL, WASM_SHAPE_QUAD, WASM_SHAPE_TEXT, WASM_SHAPE_BAR, WASM_SHAPE_KINDS };
enum { WASM_PANEL_DARK, WASM_PANEL_STARS, WASM_PANELS };   // a slanted HUD readout; the top item rarity's starfield
enum { WASM_QUAD_OPEN = 1 };                               // the outline is a line through the four points, not closed
enum { WASM_TEXT_CENTER = 1, WASM_TEXT_RIGHT = 2, WASM_TEXT_MIDDLE = 4 /* y is its middle */,
       WASM_TEXT_NUMERALS = 8 /* the font of the game's own numbers */, WASM_TEXT_STYLES = 16 };
typedef struct WasmShape {
    uint32_t what, style;   // the panel's, or a quad's or a text's flags
    uint32_t color, line;   // 0xRRGGBBAA: the fill, a quad's outline
    float v[9];             // panel: x y w h slant; quad: x y of 4 points, the line's width; text: x y size angle (radians, about x y);
                            // bar: x y w h share
    uint32_t len;           // of the text, as given: more than fits is for the game to refuse
    char text[WASM_MOD_TEXT];
} WasmShape;

// What a draw may read (mod_draw.c), values and settings by name: copies the game made, good until the next feed.
typedef struct WasmModFeed {
    uint32_t nvalues, nsettings;
    uint32_t target;   // the family of the enemy the player has targeted, 0 none
    const char (*value_names)[48];
    const uint32_t *values;
    const char (*setting_names)[65];
    const uint32_t *settings;
} WasmModFeed;

// What the mod asks the game for, answered at once. text is not ended by a 0.
enum { WASM_ASK_LOG = 1, WASM_ASK_HAS, WASM_ASK_LIMIT, WASM_ASK_FLAG, WASM_ASK_VALUE, WASM_ASK_SETTING, WASM_ASK_SET_FLAG, WASM_ASK_GIVE,
       WASM_ASK_TOAST, WASM_ASK_SHOW };
typedef struct WasmModAsk {
    uint32_t what, len, a, b, c;
    const char *text;
} WasmModAsk;
typedef int (*WasmModAnswer)(void *mod, const WasmModAsk *ask, uint32_t *out);   // 0: the mod is stopped (WASM_MOD_REFUSED)

// An event's fields by number, as mod_calls.json names them for authors (EVENT_ROW); one the event does not have reads 0.
enum { WASM_FIELD_SEQ, WASM_FIELD_TIME, WASM_FIELD_ROW, WASM_FIELD_FAMILY, WASM_FIELD_KIND, WASM_FIELD_ZONE, WASM_FIELD_FROM, WASM_FIELDS };

// steps: how many the call may take (docs/wasm-mods.md says what one is).
typedef struct {
    uint32_t abi, size;
    // The script: the names of the handlers the mod has ("init", "on_enemy_defeated"), NULL after the last.
    const char *const *handlers;
    void (*host)(WasmModAnswer answer, void *mod);   // who answers what it asks for: before its start
    int (*start)(int side, uint32_t steps);          // from the beginning, its memory as the file has it; after a stop, the only way back
    int (*call)(int handler, const uint32_t fields[WASM_FIELDS], uint32_t steps);   // one by its place in handlers; fields NULL: no event
    uint32_t (*steps_used)(int side);                // of its last call, for a log line
    uint32_t (*memory)(int side);                    // bytes of its memory now
    void (*end)(int side);                           // gives its memory back: before the library is closed, which alone would keep it
    // NULL for a mod that draws nothing. One draw, with what the script showed last; *stay 0: the box is finished.
    int (*draw)(uint32_t ms, const WasmModFeed *feed, const uint8_t *state, uint32_t len, uint32_t steps, int *stay);
    int (*shapes)(const WasmBox **box, const WasmShape **out);   // of the last draw that returned; *box NULL: none asked for
    const char *(*missed)(void);                     // a name the last draw asked for that the feed does not have (it got 0), else NULL
} WasmModApi;
// The library exports: const WasmModApi *wasm_mod_api(void);

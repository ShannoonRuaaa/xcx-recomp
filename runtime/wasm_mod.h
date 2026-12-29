// What the game and a compiled WebAssembly mod (a library made from its .wasm) say to each other. The library's side is the shim
// it is built with, tools/wasm_mod/shim.c; the game checks abi and size before it uses one.
#pragma once
#include <stdint.h>

enum { WASM_MOD_ABI = 7, WASM_MOD_TEXT = 64, WASM_MOD_STATE = 256, WASM_MOD_SHAPES = 64,
       WASM_PAGE_SHAPES = 1024, WASM_PAGE_TEXT = 32 << 10 /* of a frame */, WASM_PAGE_ONE = 512 /* of one text */ };

// Why a call did not return on its own. Below 100: wasm2c's own traps (out of bounds, deep recursion, division...).
enum { WASM_MOD_OK = 0, WASM_MOD_OUT_OF_STEPS = 100, WASM_MOD_BAD_POINTER, WASM_MOD_NO_STACK, WASM_MOD_NOT_LIVE,
       WASM_MOD_REFUSED /* the game said no, with a reason */, WASM_MOD_NO_MEMORY, WASM_MOD_WRONG_PLACE /* a drawing call in the script, or the
       other way round */, WASM_MOD_TOO_MANY_SHAPES, WASM_MOD_SHOWS_TOO_MUCH };

// A mod has up to three instances, each with its own memory and limits, so that the game's frames never wait for the mod thread: the script,
// which hears the game's events on the mod thread, and the drawing, on the overlay's. All the drawing knows of the script is the state it
// gave with show(). The third is a page the mod opens from the game's menu (mod_screen.h), also on the overlay's thread and there only while
// it is open. Each side is for one thread at a time; they may run at once.
enum { WASM_MOD_SCRIPT, WASM_MOD_DRAWS, WASM_MOD_SCREEN, WASM_MOD_SIDES };

// One draw. Sizes and places are pixels of a 1280 x 720 picture, from the box's top left corner. Everything is as the mod gave it:
// wasm_draw.h checks it.
typedef struct WasmBox { uint32_t anchor; float w, h; } WasmBox;
enum { WASM_ANCHOR_MINIMAP };   // under the mini-map, right aligned
enum { WASM_SHAPE_PANEL, WASM_SHAPE_QUAD, WASM_SHAPE_TEXT, WASM_SHAPE_BAR, WASM_SHAPE_KINDS };
enum { WASM_PANEL_DARK, WASM_PANEL_STARS, WASM_PANELS };   // a slanted HUD readout; the top item rarity's starfield
enum { WASM_QUAD_OPEN = 1 };                               // the outline is a line through the four points, not closed
enum { WASM_TEXT_CENTER = 1, WASM_TEXT_RIGHT = 2, WASM_TEXT_MIDDLE = 4 /* y is its middle */,
       WASM_TEXT_NUMERALS = 8 /* the font of the game's own numbers: a box's alone */, WASM_TEXT_STYLES = 16 };
typedef struct WasmShape {
    uint32_t what, style;   // the panel's, or a quad's or a text's flags
    uint32_t color, line;   // 0xRRGGBBAA: the fill, a quad's outline
    float v[9];             // panel: x y w h slant; quad: x y of 4 points, the line's width; text: x y size angle (radians, about x y);
                            // bar: x y w h share
    uint32_t len;           // of the text, as given: more than fits is for the game to refuse
    char text[WASM_MOD_TEXT];
} WasmShape;

// A page's shapes: places are pixels of the 1280 x 720 page. PANEL, QUAD, TEXT and BAR as in a box; these after them. The text is in the
// frame's text, len bytes from at. wasm_page.h checks each.
enum { WASM_PAGE_RECT = WASM_SHAPE_KINDS, WASM_PAGE_LINE, WASM_PAGE_CIRCLE, WASM_PAGE_CLIP, WASM_PAGE_PIECE, WASM_PAGE_FIT, WASM_PAGE_PARA,
       WASM_PAGE_CRUMB, WASM_PAGE_HINT, WASM_PAGE_NOTE, WASM_PAGE_KINDS };
// A piece of the game's look, by its place in this list (style); its text is the title or the button's word.
enum { WASM_PIECE_WINDOW, WASM_PIECE_POPUP, WASM_PIECE_CURSOR, WASM_PIECE_GRAB, WASM_PIECE_BOX, WASM_PIECE_CHECKED, WASM_PIECE_TICK, WASM_PIECE_PADLOCK,
       WASM_PIECE_BUTTON /* the one its text names, as {button.l} */, WASM_PIECES };
enum { WASM_BUTTON_A, WASM_BUTTON_B, WASM_BUTTON_X, WASM_BUTTON_Y, WASM_BUTTON_L, WASM_BUTTON_R, WASM_BUTTON_PLUS, WASM_BUTTON_MINUS, WASM_BUTTON_SIDES /* left and right */, WASM_BUTTONS };
typedef struct WasmPageShape {
    uint32_t what, style, color, line;
    float v[9];             // rect: x y w h line's width; line: x y x y width; circle: x y radius line's width; clip, piece: x y w h;
                            // fit: x y size width; para: x y size width line's height
    uint32_t at, len;
} WasmPageShape;
// The size a text takes on the page, its names filled in: WIDTH its width, PARA the height of its lines.
enum { WASM_MEASURE_WIDTH, WASM_MEASURE_PARA };
typedef float (*WasmPageMeasure)(void *user, int what, const char *text, uint32_t len, float size, float w, float line);
// The calls into a page: opened; a press (down: the buttons that went down or repeat, held: all that are down); a frame (its ms).
enum { WASM_SCREEN_OPEN, WASM_SCREEN_INPUT, WASM_SCREEN_DRAW };
typedef struct WasmPage {
    const WasmPageShape *shapes;
    const char *text;
    int n, close;           // close: the mod asked for its end in the last call
} WasmPage;

// What a draw or a page may read by name, and the target, for a draw alone: copies the game made (mod_feed.h, mod_draw.c), good until the next feed.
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
       WASM_ASK_TOAST, WASM_ASK_SHOW, WASM_ASK_TUTORIAL };
typedef struct WasmModAsk {
    uint32_t what, len, a, b, c;
    const char *text;
} WasmModAsk;
typedef int (*WasmModAnswer)(void *mod, const WasmModAsk *ask, uint32_t *out);   // 0: the mod is stopped (WASM_MOD_REFUSED)

// What any side of the mod asks for about what it keeps and shares (mod_store.h), answered at once on the side's own thread.
enum { WASM_ASK_STORE_GET = 16, WASM_ASK_STORE_SET, WASM_ASK_SHARE, WASM_ASK_SHARED };
enum { WASM_KEEP_BYTES = 4096 };   // of a block
typedef struct WasmKeepAsk {
    uint32_t what, side, len, value;   // len: the name's, not ended by a 0. value: what a set gives
    const char *name;
    const uint8_t *from;               // a share's n bytes
    uint8_t *to;                       // room for n bytes of a block: n is at most WASM_KEEP_BYTES
    uint32_t n;
} WasmKeepAsk;
typedef void (*WasmKeepAnswer)(void *mod, const WasmKeepAsk *ask, uint32_t *out);   // *out is what the mod gets if the answer leaves it

// An event's fields by number, as mod_calls.json names them for authors (EVENT_ROW); one the event does not have reads 0.
enum { WASM_FIELD_SEQ, WASM_FIELD_TIME, WASM_FIELD_ROW, WASM_FIELD_FAMILY, WASM_FIELD_KIND, WASM_FIELD_ZONE, WASM_FIELD_FROM, WASM_FIELD_RANK, WASM_FIELD_OWN, WASM_FIELDS };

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
    const char *(*missed)(int side);                 // a name the last call of that side asked for that the feed does not have (it got 0), else NULL
    // NULL for a mod without a page. Its side starts with start(WASM_MOD_SCREEN). feed as draw's; *page is good until the next call.
    int (*screen)(int what, uint32_t a, uint32_t b, const WasmModFeed *feed, uint32_t steps, WasmPage *page);
    void (*screen_host)(WasmPageMeasure measure, void *user);   // before its start
    void (*keep_host)(int side, WasmKeepAnswer answer, void *mod);   // who keeps what this side asks for: before its start
} WasmModApi;
// The library exports: const WasmModApi *wasm_mod_api(void);

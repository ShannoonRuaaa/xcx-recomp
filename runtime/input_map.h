// Keyboard, mouse and gamepad bindings, free of any window system: the tables map platform-neutral key and pad ids to
// Switch actions. input_win.c translates Win32 virtual keys and SDL buttons to these ids (one place); a Linux port
// translates SDL scancodes the same way. The remapping rows of the menu's Controls tab (ui/binds_page.cpp) edits a copy of the tables and writes
// the bind_ lines; input_win.c applies changed lines while the game runs. Layout in docs/controls.md.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Actions are the bit numbers of libnx HidNpadButton (input.h); 16..23 are the stick directions, which keys drive as
// stick deflection. B_SCREENSHOT is ours, not the game's: input_shot_key and input_shot_pressed (input.h) read it and
// the game never sees it.
enum {
    B_A = 0, B_B, B_X, B_Y, B_STICK_L, B_STICK_R, B_L, B_R, B_ZL, B_ZR, B_PLUS, B_MINUS, B_LEFT, B_UP, B_RIGHT, B_DOWN,
    B_SL_LEFT = 16, B_SL_UP, B_SL_RIGHT, B_SL_DOWN, B_SR_LEFT, B_SR_UP, B_SR_RIGHT, B_SR_DOWN,
    B_SCREENSHOT = 24,
    ACTION_COUNT = 25
};

// Keys and mouse buttons. F1, F10, F11 and Esc belong to the menu and the window, F8 to the flight recorder: no ids.
enum {
    KEY_NONE = 0,
    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,   // letters and digits are
    KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z,   // consecutive
    KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
    KEY_SPACE, KEY_TAB, KEY_LSHIFT, KEY_LCTRL, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
    KEY_MOUSE_L, KEY_MOUSE_R, KEY_MOUSE_M, KEY_MOUSE_X1, KEY_MOUSE_X2,   // the mouse buttons are consecutive
    KEY_ENTER, KEY_BACKSPACE, KEY_RSHIFT, KEY_RCTRL, KEY_LALT, KEY_CAPSLOCK, KEY_INSERT, KEY_DELETE, KEY_HOME, KEY_END,
    KEY_PAGEUP, KEY_PAGEDOWN,
    KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F9, KEY_F12,
    KEY_NUM0, KEY_NUM1, KEY_NUM2, KEY_NUM3, KEY_NUM4, KEY_NUM5, KEY_NUM6, KEY_NUM7, KEY_NUM8, KEY_NUM9,   // consecutive
    KEY_NUM_ADD, KEY_NUM_SUB, KEY_NUM_MUL, KEY_NUM_DIV, KEY_NUM_DECIMAL,
    // the punctuation keys of a US keyboard, by position; the character on the key follows the keyboard layout
    KEY_MINUS, KEY_EQUALS, KEY_LBRACKET, KEY_RBRACKET, KEY_SEMICOLON, KEY_APOSTROPHE, KEY_COMMA, KEY_PERIOD, KEY_SLASH,
    KEY_BACKSLASH, KEY_GRAVE,
    KEY_COUNT
};

// Gamepad inputs by position (Nintendo layout, as SDL names them), platform-neutral like the key ids. ZL and ZR are the
// analog triggers; input.c translates SDL buttons and axes to these (one place). The ones after ZR are on some gamepads
// only (Share is Capture on a Switch pad; paddle 1 is the upper one of its side) and have no default.
enum {
    PAD_NONE = 0,
    PAD_SOUTH, PAD_EAST, PAD_WEST, PAD_NORTH, PAD_LSTICK, PAD_RSTICK, PAD_L, PAD_R, PAD_START, PAD_BACK,
    PAD_DPAD_LEFT, PAD_DPAD_UP, PAD_DPAD_RIGHT, PAD_DPAD_DOWN, PAD_ZL, PAD_ZR,
    PAD_SHARE, PAD_PADDLE_R1, PAD_PADDLE_L1, PAD_PADDLE_R2, PAD_PADDLE_L2, PAD_TOUCHPAD,
    PAD_COUNT
};

// Gamepad layouts (XCX_PAD_LAYOUT): which face button is Switch A. Nintendo: by position, east A, south B, west Y,
// north X. Xbox: south A, east B, west X, north Y, as an Xbox pad labels them (cross A, circle B on a PlayStation pad).
enum { PAD_LAYOUT_NINTENDO, PAD_LAYOUT_XBOX, PAD_LAYOUT_COUNT };

enum { INPUT_BINDING_MAX = 96, INPUT_PAD_BINDING_MAX = 48 };

typedef struct { uint8_t key; uint8_t action; } Binding;
typedef struct { uint8_t pad; uint8_t action; } PadBinding;
// The default keys: made for this game, or the ones the recomp had before (the setting XCX_KEY_LAYOUT).
enum { KEY_LAYOUT_XCX = 0, KEY_LAYOUT_CLASSIC, KEY_LAYOUT_COUNT };
// The keyboard and mouse table and one gamepad table per layout.
typedef struct InputMap {
    Binding keys[INPUT_BINDING_MAX];
    int nkeys;
    PadBinding pads[PAD_LAYOUT_COUNT][INPUT_PAD_BINDING_MAX];
    int npads[PAD_LAYOUT_COUNT];
    uint8_t key_layout;   // KEY_LAYOUT_*: whose defaults the keys start from
} InputMap;

// The tables in effect. Defaults are the layouts in docs/controls.md; input_map_reset restores them, with the
// XCX key layout.
extern InputMap input_map;

void input_map_reset(void);
// The script and xcx.ini names, any case when parsed; NULL for an id without one. Actions: A B X Y LCLICK RCLICK L R ZL
// ZR PLUS MINUS LEFT UP RIGHT DOWN, then LSTICK_LEFT LSTICK_UP LSTICK_RIGHT LSTICK_DOWN and the same for RSTICK (the
// stick directions the keys drive), then SCREENSHOT. Keys: a-z 0-9 space tab lshift ... (key_names in input_map.c). Pads: south east ...
const char *input_action_name(int action);
const char *input_key_name(int key);
const char *input_pad_name(int pad);
// 1 for an action a gamepad button can press: all but the stick directions, which take keys only.
int input_action_takes_pad(int action);
// Replaces every binding of the action `button` (an action name) with `list`: comma separated "pad:<name>" and
// "key:<name>" entries, "key:default" / "pad:default" for that part's defaults, or "none" for no input. A part the list
// names neither way is left unbound. Pad names are physical buttons, so pad entries go into the gamepad table of every
// layout; pad:default keeps each layout's own button. Stick directions take keys only. Invalid entries are logged and
// skipped; when none is valid the action keeps its bindings. 1 when applied.
int input_map_bind(const char *button, const char *list);
// Applies the XCX_BIND_<action> settings (cfg_get) over the defaults of the key layout: at start, and again when one of
// them changes. XCX_KEY_LAYOUT names the layout; unset or auto is the XCX one, or the classic one when a line names a key
// or leaves its keys out (input_bind_lines_change_keys). A default key goes to the button that a line binds to it, unless
// its own action has a line too (in the classic layout only the screenshot's does).
void input_map_configure(void);

// KEY_LAYOUT_* for a XCX_KEY_LAYOUT value ("xcx" or "classic", any case), -1 for anything else; and back.
int input_key_layout_named(const char *setting);
const char *input_key_layout_name(int layout);
// A bind line gives a game button or a stick direction other keys than its defaults: Automatic is then the classic layout.
int input_bind_lines_change_keys(void);
// The XCX_KEY_LAYOUT value to write along with bind lines made from m, so that they keep meaning the same; NULL when the
// setting names a layout already.
const char *input_key_layout_to_write(const InputMap *m);

// The layout for a XCX_PAD_LAYOUT value: "nintendo" or "xbox" (any case); anything else ("auto", NULL) picks Nintendo
// when the pad's east button is labelled A (a Switch Pro Controller, a GuliKit) and Xbox otherwise.
int input_pad_layout_pick(const char *setting, int east_labelled_a);
// Whether SDL passes gamepad presses and stick movements to the game while its window has no focus
// (XCX_PAD_BACKGROUND, input.c start): "1" on, "0" off. Anything else ("auto", NULL) is on unless Steam started the
// game: then the focus goes to Steam's overlay and menus, whose gamepad it is while they are open; elsewhere the
// gamepad keeps playing while another window has the focus.
int input_pad_background_pick(const char *setting, int under_steam);
// down[pad] != 0 for the gamepad inputs held. Returns the Switch button bits (0..15) the layout's pad table presses.
uint64_t input_map_pad_buttons(const uint8_t down[PAD_COUNT], int layout);

// down[key] != 0 for the keys held. Returns the Switch button bits (0..15) the table presses.
uint64_t input_map_buttons(const uint8_t down[KEY_COUNT]);
// Update the keyboard movement modifier under the same lock as the bindings.
void input_walk_configure(const char *key, double scale);
// out = x, y of the stick (0 left, 1 right) from its four direction actions; up is +y; a diagonal is scaled to the
// unit circle.
void input_map_stick(const uint8_t down[KEY_COUNT], int stick, int32_t out[2]);
// Mouse motion in raw counts over dt_s seconds to right-stick deflection: full deflection at 3000 / sens counts/s.
// Clamped to the unit circle, up (negative dy) is +y.
void input_mouse_stick(int32_t dx, int32_t dy, double dt_s, float sens, int32_t out[2]);
// A gamepad stick's raw SDL axes (x right, y down, -32768..32767) to the stick the game sees (up is +y). The resting
// offset cx, cy (raw units, XCX_STICK_CENTER_*) is taken off and the deflection stretched so the edge still reads full,
// then the deadzone dead (0..0.9 of full deflection, XCX_STICK_DEADZONE_*) applies in one of two shapes
// (XCX_STICK_DEADZONE_SHAPE):
// - round 0: each axis on its own reads 0 under dead * 32767 and passes unchanged above it, the runtime's original
//   behaviour (at 0.0763, 2500 of 32767, with no offset the output is the original one exactly);
// - round 1: the stick's distance from center reads 0 under dead, the rest is stretched from 0 to full deflection and
//   clamped to the unit circle.
// Pure.
void input_stick_shape(int32_t x, int32_t y, int32_t cx, int32_t cy, float dead, int round, int32_t out[2]);
// The most a resting offset (XCX_STICK_CENTER_*) can be on each axis: half of full deflection (32767).
enum { INPUT_STICK_CENTER_MAX = 16384 };
// "x,y" (XCX_STICK_CENTER_*) to a resting offset, each clamped to +-INPUT_STICK_CENTER_MAX; 0, 0 and returns 0 for NULL,
// "" or a bad value.
int input_stick_center_parse(const char *s, int32_t *cx, int32_t *cy);

// ---- the remapping rows' edits, on a copy of input_map. Pure.
// action's keys (table order) / its gamepad buttons in layout, at most max; returns how many.
int input_map_keys_of(const InputMap *m, int action, uint8_t *out, int max);
int input_map_pads_of(const InputMap *m, int action, int layout, uint8_t *out, int max);
// Key slot (0 or 1) of action becomes key; KEY_NONE clears the slot. A key another action has moves here: returns that
// action, -1 when none lost it.
int input_map_set_key(InputMap *m, int action, int slot, int key);
// action's gamepad button in layout becomes pad; PAD_NONE clears it. The action that had pad takes action's old button
// (a swap; it is left without one when there was none, but the screenshot does not take the last button of A, B, Plus or
// Minus, which our menu needs: nothing changes and INPUT_PAD_NEEDED comes back): returns it, -1 when none. A remapped
// button is physical, so the face buttons (A B X Y) and the changed actions get the result in every layout: the layout
// setting no longer moves them. The screenshot's button leaves the face buttons alone unless it takes one. A change that
// puts every button of layout back at its default restores the defaults of every layout instead.
enum { INPUT_PAD_NEEDED = -2 };
int input_map_set_pad(InputMap *m, int action, int layout, int pad);
// Every key, or every gamepad button in every layout, back at its default; the other device's bindings stay.
void input_map_reset_keys(InputMap *m);
void input_map_reset_pads(InputMap *m);
// The bind_ value that gives action its bindings of m: "" when they are the defaults (no line needed), else the entries,
// with key:default / pad:default for a part at its defaults, or "none".
void input_map_line(const InputMap *m, int action, char *out, size_t n);

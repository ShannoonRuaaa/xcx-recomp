// Made by make_api.py from tools/data/mod_calls.json: change it there.
// What a mod written in C and compiled to WebAssembly may ask the game for. EXPERIMENTAL: names and meanings can still change.
//
// The module exports a function for each thing it wants to hear, all void f(void): init, on_started, on_settings_changed,
// on_enemy_defeated, on_save_loaded, on_zone_entered, on_fast_traveled, on_party_wiped, on_zone_moved, on_city_entered. The game
// calls them a moment after the event, as it does a Lua script's (docs/lua-mods.md).
//
// A module that draws exports uint32_t draw(uint32_t ms), called every frame while its box is up: 1 to stay up, 0 when there is nothing to
// show; the game then asks again when a value or setting of the mod changes, its script shows something else or a save loads. A call whose
// line begins with "draw" is for draw alone, "script" for the others alone. The two have a memory each: only show and state pass bytes across.
// Places are pixels of a 1280 x 720 picture from the box's top left corner; colors are 0xRRGGBBAA. At most 64 shapes a frame.
//
// Each call has a limit of steps. A step is a loop turn or a function call, one more for every 32 lines of C in it; a call here is 32.
// Past it, or outside its memory, the mod is stopped. Memory: at most 1 MB, with a largest size declared.
#pragma once
#include <stdint.h>
#define MOD_EXPORT(name) __attribute__((export_name(#name), visibility("default"))) name
#define MOD_IMPORT(name) __attribute__((import_module("host"), import_name(#name)))
static inline uint32_t mod_length(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

// script: a line in the game's log, at most 256 bytes; 16 lines a run
MOD_IMPORT(log) void mod_log_n(const char *s, uint32_t len);
static inline void mod_log(const char *s) { mod_log_n(s, mod_length(s)); }
// script: 1 when this build has it: "game.enemy.defeated", "event.seq" (host.has in docs/lua-mods.md)
MOD_IMPORT(has) uint32_t has_n(const char *name, uint32_t len);
static inline uint32_t has(const char *name) { return has_n(name, mod_length(name)); }
// script: one of this build's limits: "steps_per_event", "memory", "event_queue"; 0 when it has no such one
MOD_IMPORT(limit) uint32_t limit_n(const char *name, uint32_t len);
static inline uint32_t limit(const char *name) { return limit_n(name, mod_length(name)); }
// script: a field of the event being handled; 0 when it has no such one
MOD_IMPORT(event_get) uint32_t event_get(uint32_t field);
// script: one of the mod's flags ("flags" in mod.json); 0 for a name that is not there, and in init and on_started
MOD_IMPORT(flag) uint32_t flag_n(const char *name, uint32_t len);
static inline uint32_t flag(const char *name) { return flag_n(name, mod_length(name)); }
// a value of the mod's rules ("logic", "values" in mod.json); 0 for a name that is not there, and in init and on_started
MOD_IMPORT(value) uint32_t value_n(const char *name, uint32_t len);
static inline uint32_t value(const char *name) { return value_n(name, mod_length(name)); }
// a setting of the mod's page: 1 or 0 for on or off, a choice's place in its list from 0, a number as it is
MOD_IMPORT(setting) uint32_t setting_n(const char *name, uint32_t len);
static inline uint32_t setting(const char *name) { return setting_n(name, mod_length(name)); }
// script: sets one of the mod's flags. As every action: 1 taken, 0 refused (the log says why), as all are in init and on_started
MOD_IMPORT(action_flag) uint32_t action_flag_n(const char *name, uint32_t len, uint32_t value);
static inline uint32_t action_flag(const char *name, uint32_t value) { return action_flag_n(name, mod_length(name), value); }
// script: gives the player an item: type 1 to 63 but not 27, id 1 to 8191, count 1 to 99
MOD_IMPORT(action_give) uint32_t action_give(uint32_t type, uint32_t id, uint32_t count);
// script: a line on a card at the left, 1 to 95 bytes, in the player's language
MOD_IMPORT(action_toast) uint32_t action_toast_n(const char *s, uint32_t len);
static inline uint32_t action_toast(const char *s) { return action_toast_n(s, mod_length(s)); }
// draw: ms, the clock draw(ms) runs on; compare by subtracting: it wraps
MOD_IMPORT(now) uint32_t now(void);
// draw: the family of the enemy the player has targeted, the number EVENT_FAMILY and event.family give; 0 for none, or one the game counts under no family
MOD_IMPORT(target) uint32_t target(void);
// draw: once: the size of the mod's box, at most 320 x 180
MOD_IMPORT(box) void box(uint32_t anchor, float w, float h);
// draw: a slanted readout as the game's HUD has; slant: how far its top leans to the right, in pixels, at most w
MOD_IMPORT(panel) void panel(uint32_t style, float x, float y, float w, float h, float slant);
// draw: four points, filled and outlined; a point given twice in a row makes a triangle; colors are 0xRRGGBBAA, the outline 0 to 8 wide
MOD_IMPORT(quad) void quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t fill, uint32_t line, float width, uint32_t flags);
// draw: at most 64 bytes, size 6 to 60, angle in radians about x y; {name} in it is the mod's text of that name ("logic", "texts" in mod.json) in the player's language
MOD_IMPORT(text) void text_n(const char *s, uint32_t len, float x, float y, float size, float angle, uint32_t color, uint32_t flags);
static inline void text(const char *s, float x, float y, float size, float angle, uint32_t color, uint32_t flags) { text_n(s, mod_length(s), x, y, size, angle, color, flags); }
// draw: filled to share, 0 to 1
MOD_IMPORT(bar) void bar(float x, float y, float w, float h, float share, uint32_t color);
// draw: the bytes the script gave last with show, into your memory: how many, never more than len
MOD_IMPORT(state) uint32_t state(void *to, uint32_t len);
// script: hands draw at most 256 bytes, which state gives it; more stops the script
MOD_IMPORT(show) void show(const void *from, uint32_t len);
// event_get's fields: which event of its kind this is, when it happened (ms, compare by subtracting); a defeat's row, family and kind; a zone and the one before
enum { EVENT_SEQ = 0, EVENT_TIME = 1, EVENT_ROW = 2, EVENT_FAMILY = 3, EVENT_KIND = 4, EVENT_ZONE = 5, EVENT_FROM = 6 };
// box's anchor: under the mini-map, below the boxes of other mods
enum { UNDER_MINIMAP = 0 };
// panel's style
enum { PANEL_DARK = 0, PANEL_STARS = 1 };
// quad's flags: the outline is a line through the points, not closed
enum { OPEN = 1 };
// text's flags: x is the middle or the right end, y the middle; the font of the game's own numbers
enum { CENTER = 1, RIGHT = 2, MIDDLE = 4, NUMERALS = 8 };

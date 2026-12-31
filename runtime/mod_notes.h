// Notes for a mod's author: what is wrong in its mod.json (or a Lua mod's mod.ini), on which line, and what the game
// does because of it. This file, mod_notes.c and its table (mod_notes_rules.inc, written from
// tools/data/mod-check/mod-rules.json) know the rules and nothing else: no files, no menu texts, no other runtime code,
// so a check outside the game can use the same table. Reading a mod's folder and putting a note into the menu's words
// is mod_catalog_notes.h.
//
// The notes only tell. What the game accepts or refuses is decided by the files that read mod.json for real
// (mod_catalog_card.c, mod_page.c, mod_state.c, mod_rules.c, mod_package.c), and "effect" is what they do. A note never
// says a mod is fine: what a rule means, or whether another mod is there, is not looked at.
#pragma once
#include "mod_limits.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MOD_NOTES_MAX 32     // notes kept for a mod; an error takes the place of a lesser note when there are more
#define MOD_NOTE_KEY 96      // "settings.sections[0].fields[2].label", with its NUL; a longer one is cut at its start
#define MOD_NOTE_ARG 160

enum { MOD_FILE_JSON, MOD_FILE_INI, MOD_FILES };   // the file a note is about: mod.json, mod.ini; others go at the end
enum { MOD_NOTE_INFO, MOD_NOTE_WARN, MOD_NOTE_ERROR };   // skipped, nothing lost; a value cut or not used; a whole part or more lost

// What is wrong. The names mod_note_code_name gives are kept: a new code goes at the end of its group.
// a, b: the note's arguments. "line": the note's own line.
typedef enum {
    MOD_NOTE_NO_CODE,
    // the file is not JSON: always the only note of that file
    MOD_NOTE_JSON_EMPTY,        // nothing in it
    MOD_NOTE_JSON_TOP,          // it doesn't start with {
    MOD_NOTE_JSON_COMMA,        // a: the bracket that could close here ("}" or "]"); a comma is missing, or that
    MOD_NOTE_JSON_LAST_COMMA,   // a: the bracket after a comma that has nothing behind it
    MOD_NOTE_JSON_KEY,          // a key in double quotes should be here
    MOD_NOTE_JSON_COLON,        // a: the key that has no ":" after it
    MOD_NOTE_JSON_VALUE,        // a value should be here
    MOD_NOTE_JSON_QUOTE,        // a text that starts on this line has no closing quote on it
    MOD_NOTE_JSON_CONTROL,      // a tab or another control character in a text
    MOD_NOTE_JSON_ESCAPE,       // a: what follows the backslash, which is no escape
    MOD_NOTE_JSON_NUMBER,       // a: as written
    MOD_NOTE_JSON_COMMENT,      // // or /*
    MOD_NOTE_JSON_OPEN,         // the file ends inside something; a: the bracket opened on this line
    MOD_NOTE_JSON_AFTER,        // text after the last }
    MOD_NOTE_JSON_DEEP,         // a: the levels allowed
    MOD_NOTE_FILE_BIG,          // a: the size allowed ("64 KB", "1 MB")
    MOD_NOTE_FILE_NUL,          // a zero byte: not a text file (UTF-16, usually)
    MOD_NOTE_FILE_BOM,          // starts with a byte order mark: read in mod.json, refused in mod.ini
    MOD_NOTE_FILE_UTF8,         // not UTF-8
    // keys
    MOD_NOTE_UNKNOWN,           // a: the key
    MOD_NOTE_MISSPELLED,        // a: the key, fix: the likely one
    MOD_NOTE_IN_CARD,           // a: a key of the card, written outside it
    MOD_NOTE_NOT_IN_CARD,       // a: a key of the file's top level, written in the card
    MOD_NOTE_TWICE,             // a: the key
    MOD_NOTE_MISSING,           // a: the key
    // values
    MOD_NOTE_TYPE,              // a: what it should be (mod_note_kind_name)
    MOD_NOTE_LONG,              // a: the bytes allowed
    MOD_NOTE_EMPTY_TEXT,        // a text with nothing in it
    MOD_NOTE_MANY,              // a: the entries allowed
    MOD_NOTE_FEW,               // a: the entries needed
    MOD_NOTE_RANGE,             // a, b: the lowest and highest
    MOD_NOTE_WORD,              // a: as written, b: the words it may be ("" when there are many), fix: the likely one
    MOD_NOTE_ID,                // a: as written; not an id
    MOD_NOTE_NAME,              // a: as written; a quote, backslash, control character, or a space at an end
    MOD_NOTE_TAG,               // a: as written
    MOD_NOTE_LINK,              // not an https address
    MOD_NOTE_PICTURE,           // a: as written; not a picture's path
    MOD_NOTE_WEBP,              // a: as written
    MOD_NOTE_VERSION,           // a: as written; not three numbers
    MOD_NOTE_FORM,              // a: as written, b: how it is written ("<field>=<option>")
    MOD_NOTE_NUMBERED,          // a: the key that gives a number of its own where the name is enough
    MOD_NOTE_SETTINGS,          // the settings page's own reader refused it; a: its reason (English), cut
    MOD_NOTE_WAS,               // the reader of "was" skipped an old name; a: its reason (English), cut
    MOD_NOTE_RULES,             // the rules' own reader refused "logic"; a: its reason (English), cut
    MOD_NOTE_REQUIRES,          // "requires" names what the game doesn't have; a: those names, ", " between them, cut
    // a Lua mod's script
    MOD_NOTE_FOLDER_ID,         // a: the id written, fix: the folder's name. Without a script it costs nothing by itself
    MOD_NOTE_SCRIPT_NAME,       // a: as written
    MOD_NOTE_SCRIPT_MISSING,    // a: the file
    MOD_NOTE_SCRIPT_BIG,        // a: the file, b: the size allowed
    MOD_NOTE_SCRIPT_COMPILED,   // a: the file
    MOD_NOTE_SCRIPT_LINK,       // a: the mod's folder or file that is a link
    MOD_NOTE_WASM_REQUIRES,     // "requires" doesn't have the "wasm-mods" a .wasm script needs
    MOD_NOTE_WASM_API,          // a .wasm script with "api": 1
    MOD_NOTE_WASM_FILE,         // the check the game makes before it uses a .wasm refused it; a: its reason (English), cut
    MOD_NOTE_DRAW_NAME,         // "draw" is no .wasm file's name; a: as written, "" when it is no text
    MOD_NOTE_DRAW_REQUIRES,     // "requires" doesn't have the "wasm-draw" a mod with "draw" needs
    MOD_NOTE_DRAW_NONE,         // the .wasm file "draw" names exports no draw
    MOD_NOTE_MENU,              // the reader of "menu" refused it; a: its reason (English), cut
    MOD_NOTE_INI_LINE,          // a line of mod.ini without "="
    MOD_NOTE_CODES
} ModNoteCode;

// What the game does because of it.
typedef enum {
    MOD_EFFECT_NONE,       // the key is skipped; nothing else is lost
    MOD_EFFECT_CUT,        // the rest of the text or list is left off
    MOD_EFFECT_DEFAULT,    // the usual value is used
    MOD_EFFECT_VALUE,      // this value is not used
    MOD_EFFECT_ENTRY,      // this entry of the list is left out
    MOD_EFFECT_SAVES,      // no save is marked as needing the mod
    MOD_EFFECT_PAGE,       // the mod has no settings page
    MOD_EFFECT_RULES,      // all of "logic" is left out
    MOD_EFFECT_STATE,      // the mod's features, flags, regions and its other names are left out
    MOD_EFFECT_SCRIPT,     // the script doesn't run
    MOD_EFFECT_FILE,       // the card isn't read, and the rest of the file may be left out too
    MOD_EFFECT_ALL_BUT_SCRIPT,   // the same, and the script runs all the same: its reader only looks for the keys it needs
                           // (mod_catalog_notes.c, which sees the files, says this one)
    MOD_EFFECT_MOD,        // the mod isn't used at all
    MOD_EFFECTS
} ModNoteEffect;

typedef struct {
    uint8_t severity;           // MOD_NOTE_INFO...
    uint8_t code, effect;       // ModNoteCode, ModNoteEffect
    uint8_t file;               // MOD_FILE_*
    int line, col;              // from 1; 0: the file as a whole (col counts characters, not bytes)
    int times;                  // the same note at the same place of further list entries counts here (1: only this)
    char key[MOD_NOTE_KEY];     // where, "" at the top; safe to show: UTF-8, no control characters
    char a[MOD_NOTE_ARG], b[MOD_NOTE_ARG];   // as key
    char fix[MOD_NOTE_ARG];     // what to write instead, as key; "" when it isn't known
} ModNote;

typedef struct {
    int count;                  // notes in note, in the order of the file
    int more;                   // notes that found no room
    ModNote note[MOD_NOTES_MAX];
} ModNotes;

// The script file a mod names, as the caller found it (mod_notes_script says which to look for).
enum { MOD_SCRIPT_UNKNOWN, MOD_SCRIPT_OK, MOD_SCRIPT_MISSING, MOD_SCRIPT_BIG, MOD_SCRIPT_COMPILED };   // of a .lua: a .wasm is mod_catalog_notes.c's

typedef struct {
    const char *folder;               // the mod's folder name
    const char *json; size_t json_n;  // mod.json as it is on disk; NULL: none
    const char *ini; size_t ini_n;    // mod.ini; NULL: none. A mod with one doesn't take its script from mod.json
    int script;                       // MOD_SCRIPT_*; UNKNOWN: nothing is said about the file
} ModNotesFiles;

// Sizes past which the game doesn't read a file. Of a bigger one only the size counts here: json and ini may then be any 3 bytes.
#define MOD_NOTES_JSON_BYTES MOD_LIMIT_JSON_BYTES
#define MOD_NOTES_SCRIPT_JSON_BYTES MOD_LIMIT_SCRIPT_JSON_BYTES   // mod.json when it names the script
#define MOD_NOTES_INI_BYTES MOD_LIMIT_INI_BYTES

// Looks both files through. Any bytes are safe; the time is in proportion to their size.
void mod_notes_check(const ModNotesFiles *files, ModNotes *out);
// The script file the mod runs ("main.lua" beside a mod.ini) into out: 1, or 0 when it has none or its name is refused.
int mod_notes_script(const ModNotesFiles *files, char *out, size_t cap);

// Where a value is in mod.json (json[0..n)), by the path a note's key has ("logic.rules[2].do[0]", "settings.text.de.rain.desc"; a
// key may hold dots): its line and column from 1. 1 when it is there; 0 with the place of the innermost part of the path that is
// there. Of two equal keys the last counts, as in the readers of "logic".
int mod_notes_line(const char *json, size_t n, const char *path, int *line, int *col);

// Names that stay as they are, for logs and other tools ("unknown-key", "rules").
const char *mod_note_code_name(int code);
const char *mod_note_effect_name(int effect);

// What MOD_NOTE_TYPE's a holds: "text", "whole", "bool", "list", "object", "text-or-list", "text-or-object",
// "option".

#ifdef __cplusplus
}
#endif

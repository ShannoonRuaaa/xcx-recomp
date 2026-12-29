// The notes for a mod's author (mod_notes.h): read from the mod's folder, and put into the menu's language. Nothing is kept: a
// file the author has just saved is read anew the next time.
#pragma once
#include "mod_notes.h"

#ifdef __cplusplus
extern "C" {
#endif

// 1 when the game takes a folder of this name for a mod: a-z first, then a-z, 0-9, '.', '_' and '-', 64 at most.
int cat_notes_folder_ok(const char *id);
// The notes of the mod in mods/<id>, on or off, from the files on disk; the number of notes (0 too when there is no such
// folder). Reads up to three files. "requires" is held against the capabilities registered so far (mod_state.h). Any thread with 256 KB of stack.
int cat_notes_read_disk(const char *id, ModNotes *out);
// A note as one or two sentences in the menu's language, without its place: what is wrong, then what the game does.
void cat_note_text(const ModNote *n, char *out, size_t cap);
// Its place: "mod.json, line 12: card.tagline" ("mod.json" for the file as a whole).
void cat_note_place(const ModNote *n, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

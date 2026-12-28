// Any mod's folder texts by name (mods/<mod>/text/<lang>.json, folder_text.h): the names are read from the folder, as our code does not
// know what a stranger's mod has. In the game's language, with the game's own words filled in, current after a change of language.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_TEXTS_MODS = 16, MOD_TEXTS_NAMES = 1024 };   // folders for the run, names of one

// Reads the names of a mod's text/en.json and loads the texts, again when the files are others: files, so not on a draw path. How many there are; 0 for a
// folder without texts. Any thread.
int mod_texts_load(const char *folder);
// The text of that name, NULL when the folder has none (or was not loaded). Any thread, cheap; valid for the run.
const char *mod_texts_get(const char *folder, const char *name);
// Text i of all that are loaded, NULL past the last: for a font's characters.
const char *mod_texts_each(int i);
uint32_t mod_texts_version(void);   // another number when any text may be another: a font made before may lack its characters

#ifdef __cplusplus
}
#endif

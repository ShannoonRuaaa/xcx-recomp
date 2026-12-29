// Which language's text a mod's files change. The game keeps its text in bdat/<folder>/, one folder a language, and reads that of its own
// language only; everything else of a mod works in any. Voices are no text: they have a setting of their own.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_LANG_EN, MOD_LANG_JA, MOD_LANG_FR, MOD_LANG_ES, MOD_LANG_DE, MOD_LANG_IT, MOD_LANG_ZH_HANS, MOD_LANG_ZH_HANT, MOD_LANG_KO, MOD_LANGS };

typedef struct { unsigned langs; int any; } ModLanguages;   // a bit a language; any: text every language gets. Start from zeros
// path: a mod's file, "romfs/<path>" (others change no text), in any case.
void mod_language_add(ModLanguages *l, const char *path);
// The same for all files of the installed mod id. Reads two or three folders.
void mod_language_add_mod(ModLanguages *l, const char *id);
// The line for a mod whose text is all of one language, while the game runs in another, in the menu's language. 0, and out "", for every
// other mod.
int mod_language_line(const ModLanguages *l, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

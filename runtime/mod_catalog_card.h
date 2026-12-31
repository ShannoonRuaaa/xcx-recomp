// Reads what a mod's own files say about it (mod.json, mod.ini) into a CatRow (mod_catalog_card.c). Plain C, no files
// opened: the caller hands in the text.
#pragma once
#include "mod_catalog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// One line about something a card gave that was dropped (a bad path, an unknown category...), for the log.
typedef void (*CatWarn)(void *ctx, const char *what);
// A plain card for mod id: name = id, category Other, the drawn pattern's hue and motif from the id, scope all saves,
// co-op unknown, applies live. Every row starts with it.
void cat_card_defaults(CatRow *r, const char *id);
// Reads a mod.json into r: the "card" block (its "text" in lang, English per string where lang has none; a
// name there goes over r->name, the one before it into r->name_en), "scope", "coop", "applies", "depends", "conflicts" and
// "name", and "version" where r has none of its own yet (r->version ""). Bad values are dropped with one warn line each,
// never the row. 1 read; 0 not JSON (or not an object) or no memory, r unchanged. warn may be NULL. Several threads may read at once.
int cat_card_json(CatRow *r, const char *json, size_t n, const char *lang, CatWarn warn, void *ctx);
// A Lua mod's mod.ini: "name", "version" and "coop" where r has none of its own yet, "requires=a,b" as depends on any
// version. What is dropped gets a line, as above.
void cat_card_ini(CatRow *r, const char *ini, size_t n, CatWarn warn, void *ctx);
// A card picture path (mod_catalog_paths.c): inside the mod's folder, [a-z0-9_./-], no "..", no leading '/', no name
// Windows keeps for a device, .png or .jpg.
int cat_card_path_ok(const char *path);
// A card link: https://, at most 256 bytes, no space and nothing text_clean.h would take out.
int cat_card_link_ok(const char *url);

// ---- mod.json "credits" (mod_catalog_card.c)
// "credits": [{"group": "testers", "names": ["Ann", "Bo"], "line": "Played every boss twice",
//              "text": {"fr": "...", "zh-Hans": "..."}}, ...]
// group: one of the known ids (CAT_CREDIT_*: testers, inspiration, thanks, translation, art, code), drawn in the menu
// language, or any other words, shown as written. line: optional; "text" gives it in other menu languages.
#define CAT_CREDIT_GROUPS 8
#define CAT_CREDIT_NAMES 16
enum { CAT_CREDIT_OTHER, CAT_CREDIT_TESTERS, CAT_CREDIT_INSPIRATION, CAT_CREDIT_THANKS, CAT_CREDIT_TRANSLATION,
       CAT_CREDIT_ART, CAT_CREDIT_CODE };
typedef struct {
    int kind;                      // CAT_CREDIT_*
    char group[CAT_NAME];          // as written (CAT_CREDIT_OTHER shows it)
    char line[CAT_LINE];           // in the menu language, else English, "" none
    char names[CAT_CREDIT_NAMES][CAT_AUTHOR];
    int name_count;
} CatCreditGroup;
typedef struct {
    CatCreditGroup groups[CAT_CREDIT_GROUPS];
    int count;
} CatCredits;
// Reads mod.json's "credits" into *out (count 0 when there is none). lang: the menu language ("en" or NULL: English).
// Bad entries are left out with a line through warn. Returns 0 when the file is not JSON.
int cat_card_credits(const char *json, size_t n, const char *lang, CatCredits *out, CatWarn warn, void *ctx);

#ifdef __cplusplus
}
#endif

// "menu" in a mod.json (docs/mod-screens.md), as the game (mod_screen.c) and the author's check (mod_catalog_notes.c) both read it.
#pragma once
#include "mod_json.h"
#include "mod_screen.h"
#include <string.h>

typedef struct {
    int list;                    // MOD_LIST_*
    char label[96], file[64];    // file: its "screen"
} ModScreenRow;

// 1: a row. 0: none, and *why says what is wrong with the one it asks for (NULL: it asks for none).
static inline int mod_screen_row_read(const char *text, size_t size, ModScreenRow *r, const char **why) {
    static const char *const lists[MOD_LISTS] = {[MOD_LIST_INTEL] = "intel"};
    size_t in = 0, n;
    char list[16] = "";
    const char *menu = json_object(text, size, "menu", &in);
    *why = NULL;
    memset(r, 0, sizeof *r);
    r->list = -1;
    if (!menu) {
        if (json_has(text, size, "menu")) *why = "it has to be an object with \"list\", \"label\" and \"screen\"";
        return 0;
    }
    for (int k = 0; json_copy(menu, in, "list", list, sizeof list) && k < MOD_LISTS; k++)
        if (!strcmp(list, lists[k])) r->list = k;
    const int named = json_copy(menu, in, "screen", r->file, sizeof r->file) && (n = strlen(r->file)) > 5 && !strcmp(r->file + n - 5, ".wasm") &&
                      strspn(r->file, "abcdefghijklmnopqrstuvwxyz0123456789_-") == n - 5;
    if (r->list < 0) *why = "its \"list\" has to be \"intel\"";
    else if (!json_copy(menu, in, "label", r->label, sizeof r->label) || !r->label[0]) *why = "it has no \"label\" of 1 to 95 bytes without a backslash";
    else if (!named) *why = "its \"screen\" has to be the name of a .wasm file in the mod's folder (a-z, 0-9, _ and -)";
    else if (!json_lists(text, text + size, "requires", "mod-screens")) *why = "the mod needs \"mod-screens\" in \"requires\"";
    return !*why;
}

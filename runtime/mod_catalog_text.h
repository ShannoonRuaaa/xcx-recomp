// Small helpers for text that the catalog's files share: copying it whole, a list of names for the player, capitals, and a JSON
// reader for the files the catalog keeps. Pure C, any thread (cat_names_text: the menu's, as menu_text).
#pragma once
#include "mod_catalog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// strncpy that ends with a NUL and never cuts a UTF-8 character in half.
void cat_text_copy(char *out, size_t cap, const char *s);
#define CATP_MISSING_NAMED 3   // names a line lists before "and 2 more"
// "Far grass, Photo Mode Plus and 2 more": as many of the shown names (of count in all) as fit in cap.
void cat_names_text(const char (*names)[CAT_NAME], int shown, int count, char *out, size_t cap);
// Upper case in place, for small labels: ASCII and Cyrillic letters (the same byte lengths); the rest as it is.
void cat_md_upper(char *s, size_t n);

// ---- JSON: a file of at most 256 KB, 16 levels deep
enum { CATJ_NULL, CATJ_BOOL, CATJ_NUMBER, CATJ_STRING, CATJ_ARRAY, CATJ_OBJECT };
typedef struct CatJson {
    int type;
    char *key, *str;             // key: its name in an object; str: a string's value
    double num;                  // a number, or a bool as 0 / 1
    struct CatJson *child, *next;
} CatJson;
CatJson *cat_json_parse(const char *s, size_t n, char *err, size_t cap);   // NULL on error
void cat_json_free(CatJson *j);
const CatJson *cat_json_get(const CatJson *o, const char *key);            // NULL when absent or o is no object
// The member's string into out (cut at a UTF-8 boundary); "" and 0 when absent or not a string.
int cat_json_string(const CatJson *o, const char *key, char *out, size_t cap);
// s as a JSON string, quotes included; at most 6 bytes for each of its own. "\"\"" when it doesn't fit.
void cat_json_quote(const char *s, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

// The one way to read a file somebody else can write: a setup from another player, a copied list, and the mod
// catalog's own state files, which another program or a crash may have changed. What it keeps to:
//   - the size is looked at before the file is read;
//   - it is UTF-8 without a zero byte, and strict JSON; a byte order mark at the start is stepped over;
//   - levels and values are counted, and the file is given up past the caps, so no file costs much memory or stack;
//   - a key the caller doesn't ask for is nothing to it; of two equal keys the first counts;
//   - a text goes on screen only through mod_read_text, which takes out control characters and marks that turn the
//     writing direction;
//   - an id becomes part of a path only through mod_read_path;
//   - a state file carries "format"; one from a newer build is told apart (MOD_READ_NEWER) and must be left as it is.
// What the caller keeps to: a bad entry is dropped alone, with its reason (mod_value's line); no web address from such a
// file is ever fetched, and nothing is written or downloaded because of one without asking the player.
//
// No state and no locks: any thread, a document is its caller's.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MOD_READ_OK,
    MOD_READ_MISSING,     // no such file, or a folder
    MOD_READ_FAILED,      // it can't be opened, or no memory
    MOD_READ_BIG,         // more bytes than the caller takes
    MOD_READ_NOT_TEXT,    // a zero byte, or not UTF-8
    MOD_READ_NOT_JSON,
    MOD_READ_DEEP,        // too many levels
    MOD_READ_MANY,        // too many values
    MOD_READ_NO_FORMAT,   // no "format", or not a whole number from 1 (mod_read_format)
    MOD_READ_NEWER,       // a newer build's format: leave the file alone
    MOD_READ_RESULTS
} ModReadResult;

typedef struct { size_t bytes; int levels, values; } ModReadCaps;   // levels under the outermost value; 64 at most
extern const ModReadCaps MOD_READ_SHARED;                           // mod_limits.h, MOD_LIMIT_SHARED_*

typedef enum { MOD_VALUE_NULL, MOD_VALUE_BOOL, MOD_VALUE_NUMBER, MOD_VALUE_TEXT, MOD_VALUE_LIST, MOD_VALUE_OBJECT } ModValueType;
typedef struct ModValue ModValue;
struct ModValue {
    uint8_t type;                    // ModValueType
    uint8_t whole;                   // MOD_VALUE_NUMBER: written as digits only, and it fits i
    int line;                        // from 1
    int count;                       // entries of a list or object
    const char *key;                 // in an object: its key; NULL elsewhere
    const char *text;                // MOD_VALUE_TEXT: as in the file, any character in it: for comparing, not for showing
    int64_t i;                       // a whole number; 0 or 1 for MOD_VALUE_BOOL
    double number;
    const ModValue *child, *next;    // a list's or object's first entry; the entry after this one
};
typedef struct ModDoc ModDoc;

// The file's bytes with a 0 after them (free() them) and their number in *n; NULL with why in *result.
char *mod_read_file(const char *path, size_t max_bytes, size_t *n, ModReadResult *result);
// The document, NULL with why in *result and the line in *line (0: the file as a whole). result and line may be NULL.
ModDoc *mod_doc_read(const char *path, const ModReadCaps *caps, ModReadResult *result, int *line);
ModDoc *mod_doc_parse(const char *text, size_t n, const ModReadCaps *caps, ModReadResult *result, int *line);
void mod_doc_free(ModDoc *d);   // NULL is fine
const ModValue *mod_doc_root(const ModDoc *d);
// A state file's "format": OK for 1 .. newest, else MOD_READ_NO_FORMAT or MOD_READ_NEWER. *format may be NULL.
ModReadResult mod_read_format(const ModDoc *d, int newest, int *format);

// All of these take NULL and values of another type, and answer NULL or 0 then.
const ModValue *mod_value_get(const ModValue *object, const char *key);
const char *mod_value_text(const ModValue *v);                       // as ModValue.text

// s for one line on screen: whole characters, spaces for line breaks and tabs, none of the characters that don't show
// or turn the writing direction; what doesn't fit is cut. Its length.
size_t mod_read_text(char *out, size_t cap, const char *s);
// A mod's id or a mod folder's name: a-z first, then a-z 0-9 . _ - up to 64 bytes; no dot at the end and no name Windows
// keeps for a device (con, nul.txt), as neither can be a folder there.
int mod_read_id_ok(const char *id);
// "<folder>/<id><tail>" (tail: our own words, such as "/mod.json" or ".ini") into out: 1, or 0 for an id that is none
// or a path that doesn't fit; out is "" then.
int mod_read_path(char *out, size_t cap, const char *folder, const char *id, const char *tail);

const char *mod_read_why(ModReadResult r);   // "not UTF-8 text": English, for the log

#ifdef __cplusplus
}
#endif

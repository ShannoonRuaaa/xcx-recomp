// What the data merges say about a mod, as catalog health: mods that set
// the same values are a quiet note (CatRow.fyi), the same value set differently is attention, until the player says
// the later one may win.
//
// The merges report, per pair of data mods and table, how many values both change alike and how many differently
// (bdat_merge_overlaps). A table is one "setting" here, or one column of it when every value the two set differently is
// in that column: the line names it in a player's words ("squad mission rewards", "weapon damage") from our own list
// of the tables mods change most, else by the table's name when a JSON table of either mod gives it, else by
// its hash and file. Alike only: CatRow.fyi on both mods, health untouched. Different: health NOTE on
// both mods, with health_why naming the other mod and the table, until the player acknowledges that pair and table
// ("I know: let <winner> win"). An acknowledgement keeps a fingerprint of both mods' values there and the order of the
// pair, so it comes back when either mod's values change or the player puts the other one on top. They are kept
// in mod-catalog-acks.txt beside xcx.exe (as mod-catalog-seen.txt), not per save.
//
// A row may stand for several data mods (a library group folded into one card): a mod id that
// starts with "<row id>." is one of its parts, and two parts of one row are never an overlap of it.
//
// A change made while the game runs counts at once: the clashes are those of the next start (romfs_mods_next), from the
// merge made ahead for it. Until that merge is done, CatRow.unsure says so on every mod it is about, and of the clashes
// of before only those between two mods that are both still on, in the same order, stay.
#pragma once
#include "mod_catalog.h"
#include "bdat_merge.h"

#ifdef __cplusplus
extern "C" {
#endif

// Called by the row builder (mod_catalog_source.c) for every mod row, after its own health.
void cat_attention_row(CatRow *r);

// On the row builder's thread, at each of its looks while the catalog is open: what the next start will be made of. 1 when
// the rows have to be built again for it.
int cat_attention_poll(void);

// One table two mods set differently, for the mod page's list (ui/catalog_attention.cpp).
typedef struct {
    char other[CAT_ID];         // the other mod
    char other_name[96];
    char winner_name[96];       // whose values are used: the one with the higher priority
    int wins;                   // 1: the row's own mod (or one of its parts) wins
    char setting[96];           // the setting in words ("squad mission rewards"; "FLD_X", "table 47F10B1E of common")
    unsigned same, differ;
    int acked;                  // the player said the winner may win, and nothing changed since
    BdatOverlap o;              // what it was made from (for cat_attention_ack)
} CatClash;

// The tables the mods of row id set differently from other mods, acknowledged ones included (acked 1), into out; the
// count, up to cap. Any thread.
int cat_attention_clashes(const char *id, CatClash *out, int cap);
// Acknowledges c (on 1) or takes that back (on 0), in mod-catalog-acks.txt. 1 written; 0 not (it holds for this run).
// The rows follow at their next build (a few seconds while the catalog is open).
int cat_attention_ack(const CatClash *c, int on);
// A number that goes up with each acknowledgement or undo (the page redraws its list from it).
unsigned cat_attention_serial(void);

// in with its first letter a capital (Latin and Cyrillic; others as they are), into out.
void cat_attention_capital(const char *in, char *out, size_t cap);

// Tests: where the acknowledgements are kept (before the first use; "" = beside xcx.exe).
void cat_attention_ack_file(const char *path);

#ifdef __cplusplus
}
#endif

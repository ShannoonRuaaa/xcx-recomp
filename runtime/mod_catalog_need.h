// What an install brings with it: a mod of the library and everything it needs that isn't here, worked out from the rows
// alone, with no download (mod_catalog_need.c). The question before the install shows it (ui/catalog_queue.cpp), the queue
// carries it out (mod_catalog_queue.h). Menu thread.
#pragma once
#include "mod_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_GET_MAX 32   // mods in one install: MODLIB_SET_MAX

enum { CAT_GET_ON, CAT_GET_UPDATE, CAT_GET_INSTALL };   // it is here and off; the library's version takes its place; it comes
typedef struct {
    char id[CAT_ID], name[CAT_NAME], version[CAT_VERSION];   // version: the one it will have
    uint64_t size;                                           // of its download, 0 not known
    int act;                                                 // CAT_GET_*
} CatGetItem;

typedef struct {
    CatGetItem item[CAT_GET_MAX];   // what is needed first, the mod itself last; a need that is on as it should be isn't listed
    int n, fetch;                   // of them, how many are downloaded
    uint64_t bytes;                 // ... and their size; 0 when one of them isn't known
    char off[CAT_GET_MAX][CAT_ID];  // the mods that go off when the mod turns on: they clash with it or with something it needs,
    int off_n;                      // or need one that does
    // Why the mod can't be had: the one that stops it and the reason, in the menu language; "" when it can.
    char cant_id[CAT_ID], cant_name[CAT_NAME], cant_why[400];
    char on_why[300];               // it can be installed but not turned on: why; "" when it can
} CatGetPlan;

// The plan for a row, one of the library's (CAT_F_AVAILABLE) or one that is here and lacks what it needs. 1 when the mod can be
// had; 0 when it can't, with cant_*: a need that is nowhere, is on another site, can't run in this game or has no version that
// fits everyone, or the disk is full.
int cat_get_plan(int row, CatGetPlan *plan);

// The same for the update of a row that is here: the mod itself, last, as CAT_GET_UPDATE, and what the new version needs. 0 also when
// another mod that is here works only with the old one. An empty plan and 1 when the row has no update.
int cat_get_update(int row, CatGetPlan *plan);
// An update of a mod that is off and stays off: only the downloads are left in the plan, as nothing else goes on or off for it.
void cat_get_only_fetched(CatGetPlan *plan);

// 1 when turning these rows on would put more mods of game files on than the game loads at once, with the sentence that says so in
// the menu language in why; 0, and why "", when there is room. part: as CatPlan.turn_on_part has it, NULL for whole rows. off: the
// rows that go off first.
int cat_files_over(const int *on, const int *part, int on_n, const int *off, int off_n, char *why, size_t cap);

#ifdef __cplusplus
}
#endif

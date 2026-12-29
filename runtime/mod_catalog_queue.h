// The catalog's installs, one after the other: each is a mod with what it needs (mod_catalog_need.h), placed whole or not at all
// by the library (modlib_install_set) and turned on afterwards when the player asked for that. An install asked for while another
// runs waits its turn. Nothing is kept over a close of the game: a download under way is gone then, and what was placed is whole.
//
// The strip at the top of the catalog and the boxes are ui/catalog_queue.cpp; this is their model. Menu thread.
#pragma once
#include "mod_catalog_need.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_QUEUE_MAX 64

// Adds an install the player said yes to; turn_on: the mod and what it needs go on once they are here. 1 when it was added or is
// in the queue already; 0 when the plan has nothing to download or can't be had, or the queue is full.
int cat_queue_add(const CatGetPlan *plan, int turn_on);
// Each frame of the menu's overlay, the catalog open or not; cheap while there is nothing to install. now: milliseconds.
void cat_queue_tick(uint64_t now);

enum {
    CAT_QUEUE_IDLE,
    CAT_QUEUE_WORKING,   // it downloads, or waits for the library to be done with something else
    CAT_QUEUE_PLACED,    // the mods are here; the catalog's rows are being read again, then they turn on
    CAT_QUEUE_FAILED,    // stands still until cat_queue_answer: why says what went wrong
    CAT_QUEUE_CHANGED,   // stands still until cat_queue_answer: the mod needs more than the player said yes to (cat_queue_plan)
};
typedef struct {
    int state;
    int at, n;               // the download it is at, from 1, of all there are until the queue is empty
    char id[CAT_ID], name[CAT_NAME];   // that mod
    uint64_t done, total;    // its bytes; total 0 while they aren't known
    char why[400];           // CAT_QUEUE_FAILED: the reason, in the menu language
    int fetched;             // ... 1 when it went wrong while downloading, 0 when placing it
    int ready, of;           // ... how many mods of this install are downloaded, of how many
    int stays;               // ... 1 when some of it is in the mods folder all the same (else nothing has changed)
    int canceled;            // the player canceled it; the library is about to stop
} CatQueueStatus;
int cat_queue_status(CatQueueStatus *s);   // its state

// The install the queue is at; NULL when idle.
const CatGetPlan *cat_queue_plan(void);

// To FAILED: YES tries again, with what was downloaded kept. To CHANGED: YES_ON or YES (an update: either). NO gives this install up; the next one goes on.
enum { CAT_QUEUE_NO, CAT_QUEUE_YES, CAT_QUEUE_YES_ON };
void cat_queue_answer(int what);

// Cancel: ends the download and every install that waits, and deletes what came for them. One that is being placed at this moment
// is finished, and stays off.
void cat_queue_cancel(void);

// 1 when the queue will install or update this mod and isn't at it yet.
int cat_queue_waits(const char *id);

// Something to tell about an install that ended other than asked: installed but still off, or the player's own copy was kept.
// Once each. plain: it is no fault. 0 when there is nothing.
int cat_queue_note(char *out, size_t cap, int *plain);

#ifdef __cplusplus
}
#endif

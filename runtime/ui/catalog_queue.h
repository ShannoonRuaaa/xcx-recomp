// The catalog's installs on screen: the question before one that brings other mods, the strip while they download, and the box
// when one fails. The installs themselves: mod_catalog_queue.h. Menu thread only.
#pragma once
extern "C" {
#include "mod_catalog_found.h"
}

// Install was pressed on a mod of the library, or a mod that is here lacks something the library has: asks when more than that
// one mod comes, or says why it can't be had; a mod alone goes to the queue at once and arrives off. false when the library can't
// help a mod that is here (its own box says what it lacks).
bool catalog_queue_ask(int row);

// Update was pressed on a mod that has one: asks when the new version brings or turns off other mods, or says why it can't be had.
void catalog_queue_update(int row);

// The files of a mod from its own page (cat_own_show): each frame its page or box is up.
const CatOwn *catalog_queue_own(int row);

// A scripted run looks in no Downloads folder but XCX_CATALOG_DOWNLOADS: before the first look at it.
void catalog_queue_downloads(void);

// Install was pressed on a mod whose files were found in Downloads (mod_catalog_found.h): asks whether they go on too. Newer files
// of what is here go to the queue at once.
void catalog_queue_files(int row);

// "Installing 2 of 3" with Cancel, in the place of the restart bar. false when nothing is being installed.
bool catalog_queue_strip(float scale);

// The question and the failure box, each frame over whatever asked.
void catalog_queue_boxes(float scale);

// The menu was closed: a question the player hasn't answered is over.
void catalog_queue_menu_closed(void);

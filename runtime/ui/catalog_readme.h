// A mod's README.md and CHANGELOG.md on its page (catalog_page.cpp): the Overview and the Versions tab. Menu thread only.
// The files are read when the page shows another mod, they change or the menu's language does; laid out once
// per width and font size; drawn each frame, only what is in view.
#pragma once
extern "C" {
#include "mod_catalog.h"
}

// Reads the two files of row's mod when that is due: each frame, before the tabs.
void catalog_readme_load(int row, const CatRow *r);
// The Overview from the README, with the card's points under one that has no sections of its own. false: there is no README.
bool catalog_readme_overview(const CatRow *r, float scale);
// The changelog, which then counts as read. false: there is none.
bool catalog_readme_turn_off(void);   // the README has a paragraph on what turning the mod off means for the saves
bool catalog_readme_changelog(float scale);
// The changelog changed since the player last read it. One seen for the first time counts as read: a new mod is no news.
bool catalog_readme_dot(void);
int catalog_readme_version_head(void);   // the changelog's heading of the version that is here, -1 none
int catalog_readme_partner(int stop, bool changelog);   // the row a stop of the README or the changelog (a works-with card) opens, -1 none
bool catalog_readme_jumps(void);         // the README is long and in sections: UP / DOWN go from one to the next
void catalog_readme_skipped(void);       // for the mod's author: the pictures of both files left out for their size, and why

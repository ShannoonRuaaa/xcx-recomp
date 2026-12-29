// The Catalog tab's Updates filter: a row for each mod with an update, both versions, its size and what's new, and Update all over
// them. In place of the cards; catalog_window.cpp draws the rest. Menu thread only.
#pragma once
#include "ui/catalog_kit.h"

extern "C" {
#include "mod_catalog_job.h"
}

struct CatalogUpdates {
    kit::GridEvent ev;   // A opens the row's page, X updates it
    bool all;            // Update all was pressed
    bool on_all;         // the cursor is on it
};
// rows: the filter's, with those kept that were updated since. job_words: what a card says about a job under way.
CatalogUpdates catalog_updates_draw(const int *rows, int n, int *focus, float height, float scale,
                                    bool (*job_words)(const CatJob &j, char *out, size_t cap));
// Hands every update to the queue. note: the mods left out and why, "" when none is.
void catalog_updates_all(char *note, size_t cap);

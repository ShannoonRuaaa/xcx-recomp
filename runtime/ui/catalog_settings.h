// The Settings tab of a mod's page in the mod catalog: the mod's settings as F1 rows. Menu thread only.
#pragma once

extern "C" {
#include "mod_catalog.h"
}

void catalog_settings_body(int row, const CatRow *r, float scale);      // the tab's body
void catalog_settings_confirm(const CatRow *r, float scale);   // each frame, after the page: asks before a save's data is dropped

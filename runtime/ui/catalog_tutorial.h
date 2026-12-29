// The mod page's "Show me how": the pages of a mod's tutorial in a box of the catalog's own, over the page. It reads them from
// the mod's folder (tutorial_view in tutorials.h), so it needs neither the mod on nor a save loaded, and it leaves the game's own tip
// window, and what that remembers as shown, alone. Menu thread only.
#pragma once

#include "ui/catalog_kit.h"

// Opens it on the first page at the next catalog_tutorial_draw; 0 when the folder has no page that can be read. Reads files.
int catalog_tutorial_open(int row, const CatRow *r);
// Each frame of the page, where its boxes are drawn. True on the frame it closed: that press was its own.
bool catalog_tutorial_draw(float scale, bool pad);

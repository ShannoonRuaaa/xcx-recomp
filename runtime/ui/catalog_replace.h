// The box before an install replaces a mod folder that may be somebody's only copy (runtime/mod_library.h, modlib_ask):
// another mod with the same id, a folder put there by hand, or files changed since their install. In the catalog's box look,
// Cancel under the cursor and Replace above it; B and Esc cancel. Menu thread only.
#pragma once

// Draws the box while a question waits and returns true: the menu then draws nothing else this frame.
bool catalog_replace_draw(float scale);

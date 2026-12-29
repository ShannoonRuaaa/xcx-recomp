// The mods folder. On F1 > Mods: where it is, a row that opens it in the file manager, a row that reads it again for mods
// copied in by hand, and the notes from the library's last reading (a folder moved to the layout the game reads, or not
// read and why). In the catalog: a line over the cards that opens a box with the same notes. Menu thread only.
#pragma once

// idle: the mod library has no work under way (MODLIB_IDLE).
void catalog_folder_draw(float scale, bool idle);
// The line over the cards, only while there is a note, or a mod the catalog has no place for. Returns whether it is there.
// focused: whether the cursor is on it.
bool catalog_folder_line(float scale, bool *focused);
// Its box, from the window that holds the line.
void catalog_folder_box(float scale);

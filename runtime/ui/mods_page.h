#pragma once
void mods_page(float scale,float reserved_bottom,bool focus_first);

void mods_page_select(const char *owner,const char *page);

// The Mod priority section (game-file mods that are on, highest first, to be moved or turned off, and the merges' lines)
// and the map pieces' lines, for the mod catalog's Load order tab. row_health: a cell drawn before each row's name
// (NULL none). turn_off: asked before a row's Turn off; true: it takes the change over (the catalog's confirm; NULL
// none). Returns whether anything was drawn (nothing when no game-file mod is on and nothing was merged).
bool mods_load_order(float scale,void (*row_health)(const char *id),bool (*turn_off)(const char *id)=nullptr);

// What the cursor is on there, for the window's hints, and whether a mod is held (carried with the pad or the keyboard, or
// dragged): then B puts it back instead of closing the window, and LB / RB do nothing.
struct ModsOrderState{bool held,dragged,row,move,off,has_note,note;};   // row: a mod's, move / off: what works on it; note: a row's note
ModsOrderState mods_load_order_state(void);
void mods_load_order_let_go(void);   // the window closes: a held mod goes back

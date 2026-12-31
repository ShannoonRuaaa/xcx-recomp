// --mod-catalog in the menu (runtime/mod_catalog_ask.h decides when): the menu opens at the title screen with the catalog
// on Collections. Menu thread only.
#pragma once

// Every frame, after the update check's (upd_ui_tick); open: the menu is open, busy: a text entry
// is up, or the menu can't draw. True when it opened the catalog: the menu should open, with F1 on its Mods tab.
bool catalog_ask_open(bool open, bool busy);

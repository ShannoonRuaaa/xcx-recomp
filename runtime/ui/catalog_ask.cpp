// --mod-catalog in the menu: see ui/catalog_ask.h.
#include "ui/catalog_ask.h"

#include "ui/catalog_window.h"
#include "ui/update_ui.h"

extern "C" {
#include "cfg.h"
#include "mod_catalog_ask.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "update_check.h"
}

bool catalog_ask_open(bool open, bool busy) {
    if (!catalog_ask_waits()) return false;
    // A start that makes or joins a co-op room by itself: its player is on the way there. Back at the title screen from
    // any other room, the room is gone (coop_addon_title).
    static const bool coop = [] { const char *room = cfg_get("XCX_COOP_START"); return room && *room; }();
    const bool title = romfs_mods_at_title() && !romfs_mods_menu_loading();   // a Load from the menu is no title screen (update_ui.cpp)
    // What's new comes first; and the update card: F1 opening under it would open the update window
    if (!catalog_ask_tick(plat_now_ms(), title, open || busy || upd_whats_new_due() || coop || upd_ui_live())) return false;
    catalog_window_show_collections();
    return true;
}

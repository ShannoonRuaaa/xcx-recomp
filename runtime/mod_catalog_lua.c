// A Lua mod's settings on its mod catalog page: whether they can change now (mod_catalog_lua.h).
#include "mod_catalog_lua.h"
#include "mod_settings.h"
#include "ui_text.h"

CatLuaState cat_lua_state(int on, int has_view, int status, int at_start) {
    if (!on) return CAT_LUA_OFF;
    const CatLuaState soon = at_start ? CAT_LUA_NEXT_START : CAT_LUA_STARTING;   // turned on since the game started
    if (!has_view) return soon;
    switch (status) {
    case MOD_LOADED: return CAT_LUA_LIVE;
    case MOD_STARTING: return CAT_LUA_STARTING;
    case MOD_FAULTED: return CAT_LUA_STOPPED;
    case MOD_INCOMPATIBLE: return CAT_LUA_BLOCKED;
    default: return soon;   // MOD_DISABLED: listed, not started this run
    }
}

int cat_lua_none_text(int on, int has_view, int status, int at_start) {
    if (on) {
        const int grey = cat_lua_grey_text(cat_lua_state(on, has_view, status, at_start));
        return grey ? grey : UI_CAT_PAGE_NO_SETTINGS;
    }
    // turned off in this run, its script still runs: its page is known
    return has_view && (status == MOD_LOADED || status == MOD_STARTING) ? UI_CAT_PAGE_NO_SETTINGS
         : at_start ? UI_CAT_JOB_LUA_OFF : UI_CAT_JOB_LUA_OFF_NOW;
}

int cat_lua_grey_text(CatLuaState state) {
    switch (state) {
    case CAT_LUA_NEXT_START: return UI_CAT_LUA_NEXT_START;
    case CAT_LUA_STARTING: return UI_CAT_LUA_STARTING;
    case CAT_LUA_STOPPED: return UI_CAT_LUA_STOPPED;
    case CAT_LUA_BLOCKED: return UI_CAT_LUA_BLOCKED;
    default: return 0;
    }
}

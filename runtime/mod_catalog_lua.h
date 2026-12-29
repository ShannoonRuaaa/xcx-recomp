// A Lua mod's settings on its mod catalog page (ui/catalog_settings.cpp): whether its rows can change now, and why not.
// The page is the one place a Lua mod's settings, buttons and status line show. Pure: a test runs it without the Lua runtime (tests/mod_catalog_lua_test.py).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

// What a Lua mod's page can do with its settings this frame.
typedef enum {
    CAT_LUA_LIVE = 0,     // its script runs: rows and buttons work
    CAT_LUA_OFF,          // the mod is off in the catalog: its switch says so (rows greyed as every mod's)
    CAT_LUA_NEXT_START,   // on, but its script was not started this run (turned on since), and only a start does it
    CAT_LUA_STARTING,     // its script is starting
    CAT_LUA_STOPPED,      // its script faulted: stopped until the next start
    CAT_LUA_BLOCKED,      // its script can't run on this game or recomp (incompatible)
} CatLuaState;

// on: the catalog row's switch (CatRow.on); has_view: the Lua runtime has a page for it this run (ModView);
// status: that page's MOD_* status (mod_settings.h), ignored without a view. at_start: its switch waits for the next start of the
// game (CatRow.applies); else a script that is on and has no page yet is about to start.
CatLuaState cat_lua_state(int on, int has_view, int status, int at_start);

// The Settings tab's one line when the mod shows no settings (a UiTextId): only a script that ran knows whether the mod has
// any, so a mod whose script doesn't run never says it has none.
int cat_lua_none_text(int on, int has_view, int status, int at_start);

// The line under a greyed row for state (a UiTextId; 0 for CAT_LUA_LIVE and CAT_LUA_OFF, which say nothing of their own).
int cat_lua_grey_text(CatLuaState state);

#ifdef __cplusplus
}
#endif

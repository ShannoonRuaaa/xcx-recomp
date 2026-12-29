// A Lua mod's settings on its mod catalog page (runtime/mod_catalog_lua.h), for tests/mod_catalog_lua_test.py: which
// state each switch and script status gives, and which line says why the rows are greyed. Prints "ok" and returns 0, or
// names the checks that failed and returns 1.
#include "../runtime/mod_catalog_lua.c"

#include <stdio.h>

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)

int main(void) {
    // off in the catalog: the Mod row says so, whatever the script does
    CHECK(cat_lua_state(0, 1, MOD_LOADED, 1) == CAT_LUA_OFF, "off, running");
    CHECK(cat_lua_state(0, 0, 0, 1) == CAT_LUA_OFF, "off, no view");
    CHECK(cat_lua_grey_text(CAT_LUA_OFF) == 0, "off has no line of its own");
    // on and running: live, no line
    CHECK(cat_lua_state(1, 1, MOD_LOADED, 1) == CAT_LUA_LIVE, "on, loaded");
    CHECK(cat_lua_grey_text(CAT_LUA_LIVE) == 0, "live has no line");
    // on, but not started this run (turned on since the game started): next start
    CHECK(cat_lua_state(1, 0, 0, 1) == CAT_LUA_NEXT_START, "on, no view");
    CHECK(cat_lua_state(1, 1, MOD_DISABLED, 1) == CAT_LUA_NEXT_START, "on, listed disabled");
    CHECK(cat_lua_grey_text(CAT_LUA_NEXT_START) == UI_CAT_LUA_NEXT_START, "next start line");
    // one that is switched while the game runs is about to start
    CHECK(cat_lua_state(1, 0, 0, 0) == CAT_LUA_STARTING, "on, no view yet");
    CHECK(cat_lua_state(1, 1, MOD_DISABLED, 0) == CAT_LUA_STARTING, "on again");
    CHECK(cat_lua_none_text(1, 0, 0, 0) == UI_CAT_LUA_STARTING, "its line");
    // the script's own states
    CHECK(cat_lua_state(1, 1, MOD_STARTING, 1) == CAT_LUA_STARTING, "starting");
    CHECK(cat_lua_grey_text(CAT_LUA_STARTING) == UI_CAT_LUA_STARTING, "starting line");
    CHECK(cat_lua_state(1, 1, MOD_FAULTED, 1) == CAT_LUA_STOPPED, "faulted");
    CHECK(cat_lua_grey_text(CAT_LUA_STOPPED) == UI_CAT_LUA_STOPPED, "stopped line");
    CHECK(cat_lua_state(1, 1, MOD_INCOMPATIBLE, 1) == CAT_LUA_BLOCKED, "incompatible");
    CHECK(cat_lua_grey_text(CAT_LUA_BLOCKED) == UI_CAT_LUA_BLOCKED, "blocked line");
    // no settings to show: "has no settings" only once its script could say so
    CHECK(cat_lua_none_text(0, 0, 0, 1) == UI_CAT_JOB_LUA_OFF, "off: they appear once it runs");
    CHECK(cat_lua_none_text(0, 0, 0, 0) == UI_CAT_JOB_LUA_OFF_NOW, "off, and no restart for it");
    CHECK(cat_lua_none_text(0, 1, MOD_DISABLED, 1) == UI_CAT_JOB_LUA_OFF, "off, listed");
    CHECK(cat_lua_none_text(0, 1, MOD_LOADED, 1) == UI_CAT_PAGE_NO_SETTINGS, "turned off, still running");
    CHECK(cat_lua_none_text(1, 1, MOD_LOADED, 1) == UI_CAT_PAGE_NO_SETTINGS, "running without a page");
    CHECK(cat_lua_none_text(1, 0, 0, 1) == UI_CAT_LUA_NEXT_START, "on since the start: at the next one");
    CHECK(cat_lua_none_text(1, 1, MOD_INCOMPATIBLE, 1) == UI_CAT_LUA_BLOCKED, "refused: why");
    if (!failed) printf("ok\n");
    return failed;
}

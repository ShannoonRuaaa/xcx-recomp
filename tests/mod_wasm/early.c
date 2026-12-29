// Asks the game for things before it has started, and says at the first enemy what it finds then (tests/mod_wasm_test.py).
#include "mod_api.h"
static uint32_t got;
static uint32_t ask(void) { return flag("badge") + value("kills") + action_flag("early", 1) + action_give(1, 1, 1) + action_toast("early") + action_tutorial(); }
void MOD_EXPORT(init)(void) { got = ask(); }
void MOD_EXPORT(on_started)(void) { got += ask(); }
void MOD_EXPORT(on_enemy_defeated)(void) {
    static uint32_t done;
    if (done++) return;
    if (event_get(EVENT_SEQ) != 1) action_toast("seq");
    if (got) action_toast("heard too early");
    if (flag("badge") == 7 && value("kills") == 3) action_toast("found");
    // what no module can ask for is not there; what it can is
    if (has("save.loaded.saved_version") || has("host.menu.register") || has("host.ui.status") || has("answer.chest-bonus") || has("host.answer.set") || !has("host.action.give") || !has("game.zone.entered")) action_toast("has");
    if (setting("way") != 1 || setting("loud") != 1 || setting("later") != 5) action_toast("settings");
    if (limit("memory") != 1u << 20 || limit("nothing")) action_toast("limits");
    if (flag("no such") || flag("nor this")) action_toast("flags");
}

#include "mod_api.h"
static uint32_t n, last;
void MOD_EXPORT(init)(void) { n = 100; }
void MOD_EXPORT(on_started)(void) { action_toast("started"); }
void MOD_EXPORT(on_save_loaded)(void) { n = last = 0; }
void MOD_EXPORT(on_party_wiped)(void) { if (action_toast("wiped") != 1 || action_tutorial() != 1) action_toast("refused"); }
void MOD_EXPORT(on_fast_traveled)(void) { action_flag("trips", n % 4); }
void MOD_EXPORT(on_zone_entered)(void) {
    action_give(3, event_get(EVENT_ZONE), 1);
    if (event_get(EVENT_FROM) != 1500) action_toast("from");
}
void MOD_EXPORT(on_enemy_defeated)(void) {
    const uint32_t family = event_get(EVENT_FAMILY), row = event_get(EVENT_ROW);
    if (!event_get(EVENT_OWN)) return;
    n++;
    if (family == last) action_flag("streak", n % 30);
    last = family;
    if (row % 50 == 0) action_give(event_get(EVENT_KIND) % 60 + 1, row, flag("badge") + value("kills"));
    if (n % 100 == 0) action_toast("a hundred");
    if (has("event.seq") && !has("game.nothing") && n % 97 == 0) action_flag("seen", limit("event_queue"));
    if (n % 101 == 0) action_give(2, event_get(EVENT_TIME), 1);
    if (n % 500 == 0) action_flag("power", setting("power"));
}
void MOD_EXPORT(on_chest_dropped)(void) { if (event_get(EVENT_RANK) == 1) action_give(4, event_get(EVENT_ROW), 1); }
void MOD_EXPORT(on_settings_changed)(void) { mod_log(setting("power") == 2 ? "power is 2" : "power is something else"); }

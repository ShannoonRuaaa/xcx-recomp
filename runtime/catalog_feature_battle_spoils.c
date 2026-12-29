// Battle Spoils' code (battle_spoils.c) for the list of mods. The mod is its folder (docs/mod-folders.md): card, page, switch and
// choices come from there. This only says whether the code can run on this game build, which the folder can't know.
#include "host.h"
#include "mod_catalog_features.h"

#include <stdio.h>

static int battle_spoils_health(char *why, size_t cap) {
    if (rt_battle_spoils_available()) return CAT_HEALTH_OK;
    snprintf(why, cap, "%s", menu_text(UI_MENU_NEEDS_GAME_200));
    return CAT_HEALTH_BLOCKED;
}

CAT_FEATURE(battle_spoils) {
    static const CatFeature f = {.id = "battle-spoils", .health = battle_spoils_health};
    cat_feature_register(&f);
}

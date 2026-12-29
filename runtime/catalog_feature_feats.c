// The Feats code (feats.c) for the mod catalog. The mod is its folder (docs/mod-folders.md): card, page and switch come from
// there. This only says whether the code can run on this game build, which the folder can't know.
#include "battle_actors.h"
#include "host.h"
#include "mod_catalog_features.h"

#include <stdio.h>

static int feats_health(char *why, size_t cap) {
    if (battle_actors_available()) return CAT_HEALTH_OK;   // feats.c reads the distance from the player's actor
    snprintf(why, cap, "%s", menu_text(UI_MENU_NEEDS_GAME_200));
    return CAT_HEALTH_BLOCKED;
}

CAT_FEATURE(feats) {
    static const CatFeature f = {.id = "feats", .health = feats_health};
    cat_feature_register(&f);
}

// Party AI Positioning's code (squad_position.c) for the list of mods. The mod is its folder (docs/mod-folders.md): card, page and
// switch come from there. This only says whether the code can run on this game build, which the folder can't know.
#include "mod_catalog_features.h"

#include <stdio.h>
#include <string.h>

extern const char rt_game_name[];

static int positioning_health(char *why, size_t cap) {
    if (!strcmp(rt_game_name, "2.0.0")) return CAT_HEALTH_OK;
    snprintf(why, cap, "%s", menu_text(UI_MENU_NEEDS_GAME_200));
    return CAT_HEALTH_BLOCKED;
}

CAT_FEATURE(positioning) {
    static const CatFeature f = {.id = "positioning", .health = positioning_health};
    cat_feature_register(&f);
}

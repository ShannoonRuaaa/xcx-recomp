// What Target Lines and Battle Spoils declare for the list of mods (runtime/catalog_feature_target_lines.c,
// catalog_feature_battle_spoils.c), for tests/catalog_feature_battle_test.py: each one's health on a 2.0.0 game build and
// on another one.
#include "../runtime/mod_catalog_features.c"

#include <stdio.h>

static int hooks;
int rt_target_lines_available(void) { return hooks; }
int rt_battle_spoils_available(void) { return hooks; }
const char *menu_text(UiTextId id) { return id == UI_MENU_NEEDS_GAME_200 ? "needs 2.0.0" : "text"; }

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const CatFeature *f = cat_feature_find(argv[i]);
        for (hooks = 1; f && hooks >= 0; hooks--) {
            char why[64] = "";
            const int h = f->health(why, sizeof why);
            printf("%s hooks=%d %d %s\n", f->id, hooks, h, why);
        }
    }
    return 0;
}

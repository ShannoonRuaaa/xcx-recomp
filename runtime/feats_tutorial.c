// When the Feats' tutorial opens in the game's own tip window (tutorials.c), and the game menu's Intel > Feats row (the row
// itself: mod_menu_adapter.c). It comes up once per save, the first time the row is chosen, before the screen opens, and
// is then listed in System > Gameplay Tips. Its pages, texts and pictures are the mod's folder's (tutorials_mod.c); without them
// the row goes straight to the screen.
//
// Off, it adds nothing: the tutorial joins the game's tips the first time Feats is on.
#include "feats_tutorial.h"
#include "feats.h"
#include "host.h"
#include "tutorials.h"
#include <string.h>

extern const char rt_game_name[];
#define MOD "feats"
#define TUTORIAL "feats"   // its id in the folder's mod.json; its mark is kept under it in the mod's section (feats.c opens it)

static int ready;   // the build with the hooks, and the folder has a tutorial
void feats_tutorial_init(void) { ready = !strcmp(rt_game_name, "2.0.0") && tutorials_from_mod(MOD, 0); }

void feats_tutorial_frame(void) {
    static int added;
    if (ready && !added && feats_on()) added = tutorials_from_mod(MOD, 1);
}

// The row: the tutorial the first time, then the screen; the screen's Minus opens the tutorial again in the game's
// Gameplay Tips, and the screen comes back after it. The menu waits meanwhile, as for its own rows' pages.

enum { UP_NONE, UP_TIP, UP_SCREEN, UP_RELATED };
static int up;   // the menu's thread only

static void show_screen(void) { up = UP_SCREEN, feats_screen_request(); }

static int ended(Cpu *c) {   // asked every frame while the menu waits
    switch (up) {
    case UP_TIP:
        if (tutorial_showing(c)) return 0;
        rt_log("feats: the tutorial closed");
        show_screen();
        return 0;
    case UP_SCREEN:
        if (feats_screen_pending()) return 0;
        if (feats_tips_take() && tutorial_list_open(c, TUTORIAL)) {
            up = UP_RELATED;
            return 0;
        }
        break;
    case UP_RELATED:
        if (tutorial_list_showing(c)) return 0;
        rt_log("feats: Related Tips closed");
        show_screen();
        return 0;
    }
    up = UP_NONE;
    return 1;
}

// Entry hook of the plain parent rows' handler (docs/menu-rows.md has the questions). 1: it was the Feats row's, the
// answer is in x0.
int rt_feats_row(Cpu *c) {
    if ((c->x[0] & 7) != FEATS_ROW_TAG) return 0;
    enum { OP_NO = 3, OP_ENDED = 4, OP_CHOOSE = 6 };
    const uint32_t op = (uint32_t)c->x[1];
    uint64_t x[19], lr = c->x[30], yes = op != OP_NO;   // the rest as the plain handler answers
    memcpy(x, c->x, sizeof x);
    if (op == OP_CHOOSE) {
        rt_log("feats: intel row chosen");
        feats_tips_take();
        if (tutorial_first(c, TUTORIAL)) up = UP_TIP;
        else show_screen();
    } else if (op == OP_ENDED) {
        yes = (uint64_t)ended(c);
    }
    memcpy(c->x, x, sizeof x);
    c->x[30] = lr;
    c->x[0] = yes;
    return 1;
}

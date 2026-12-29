// The texts Feats shows while you play, from its mod's folder (mods/feats/text/, folder_text.h): the screen's, the card's and
// those of the game's own group. The tutorial's are named in the folder's mod.json.
#include "feats.h"

static const FolderTextUse uses[FEATS_TEXTS] = {
    [FEATS_T_MENU] = {"menu.row", NULL},
    [FEATS_T_PARENT] = {"screen.parent", NULL},
    [FEATS_T_BACK] = {"screen.back", NULL},
    [FEATS_T_TIPS] = {"screen.tips", NULL},
    [FEATS_T_NEW] = {"screen.new", NULL},
    [FEATS_T_TOTAL] = {"screen.total", NULL},
    [FEATS_T_GENERAL] = {"group.general", NULL},
    [FEATS_T_KIND] = {"detail.kind", NULL},
    [FEATS_T_TIER] = {"detail.tier", "%u"},
    [FEATS_T_RECORD] = {"detail.record", NULL},
    [FEATS_T_NEXT_TIER] = {"detail.next-tier", NULL},
    [FEATS_T_EVERY_TIER] = {"detail.every-tier", NULL},
    [FEATS_T_TIER_OF] = {"detail.tier-of", "%u %u"},
    [FEATS_T_KM] = {"unit.km", NULL},
    [FEATS_T_FOOT] = {"part.foot", NULL},
    [FEATS_T_SKELL] = {"part.skell", NULL},
    [FEATS_T_FLIGHT] = {"part.flight", NULL},
    [FEATS_T_TYRANTS] = {"feat.tyrants", NULL},
    [FEATS_T_TYRANTS_DESC] = {"feat.tyrants.desc", NULL},
    [FEATS_T_DISTANCE] = {"feat.distance", NULL},
    [FEATS_T_DISTANCE_DESC] = {"feat.distance.desc", NULL},
    [FEATS_T_OVERDRIVE] = {"feat.overdrive", NULL},
    [FEATS_T_OVERDRIVE_DESC] = {"feat.overdrive.desc", NULL},
};
FolderTexts feats_texts = {"feats", FOLDER_TEXT_MENU, uses, FEATS_TEXTS, NULL};

// The row in the game's own menu is in the game's language.
static const FolderTextUse row_use[1] = {{"menu.row", NULL}};
FolderTexts feats_row_text = {"feats", FOLDER_TEXT_GAME, row_use, 1, NULL};

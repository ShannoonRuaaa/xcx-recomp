// Parts of folded library entries the catalog no longer offers, with the reason in a player's words.
//
// A part listed here (its entry's library.ini group and its library.ini part) is greyed on the folded page with the
// reason, never turned on (its switch, the folded Mod row's On and cat_set_part all refuse), and while a player still
// has it on it is attention (amber) with the same reason; turning it off is allowed. The list is ours: add a line,
// nothing else changes.
//
// Fhav6X's Tweaks "All tweaks": its two whole data files are copies of an older game version, so
// beside the six tweaks and the percent text fix it puts back older game data in about a dozen tables (help entries the
// game added, newer texts, two field talk spots' conditions). The six tweaks on their own give the same tweaks.
// Its "Earlier missions": its one table is an older whole copy of the mission conditions, which
// leaves out the game's 7 newest; two talk spots in the field (one row in each of two zone tables) name 6 of them.
#pragma once
#include <stddef.h>
#include <string.h>

#include "ui_text.h"

typedef struct {
    const char *group;   // library.ini group (the folded row's id)
    const char *part;    // library.ini part (the folded page's setting key)
    UiTextId why;        // the reason, one line, while it is off (under the greyed switch)
    UiTextId why_on;     // the same while a player still has it on (attention on the row and the switch)
} CatWithdrawn;

// The entry for part of group, or NULL when it is offered.
static inline const CatWithdrawn *cat_withdrawn(const char *group, const char *part) {
    static const CatWithdrawn list[] = {
        {"fhav6x-tweaks", "all", UI_CAT_BUNDLE_OLD_DATA, UI_CAT_BUNDLE_OLD_DATA_ON},
        {"fhav6x-tweaks", "missions", UI_CAT_BUNDLE_TALK_SPOTS, UI_CAT_BUNDLE_TALK_SPOTS_ON},
    };
    if (!group || !part) return NULL;
    for (size_t i = 0; i < sizeof list / sizeof *list; i++)
        if (!strcmp(list[i].group, group) && !strcmp(list[i].part, part)) return &list[i];
    return NULL;
}

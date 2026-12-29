// Names of the parts of folded library entries in the menu language.
//
// The library index gives each part one English name. For the parts listed here we carry our own Chinese
// names (ui_text.c), using the game's own terms where it has one. English has no text of its
// own, so it keeps the library's name, and a library that renames a part is followed in English at once.
#pragma once
#include <stddef.h>
#include <string.h>

#include "ui_text.h"

// The part's name in the menu language, or NULL when we carry none (English, a language without one, a part not listed).
static inline const char *cat_part_name(const char *group, const char *part) {
    static const struct { const char *group, *part; UiTextId name; } list[] = {
        {"fhav6x-tweaks", "all", UI_CAT_BUNDLE_PART_ALL},
        {"fhav6x-tweaks", "probe", UI_CAT_BUNDLE_PART_PROBE},
        {"fhav6x-tweaks", "treasure-sensor", UI_CAT_BUNDLE_PART_TREASURE},
        {"fhav6x-tweaks", "timeattack", UI_CAT_BUNDLE_PART_TIMEATTACK},
        {"fhav6x-tweaks", "appendages", UI_CAT_BUNDLE_PART_APPENDAGES},
        {"fhav6x-tweaks", "multiguns", UI_CAT_BUNDLE_PART_MULTIGUNS},
        {"fhav6x-tweaks", "missions", UI_CAT_BUNDLE_PART_MISSIONS},
    };
    if (!group || !part) return NULL;
    for (size_t i = 0; i < sizeof list / sizeof *list; i++)
        if (!strcmp(list[i].group, group) && !strcmp(list[i].part, part)) {
            const char *t = menu_text(list[i].name);
            return t[0] ? t : NULL;
        }
    return NULL;
}

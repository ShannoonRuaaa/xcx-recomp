// Feats (feats.c), the mod feats: records the game itself doesn't keep, kept per save in the mod state's sidecar.
#ifndef FEATS_H
#define FEATS_H
#include <stddef.h>
#include <stdint.h>
#include "cpu.h"
#include "folder_text.h"
#include "ui_text.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { FEAT_TIERS = 4, FEAT_PARTS = 3, FEATS_MAX = 128, FEAT_GROUPS_MAX = 32 };
// The texts of the mod's folder, by number (feats_text.c); loaded when Feats first comes on.
enum {
    FEATS_T_MENU, FEATS_T_PARENT, FEATS_T_BACK, FEATS_T_TIPS, FEATS_T_NEW, FEATS_T_TOTAL, FEATS_T_GENERAL, FEATS_T_KIND,
    FEATS_T_TIER, FEATS_T_RECORD, FEATS_T_NEXT_TIER, FEATS_T_EVERY_TIER, FEATS_T_TIER_OF, FEATS_T_KM,
    FEATS_T_FOOT, FEATS_T_SKELL, FEATS_T_FLIGHT, FEATS_T_TYRANTS, FEATS_T_TYRANTS_DESC, FEATS_T_DISTANCE,
    FEATS_T_DISTANCE_DESC, FEATS_T_OVERDRIVE, FEATS_T_OVERDRIVE_DESC, FEATS_TEXTS
};
extern FolderTexts feats_texts;      // in the menu's language
extern FolderTexts feats_row_text;   // one text: the game menu's Intel > Feats row, in the game's language

typedef struct ModFeatText ModFeatText;   // mod_feats.h: a mod's text in the languages it gives

// ---- For the features that bring feats
// A feat is something a player would boast of that the game's own achievements don't count; two or three to a feature.
typedef struct {
    const char *name;              // its name in the save's file, one for all features; never changed once released
    const FolderTexts *texts;      // title, desc and part_title are numbers in this list of a mod's folder; NULL: UiTextId
    int title, desc;
    uint32_t goals[FEAT_TIERS];    // rising; the counter reaching goals[i] earns tier i + 1
    int distance;                  // the counter is meters: shown in km
    const char *part[FEAT_PARTS];  // the counter's parts, kept as <name>.<part> and listed under the record; NULL: none
    int part_title[FEAT_PARTS];
    // A mod's feat (mod_feats.h): its texts instead of title and desc, and gone while the mod no longer declares it.
    const ModFeatText *name_words, *desc_words;
    int gone;
} FeatDef;

typedef struct {
    const char *id;                // for the log
    const FolderTexts *texts;      // as FeatDef's, for title
    int title;                     // the section's heading on the Feats screen
    int order;                     // sections go by this, the game's own first (0)
    int (*shown)(void);            // the feature is on: NULL = always. Off, its feats are not on the screen and give no notice
    const FeatDef *defs;
    int n;
    const ModFeatText *title_words;   // a mod's section heading, instead of title
    // The section's cards: one line each (name, record, medal) with a total in the heading, for many feats of one kind.
    int compact;                   // 1 yes, -1 no; 0: when more than FEATS_FULL_MAX of them are on the screen
    int total;                     // the heading's total, as title: two %u, those with a record and all; 0: "5 / 12"
} FeatGroup;
enum { FEATS_FULL_MAX = 8 };

// Adds a feature's feats (g and what it points to stay) and returns the first one's index, the others following; the same
// group again returns the same index; -1 when there is no room. From an every-present update, before the save loads if
// possible; later works too.
int feats_add_group(const FeatGroup *g);
int feats_ready(void);                       // a save is loaded, in the world, and what is reported now counts
void feats_set(int i, uint32_t value);       // any thread; dropped while no save is loaded
void feats_add(int i, uint32_t by);
void feats_raise(int i, uint32_t value);     // a best: only a higher value counts
void feats_add_part(int i, int part, uint32_t by);   // to one of its parts and to the counter

// ---- For what shows them
typedef struct {
    const FeatDef *def;
    const FeatGroup *group;
    uint32_t value;               // the counter
    uint32_t tier;                // tiers earned, 0..FEAT_TIERS
    uint32_t at[FEAT_TIERS];      // when each tier was earned (Unix seconds, host clock), 0 = not earned
    uint32_t seen;                // the highest tier the player has seen on the Feats screen: NEW while tier > seen
    uint32_t part[FEAT_PARTS];
} Feat;

// A feat's name, what it counts and one of its parts, and a section's heading, in a language (ui_text.c's codes, or a mod's
// own). The menu's language costs an index; another may read the folder's file the first time.
const char *feats_name_in(const FeatDef *def, const char *lang);
const char *feats_desc_in(const FeatDef *def, const char *lang);
const char *feats_part_in(const FeatDef *def, int part, const char *lang);
const char *feats_section_in(const FeatGroup *g, const char *lang);
void feats_total_in(const FeatGroup *g, unsigned done, unsigned all, char *out, size_t n, const char *lang);
const char *feats_text_in(const FolderTexts *t, int i, const char *lang);   // text i of a folder's list

// The feats on the screen now, section by section: their indices into out, at most cap; how many.
int feats_wall(int *out, int cap);
int feats_compact(const FeatGroup *g, int n);   // a section with n feats on the screen has one-line cards
int feats_on(void);         // the row: what is shown (the Intel row, the screen, the notices)
int feats_counting(void);   // the records are counted: on or off, on the game build whose addresses are known
const Feat *feats_get(int i);
// The earned tier to show now: its feat, the host ms its card started showing, the tier and the record it was earned
// with; -1 when none. Tiers earned
// close together queue (up to 4) and show 5 s each in turn; tiers of one feat passed at once are one card. A card waits
// while the map, a menu or a cutscene is up and while the game shows a notice of its own in that corner.
int feats_notice(uint64_t *at_ms, uint32_t *tier, uint32_t *value);
// For the tests and the counting hooks: the tier a value reaches.
uint32_t feats_tier_of(const uint32_t *goals, uint32_t value);

// The game menu's Intel > Feats row (mod_menu_adapter.c) asks for the Feats screen.
void feats_screen_request(void);
int feats_screen_pending(void);   // asked for or up
// Minus on the screen: it closes for the tutorial in Gameplay Tips (feats_tutorial.c); take returns 1 once.
void feats_tips_request(void);
int feats_tips_take(void);
// The Feats screen (ui/menu.cpp feats_screen_draw): up from a request (taken in rt_feats_update while feats are on and
// a save is loaded) until feats_screen_close or the next save load. While it is up the game gets no input
// (input_screen, input.h), so the game's menu waits underneath on the Intel list.
int feats_screen_up(void);
void feats_screen_close(void);
// The screen's cursor is on feat i: its NEW mark goes (seen = tier, kept per save at the next rt_feats_update). Any thread.
void feats_view(int i);

void rt_feats_update(void);              // every present
void feats_defeat(Cpu *c, uint32_t enemy);   // the game reported a defeated enemy (game_field.c)
#ifdef __cplusplus
}
#endif
#endif

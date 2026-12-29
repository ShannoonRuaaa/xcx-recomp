// Mods' feats (mod_feats.c): the Feats records a mod declares, from its mod.json ("logic" > "feats", mod_rules.c) or
// its script (host.feats.register, mod_runtime.c), and the counts it reports until feats.c takes them on the present
// thread. Any thread may declare and report: nothing here touches feats.c or the save, so a rule may report from the
// game's own threads. feats.c puts the declared feats on the Feats screen and keeps their records per save under
// "<mod id>/<feat id>": the ids are the mod's own, and records stay with the save while the mod is gone.
#pragma once
#include "feats.h"
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_FEATS_OWNERS = 16, MOD_FEATS_PER_MOD = 8, MOD_FEATS_ALL = 64 };
enum { MOD_FEAT_ID_MAX = 24, MOD_FEAT_NAME_MAX = 63, MOD_FEAT_DESC_MAX = 191, MOD_FEAT_LANGS = 10 };

// A text in the languages the mod gives; "en" is always one of them.
struct ModFeatText {
    int n;
    struct { char lang[12], s[MOD_FEAT_DESC_MAX + 1]; } t[MOD_FEAT_LANGS];
};
typedef struct {
    char id[MOD_FEAT_ID_MAX + 1];
    ModFeatText name, desc;
    uint32_t goals[FEAT_TIERS];
} ModFeat;
typedef struct {
    ModFeatText title;   // the section's heading
    int compact;         // FeatGroup's: 1 one-line cards, -1 full ones, 0 not said
    int n;
    ModFeat feat[MOD_FEATS_PER_MOD];
} ModFeatSet;

// Where a mod's declaration comes from. When a mod has both, its mod.json's is the one that counts.
enum { MOD_FEATS_JSON, MOD_FEATS_SCRIPT, MOD_FEATS_SOURCES };

// Adds a text's language, or replaces it: 1 done; 0 for a bad code, bad UTF-8, a control character, more than max bytes,
// an empty string or an eleventh language.
int mod_feats_text(ModFeatText *t, const char *lang, size_t lang_len, const char *s, size_t len, size_t max);
// The text in a language: its own, its language without the region ("fr-CA" -> "fr"), else English.
const char *mod_feats_pick(const ModFeatText *t, const char *lang);
// 1 when the set can be declared; 0 with what is wrong in err.
int mod_feats_check(const ModFeatSet *set, char *err, size_t cap);
// Puts the set (copied) in place of what the owner had from this source; 0 with the reason in err.
int mod_feats_declare(const char *owner, int source, const ModFeatSet *set, char *err, size_t cap);
void mod_feats_drop(const char *owner, int source);
// Counts toward the owner's feat: raise 0 adds value, 1 keeps the higher of the record and value. Counted by feats.c at
// its next update and dropped if a save loads first. 0 when the owner declares no such feat.
int mod_feats_report(const char *owner, const char *id, int raise, uint32_t value);

// ---- For feats.c
uint32_t mod_feats_changes(void);   // bumped by each declare and drop
// Owner slot i (0 ..< MOD_FEATS_OWNERS): its id, the set that counts and its source; 0 when the slot has none.
int mod_feats_get(int i, char owner[65], ModFeatSet *set, int *source);
int mod_feats_waiting(void);        // some report has not been taken
// What was reported for one feat since the last take, if it was under save load `loads` (mod_state_save_loads: a
// change of the enabled mods is the same save); 0 when none.
int mod_feats_take(const char *owner, const char *id, uint32_t loads, uint32_t *add, uint32_t *best);

#ifdef __cplusplus
}
#endif

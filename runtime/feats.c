// Feats, the mod feats (its folder: docs/mod-folders.md), on or off by the mod's switch; XCX_FEATS (1 or 0) in the
// environment overrides it. The player's records of what the game's own achievements (Intel > Achievements) don't count,
// each with four tiers, with a notice when a tier is earned and a screen in the game's menu.
//
// A record book that features add their own pages to: each brings a group of feats (feats.h FeatGroup: name, texts, the
// four goals) with feats_add_group and reports its counts; saving, tiers, dates, notices and the screen are done here.
// The group of the game itself, below, is always there. A group whose feature is off is left out of the screen and gives
// no notices; its records stay with the save, and count on if the feature counts unseen.
//
// Counted with Feats off too, so a player who finds it late has their records from before: off, nothing shows (no
// notice, no Intel row, no screen), and the numbers and dates wait in the mod state's file. The game's own group counts:
// - tyrants slain: a defeat (game_field.c's hook on the game's defeat report) of an enemy whose CHR_EnList row has
//   the Named flag (column 17), read through the game's table lookup (main+0x3dd6e0 by name hash)
// - distance traveled: the position of who the player drives (battle_actor_leader, the actor's +0x50), sampled twice a
//   second while a save is loaded; a step over 125 m (a warp, fast travel) doesn't count, nor one from another actor (a
//   load, getting in or out of a Skell). Not the game's copy of the leader's position (main+0x1f97ea0): while a map loads
//   it holds the camera's, 16 m behind the player and 41 m behind a Skell. Each step also goes to its travel mode
//   (<name>.foot / .skell / .flight): the party's leader slot (*(main+0x1d55110)) byte
//   +0x16 is 1 on foot; in a Skell, its actor (battle_actor_leader, battle_actors.c) has a state block
//   (*(actor+0x1e0)) whose u32 +0x34 is 4..6 in flight (the game's own flight test, main+0x3da220, reads the same),
//   2 walking, 9 in car form
// - Overdrives used by the player's own member: the game's Overdrive table (*(main+0x1dfc988), 4 slots of 0x30 from
//   +8, one per party position) has state 1 while one runs (set by main+0x89540, which only extends a running one);
//   a 0 -> 1 change of the slot whose party slot (party + pos * 0x14) has +0x15 set (the player's character) counts
//
// Mods' feats (mod_feats.h, docs/mod-logic.md "Feats") are declared and counted from any thread and taken here: each
// mod has a section of its own, its records kept as <mod id>/<feat id> under the same owner as the game's, so they stay
// with the save while the mod is gone and come back with it.
//
// Kept per save in the mod state's sidecar (mod_state.h "Runtime values", owner "feats", the save's
// mods/state-<slot>.json): each feat's counter (<name>), tier (<name>.tier), the date each tier was earned
// (<name>.at1 .. .at4, Unix seconds from the host clock; an older <name>.at is read as tier 1's) and the highest tier
// seen on the Feats screen (<name>.seen; the card shows NEW while the tier is higher). A save without them starts at 0.
//
// The Feats screen (ui/menu.cpp feats_screen_draw) opens from the game menu's Intel > Feats row: the request is taken
// here, and while the screen is up the game's input is blocked (input_screen) so its menu waits on the Intel list.
#include "battle_actors.h"
#include "cfg.h"
#include "feats.h"
#include "game_field.h"
#include "host.h"
#include "input.h"
#include "mod_events.h"
#include "mod_feats.h"
#include "mod_rules.h"
#include "mod_state.h"
#include "mod_switch.h"
#include "romfs_mods.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define OWNER "feats"
enum { ACTOR_POS = 0x50, TABLE_BY_HASH = 0x3dd6e0 };
enum { PARTY = 0x1d55110, OVERDRIVE_TABLE = 0x1dfc988, PARTY_SLOT = 0x14 };
enum { EN_LIST_HASH = 0x674672B0u, EN_NAMED_COL = 17, SAMPLE_MS = 500 };
enum { MAX_STEP_M = 125 };   // a sample, so 250 m/s: a Skell flies at 37, with the speed cheat up to 220

enum { TYRANTS, DISTANCE, OVERDRIVE, MINE };
enum { FOOT, SKELL, FLIGHT };   // the distance's parts
static const FeatDef defs[MINE] = {
    [TYRANTS] = {.name = "tyrants", .texts = &feats_texts, .title = FEATS_T_TYRANTS, .desc = FEATS_T_TYRANTS_DESC,
                 .goals = {5, 50, 125, 250}},
    [DISTANCE] = {.name = "distance", .texts = &feats_texts, .title = FEATS_T_DISTANCE, .desc = FEATS_T_DISTANCE_DESC,
                  .distance = 1,
                  .goals = {50000, 500000, 2000000, 5000000},   // 50 .. 5,000 km
                  .part = {"foot", "skell", "flight"}, .part_title = {FEATS_T_FOOT, FEATS_T_SKELL, FEATS_T_FLIGHT}},
    [OVERDRIVE] = {.name = "overdrive", .texts = &feats_texts, .title = FEATS_T_OVERDRIVE, .desc = FEATS_T_OVERDRIVE_DESC,
                   .goals = {10, 100, 250, 500}},
};
static const FeatGroup game_group = {.id = "game", .texts = &feats_texts, .title = FEATS_T_GENERAL, .order = 0, .defs = defs, .n = MINE};

// Feats are only ever added, at their groups' end: an index stays good. Groups come from the present's thread; nfeats moves
// past a group once it is all there, for the hooks' threads.
static Feat feats[FEATS_MAX];
static const FeatGroup *groups[FEAT_GROUPS_MAX];
static int ngroups;
static atomic_int nfeats;
static int on, counts, have_state;   // on: the mod; counts: this game build's addresses are known
static uint64_t base;

// The notices of earned tiers, each shown for NOTICE_MS in turn. They wait in a ring of the last NOTICES (notice_add; an
// entry is written before qend moves past it) until notice_tick, every present, puts the next one up for the overlay
// (feats_notice). A card waits while the field's HUD is away and while the game shows a notice of its own in the same
// corner (game_field.h); one that is up when that starts steps back, and comes again in full unless most of it
// was seen. It also waits NOTICE_LEAD_MS after the tier: the game's notice for the same defeat comes a moment later.
enum { NOTICES = 4, NOTICE_MS = 5000, NOTICE_SEEN_MS = 3000, NOTICE_LEAD_MS = 500 };
static struct { int feat; uint32_t tier, value; uint64_t ms; } q[NOTICES];   // the record and the time it was earned at
static atomic_uint qend, qfrom;
static atomic_int card;              // the one up: 1 + feat | tier << 8; 0 = none
static _Atomic uint64_t card_ms;     // when it went up
static atomic_uint card_value;       // the record it shows
static int card_again;               // one that stepped back

static uint32_t loads_seen = ~0u;
static atomic_uint forgets_seen;   // mod_state_forgets when the records were last read
// Data was forgotten since: what is held here must not be written back. The next update reads the records again.
static int forgotten(void) { return mod_state_forgets() != atomic_load(&forgets_seen); }

static atomic_int screen_wanted, screen_up, tips_wanted, viewed = -1;

int feats_on(void) { return on; }
int feats_counting(void) { return counts; }
void feats_screen_request(void) { atomic_store(&screen_wanted, 1); }
int feats_screen_pending(void) { return atomic_load(&screen_wanted) || atomic_load(&screen_up); }
void feats_tips_request(void) { atomic_store(&tips_wanted, 1); }
int feats_tips_take(void) { return atomic_exchange(&tips_wanted, 0); }
int feats_screen_up(void) { return atomic_load(&screen_up); }
void feats_view(int i) { atomic_store(&viewed, i); }
void feats_screen_close(void) {
    if (!atomic_exchange(&screen_up, 0)) return;
    input_screen(0);   // the game reads nothing until the B that closed it is released
    rt_log("feats: screen closed");
}
const Feat *feats_get(int i) { return i >= 0 && i < atomic_load(&nfeats) ? &feats[i] : NULL; }
static int shown(const FeatGroup *g) { return !g->shown || g->shown(); }

const char *feats_text_in(const FolderTexts *t, int i, const char *lang) {
    if (__atomic_load_n(&t->now, __ATOMIC_ACQUIRE) && !strcmp(lang, menu_lang())) return folder_text(t, i);
    const char *s = folder_text_in(t, lang, i);
    if (!s) s = folder_text_in(t, "en", i);
    return s ? s : folder_text(t, i);
}
static const char *text_in(const FolderTexts *t, int i, const char *lang) {
    return t ? feats_text_in(t, i, lang) : ui_text_in(lang, (UiTextId)i);
}
const char *feats_name_in(const FeatDef *d, const char *lang) {
    return d->name_words ? mod_feats_pick(d->name_words, lang) : text_in(d->texts, d->title, lang);
}
const char *feats_desc_in(const FeatDef *d, const char *lang) {
    return d->desc_words ? mod_feats_pick(d->desc_words, lang) : text_in(d->texts, d->desc, lang);
}
const char *feats_part_in(const FeatDef *d, int part, const char *lang) {
    return text_in(d->texts, d->part_title[part], lang);
}
const char *feats_section_in(const FeatGroup *g, const char *lang) {
    return g->title_words ? mod_feats_pick(g->title_words, lang) : text_in(g->texts, g->title, lang);
}

// done / all of a section's feats have a record. A total text that lost its two numbers in a translation is not used.
void feats_total_in(const FeatGroup *g, unsigned done, unsigned all, char *out, size_t n, const char *lang) {
    const char *s = g->total ? text_in(g->texts, g->total, lang) : "", *a = strstr(s, "%u"), *b = a ? strstr(a + 2, "%u") : NULL;
    if (!b) return (void)snprintf(out, n, "%u / %u", done, all);
    snprintf(out, n, "%.*s%u%.*s%u%s", (int)(a - s), s, done, (int)(b - a - 2), a + 2, all, b + 2);
}

int feats_compact(const FeatGroup *g, int n) { return g->compact ? g->compact > 0 : n > FEATS_FULL_MAX; }

int feats_wall(int *out, int cap) {
    int n = 0;
    for (int g = 0; g < ngroups; g++)
        for (int i = 0; shown(groups[g]) && i < atomic_load(&nfeats) && n < cap; i++)
            if (feats[i].group == groups[g] && !feats[i].def->gone) out[n++] = i;
    return n;
}

// From the present and from the hooks' threads (a defeat): one at a time, so that two never take the same place.
static void notice_add(int i, uint32_t tier, uint32_t value) {
    static atomic_flag adding = ATOMIC_FLAG_INIT;
    while (atomic_flag_test_and_set_explicit(&adding, memory_order_acquire)) {}
    const unsigned e = atomic_load(&qend);
    q[e % NOTICES].feat = i, q[e % NOTICES].tier = tier, q[e % NOTICES].value = value, q[e % NOTICES].ms = kern_now_ns() / 1000000;
    atomic_store(&qend, e + 1);
    atomic_flag_clear_explicit(&adding, memory_order_release);
}

static void notice_drop(void) {
    atomic_store(&card, 0), card_again = 0;
    atomic_store(&qfrom, atomic_load(&qend));
}

// Every present: the card that is up ends or steps back, and the next one goes up once nothing is in its way.
static void notice_tick(uint64_t now, const char *hold) {
    static const char *told;   // why a card waits, logged once
    const int up = atomic_load(&card);
    if (up) {
        const uint64_t shown = now - atomic_load(&card_ms);
        if (shown < NOTICE_MS && !hold) return;
        if (shown < NOTICE_SEEN_MS) card_again = up;
        atomic_store(&card, 0);
    }
    const unsigned e = atomic_load(&qend);
    unsigned from = atomic_load(&qfrom);
    if (e - from > NOTICES) from = e - NOTICES;   // more than the ring holds: the oldest are gone
    if (!card_again && (from == e || now < q[from % NOTICES].ms + NOTICE_LEAD_MS)) return;
    if (hold) {
        if (told != hold) rt_log("feats: a card waits: %s", hold);
        told = hold;
        return;
    }
    told = NULL;
    const int next = card_again ? card_again : (1 + q[from % NOTICES].feat) | (int)(q[from % NOTICES].tier << 8);
    if (card_again) card_again = 0;
    else atomic_store(&card_value, q[from % NOTICES].value), atomic_store(&qfrom, from + 1);
    atomic_store(&card_ms, now);
    atomic_store(&card, next);
    rt_log("feats: card up: %s tier %d", feats[(next & 0xff) - 1].def->name, next >> 8);
}

int feats_notice(uint64_t *at_ms, uint32_t *tier, uint32_t *value) {
    const int up = atomic_load(&card);
    const uint64_t at = atomic_load(&card_ms);
    if (!up || kern_now_ns() / 1000000 >= at + NOTICE_MS) return -1;
    if (at_ms) *at_ms = at;
    if (tier) *tier = (uint32_t)up >> 8;
    if (value) *value = atomic_load(&card_value);
    return (up & 0xff) - 1;
}

uint32_t feats_tier_of(const uint32_t *goals, uint32_t value) {
    uint32_t t = 0;
    while (t < FEAT_TIERS && value >= goals[t]) t++;
    return t;
}

enum { NAME_LEN = 96 };   // the mod state's longest value name: <mod id>/<feat id>.seen fits

static void store(int i) {
    const Feat *f = &feats[i];
    char n[NAME_LEN];
    mod_state_set_value(OWNER, f->def->name, f->value);
    snprintf(n, sizeof n, "%s.tier", f->def->name);
    mod_state_set_value(OWNER, n, f->tier);
    for (int t = 0; t < FEAT_TIERS; t++)
        if (f->at[t]) snprintf(n, sizeof n, "%s.at%d", f->def->name, t + 1), mod_state_set_value(OWNER, n, f->at[t]);
    snprintf(n, sizeof n, "%s.seen", f->def->name);
    mod_state_set_value(OWNER, n, f->seen);
    for (int p = 0; p < FEAT_PARTS && f->def->part[p]; p++)
        snprintf(n, sizeof n, "%s.%s", f->def->name, f->def->part[p]), mod_state_set_value(OWNER, n, f->part[p]);
}

static uint32_t stored(const char *feat, const char *what) {
    char n[NAME_LEN];
    uint32_t v;
    snprintf(n, sizeof n, "%s%s", feat, what);
    return mod_state_value(OWNER, n, &v) ? v : 0;
}

static void load_one(int i) {
    Feat *f = &feats[i];
    const char *name = f->def->name;
    char what[24];
    f->value = stored(name, ""), f->tier = stored(name, ".tier"), f->seen = stored(name, ".seen");
    if (f->tier > FEAT_TIERS) f->tier = FEAT_TIERS;
    for (int t = 0; t < FEAT_TIERS; t++) snprintf(what, sizeof what, ".at%d", t + 1), f->at[t] = stored(name, what);
    if (!f->at[0] && f->tier) f->at[0] = stored(name, ".at");   // before the dates per tier: one date, read as tier 1's
    for (int p = 0; p < FEAT_PARTS && f->def->part[p]; p++)
        snprintf(what, sizeof what, ".%s", f->def->part[p]), f->part[p] = stored(name, what);
}

static void load(void) {
    for (int i = 0; i < atomic_load(&nfeats); i++) load_one(i);
    notice_drop();
}

// "Forget this save's data" (mod_state_forget): Feats' own empties every section, other mods' too, as all are kept under
// its owner. Another mod's changes nothing here, and a card that waits stays.
static void load_forgotten(void) {
    atomic_store(&forgets_seen, mod_state_forgets());   // before the reading: a later one is seen at the next update
    int gone = 0;
    for (int i = 0; i < atomic_load(&nfeats); i++) {
        const uint32_t was = feats[i].value;
        load_one(i);
        gone |= feats[i].value < was;
    }
    if (gone) notice_drop();
}

// Sections in their order; mods' sections share one order and go by mod id.
static void section_add(const FeatGroup *g) {
    int k = ngroups++;
    for (; k > 0 && (groups[k - 1]->order > g->order ||
                     (groups[k - 1]->order == g->order && g->title_words && strcmp(groups[k - 1]->id, g->id) > 0));
         k--)
        groups[k] = groups[k - 1];
    groups[k] = g;
}

int feats_add_group(const FeatGroup *g) {
    const int at = atomic_load(&nfeats);
    for (int i = 0; i < at; i++)
        if (feats[i].group == g) return i;
    if (ngroups == FEAT_GROUPS_MAX || at + g->n > FEATS_MAX) {
        rt_log("feats: no room for the feats of %s", g->id);
        return -1;
    }
    for (int i = 0; i < g->n; i++) {
        feats[at + i] = (Feat){.def = &g->defs[i], .group = g};
        if (have_state) load_one(at + i);
    }
    section_add(g);
    atomic_store(&nfeats, at + g->n);
    rt_log("feats: %s adds %d", g->id, g->n);
    return at;
}

// ---- Mods' feats. A mod's section and a feat's slot, once there, stay for the run: a mod gone and back finds its own.
enum { MOD_ORDER = 1000 };   // after the features' sections
static struct { char owner[65]; ModFeatText title; FeatGroup g; int on; } mod_sections[MOD_FEATS_OWNERS];
static struct { char name[NAME_LEN], *id; ModFeatText title, desc; FeatDef d; int section; } mod_defs[MOD_FEATS_ALL];
static int nmod_sections, nmod_defs;
static uint32_t mods_changes, mods_generation = ~0u, rules_generation = ~0u;

// The slot of a mod's feat, made on first use; NULL when there is no room.
static FeatDef *mod_def(int section, const char *id) {
    char name[NAME_LEN];
    snprintf(name, sizeof name, "%s/%s", mod_sections[section].owner, id);
    for (int i = 0; i < nmod_defs; i++)
        if (!strcmp(mod_defs[i].name, name)) return &mod_defs[i].d;
    const int at = atomic_load(&nfeats);
    if (nmod_defs == MOD_FEATS_ALL || at == FEATS_MAX) {
        rt_log("feats: no room for %s", name);
        return NULL;
    }
    const int k = nmod_defs++;
    memcpy(mod_defs[k].name, name, sizeof name);
    mod_defs[k].id = strchr(mod_defs[k].name, '/') + 1;
    mod_defs[k].section = section;
    FeatDef *d = &mod_defs[k].d;
    d->name = mod_defs[k].name, d->name_words = &mod_defs[k].title, d->desc_words = &mod_defs[k].desc;
    return d;
}

// What the mods declare now, onto the screen: after a declare or drop, and after the enabled mods change.
static void mod_publish(void) {
    mods_changes = mod_feats_changes(), mods_generation = romfs_mods_generation();
    rules_generation = mod_rules_mods_generation();
    static ModFeatSet set;   // large: the present's thread alone publishes
    for (int i = 0; i < nmod_defs; i++) mod_defs[i].d.gone = 1;
    for (int o = 0; o < MOD_FEATS_OWNERS; o++) {
        char owner[65];
        int source = 0;
        if (!mod_feats_get(o, owner, &set, &source)) continue;
        // A script whose data mod is left out or was switched off changes nothing (mod_game_let_in): no section either.
        char why[ROMFS_MOD_WHY];
        if (source == MOD_FEATS_SCRIPT && (romfs_mods_unmet(owner, why, sizeof why) || mod_rules_mod_off(owner))) continue;
        int s = 0;
        while (s < nmod_sections && strcmp(mod_sections[s].owner, owner)) s++;
        if (s == nmod_sections) {
            if (s == MOD_FEATS_OWNERS || ngroups == FEAT_GROUPS_MAX) {
                rt_log("feats: no room for the feats of %s", owner);
                continue;
            }
            snprintf(mod_sections[s].owner, sizeof mod_sections[s].owner, "%s", owner);
            mod_sections[s].g = (FeatGroup){.id = mod_sections[s].owner, .order = MOD_ORDER,
                                            .title_words = &mod_sections[s].title};
            nmod_sections++;
        }
        mod_sections[s].title = set.title, mod_sections[s].g.compact = set.compact;
        if (!mod_sections[s].on) section_add(&mod_sections[s].g), mod_sections[s].on = 1;
        for (int f = 0; f < set.n; f++) {
            FeatDef *d = mod_def(s, set.feat[f].id);
            if (!d) continue;
            int k = 0;
            while (strcmp(mod_defs[k].name, d->name)) k++;
            mod_defs[k].title = set.feat[f].name, mod_defs[k].desc = set.feat[f].desc;
            memcpy(d->goals, set.feat[f].goals, sizeof d->goals);
            d->gone = 0;
            const int at = atomic_load(&nfeats);
            int i = 0;
            while (i < at && feats[i].def != d) i++;
            if (i < at) continue;
            feats[at] = (Feat){.def = d, .group = &mod_sections[s].g};
            if (have_state) load_one(at);
            atomic_store(&nfeats, at + 1);
            rt_log("feats: %s added", d->name);
        }
    }
}

// What the mods reported since the last update, counted like a feature's own.
static void mod_counts(uint32_t loads) {
    // a declaration since the publish: at the next update, with its feats on the list
    if (mod_feats_changes() != mods_changes || !mod_feats_waiting()) return;
    for (int i = 0; i < atomic_load(&nfeats); i++) {
        const FeatDef *d = feats[i].def;
        int k = 0;
        while (k < nmod_defs && &mod_defs[k].d != d) k++;
        uint32_t add, best;
        // a feat that is gone is asked too: its mod can have counted just before it was switched off
        if (k == nmod_defs ||
            !mod_feats_take(mod_sections[mod_defs[k].section].owner, mod_defs[k].id, loads, &add, &best))
            continue;
        if (add) feats_add(i, add);
        if (best) feats_raise(i, best);
    }
}

int feats_ready(void) { return counts && have_state && rt_world_loaded(); }

// A counter changed: keep it, and earn the tiers it reached.
void feats_set(int i, uint32_t value) {
    if (!counts || !have_state || forgotten() || i < 0 || i >= atomic_load(&nfeats) || value == feats[i].value) return;
    Feat *f = &feats[i];
    f->value = value;
    const uint32_t t = feats_tier_of(f->def->goals, value);
    if (t > f->tier) {
        const uint32_t now = (uint32_t)time(NULL);
        for (uint32_t k = f->tier; k < t; k++) f->at[k] = now;   // tiers passed at once share the date
        f->tier = t;
        if (on && shown(f->group) && !f->def->gone) notice_add(i, t, value);   // tiers passed at once: one card, the highest
        rt_log("feats: %s tier %u earned (%u)", f->def->name, t, value);
    }
    store(i);
}

void feats_add(int i, uint32_t by) {
    const Feat *f = feats_get(i);
    if (f) feats_set(i, by < UINT32_MAX - f->value ? f->value + by : UINT32_MAX);
}

void feats_raise(int i, uint32_t value) {
    const Feat *f = feats_get(i);
    if (f && value > f->value) feats_set(i, value);
}

void feats_add_part(int i, int part, uint32_t by) {
    if (!counts || !have_state || !feats_get(i) || part < 0 || part >= FEAT_PARTS) return;
    feats[i].part[part] += by;   // before the add: its store writes the parts too
    feats_add(i, by);
}

static int mine = -1;   // the game group's first feat

void feats_defeat(Cpu *c, uint32_t enemy) {
    if (!counts || !have_state) return;
    if (!base || !enemy) return;
    static uint64_t table;
    if (!table) table = rt_call(c, base + TABLE_BY_HASH, 1, (uint64_t)EN_LIST_HASH);
    if (!table) return;
    uint32_t first = LD32(table + 16), rows = LD32(table + 12);
    if (enemy < first || enemy - first >= rows) return;
    static const uint8_t size[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    uint32_t off = 0, cols = LD32(table + 8);
    if (cols <= EN_NAMED_COL) return;
    for (uint32_t i = 0; i < EN_NAMED_COL; i++) off += size[LD8(table + LD32(table + 24) + 3 * i) % 14];
    uint32_t s = size[LD8(table + LD32(table + 24) + 3 * EN_NAMED_COL) % 14];
    uint64_t p = table + LD32(table + 32) + (uint64_t)(enemy - first) * LD32(table + 36) + off;
    uint32_t named = s == 1 ? LD8(p) : s == 2 ? LD16(p) : LD32(p);
    if (named) feats_add(mine + TYRANTS, 1);
}

// Guest memory read only where mapped and readable (the party and actor objects come and go with loads).
static int rd(uint64_t a, void *out, size_t n) {
    RtMemoryInfo m;
    if (!a || a > UINT64_MAX - n || mem_query(a, &m) || a < m.base || a - m.base > m.size || n > m.size - (a - m.base) ||
        !(m.perm & 1))
        return 0;
    memcpy(out, (const void *)(uintptr_t)a, n);
    return 1;
}

// The leader's travel mode now (the distance's part): on foot unless the leader slot says a Skell; flight from the Skell
// actor's state. Anything unreadable counts as on foot.
static int travel_mode(uint64_t base) {
    uint64_t party = 0, st = 0;
    uint8_t foot = 1;
    uint32_t state = 0;
    if (!rd(base + PARTY, &party, 8) || !rd(party + 0x16, &foot, 1) || foot) return FOOT;
    const uint64_t skell = battle_actor_leader();
    if (!skell) return FOOT;
    if (!rd(skell + 0x1e0, &st, 8) || !rd(st + 0x34, &state, 4)) return SKELL;
    return state >= 4 && state <= 6 ? FLIGHT : SKELL;
}

// Overdrives the player's own member started since the last call: a slot's state going to 1 (see the top).
static uint32_t overdrive_starts(uint64_t base, uint32_t loads) {
    static uint32_t prev[4], prev_loads = ~0u;
    uint64_t party = 0, table = 0;
    uint32_t started = 0, st[4] = {0};
    if (!rd(base + OVERDRIVE_TABLE, &table, 8) || !rd(base + PARTY, &party, 8)) return 0;
    for (int pos = 0; pos < 4; pos++) rd(table + 8 + (uint64_t)pos * 0x30, &st[pos], 4);
    if (prev_loads != loads) prev_loads = loads, memcpy(prev, st, sizeof prev);   // a new save: take its states in
    for (int pos = 0; pos < 4; pos++) {
        uint8_t mine = 0;
        if (st[pos] == 1 && prev[pos] != 1 && rd(party + (uint64_t)pos * PARTY_SLOT + 0x15, &mine, 1) && mine) started++;
        prev[pos] = st[pos];
    }
    return started;
}

// The whole meters the player went since the last call, who (an actor, 0 = none) being at p now.
static uint32_t traveled(uint64_t who, const float p[3]) {
    static uint64_t last_who;
    static float last[3], carry;
    float d = 0;
    if (who && who == last_who) {
        const float dx = p[0] - last[0], dy = p[1] - last[1], dz = p[2] - last[2];
        d = sqrtf(dx * dx + dy * dy + dz * dz);
    }
    last_who = who;
    if (who) memcpy(last, p, sizeof last);
    if (d < MAX_STEP_M) carry += d;
    const uint32_t whole = (uint32_t)carry;
    carry -= (float)whole;
    return whole;
}

void rt_feats_update(void) {
    static int owned;
    if (!owned) owned = 1, mod_state_owner(OWNER), mine = feats_add_group(&game_group);
    static ModSwitch mod = {.feature = "feats", .env = "XCX_FEATS", .on_words = "1"};
    counts = battle_actors_available();   // the addresses are 2.0.0's
    const int want = counts && mod_switch_on(&mod);
    if (want && !on) folder_texts_load(&feats_texts), folder_texts_load(&feats_row_text);   // read the first time only
    on = want;
    uint32_t loads = mod_state_loads();
    if (loads != loads_seen) loads_seen = loads, have_state = 0;
    static uint32_t save_seen = ~0u;
    if (save_seen != mod_state_save_loads()) {
        save_seen = mod_state_save_loads();
        feats_screen_close();   // another save: its feats are not the ones on the screen. A mod's switch is the same save
    }
    if (mod_feats_changes() != mods_changes || romfs_mods_generation() != mods_generation ||
        mod_rules_mods_generation() != rules_generation) mod_publish();
    if (!have_state && mod_state_current()) {
        atomic_store(&forgets_seen, mod_state_forgets());
        load(), have_state = 1;
    }
    else if (have_state && forgotten()) load_forgotten();
    if (have_state) mod_counts(mod_state_save_loads());   // the mods' counts are kept per save, not per mod switch
    if (!on) notice_drop();
    else {
        notice_tick(kern_now_ns() / 1000000, field_hud_away() ? "the field's HUD is away"
                        : field_notice_up() ? "the game's own notice is up"
                        : mod_toast_now(NULL, 0, NULL) ? "a mod's notice is up" : NULL);
    }
    if (atomic_load(&screen_wanted)) {
        if (on && have_state && !atomic_exchange(&screen_up, 1)) {
            input_screen(1);
            rt_log("feats: screen open");
        } else if (!atomic_load(&screen_up)) {
            rt_log("feats: screen requested while %s; not shown", on ? "no save is loaded" : "feats are off");
        }
        atomic_store(&screen_wanted, 0);   // after the screen is up: the menu's row never sees neither (feats_screen_pending)
    }
    // the screen's cursor rested on a card: its NEW mark goes, kept with the save
    int vi = atomic_exchange(&viewed, -1);
    if (feats_get(vi) && have_state && feats[vi].seen < feats[vi].tier) {
        feats[vi].seen = feats[vi].tier;
        store(vi);
    }
    if (!feats_ready()) return;
    if (!base) {
        const RtLoaded *m = ldr_module(0);
        if (!m) return;
        base = m->base;
    }
    static uint64_t last_ms;
    uint64_t now = kern_now_ns() / 1000000;
    if (now - last_ms < SAMPLE_MS) return;
    last_ms = now;
    uint32_t od = overdrive_starts(base, loads);
    if (od) {
        rt_log("feats: overdrive started (%u in all)", feats[mine + OVERDRIVE].value + od);
        feats_add(mine + OVERDRIVE, od);
    }
    float p[3];
    uint64_t who = battle_actor_leader();
    if (!rd(who + ACTOR_POS, p, sizeof p) || !isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2])) who = 0;
    const uint32_t went = traveled(who, p);
    if (!went) return;
    static int last_mode = -1;
    const int mode = travel_mode(base);
    if (mode != last_mode) {
        static const char *const mode_name[] = {"on foot", "by Skell", "flying"};
        rt_log("feats: travel %s", mode_name[mode]);
        last_mode = mode;
    }
    feats_add_part(mine + DISTANCE, mode, went);
}

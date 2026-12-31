// What the data merges say about a mod (mod_catalog_attention.h): the quiet note for values set alike, attention for
// values set differently, and the player's acknowledgements of those.
#include "mod_catalog_attention.h"

#include "mod_catalog_source.h"

#include "bdat_merge.h"
#include "host.h"
#include "mod_library.h"
#include "romfs_mods.h"
#include "ui_text.h"
#include "platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OVERLAPS_MAX 512   // as bdat_merge_serve.c keeps (OVERLAP_CAP)
#define ACKS_MAX 512

static PlatMutex lock = PLAT_MUTEX_INIT;   // guards everything below
static BdatOverlap overlaps[OVERLAPS_MAX];
static int noverlaps;
static int have_read;
static int next_state = ROMFS_NEXT_SAME;   // of the last poll
static int from_ahead;                     // the overlaps are those of the merge made ahead, not this run's

// An acknowledgement: the pair by priority (lo below, hi above), the file and table, and both mods' fingerprints.
typedef struct {
    char lo[CAT_ID], hi[CAT_ID], key[64];
    uint32_t table;
    uint64_t fhi, flo;
} Ack;
static Ack acks[ACKS_MAX];
static int nacks, acks_read;
static char ack_file[1024];
static unsigned serial;

// The catalog's names of the rows seen so far (cat_attention_row fills it, every build): the merge's report names a
// mod by its library name or else its id, the catalog by its mod.json name too. Kept across builds, so a row built
// after another in the same build still finds the other's name from the build before.
#define NAMES_MAX CAT_MODS_MAX
static struct { char id[CAT_ID], name[CAT_NAME]; } names[NAMES_MAX];
static int nnames;
static int names_due;   // the overlaps are others than learn_names last saw

static void fresh(void);

// Under lock: remember row id's name.
static void name_put(const char *id, const char *name) {
    int i = 0;
    while (i < nnames && strcmp(names[i].id, id)) i++;
    if (i == nnames) {
        if (nnames == NAMES_MAX) return;
        nnames++;
    }
    snprintf(names[i].id, sizeof names[i].id, "%s", id);
    snprintf(names[i].name, sizeof names[i].name, "%s", name);
}

// Under lock: the catalog's name for mod (its row's, or the row it is a part of: "<row id>.<part>"), or NULL. asked: also ""
// for one learn_names found no name for.
static const char *known_name(const char *mod, int asked) {
    const char *best = NULL;
    size_t best_n = 0;
    for (int i = 0; i < nnames; i++) {
        size_t n = strlen(names[i].id);
        if ((names[i].name[0] || asked) && !strncmp(mod, names[i].id, n) && (!mod[n] || mod[n] == '.') && n > best_n)
            best = names[i].name, best_n = n;
    }
    return best;
}

// Under lock: the name for mod, else fallback.
static void name_of(const char *mod, const char *fallback, char *out, size_t cap) {
    const char *name = known_name(mod, 0);
    snprintf(out, cap, "%s", name ? name : fallback);
}

// A mod the report names by its id (no library name) whose row isn't built yet: the name its own mod.json gives (as the
// row builder reads it). The row builder's thread alone. The files are read outside the lock, which the menu takes each
// frame.
static void learn_names(void) {
    static char ids[64][CAT_ID];
    int n = 0;
    plat_mutex_lock(&lock);
    fresh();
    for (int i = 0; names_due && i < noverlaps * 2 && n < 64; i++) {
        const BdatOverlap *o = &overlaps[i / 2];
        const char *id = i & 1 ? o->hi : o->lo, *name = i & 1 ? o->hi_name : o->lo_name;
        int k = 0;
        while (k < n && strcmp(ids[k], id)) k++;
        if (k == n && !strcmp(name, id) && !known_name(id, 1)) snprintf(ids[n++], sizeof ids[0], "%s", id);
    }
    names_due = 0;
    plat_mutex_unlock(&lock);
    const char *dir = n ? romfs_mods_dir() : NULL;
    for (int i = 0; dir && i < n; i++) {
        char path[1200];
        snprintf(path, sizeof path, "%s/%s/mod.json", dir, ids[i]);
        uint64_t size = 0;
        char *json = (char *)plat_file_read(path, &size);
        static CatRow tmp;
        cat_card_defaults(&tmp, ids[i]);
        const char *lang = menu_lang();
        const int ok = json && cat_card_json(&tmp, json, (size_t)size, lang && *lang ? lang : "en", NULL, NULL) && strcmp(tmp.name, ids[i]);
        free(json);
        plat_mutex_lock(&lock);
        name_put(ids[i], ok ? tmp.name : "");
        if (ok) serial++;   // the page's list
        plat_mutex_unlock(&lock);
    }
}

void cat_attention_ack_file(const char *path) {
    plat_mutex_lock(&lock);
    snprintf(ack_file, sizeof ack_file, "%s", path ? path : "");
    acks_read = 0;
    plat_mutex_unlock(&lock);
}

unsigned cat_attention_serial(void) {
    plat_mutex_lock_shared(&lock);
    unsigned s = serial;
    plat_mutex_unlock_shared(&lock);
    return s;
}

// ---- the acknowledgements file: one line each, "<lo> <hi> <key> <table> <fhi> <flo>" (ids and keys have no spaces)

// Beside xcx.exe (with xcx.ini), as mod-catalog-seen.txt: test instances link the player's mods folder, and a test
// boot must not change what the player acknowledged.
static int acks_path(char *out, size_t cap) {
    if (ack_file[0]) return snprintf(out, cap, "%s", ack_file) < (int)cap;
    if (!plat_exe_path(out, cap)) return 0;
    char *s = strrchr(out, '/'), *b = strrchr(out, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) return 0;
    *s = 0;
    size_t n = strlen(out);
    return snprintf(out + n, cap - n, "/mod-catalog-acks.txt") < (int)(cap - n);
}

// Under lock (exclusive).
static void read_acks(void) {
    acks_read = 1;
    nacks = 0;
    char path[1200];
    uint64_t n = 0;
    char *text = acks_path(path, sizeof path) ? (char *)plat_file_read(path, &n) : NULL;
    if (!text) return;
    char *t = realloc(text, n + 1);
    if (!t) {
        free(text);
        return;
    }
    text = t;
    text[n] = 0;
    for (char *p = text; p && *p && nacks < ACKS_MAX;) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        Ack a;
        unsigned long long fhi, flo;
        unsigned table;
        memset(&a, 0, sizeof a);
        if (sscanf(p, "%64s %64s %63s %x %llx %llx", a.lo, a.hi, a.key, &table, &fhi, &flo) == 6) {
            a.table = table, a.fhi = fhi, a.flo = flo;
            acks[nacks++] = a;
        }
        p = e ? e + 1 : NULL;
    }
    free(text);
}

static int write_acks(void) {
    char path[1200];
    if (!acks_path(path, sizeof path)) return 0;
    size_t cap = (size_t)nacks * 240 + 1, w = 0;
    char *text = malloc(cap);
    if (!text) return 0;
    text[0] = 0;
    for (int i = 0; i < nacks; i++)
        w += (size_t)snprintf(text + w, cap - w, "%s %s %s %08X %016llX %016llX\n", acks[i].lo, acks[i].hi,
                              acks[i].key, acks[i].table, (unsigned long long)acks[i].fhi,
                              (unsigned long long)acks[i].flo);
    int ok = plat_file_write_atomic(path, text, w);
    free(text);
    return ok;
}

// The acknowledgement of o's pair and table (whatever its fingerprints), or -1; under lock.
static int ack_of(const BdatOverlap *o) {
    if (!acks_read) read_acks();
    for (int i = 0; i < nacks; i++)
        if (acks[i].table == o->table && !strcmp(acks[i].lo, o->lo) && !strcmp(acks[i].hi, o->hi) &&
            !strcmp(acks[i].key, o->key))
            return i;
    return -1;
}

// Acknowledged, and neither mod's values there changed since.
static int acked(const BdatOverlap *o) {
    int i = ack_of(o);
    return i >= 0 && acks[i].fhi == o->fhi && acks[i].flo == o->flo;
}

// Under lock: a place for one more. When all are taken, the oldest one goes whose mods don't clash now (its mod is off or
// removed, most likely), else the oldest.
static int ack_room(void) {
    if (nacks < ACKS_MAX) return nacks++;
    int out = 0;
    for (int i = 0; i < nacks; i++) {
        int now = 0;
        for (int k = 0; k < noverlaps && !now; k++)
            now = acks[i].table == overlaps[k].table && !strcmp(acks[i].lo, overlaps[k].lo) && !strcmp(acks[i].hi, overlaps[k].hi) &&
                  !strcmp(acks[i].key, overlaps[k].key);
        if (now) continue;
        out = i;
        break;
    }
    memmove(acks + out, acks + out + 1, (size_t)(nacks - out - 1) * sizeof *acks);
    return nacks - 1;
}

int cat_attention_ack(const CatClash *c, int on) {
    plat_mutex_lock(&lock);
    int i = ack_of(&c->o);
    if (on) {
        if (i < 0) i = ack_room();
        Ack *a = &acks[i];
        memset(a, 0, sizeof *a);
        snprintf(a->lo, sizeof a->lo, "%s", c->o.lo);
        snprintf(a->hi, sizeof a->hi, "%s", c->o.hi);
        snprintf(a->key, sizeof a->key, "%s", c->o.key);
        a->table = c->o.table, a->fhi = c->o.fhi, a->flo = c->o.flo;
    } else if (i >= 0) {
        memmove(acks + i, acks + i + 1, (size_t)(nacks - i - 1) * sizeof *acks);
        nacks--;
    }
    serial++;
    int ok = write_acks();
    plat_mutex_unlock(&lock);
    if (!ok) rt_log("mod catalog: mod-catalog-acks.txt could not be written; the acknowledgement holds for this run");
    return ok;
}

// ---- the overlaps

static void fresh_parts(void);

// Under lock (exclusive): this run's overlaps, or those of the merge made ahead. 1 when they are others than before.
static int read_overlaps(int ahead) {
    static BdatOverlap got[OVERLAPS_MAX];   // under lock
    int n = (ahead ? bdat_merge_next_overlaps : bdat_merge_overlaps)(got, OVERLAPS_MAX);
    if (n < 0) n = 0;
    if (have_read && n == noverlaps && !memcmp(got, overlaps, (size_t)n * sizeof *got)) return 0;
    memcpy(overlaps, got, (size_t)n * sizeof *got);
    noverlaps = n, have_read = 1, names_due = 1;
    return 1;
}

// Under lock: before the first poll (a page asked before any row was built) this run's overlaps.
static void fresh(void) {
    if (have_read) return;
    fresh_parts();
    read_overlaps(0);
}

// Under lock: only the overlaps that a change of the list left as they were: both mods on, in the same order.
// ids: the n mods that are on, in that order.
static int drop_changed(char (*ids)[65], int n) {
    int w = 0;
    for (int i = 0; i < noverlaps; i++) {
        int lo = -1, hi = -1;
        for (int k = 0; k < n; k++) {
            if (!strcmp(ids[k], overlaps[i].lo)) lo = k;
            if (!strcmp(ids[k], overlaps[i].hi)) hi = k;
        }
        if (hi >= 0 && lo > hi) overlaps[w++] = overlaps[i];
    }
    const int dropped = w != noverlaps;
    noverlaps = w;
    return dropped;
}

int cat_attention_poll(void) {
    // outside the lock, which the menu takes each frame: these read files
    static char ids[ROMFS_MODS_MAX * 4][65];   // the row builder's thread alone
    const int s = romfs_mods_next();
    const int n = s != ROMFS_NEXT_CHECKING ? 0 : romfs_mods_priority(ids, (int)(sizeof ids / sizeof *ids));
    plat_mutex_lock(&lock);
    fresh_parts();
    int differs = s != next_state;
    next_state = s;
    if (s == ROMFS_NEXT_SAME || s == ROMFS_NEXT_MADE) {
        from_ahead = s == ROMFS_NEXT_MADE;
        differs |= read_overlaps(from_ahead);
    } else {
        fresh();
        if (s == ROMFS_NEXT_LATER) differs |= noverlaps != 0, noverlaps = 0;
        else differs |= drop_changed(ids, n);
    }
    if (differs) serial++;   // the page's list too
    plat_mutex_unlock(&lock);
    return differs;
}

// ---- which card a mod is on

// The library's parts folded into one card (mod_catalog_source.c, folded: installed, in a group, not built in): each
// part's id and its group, the card's row id. Under lock, read again with the overlaps.
#define PARTS_MAX 64
static struct { char id[65], group[65]; } parts[PARTS_MAX];
static int nparts;

static void fresh_parts(void) {
    static ModLibView v;   // large: under lock
    modlib_snapshot(&v);
    nparts = 0;
    for (int i = 0; i < v.count && nparts < PARTS_MAX; i++) {
        const ModLibRow *m = &v.rows[i];
        if (!m->installed || !m->group[0] || m->builtin) continue;
        snprintf(parts[nparts].id, sizeof parts[nparts].id, "%s", m->id);
        snprintf(parts[nparts].group, sizeof parts[nparts].group, "%s", m->group);
        nparts++;
    }
}

// The row id of the card mod is on: its folded card's (the group), else its own.
static const char *card_of(const char *mod) {
    for (int i = 0; i < nparts; i++)
        if (!strcmp(parts[i].id, mod)) return parts[i].group;
    return mod;
}

// 1 when mod is row id's own mod: the mod itself, or one of the parts of folded card id.
static int mine(const char *id, const char *mod) { return !strcmp(mod, id) || !strcmp(card_of(mod), id); }

// 1 when the two mods of an overlap are parts of one card: nothing to say about it anywhere (the card's own business).
static int one_card(const BdatOverlap *o) { return !strcmp(card_of(o->lo), card_of(o->hi)); }

// ---- settings in a player's words: our own names for the tables mods change most, and for a few columns
// whose one name says more than the table's. Table and column names hash as the game's (murmur3); a table's "_ms"
// twin (its texts in the player's language) is named "<words> (texts)" by the same row.
typedef struct {
    const char *table, *col;   // col NULL: the whole table
    int text;                  // UI_CAT_TABLE_*
} SettingName;
static const SettingName setting_names[] = {
    {"SCL_SquadQuestList", NULL, UI_CAT_TABLE_SQUAD_MISSIONS},
    {"SCL_SquadQuestList", "limit_time", UI_CAT_TABLE_SQUAD_TIME},
    {"SCL_SquadQuestList", "LvMin", UI_CAT_TABLE_SQUAD_LEVELS},
    {"SCL_SquadQuestList", "LvMax", UI_CAT_TABLE_SQUAD_LEVELS},
    {"SCL_SquadQuestList", "reward", UI_CAT_TABLE_SQUAD_REWARDS},
    {"SCL_SquadRewardList", NULL, UI_CAT_TABLE_SQUAD_REWARDS},
    {"SCL_SquadRewardList", "money", UI_CAT_TABLE_SQUAD_CREDITS},
    {"SCL_SquadRewardList", "exp", UI_CAT_TABLE_SQUAD_EXP},
    {"SCL_SquadItemPerList", NULL, UI_CAT_TABLE_SQUAD_ITEMS},
    {"SCL_SquadTaskList", NULL, UI_CAT_TABLE_SQUAD_TASKS},
    {"SCL_SquadProgressList", NULL, UI_CAT_TABLE_SQUAD_PROGRESS},
    {"BTL_ArtsList", NULL, UI_CAT_TABLE_ARTS},
    {"BTL_DlArtsList", NULL, UI_CAT_TABLE_SKELL_ARTS},
    {"BTL_PcArtsInfo", NULL, UI_CAT_TABLE_ARTS_LEARN},
    {"BTL_Enhance", NULL, UI_CAT_TABLE_EFFECTS},
    {"DRP_AffixTable", NULL, UI_CAT_TABLE_AFFIXES},
    {"DRP_GoldBoxTable", NULL, UI_CAT_TABLE_GOLD_BOXES},
    {"DRP_ItemTable", NULL, UI_CAT_TABLE_DROPS},
    {"QUEST_itemset", NULL, UI_CAT_TABLE_MISSION_REWARDS},
    {"FLD_GameCondition", NULL, UI_CAT_TABLE_CONDITIONS},
    {"FLD_ConditionList_Flag", NULL, UI_CAT_TABLE_CONDITIONS},
    {"ITM_BeaconList", NULL, UI_CAT_TABLE_PROBES},
    {"ITM_BeaconList", "Price", UI_CAT_TABLE_PROBE_PRICES},
    {"WPN_PcList", NULL, UI_CAT_TABLE_WEAPONS},
    {"WPN_PcList", "Damage", UI_CAT_TABLE_WEAPON_DAMAGE},
    {"AMR_PcList", NULL, UI_CAT_TABLE_ARMOR},
    {"CHR_EnList", NULL, UI_CAT_TABLE_ENEMIES},
    {"CHR_DlList", NULL, UI_CAT_TABLE_SKELLS},
    {"MultiQuest_Title", NULL, UI_CAT_TABLE_ONLINE_MISSIONS},
    {"MultiQuest_Purpose", NULL, UI_CAT_TABLE_ONLINE_MISSIONS},
    {"MultiQuest_Summary", NULL, UI_CAT_TABLE_ONLINE_MISSIONS},
    {"MultiQuest_Navi", NULL, UI_CAT_TABLE_ONLINE_MISSIONS},
    {"ITM_Blueprint", NULL, UI_CAT_TABLE_BLUEPRINTS},
    {"SHP_WpnPC", NULL, UI_CAT_TABLE_WEAPON_SHOP},
    {"SEG_Segment", NULL, UI_CAT_TABLE_SEGMENTS},
    {"RSC_BattleBgm", NULL, UI_CAT_TABLE_BATTLE_MUSIC},
    {"MNU_OnDemand", NULL, UI_CAT_TABLE_MENUS},
    {"MNU_MemberChange", NULL, UI_CAT_TABLE_MENUS},
};
#define CLASS_GROWTH_MAX 20   // CHR_Class01Growth .. CHR_Class20Growth: one name for all of them

// The list above by hashes; texts 1 for a "_ms" twin. Made once (under lock, as setting_words is).
#define HASHED_MAX ((int)(sizeof setting_names / sizeof *setting_names) * 2 + CLASS_GROWTH_MAX * 2)
static struct { uint32_t table, col; int text, texts; } hashed[HASHED_MAX];
static int nhashed = -1;

// murmur3 (seed 0), as the game hashes table and column names (bdat_merge.c's mm3; kept here so the catalog's tests
// need no merge).
static uint32_t hash_of(const char *s) {
    const uint8_t *p = (const uint8_t *)s;
    size_t n = strlen(s), i = 0;
    uint32_t h = 0, k;
    for (; i + 4 <= n; i += 4) {
        k = (uint32_t)p[i] | (uint32_t)p[i + 1] << 8 | (uint32_t)p[i + 2] << 16 | (uint32_t)p[i + 3] << 24;
        k *= 0xcc9e2d51u, k = k << 15 | k >> 17, k *= 0x1b873593u;
        h ^= k, h = h << 13 | h >> 19, h = h * 5 + 0xe6546b64u;
    }
    k = 0;
    switch (n & 3) {
    case 3: k ^= (uint32_t)p[i + 2] << 16; /* fall through */
    case 2: k ^= (uint32_t)p[i + 1] << 8; /* fall through */
    case 1: k ^= p[i], k *= 0xcc9e2d51u, k = k << 15 | k >> 17, k *= 0x1b873593u, h ^= k;
    }
    h ^= (uint32_t)n;
    h ^= h >> 16, h *= 0x85ebca6bu, h ^= h >> 13, h *= 0xc2b2ae35u, h ^= h >> 16;
    return h;
}

static void hashed_put(const char *table, const char *col, int text) {
    char ms[80];
    snprintf(ms, sizeof ms, "%s_ms", table);
    for (int texts = 0; texts < 2 && nhashed < HASHED_MAX; texts++) {
        if (texts && col) break;   // a text table's columns: only the table is named
        hashed[nhashed].table = hash_of(texts ? ms : table);
        hashed[nhashed].col = col ? hash_of(col) : 0;
        hashed[nhashed].text = text, hashed[nhashed].texts = texts;
        nhashed++;
    }
}

static void hash_names(void) {
    nhashed = 0;
    for (size_t i = 0; i < sizeof setting_names / sizeof *setting_names; i++)
        hashed_put(setting_names[i].table, setting_names[i].col, setting_names[i].text);
    for (int k = 1; k <= CLASS_GROWTH_MAX; k++) {
        char t[32];
        snprintf(t, sizeof t, "CHR_Class%02dGrowth", k);
        hashed_put(t, NULL, UI_CAT_TABLE_CLASS_GROWTH);
    }
}

// Our words for o's setting: its column's when we name that column, else its table's. 0 when we have none.
static int player_words(const BdatOverlap *o, char *out, size_t cap) {
    if (nhashed < 0) hash_names();
    int at = -1;
    for (int i = 0; i < nhashed; i++) {
        if (hashed[i].table != o->table) continue;
        if (o->col && hashed[i].col == o->col) {
            at = i;
            break;
        }
        if (!hashed[i].col && at < 0) at = i;
    }
    if (at < 0) return 0;
    if (hashed[at].texts) snprintf(out, cap, menu_text(UI_CAT_TABLE_TEXTS), menu_text(hashed[at].text));
    else snprintf(out, cap, "%s", menu_text(hashed[at].text));
    return 1;
}

// The setting in words: ours, else the table's name, else its hash and the file's name ("table 47F10B1E of common").
static void setting_words(const BdatOverlap *o, char *out, size_t cap) {
    if (player_words(o, out, cap)) return;
    if (o->name[0]) {
        snprintf(out, cap, "%s", o->name);
        return;
    }
    const char *base = strrchr(o->key, '/');
    base = base ? base + 1 : o->key;
    char hex[12], file[64];
    snprintf(hex, sizeof hex, "%08X", o->table);
    snprintf(file, sizeof file, "%.*s", (int)strcspn(base, "."), base);
    snprintf(out, cap, menu_text(UI_CAT_CLASH_TABLE), hex, file);
}

// Under lock: the clashes of row id into out (up to cap); the count.
static int clashes(const char *id, CatClash *out, int cap) {
    int n = 0;
    for (int i = 0; i < noverlaps && n < cap; i++) {
        const BdatOverlap *o = &overlaps[i];
        int lo = mine(id, o->lo), hi = mine(id, o->hi);
        if (lo == hi || one_card(o) || !o->differ) continue;   // not this row's; between parts of one card; alike only
        CatClash *c = &out[n++];
        memset(c, 0, sizeof *c);
        c->wins = hi;
        snprintf(c->other, sizeof c->other, "%s", hi ? o->lo : o->hi);
        name_of(c->other, hi ? o->lo_name : o->hi_name, c->other_name, sizeof c->other_name);
        name_of(o->hi, o->hi_name, c->winner_name, sizeof c->winner_name);
        setting_words(o, c->setting, sizeof c->setting);
        c->same = o->same, c->differ = o->differ;
        c->acked = acked(o);
        c->o = *o;
    }
    return n;
}

void cat_attention_capital(const char *in, char *out, size_t cap) {
    if (!cap) return;
    snprintf(out, cap, "%s", in);
    unsigned char *s = (unsigned char *)out;
    if (s[0] >= 'a' && s[0] <= 'z') s[0] = (unsigned char)(s[0] - 32);
}

int cat_attention_clashes(const char *id, CatClash *out, int cap) {
    plat_mutex_lock(&lock);
    fresh();
    int n = clashes(id, out, cap);
    plat_mutex_unlock(&lock);
    return n;
}

// ---- the row

static void set_note(CatRow *r, const char *words) {
    if (r->health <= CAT_HEALTH_NOTE) {   // as note() in mod_catalog_source.c: the worst health wins, its reason first
        r->health = CAT_HEALTH_NOTE;
        snprintf(r->health_why, sizeof r->health_why, "%s", words);
    }
}

void cat_attention_row(CatRow *r) {
    if (!(r->flags & CAT_F_DATA) || !r->on) return;
    char why[ROMFS_MOD_WHY];
    int tag_flags = 0;
    plat_mutex_lock_shared(&lock);
    const int state = next_state, ahead = from_ahead;
    plat_mutex_unlock_shared(&lock);
    if (state == ROMFS_NEXT_LATER) r->unsure = r->flags & CAT_F_NO_FILES ? CAT_UNSURE_NO : CAT_UNSURE_NEXT_START;
    else if (state == ROMFS_NEXT_MADE && romfs_mods_next_unknown(r->id)) r->unsure = CAT_UNSURE_NEXT_START;
    else if (state == ROMFS_NEXT_CHECKING && romfs_mods_in_tables(r->id)) r->unsure = CAT_UNSURE_CHECKING;
    // while the next start's merge is being made there is no report of it, and "adds nothing" may no longer be so
    int tagged = state == ROMFS_NEXT_MADE ? bdat_merge_ahead_mod_tag(r->id, why, sizeof why, &tag_flags)
               : ahead ? 0 : bdat_merge_mod_tag(r->id, why, sizeof why, &tag_flags);
    if (state == ROMFS_NEXT_CHECKING) tag_flags &= ~BDAT_TAG_ADDS_NOTHING;
    // a change left out is attention as before (nothing to acknowledge: the mod doesn't work as it means to)
    if (tagged && (tag_flags & BDAT_TAG_LEFT_OUT)) {
        char words[ROMFS_MOD_WHY + 160];
        snprintf(words, sizeof words, menu_text(UI_CAT_LEFT_OUT), why);
        set_note(r, words);
    }

    learn_names();
    static CatClash list[64];   // the row builder's thread alone
    int nlist, nsame = 0, open = 0, first_open = -1;
    const char *same_with = NULL, *all_with = NULL;
    int inside = 0, outside = 0;   // this mod's changes a higher part of its own card has, or a higher other mod
    char all_name[96] = "";
    plat_mutex_lock(&lock);
    name_put(r->id, r->name);
    fresh();
    nlist = clashes(r->id, list, (int)(sizeof list / sizeof *list));
    for (int i = 0; i < nlist; i++)
        if (!list[i].acked && open++ == 0) first_open = i;
    // values set alike only: the quiet note names the other mod (the first one; "and other mods" past it). A mod
    // whose every change a higher one has ("adds nothing") says so, naming that mod when an overlap shows which.
    char same_name[96] = "";
    for (int i = 0; i < noverlaps; i++) {
        const BdatOverlap *o = &overlaps[i];
        int lo = mine(r->id, o->lo), hi = mine(r->id, o->hi);
        if (lo == hi || !o->same) continue;
        if (one_card(o)) {   // the card's own parts: no note for it
            if (lo) inside = 1;
            continue;
        }
        if (lo) outside = 1;
        if (o->differ) continue;
        char other[96];
        name_of(lo ? o->hi : o->lo, lo ? o->hi_name : o->lo_name, other, sizeof other);
        if (!nsame) nsame = 1, snprintf(same_name, sizeof same_name, "%s", other);
        else if (strcmp(same_name, other)) nsame = 2;   // another mod: "and other mods"
        if (lo && !all_with) name_of(o->hi, o->hi_name, all_name, sizeof all_name), all_with = all_name;
    }
    same_with = same_name[0] ? same_name : NULL;
    plat_mutex_unlock(&lock);

    // "adds nothing" only because another part of its card has it all (an "All" part): nothing to say
    if (r->fyi[0]) {
        // it is being made ready, or is from the next start: that note comes first
    } else if (tagged && (tag_flags & BDAT_TAG_ADDS_NOTHING) && !(inside && !outside)) {
        if (all_name[0]) snprintf(r->fyi, sizeof r->fyi, menu_text(UI_CAT_CLASH_FYI_ALL), all_name);
        else snprintf(r->fyi, sizeof r->fyi, "%s", menu_text(UI_CAT_CLASH_FYI_ALL_ABOVE));
    } else if (same_with) {
        snprintf(r->fyi, sizeof r->fyi, menu_text(nsame > 1 ? UI_CAT_CLASH_FYI_SAME_MORE : UI_CAT_CLASH_FYI_SAME),
                 same_with);
    }

    if (open == 1) {
        const CatClash *c = &list[first_open];
        char words[CAT_LINE * 2];
        snprintf(words, sizeof words, menu_text(c->wins ? UI_CAT_CLASH_WINS : UI_CAT_CLASH_LOSES), c->other_name,
                 c->setting);
        set_note(r, words);
    } else if (open > 1) {
        char words[CAT_LINE];
        snprintf(words, sizeof words, menu_text(UI_CAT_CLASH_MANY), open);
        set_note(r, words);
    }
}

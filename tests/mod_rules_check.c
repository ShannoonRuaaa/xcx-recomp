// runtime/mod_rules.c with the real mod_events.c and mod_feats.c, for tests/mod_rules_test.py: what a bad "logic" is told,
// every limit, the vocabulary (values, max, keep, else, chance, flags, items, toasts in the game's language), three mods at once, the
// limit of mods with rules, when a logic starts counting, a full action queue, the line a broken mod.json gets in the
// Mods tab, a mod.json's owner, feats, and the proof: a chain of defeats written as rules gives the same count as a small C
// model of it after every event of a long random run of defeats, fast travels, wipes, zone moves, city entries and
// loads. Answers: tables, sums and the limit, loads, a mod off, updated or broken, two threads, and the example mod's file;
// the sums a mod writes, against the same worked out in C, and what the game hands over when it asks.
// No game files.
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include "../runtime/mod_events.c"
#include "../runtime/mod_feats.c"
#include "../runtime/mod_feats_text.c"
#include "../runtime/mod_rules.c"

static int fails;
#define WANT(cond, ...) do { if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

// ---- the runtime around them
int g_test_hooks;
static int verbose;
void rt_log(const char *fmt, ...) {
    if (!verbose) return;
    va_list ap;
    va_start(ap, fmt), vprintf(fmt, ap), va_end(ap), puts("");
}
// real locks, for two_threads(): a lock taken twice by one thread hangs here as it would in the game
void plat_mutex_lock(PlatMutex *m) { while (__atomic_exchange_n(&m->p, (void *)1, __ATOMIC_ACQUIRE)) sched_yield(); }
void plat_mutex_unlock(PlatMutex *m) { __atomic_store_n(&m->p, NULL, __ATOMIC_RELEASE); }
void plat_sleep_ms(uint32_t ms) { (void)ms; }
static uint64_t now_ns = 1;
uint64_t kern_now_ns(void) { return now_ns; }
static uint32_t loads = 1;
uint32_t mod_state_loads(void) { return loads; }
uint32_t mod_state_save_loads(void) { return loads; }
static int tutorials_asked, chain_asked;
int mod_tutorials_ask(const char *owner) { return tutorials_asked += !strcmp(owner, "reef"), chain_asked += !strcmp(owner, "kill-chain"), 1; }
uint32_t mod_state_switches(void) { return 0; }
static int current = 1;   // 0: a load under way
int mod_state_current(void) { return current; }
static int restamped;   // the game moved its own save time: not current, the same play
int mod_state_same_play(void) { return current || restamped; }
static const char *owner_off;   // an owner the mod state has not read yet
int mod_state_owner_on(const char *owner) { return !owner_off || strcmp(owner, owner_off); }
int mod_state_on(void) { return 1; }
static char caps[80];
void mod_capability_set(const char *name, int on) {
    const size_t o = strlen(caps);
    snprintf(caps + o, sizeof caps - o, "%s%s %d", o ? ", " : "", name, on);
}
int rt_world_loaded(void) { return 1; }
const char *test_key(const char *name) { (void)name; return NULL; }
int dev_warp_available(void) { return 1; }
uint32_t dev_warp_zone(void) { return 0; }
int field_hud_away(void) { return 0; }
int field_notice_up(void) { return 0; }
int feats_notice(uint64_t *a, uint32_t *t, uint32_t *v) { (void)a, (void)t, (void)v; return -1; }
void *mem_kernel_alloc(uint64_t size, uint64_t align) { (void)size, (void)align; return NULL; }
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) { (void)c, (void)fn, (void)n; return 0; }
static const char *lang = "en-US";
const char *ov_language(void) { return lang; }
// The mods folder for left_out_test: the enabled mods and their mod.json, by folder.
static uint32_t generation;
static struct { const char *folder, *json; } folder_json[ROMFS_MODS_MAX + 8];
static int nfolders;
uint32_t romfs_mods_generation(void) { return generation; }
int romfs_mods_enabled(char (*ids)[65], int cap) {
    int n = 0;
    for (int i = 0; i < nfolders && n < cap; i++) snprintf(ids[n++], 65, "%s", folder_json[i].folder);
    return n;
}
const char *romfs_mods_dir(void) { return "."; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    for (int i = 0; i < nfolders; i++) {
        char want[128];
        snprintf(want, sizeof want, "./%s/mod.json", folder_json[i].folder);
        if (!strcmp(path, want)) {
            *size = strlen(folder_json[i].json);
            char *copy = malloc(*size + 1);
            memcpy(copy, folder_json[i].json, *size + 1);
            return (uint8_t *)copy;
        }
    }
    return NULL;
}
// The mod state's verdict on a folder's mod.json (runtime/mod_state.c): its "id" (the folder's name without one), ""
// when the id breaks the mod id rule (here: longer than 63 bytes); every mod.json declares the flags "badge" and
// "found/shore".
static const char *json_of(const char *folder) {
    for (int i = 0; i < nfolders; i++)
        if (!strcmp(folder_json[i].folder, folder)) return folder_json[i].json;
    return NULL;
}
int mod_ids_id_of(const char *folder, char out[64]) {
    const char *j = json_of(folder), *id = j ? strstr(j, "\"id\": \"") : NULL;
    char got[200];
    if (!j) got[0] = 0;
    else if (!id) snprintf(got, sizeof got, "%s", folder);
    else snprintf(got, sizeof got, "%.*s", (int)strcspn(id + 7, "\""), id + 7);
    snprintf(out, 64, "%s", strlen(got) < 64 ? got : "");
    return out[0] != 0;
}
static ModIdDecl two_flags[2] = {{.kind = BDAT_ID_FLAG, .name = "badge"}, {.kind = BDAT_ID_FLAG, .name = "found/shore"}};
int mod_manifest_look(const char *folder, ModManifest *m) {
    memset(m, 0, sizeof *m);
    if (!mod_ids_id_of(folder, m->id)) return -1;
    m->decls = two_flags, m->n = 2;
    return 1;
}
void mod_manifest_free(ModManifest *m) { m->decls = NULL, m->n = 0; }

// The status lines (mod_status.h): each mod's line now, and how many times one was set.
static struct { char mod[65]; int text, arg; } lines[8];
static int nlines, lines_set;
void mod_status_set(const char *mod_id, UiTextId text, const int32_t *args, int nargs) {
    int i = 0;
    while (i < nlines && strcmp(lines[i].mod, mod_id)) i++;
    if (i == nlines && nlines < 8) snprintf(lines[nlines++].mod, 65, "%s", mod_id);
    if (i < 8) lines[i].text = (int)text, lines[i].arg = nargs ? args[0] : -1;
    lines_set++;
}
void mod_status_clear(const char *mod_id) {
    for (int i = 0; i < nlines; i++)
        if (!strcmp(lines[i].mod, mod_id)) lines[i] = lines[--nlines];
}
static int line_of(const char *mod) {
    for (int i = 0; i < nlines; i++)
        if (!strcmp(lines[i].mod, mod)) return i;
    return -1;
}

// the mod state: one mod "reef" declares the 1-bit flag "badge"; values kept per owner and name
static struct { char owner[65], name[96]; uint32_t v; } kept[128];
static int nkept;
static uint32_t badge_flag;
static int flag_reads, value_writes;
int mod_state_value(const char *owner, const char *name, uint32_t *v) {
    for (int i = 0; i < nkept; i++)
        if (!strcmp(kept[i].owner, owner) && !strcmp(kept[i].name, name)) return *v = kept[i].v, 1;
    return 0;
}
int mod_state_forget(const char *owner) {
    int n = 0, k = 0;
    for (int i = 0; i < nkept; i++)
        if (!strcmp(kept[i].owner, owner)) n++;
        else kept[k++] = kept[i];
    nkept = k;
    return n;
}
void mod_state_set_value(const char *owner, const char *name, uint32_t v) {
    value_writes++;
    for (int i = 0; i < nkept; i++)
        if (!strcmp(kept[i].owner, owner) && !strcmp(kept[i].name, name)) { kept[i].v = v; return; }
    if (nkept < 128) snprintf(kept[nkept].owner, 65, "%s", owner), snprintf(kept[nkept].name, 96, "%s", name), kept[nkept++].v = v;
}
uint32_t mod_state_flag_type(const char *owner, const char *name) { return !strcmp(owner, "reef") && !strcmp(name, "badge"); }
int mod_state_set_flag(const char *owner, const char *name, uint32_t v) {
    if (!mod_state_flag_type(owner, name)) return 0;
    badge_flag = v;
    return 1;
}
int mod_state_flag_value(const char *owner, const char *name, uint32_t *v) {
    flag_reads++;
    if (!mod_state_flag_type(owner, name)) return 0;
    *v = badge_flag;
    return 1;
}

// ---- helpers
static int load(const char *owner, const char *json, char *err) {
    return load_logic(owner, NULL, json, strlen(json), err, 300, NULL) != 0;
}
static void fire(uint32_t kind, uint32_t a0, uint32_t a1, uint32_t a2) {
    const uint32_t a[3] = {a0, a1, a2};
    mod_event_fire(kind, a, 3);
}
static uint32_t val(const char *owner, const char *name) { return mod_rules_value(owner, name, NULL); }
static Cpu cpu;

// ---- 1. what a bad "logic" is told
static void errors(void) {
    static const struct { const char *json, *says; } bad[] = {
        {"{\"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add chain 1\"]}]}", "\"chain\" is no value of this mod (values: none)"},
        {"{\"values\": {\"chain\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"if\": [\"chain >> 0\"], \"do\": [\"add chain 1\"]}]}",
         "rule 1, if 1 \"chain >> 0\""},
        {"{\"values\": {\"chain\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"if\": [\"chain = 0\"], \"do\": [\"add chain 1\"]}]}",
         "can't read it"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"save.loaded\", \"do\": [\"set z event.zone\"]}]}", "save.loaded has no field \"zone\""},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": [\"zone.moved\", \"enemy.defeated\"], \"do\": [\"set z event.zone\"]}]}",
         "enemy.defeated has no field \"zone\""},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"do\": [\"set z 1\"]}]}", "rule 1: no \"on\""},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.died\", \"do\": [\"set z 1\"]}]}", "\"enemy.died\" is no event"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"if\": [\"z\"]}]}", "rule 1 does nothing"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"jump z 1\"]}]}", "\"jump\" is no action"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"toast hello\"]}]}", "\"hello\" is no text"},
        {"{\"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"tutorial now\"]}]}", "\"tutorial\" is no action"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"if\": [\"chance 101\"], \"do\": [\"set z 1\"]}]}",
         "chance takes a number from 0 to 100"},
        {"{\"values\": {\"Z\": {}}}", "a name is a lower case letter"},
        {"{\"values\": {\"event.zone\": {}}}", "value \"event.zone\": a name"},

        {"{\"values\": {\"z\": {}, \"z\": {}}}", "value \"z\" twice"},
        {"{\"values\": {\"z\": {\"keep\": \"forever\"}}}", "\"keep\" is \"save\""},
        {"{\"values\": {\"z\": {\"max\": -1}}}", "\"max\" is a whole number"},
        {"{\"texts\": {\"t\": {\"en\": \"\"}}}", "1 to 95 bytes"},
        {"{\"texts\": {\"t\": {\"en\": \"a\\nb\"}}}", "only \\\" and \\\\ are escapes"},
        {"{\"texts\": {\"t\": {\"en\": \"a\xC3\"}}}", "not UTF-8"},
        {"{\"texts\": {\"t\": {\"en\": \"a\x01\"}}}", "text \"t\", en: a string"},   // a raw control character breaks the JSON
        {"{\"texts\": {\"t\": {}}}", "text \"t\" has no language"},
        {"{\"texts\": {\"t\": {\"en\": \"a\"}, \"t\": {\"en\": \"b\"}}}", "text \"t\" twice"},
        {"{\"texts\": {\"t\": {\"en\": \"a\", \"en\": \"b\"}}}", "text \"t\": en twice"},
        {"{\"texts\": {\"t\": {\"\": \"a\"}}}", "a language code is 1 to 11 bytes"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"if\": [\"setting:hard\"], \"do\": [\"set z 1\"]}]}",
         "\"setting:hard\" is no value of this mod"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set z 1\"] \"else\": []}]}",
         "rule 1 is not readable as JSON"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"give 27 1 1\"]}]}", "the item type 27 is out of range"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"give 0x40 1 1\"]}]}", "the item type 64"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"give 3 8192 1\"]}]}", "the item id 8192"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"give 3 1 0\"]}]}", "the item count 0"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"give 3 1 100\"]}]}", "the item count 100"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"if\": [\"z == 0XFF\"], \"do\": [\"set z 1\"]}]}",
         "can't read it at \"XFF\""},   // hex is lower case
        {"{\"script\": \"main.lua\"}", "\"script\" is not a part of \"logic\" (values, tables, texts, feats, answers, rules)"},
        {"{\"tables\": []}", "\"tables\" is an object of names"},
        {"{\"tables\": {\"T\": [[0, 1]]}}", "table \"T\": not a name"},
        {"{\"tables\": {\"t\": [[0, 1]], \"t\": [[0, 1]]}}", "table \"t\" twice"},
        {"{\"tables\": {\"t\": []}}", "table \"t\", row 1: [from, answer], two whole numbers"},
        {"{\"tables\": {\"t\": [[0]]}}", "table \"t\", row 1"},
        {"{\"tables\": {\"t\": [[0, -1]]}}", "table \"t\", row 1"},
        {"{\"tables\": {\"t\": [[1, 5]]}}", "row 1: the first row starts at 0"},
        {"{\"tables\": {\"t\": [[0, 5], [4, 6], [4, 7]]}}", "row 3: the first row starts at 0 and each row's"},
        {"{\"tables\": {\"t\": [[0, 5] [4, 6]]}}", "table \"t\" not closed"},
        {"{\"answers\": []}", "\"answers\" is an object of names"},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"weather\": {\"from\": \"n\"}}}", "answer \"weather\": the game asks no such question"},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"n\"}, \"chest-bonus\": {\"from\": \"n\"}}}",
         "answer \"chest-bonus\" twice"},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": 5}}", "answer \"chest-bonus\" is an object"},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {}}}", "answer \"chest-bonus\" has no \"from\""},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": 5}}}", "\"from\" names a value"},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"m\"}}}", "\"m\" is no value of this mod"},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"n\", \"through\": \"t\"}}}", "\"t\" is no table of this mod"},
        {"{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"n\", \"max\": 3}}}", "\"max\" is not a part of an answer"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set z 1\"], \"then\": []}]}",
         "\"then\" is not a part of a rule"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set z 1\",]}]}", "rule 1 is not readable as JSON"},
        {"{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"give 3 1201\"]}]}",
         "\"give <item type> <item id> <count>\""},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        char err[300];
        WANT(!load("bad", bad[i].json, err) && strstr(err, bad[i].says), "bad %u: told \"%s\", want \"%s\"", i, err, bad[i].says);
    }
    char err[300], owner[80];
    {   // a quote cut short ends with a whole character
        char act[90], json[300], want[100];
        memset(act, 'x', sizeof act), memcpy(act, "jump ", 5), memcpy(act + 79, "\xc3\xa9y", 4);
        snprintf(json, sizeof json, "{\"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"%s\"]}]}", act);
        snprintf(want, sizeof want, "%.79s\"", act);
        WANT(!load("cut", json, err) && strstr(err, want), "a character cut in half: %s", err);
    }
    memset(owner, 'a', 64), owner[64] = 0;
    WANT(!load(owner, "{}", err) && !strcmp(err, "no owner"), "an owner past 63 bytes: %s", err);
    owner[63] = 0;
    WANT(load(owner, "{}", err), "an owner of 63 bytes, the longest mod id: %s", err);
    drop_logic(owner);
    WANT(load("empty", "{\"rules\": []}", err) && nlogics == 1, "\"rules\": [] loads: %s", err);
    drop_logic("empty");
    WANT(!mod_rules_value("bad", "z", NULL) && nlogics == 0, "a bad logic left something behind");
    // a flag must be one the mod.json declares, '/' and all
    static ModManifest man;
    man.decls = two_flags, man.n = 2;
    const char *flags = "{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"if\": [\"flag:found/shore\"],"
                        " \"do\": [\"flag badge 1\"]}]}";
    WANT(load_logic("declared", &man, flags, strlen(flags), err, sizeof err, NULL) == 1, "declared flags: %s", err);
    drop_logic("declared");
    const char *undeclared = "{\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"flag hunter 1\"]}]}";
    WANT(!load_logic("undeclared", &man, undeclared, strlen(undeclared), err, sizeof err, NULL) &&
         strstr(err, "\"hunter\" is no flag in this mod.json's \"flags\""), "an undeclared flag: %s", err);
    // the same logic text with fewer flags declared is checked again, not kept
    WANT(load_logic("declared", &man, flags, strlen(flags), err, sizeof err, NULL) == 1, "%s", err);
    man.n = 1;   // "found/shore" no longer declared
    WANT(!load_logic("declared", &man, flags, strlen(flags), err, sizeof err, NULL) && strstr(err, "\"found/shore\" is no flag"),
         "a flag no longer declared, the logic unchanged: %s", err);
    man.n = 2;

}

// ---- 1b. every limit: the most loads, one more is refused with the limit named
static void build(char *out, size_t cap, int values, int texts, int langs, int text_bytes, int flags, int flag_bytes,
                  int rules, int conds, int acts) {
    char *p = out, *e = out + cap;
    p += snprintf(p, e - p, "{\"values\": {");
    for (int v = 0; v < values; v++) p += snprintf(p, e - p, "%s\"v%d\": {}", v ? ", " : "", v);
    p += snprintf(p, e - p, "}, \"texts\": {");
    for (int t = 0; t < texts; t++) {
        p += snprintf(p, e - p, "%s\"t%d\": {", t ? ", " : "", t);
        for (int l = 0; l < langs; l++) p += snprintf(p, e - p, "%s\"l%d\": \"%0*d\"", l ? ", " : "", l, text_bytes, 0);
        p += snprintf(p, e - p, "}");
    }
    p += snprintf(p, e - p, "}, \"rules\": [");
    for (int r = 0; r < rules; r++) {
        p += snprintf(p, e - p, "%s{\"on\": \"enemy.defeated\", \"if\": [", r ? ", " : "");
        for (int c = 0; c < conds; c++) p += snprintf(p, e - p, "%s\"v0 < 5\"", c ? ", " : "");
        p += snprintf(p, e - p, "], \"do\": [");
        for (int a = 0; a < acts; a++) p += snprintf(p, e - p, "%s\"add v0 1\"", a ? ", " : "");
        for (int f = 0; f < flags; f++)
            p += snprintf(p, e - p, ", \"flag f%0*d 1\"", flag_bytes - 1, f);
        p += snprintf(p, e - p, "]}");
    }
    snprintf(p, e - p, "]}");
}
static void limits(void) {
    static char json[200000];
    char err[300];
    static const struct { int v, t, l, tb, f, fb, r, c, a; const char *says; } cases[] = {
        {32, 16, 10, 95, 0, 0, 64, 8, 8, NULL},
        {33, 0, 0, 0, 0, 0, 1, 1, 1, "more than 32 values"},
        {1, 17, 1, 1, 0, 0, 1, 1, 1, "more than 16 texts"},
        {1, 1, 11, 1, 0, 0, 1, 1, 1, "more than 10 languages"},
        {1, 1, 1, 96, 0, 0, 1, 1, 1, "1 to 95 bytes"},
        {1, 0, 0, 0, 0, 0, 65, 1, 1, "more than 64 rules"},
        {1, 0, 0, 0, 0, 0, 1, 9, 1, "more than 8 in \"if\""},
        {1, 0, 0, 0, 0, 0, 1, 1, 9, "more than 8 in \"do\""},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        build(json, sizeof json, cases[i].v, cases[i].t, cases[i].l, cases[i].tb, cases[i].f, cases[i].fb, cases[i].r,
              cases[i].c, cases[i].a);
        const int ok = load("limit", json, err);
        if (!cases[i].says) WANT(ok, "limits %u: the most loads: %s", i, err);
        else WANT(!ok && strstr(err, cases[i].says), "limits %u: told \"%s\", want \"%s\"", i, err, cases[i].says);
    }
    // flags: 16 of up to 95 bytes, without a manifest to check them against
    build(json, sizeof json, 1, 0, 0, 0, 7, 95, 1, 0, 1);   // 7 flags and an add: 8 actions
    WANT(load("limit", json, err), "flags of 95 bytes: %s", err);
    build(json, sizeof json, 1, 0, 0, 0, 1, 96, 1, 0, 1);
    WANT(!load("limit", json, err) && strstr(err, "a flag name is at most 95 bytes"), "a flag of 96 bytes: %s", err);
    char *p = json;
    p += sprintf(p, "{\"values\": {\"z\": {}}, \"rules\": [");
    for (int r = 0; r < 3; r++) {   // 17 flags over three rules
        p += sprintf(p, "%s{\"on\": \"enemy.defeated\", \"do\": [", r ? ", " : "");
        for (int f = 0; f < 6; f++) p += sprintf(p, "%s\"flag f%d 1\"", f ? ", " : "", r * 6 + f);
        p += sprintf(p, "]}");
    }
    sprintf(p, "]}");
    WANT(!load("limit", json, err) && strstr(err, "rule 3, do 5 \"flag f16 1\": more than 16 flags"), "17 flags: %s", err);
    // a text that fits only without its {n}: each {n} counts as 10 bytes
    char text[200];
    snprintf(text, sizeof text, "{\"texts\": {\"t\": {\"en\": \"%0*d{n}\"}}}", 85, 0);   // 88 bytes, 95 with the number
    WANT(load("limit", text, err), "a text of 95 with its number: %s", err);
    snprintf(text, sizeof text, "{\"texts\": {\"t\": {\"en\": \"%0*d{n}\"}}}", 86, 0);
    WANT(!load("limit", text, err) && strstr(err, "each {n} counted as 10"), "a text of 96 with its number: %s", err);
    // a long list of values in an error ends with how many more
    p = json + sprintf(json, "{\"values\": {");
    for (int v = 0; v < 32; v++) p += sprintf(p, "%s\"a-long-value-name-%02d\": {}", v ? ", " : "", v);
    sprintf(p, "}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add nope 1\"]}]}");
    WANT(!load("limit", json, err) && strstr(err, " more)"), "the values listed, then how many more: %s", err);
    // 8 tables of 32 rows, and one more of each
    for (int t = 8; t <= 9; t++) for (int r = 32; r <= 33; r++) {
        p = json + sprintf(json, "{\"tables\": {");
        for (int i = 0; i < t; i++) {
            p += sprintf(p, "%s\"t%d\": [", i ? ", " : "", i);
            for (int k = 0; k < r; k++) p += sprintf(p, "%s[%d, %d]", k ? ", " : "", k, k);
            p += sprintf(p, "]");
        }
        sprintf(p, "}}");
        const int ok = load("limit", json, err);
        WANT(ok == (t == 8 && r == 32) && (ok || strstr(err, r == 33 ? "more than 32 rows" : "more than 8 tables")), "%d tables of %d: %s", t, r, err);
    }
    drop_logic("limit");
}

// ---- 2. the vocabulary
static void vocabulary(void) {
    char err[300];
    const char *reef =
        "{\"values\": {\"kills\": {\"keep\": \"save\", \"max\": 12}, \"last\": {}, \"paid\": {\"keep\": \"save\"}, \"luck\": {}},"
        " \"texts\": {\"badge\": {\"en\": \"Badge: {n} kills\", \"fr\": \"Insigne : {n}\", \"ja\": \"x{n}\"}},"
        " \"rules\": ["
        "  {\"on\": \"enemy.defeated\", \"if\": [\"event.family == 600\"], \"do\": [\"add kills 1\"], \"else\": [\"set last event.row\"]},"
        "  {\"on\": \"enemy.defeated\", \"if\": [\"kills >= 3\", \"paid == 0\"],"
        "   \"do\": [\"set paid 1\", \"flag badge 1\", \"give 3 1201 1\", \"toast badge kills\"]},"
        "  {\"on\": \"enemy.defeated\", \"if\": [\"chance 30\"], \"do\": [\"add luck 1\"]},"
        "  {\"on\": \"zone.moved\", \"if\": [\"not flag:badge\"], \"do\": [\"sub kills 100\", \"tutorial\"]}"
        " ]}";
    WANT(load("reef", reef, err), "reef did not load: %s", err);
    loads++, mod_events_update();   // a load: values start
    WANT(val("reef", "kills") == 0 && val("reef", "paid") == 0, "values at a load");
    ModActionStats st0, st;
    mod_actions_stats(&st0);
    fire(MOD_EV_ENEMY_DEFEATED, 77, 0, 0x1004d);
    WANT(val("reef", "last") == 77 && val("reef", "kills") == 0, "else ran");
    for (int i = 0; i < 2; i++) fire(MOD_EV_ENEMY_DEFEATED, 9, 600, 600);
    WANT(val("reef", "kills") == 2 && val("reef", "paid") == 0, "two kills, nothing paid");
    fire(MOD_EV_ENEMY_DEFEATED, 9, 600, 600);
    fire(MOD_EV_ENEMY_DEFEATED, 9, 600, 600);   // the same frame: paid once, because values change at once
    mod_actions_stats(&st);
    WANT(val("reef", "paid") == 1 && st.queued - st0.queued == 3, "paid once: flag, item, toast queued (%u)", st.queued - st0.queued);
    WANT(queue[(qtail - 1) % MOD_ACT_QUEUE].kind == MOD_ACT_TOAST && !strcmp(queue[(qtail - 1) % MOD_ACT_QUEUE].text, "Badge: 3 kills"),
         "the toast's text with its number: %s", queue[(qtail - 1) % MOD_ACT_QUEUE].text);
    WANT(queue[(qtail - 2) % MOD_ACT_QUEUE].kind == MOD_ACT_ITEM && queue[(qtail - 2) % MOD_ACT_QUEUE].b == 1201, "the item");
    WANT(queue[(qtail - 3) % MOD_ACT_QUEUE].kind == MOD_ACT_FLAG && !strcmp(queue[(qtail - 3) % MOD_ACT_QUEUE].text, "badge"), "the flag");
    for (int i = 0; i < 20; i++) fire(MOD_EV_ENEMY_DEFEATED, 9, 600, 600);
    WANT(val("reef", "kills") == 12, "max holds: %u", val("reef", "kills"));
    uint32_t k = 0;
    WANT(mod_state_value("reef", "logic/kills", &k) && k == 12, "kept in the mod state");
    // flag: reads the mod state; the queued flag has not been set yet (the safe point does it)
    fire(MOD_EV_ZONE_MOVED, 1601, 1501, 0);
    WANT(val("reef", "kills") == 0, "not flag:badge while the flag is still asked for");
    WANT(tutorials_asked == 1, "the tutorial asked for %d times", tutorials_asked);
    badge_flag = 1;
    mod_state_set_value("reef", "logic/kills", 5);
    loads++, mod_events_update();   // kept values back from the save, unkept ones gone
    WANT(val("reef", "kills") == 5 && val("reef", "last") == 0 && val("reef", "paid") == 1, "after a load");
    fire(MOD_EV_ZONE_MOVED, 1601, 1501, 0);
    WANT(val("reef", "kills") == 5, "flag:badge read");
    // languages: the same code, the code's language alone, English
    char t[96];
    lang = "fr-CA", toast_text(&logics[0]->texts[0], 1, 7, t, sizeof t);
    WANT(!strcmp(t, "Insigne : 7"), "fr-CA: %s", t);
    lang = "de", toast_text(&logics[0]->texts[0], 1, 7, t, sizeof t);
    WANT(!strcmp(t, "Badge: 7 kills"), "de falls back to English: %s", t);
    lang = "ja", toast_text(&logics[0]->texts[0], 0, 7, t, sizeof t);
    WANT(!strcmp(t, "x{n}"), "no number given: {n} stays: %s", t);
    lang = "en-US";
    // chance: about the share asked for, the same on every replay of the same events with the same seed
    uint32_t seed = 0;
    mod_state_value("reef", "logic/_seed", &seed);
    WANT(seed != 0, "a seed made and kept");
    // A new save's seed depends on the address of the logic. Use a fixed save for the
    // sample below so a different address cannot put a valid run outside the expected range.
    mod_state_set_value("reef", "logic/_seed", 1);
    loads++, mod_events_update();
    WANT(logics[0]->seed == 1, "reloaded the saved seed");
    for (int i = 0; i < 1000; i++) fire(MOD_EV_ENEMY_DEFEATED, 77, 0, 0x1004d);
    const uint32_t luck1 = val("reef", "luck");
    loads++, mod_events_update();
    for (int i = 0; i < 1000; i++) fire(MOD_EV_ENEMY_DEFEATED, 77, 0, 0x1004d);
    WANT(luck1 == val("reef", "luck"), "the same rolls after a reload: %u / %u", luck1, val("reef", "luck"));
    WANT(luck1 > 250 && luck1 < 350, "chance 30 in 1000: %u", luck1);
    // another mod's events change nothing: the same defeats among zone moves that only "other" runs on roll the same
    WANT(load("other", "{\"values\": {\"n\": {}}, \"rules\": [{\"on\": \"party.wiped\", \"do\": [\"add n 1\"]}]}", err), "%s", err);
    loads++, mod_events_update();
    for (int i = 0; i < 1000; i++) fire(MOD_EV_ENEMY_DEFEATED, 77, 0, 0x1004d), fire(MOD_EV_PARTY_WIPED, 0, 0, 0);
    WANT(luck1 == val("reef", "luck"), "the same rolls with another mod's events between: %u / %u", luck1, val("reef", "luck"));
    drop_logic("other");
    drop_logic("reef");
    WANT(nlogics == 0 && !mod_rules_value("reef", "kills", NULL), "dropped");
    // the example the guide for mod authors shows (docs/mod-logic.md) loads as it is
    const char *guide =
        "{\"values\":  {\"tyrant-kills\": {\"keep\": \"save\"}, \"paid\": {\"keep\": \"save\"}, \"streak\": {\"max\": 99}, \"last-kind\": {}},"
        " \"texts\":   {\"badge\": {\"en\": \"Hunter badge: {n} tyrants\", \"fr\": \"Insigne de chasseur : {n} tyrans\"}},"
        " \"rules\": ["
        "  {\"on\": \"enemy.defeated\", \"if\": [\"event.family == 600\"], \"do\": [\"add tyrant-kills 1\"]},"
        "  {\"on\": \"enemy.defeated\", \"if\": [\"tyrant-kills >= 10\", \"paid == 0\"],"
        "   \"do\": [\"set paid 1\", \"flag hunter-badge 1\", \"give 3 1201 1\", \"toast badge tyrant-kills\"]},"
        "  {\"on\": \"enemy.defeated\", \"if\": [\"streak > 0\", \"last-kind == event.kind\"], \"do\": [\"add streak 1\"],"
        "   \"else\": [\"set last-kind event.kind\", \"set streak 1\"]},"
        "  {\"on\": [\"party.wiped\", \"fast.traveled\", \"zone.moved\", \"city.entered\"], \"do\": [\"set streak 0\"]}"
        " ]}";
    WANT(load("guide", guide, err), "the guide's example: %s", err);
    drop_logic("guide");
    uint32_t s = 0;
    WANT(!mod_state_value("guide", "logic/_seed", &s), "no chance, no seed in the mod state");
}

// ---- 2b. when a logic counts: not while a load is under way, nor before the mod state has read its mod (a mod turned
// on while a save is up); then from the save's kept values
static void starting(void) {
    char err[300];
    mod_state_set_value("late", "logic/n", 40);
    owner_off = "late";
    WANT(load("late", "{\"values\": {\"n\": {\"keep\": \"save\"}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add n 1\"]}]}", err),
         "%s", err);
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    uint32_t kept = 0;
    mod_state_value("late", "logic/n", &kept);
    WANT(val("late", "n") == 0 && kept == 40, "not read yet: nothing counted, the save's value untouched (%u, %u)", val("late", "n"), kept);
    owner_off = NULL;
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(val("late", "n") == 41, "read: starts from the save's value (%u)", val("late", "n"));
    current = 0;
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(val("late", "n") == 41, "a load under way: nothing counted (%u)", val("late", "n"));
    restamped = 1;
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    restamped = 0, current = 1;
    WANT(val("late", "n") == 42, "the game moved its own save time (a fast travel): counted (%u)", val("late", "n"));
    // turned on right after a fast travel: started from the save's value at once
    mod_state_set_value("soon", "logic/n", 3);
    current = 0, restamped = 1;
    WANT(load("soon", "{\"values\": {\"n\": {\"keep\": \"save\"}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add n 1\"]}]}", err),
         "%s", err);
    WANT(val("soon", "n") == 3, "loaded while the save time has moved: the save's value (%u)", val("soon", "n"));
    restamped = 0, current = 1;
    drop_logic("soon");
    // another save in place before its save.loaded fires (a defeat on the game thread a frame earlier): its own values
    mod_state_set_value("late", "logic/n", 5);
    loads++;
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    kept = 0;
    mod_state_value("late", "logic/n", &kept);
    WANT(val("late", "n") == 6 && kept == 6, "another save before its save.loaded: from its values (%u, %u)", val("late", "n"), kept);
    mod_events_update();
    WANT(val("late", "n") == 6, "its save.loaded after: the same (%u)", val("late", "n"));
    drop_logic("late");
}

// ---- 2c. a full action queue: the first refused action stops that mod's queued actions for the rest of the event
static void full_queue(void) {
    char err[300];
    WANT(load("reef", "{\"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"flag badge 1\", \"flag badge 1\", \"flag badge 1\","
                      " \"flag badge 1\", \"flag badge 1\", \"flag badge 1\", \"flag badge 1\", \"flag badge 1\"]}]}", err), "%s", err);
    ModActionStats a, b;
    for (int i = 0; i < MOD_ACT_QUEUE / 8 + 1; i++) fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);   // full by now
    mod_actions_stats(&a);
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    mod_actions_stats(&b);
    WANT(b.refused - a.refused == 1 && b.queued == a.queued, "one refusal an event, not 8: %u", b.refused - a.refused);
    drop_logic("reef");
}

// ---- 2d. answers: what the game asks mods, read as the hook reads it
enum { BONUS = MOD_Q_CHEST_BONUS };
#define ANSWERS_N "{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"n\"}}, \"rules\": ["
static const char ADD1[] = ANSWERS_N "{\"on\": \"enemy.defeated\", \"do\": [\"add n 1\"]}]}";
static void mods_on(int n, const char *const *folders, const char *const *jsons) {   // the enabled mods, then a present
    for (int i = 0; i < n; i++) folder_json[i].folder = folders[i], folder_json[i].json = jsons[i];
    nfolders = n, generation++;
    mod_rules_update();
}
static void answers(void) {
    char err[300];
    WANT(mod_answer(BONUS) == 0 && mod_answer(-1) == 0 && mod_answer(MOD_QUESTIONS) == 0, "no mod: 0");
    mod_rules_capabilities(1);
    WANT(!strcmp(caps, "answer-chest-bonus 1, ask-chest-bonus 1"), "its capabilities: %s", caps);
    WANT(mod_question("chest-bonus") == BONUS && mod_question("chest") < 0 && mod_question("") < 0 && mod_question(NULL) < 0, "names");
    // through a table: every edge of its rows
    WANT(load("steps", "{\"values\": {\"n\": {}}, \"tables\": {\"t\": [[0, 1], [3, 5], [6, 0], [10, 20]]},"
                       " \"answers\": {\"chest-bonus\": {\"from\": \"n\", \"through\": \"t\"}},"
                       " \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set n event.row\"]}]}", err), "%s", err);
    static const uint32_t edge[][2] = {{0, 1}, {2, 1}, {3, 5}, {5, 5}, {6, 0}, {9, 0}, {10, 20}, {4294967295u, 20}};
    for (unsigned i = 0; i < sizeof edge / sizeof *edge; i++) {
        fire(MOD_EV_ENEMY_DEFEATED, edge[i][0], 0, 0);
        WANT(mod_answer(BONUS) == edge[i][1], "value %u: %u, want %u", edge[i][0], mod_answer(BONUS), edge[i][1]);
    }
    // several mods and a script add up, and the question's limit holds, past 32 bits too
    WANT(load("more", ANSWERS_N "{\"on\": \"party.wiped\", \"do\": [\"set n 7\"]}, {\"on\": \"fast.traveled\", \"do\": [\"set n 4294967295\"]}]}", err), "%s", err);
    WANT(mod_answer(BONUS) == 20, "a second mod at 0");
    fire(MOD_EV_ENEMY_DEFEATED, 3, 0, 0), fire(MOD_EV_PARTY_WIPED, 0, 0, 0);
    WANT(mod_answer(BONUS) == 12, "5 + 7: %u", mod_answer(BONUS));
    WANT(mod_rules_script_answer("lua", "chest-bonus", 4) == 1 && mod_answer(BONUS) == 16, "and a script's 4: %u", mod_answer(BONUS));
    WANT(mod_rules_script_answer("lua", "chest-bonus", 6) == 1 && mod_answer(BONUS) == 18, "its next answer replaces it: %u", mod_answer(BONUS));
    WANT(mod_rules_script_answer("lua", "weather", 6) == -1 && mod_answer(BONUS) == 18, "no such question");
    fire(MOD_EV_FAST_TRAVELED, 0, 0, 0);
    WANT(mod_answer(BONUS) == 30, "capped at 30, the sum past 32 bits: %u", mod_answer(BONUS));
    drop_logic("more");
    WANT(mod_answer(BONUS) == 11, "a mod gone has no part: %u", mod_answer(BONUS));
    mod_rules_script_drop("nobody"), mod_rules_script_drop("lua");
    WANT(mod_answer(BONUS) == 5, "nor a script that stopped: %u", mod_answer(BONUS));
    drop_logic("steps");
    WANT(mod_answer(BONUS) == 0 && !atomic_load(&answering), "all gone: 0, and nothing left to do each present");
    // the scripts' room
    char id[16];
    for (int i = 0; i <= MOD_RULES_SCRIPT_ANSWERS; i++) {
        snprintf(id, sizeof id, "s%d", i);
        WANT(mod_rules_script_answer(id, "chest-bonus", 0) == (i < MOD_RULES_SCRIPT_ANSWERS), "script %d", i);
    }
    for (int i = 0; i <= MOD_RULES_SCRIPT_ANSWERS; i++) snprintf(id, sizeof id, "s%d", i), mod_rules_script_drop(id);
    WANT(!nscripted, "%d scripts left", nscripted);
}

// A load: the last save's answer goes, and a kept value answers as soon as it is in place, with no event the mod hears.
static void answers_and_loads(void) {
    static const char KEPT[] = "{\"id\": \"kept\", \"logic\": {\"values\": {\"n\": {\"keep\": \"save\"}}, \"answers\": {\"chest-bonus\": {\"from\": \"n\"}},"
                               " \"rules\": [{\"on\": \"party.wiped\", \"do\": [\"set n 9\"]}]}}";
    mod_state_set_value("kept", "logic/n", 4);
    mods_on(1, (const char *const[]){"kept"}, (const char *const[]){KEPT});
    WANT(mod_answer(BONUS) == 4, "turned on in play: its kept value answers at once: %u", mod_answer(BONUS));
    fire(MOD_EV_PARTY_WIPED, 0, 0, 0);
    WANT(mod_answer(BONUS) == 9, "%u", mod_answer(BONUS));
    current = 0, loads++;   // another save, its state not in place yet
    mod_rules_update();
    WANT(mod_answer(BONUS) == 0, "a load under way: not the last save's answer: %u", mod_answer(BONUS));
    mod_state_set_value("kept", "logic/n", 6);
    current = 1;
    mod_rules_update();
    WANT(mod_answer(BONUS) == 6, "the save in place, no event yet: %u", mod_answer(BONUS));
    // the save's data forgotten: the rules start over, and the next event doesn't bring the old value back
    WANT(mod_rules_forget("nobody") == 0 && mod_answer(BONUS) == 6, "another owner's");
    const uint32_t before = mod_rules_version();
    WANT(mod_rules_forget("kept") == 1 && mod_answer(BONUS) == 0, "forgotten: %u", mod_answer(BONUS));
    WANT(mod_rules_version() != before, "a mod's drawing isn't told that the values are gone");
    uint32_t left;
    WANT(!mod_state_value("kept", "logic/n", &left), "nothing written back");
    mod_state_set_value("kept", "logic/n", 6);
    // the mod state reads a mod turned on in play a moment later
    owner_off = "kept", loads++;
    mod_rules_update();
    WANT(mod_answer(BONUS) == 0, "its values not read yet: %u", mod_answer(BONUS));
    owner_off = NULL;
    mod_rules_update();
    WANT(mod_answer(BONUS) == 6, "read: %u", mod_answer(BONUS));
    mods_on(0, NULL, NULL);
    WANT(mod_answer(BONUS) == 0, "switched off: %u", mod_answer(BONUS));
}

// A mod switched off, updated or broken in the Mods tab, its rules and its script.
static void answers_and_the_mods_tab(void) {
    static const char SEVEN[] = "{\"logic\": {\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"n\"}},"
                                " \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set n 7\"]}]}}";
    static const char EIGHT[] = "{\"logic\": {\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"n\"}},"
                                " \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set n 8\"]}]}}";
    static const char BROKEN[] = "{\"logic\": {\"answers\": {\"chest-bonus\": {}}}}";
    const char *const both[] = {"seven", "data"}, *const jsons[] = {SEVEN, "{}"};
    // the script answers before the first look at the mods, as one does in its init before the game starts
    WANT(mod_rules_script_answer("data", "chest-bonus", 2) == 1 && mod_rules_script_answer("lua-only", "chest-bonus", 1) == 1, "set");
    mods_on(2, both, jsons);
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(mod_answer(BONUS) == 10, "7 + 2 + 1: %u", mod_answer(BONUS));
    const uint32_t looks = mod_rules_mods_generation();
    WANT(!mod_rules_mod_off("data") && !mod_rules_mod_off("lua-only"), "both on");
    mods_on(1, both, jsons);
    WANT(mod_rules_mods_generation() != looks && mod_rules_mod_off("data") && !mod_rules_mod_off("lua-only") && !mod_rules_mod_off("seven"),
         "only the one switched off is off");
    WANT(mod_answer(BONUS) == 8, "a script whose mod is off has no part: %u", mod_answer(BONUS));
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0), loads++, mod_rules_update(), fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(mod_answer(BONUS) == 8, "nor after an event or a load: %u", mod_answer(BONUS));
    mods_on(2, both, jsons);
    WANT(mod_answer(BONUS) == 10, "on again: %u", mod_answer(BONUS));
    mods_on(2, both, (const char *const[]){EIGHT, "{}"});
    WANT(mod_answer(BONUS) == 3, "updated: its new rules start over: %u", mod_answer(BONUS));
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(mod_answer(BONUS) == 11, "8 + 2 + 1: %u", mod_answer(BONUS));
    mods_on(2, both, (const char *const[]){BROKEN, "{}"});
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(mod_answer(BONUS) == 3, "broken: no part: %u", mod_answer(BONUS));
    mods_on(0, NULL, NULL);
    WANT(mod_answer(BONUS) == 1, "the Lua-only script answers on: %u", mod_answer(BONUS));
    // off when its script answers for the first time, and when it answers anew: refused, no part
    WANT(!mod_rules_script_answer("seven", "chest-bonus", 5) && !mod_rules_script_answer("data", "chest-bonus", 5) && mod_answer(BONUS) == 1,
         "an answer given while off: %u", mod_answer(BONUS));
    mods_on(2, both, (const char *const[]){"{}", "{}"});
    WANT(mod_answer(BONUS) == 3 && mod_rules_script_answer("seven", "chest-bonus", 5) == 1 && mod_answer(BONUS) == 8, "on again: %u", mod_answer(BONUS));
    // more mods than are remembered, one after the other: one that is off is forgotten, never one that is on
    char id[16], first[64];
    snprintf(first, sizeof first, "%s", data_mods[0].id);
    for (int i = 0; i < 5 * ROMFS_MODS_MAX; i++) {
        snprintf(id, sizeof id, "m%d", i);
        mods_on(4, (const char *const[]){first, "seven", "data", id}, (const char *const[]){"{}", "{}", "{}", "{}"});
        WANT(data_mod(first) == 1 && data_mod("seven") == 1 && data_mod("data") == 1 && data_mod(id) == 1, "mod %d", i);
    }
    mods_on(0, NULL, NULL);
    WANT(mod_answer(BONUS) == 1 && !data_mod("seven") && !data_mod(id), "all off: %u", mod_answer(BONUS));
    mod_rules_script_drop("seven");
    mod_rules_script_drop("data"), mod_rules_script_drop("lua-only");
    WANT(mod_answer(BONUS) == 0, "%u", mod_answer(BONUS));
}

// ---- 2e. answers with a sum, worked out when the game asks ("ask.<input>")
#define ASK(box, bonus) mod_ask(BONUS, (const uint32_t[]){box, bonus})
static const char *sum_mod(char *out, size_t cap, const char *from) {
    snprintf(out, cap, "{\"values\": {\"a\": {}, \"b-c\": {}}, \"tables\": {\"t\": [[0, 1], [10, 2], [50, 9]]},"
             " \"answers\": {\"chest-bonus\": {\"from\": \"%s\"}},"
             " \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set a event.row\", \"set b-c event.family\"]}]}", from);
    return out;
}
static uint32_t cut(int64_t v) { return v < 0 ? 0 : v > UINT32_MAX ? UINT32_MAX : (uint32_t)v; }
static uint32_t whole(uint32_t box, uint32_t bonus) {   // reef's answer before the question's limit
    const Logic *L = logics[logic_of("reef")];
    return answer_of(L, &L->ans[BONUS], (const uint32_t[]){box, bonus});
}
static void sums(void) {
    char err[300], json[900];
    static const char *const from[] = {
        "a", "ask.bonus", "a + ask.box * 2", "(a + ask.box) * 2", "a - b-c - ask.bonus", "a - (b-c - ask.bonus)", "50 - ask.bonus",
        "a / ask.box", "a * 3 / 2 + b-c / 4", "(ask.box == 7) * 20 + (a>=b-c) * 5", "min(a, max(b-c, ask.box))", "a != b-c",
        "min(a + 1, ask.bonus) <= 0x10", "a * a * a * a * a * a", "0 - a * a * a * a * a * a + 5", "ask.box<a", "a > b-c"};
    enum { N = sizeof from / sizeof *from };
    uint64_t rng = 12345;
    for (int f = 0; f < N; f++) {
        WANT(load("reef", sum_mod(json, sizeof json, from[f]), err), "%s: %s", from[f], err);
        for (int i = 0; i < 4000; i++) {
            uint32_t v[4];
            for (int k = 0; k < 4; k++) rng = mix(rng), v[k] = i & 1 ? (uint32_t)(rng % 60) : i & 2 ? (uint32_t)rng : (uint32_t)(rng % 9);
            fire(MOD_EV_ENEMY_DEFEATED, v[0], v[1], 0);
            const int64_t a = v[0], b = v[1], box = v[2], bonus = v[3], m = b > box ? b : box;
            __int128 six = 1;   // past an int64 for a large a: the sum stops there
            for (int k = 0; k < 6; k++) six *= a, six = six > INT64_MAX ? INT64_MAX : six;
            uint32_t want = 0;
            switch (f) {
            case 0: want = cut(a); break;
            case 1: want = cut(bonus); break;
            case 2: want = cut(a + box * 2); break;
            case 3: want = cut((a + box) * 2); break;
            case 4: want = cut(a - b - bonus); break;
            case 5: want = cut(a - (b - bonus)); break;
            case 6: want = cut(50 - bonus); break;
            case 7: want = cut(box ? a / box : 0); break;
            case 8: want = cut(a * 3 / 2 + b / 4); break;
            case 9: want = cut((box == 7) * 20 + (a >= b) * 5); break;
            case 10: want = cut(a < m ? a : m); break;
            case 11: want = a != b; break;
            case 12: want = (a + 1 < bonus ? a + 1 : bonus) <= 16; break;
            case 13: want = cut((int64_t)six); break;
            case 14: want = cut(-(int64_t)six + 5); break;
            case 15: want = box < a; break;
            case 16: want = a > b; break;
            }
            const uint32_t got = whole(v[2], v[3]), asks = ASK(v[2], v[3]);
            if (got != want || asks != (want < 30 ? want : 30)) {
                WANT(0, "%s with %u %u %u %u: %u and %u, not %u", from[f], v[0], v[1], v[2], v[3], got, asks, want);
                break;
            }
        }
    }
    // at the ends of 64 bits, and below 0 on the way
    static const struct { const char *from; uint32_t is; } edge[] = {
        {"0xffffffff * 0xffffffff + ask.bonus + 1 > 0", 1}, {"0xffffffff * 0xffffffff - (0 - ask.bonus) > 0", 1},
        {"0 - 0xffffffff * 0xffffffff - ask.bonus < 0", 1}, {"0 - 0xffffffff * 0xffffffff + (0 - ask.bonus) < 0", 1},
        {"(0 - 0xffffffff) * 0xffffffff < 0", 1}, {"(0 - 0xffffffff) * (0 - 0xffffffff) > 0", 1},
        {"(0 - 0x80000000) * 0x80000000 * 2 / (0 - 1) > 0", 1}, {"(0 - 7) / 2 + 4", 1}, {"7 / (0 - 2) + 4", 1}, {"(0 - 5) / 0 + 3", 3},
        {"0xffffffff + 1", UINT32_MAX}, {"0 - 1", 0}};
    for (int i = 0; i < (int)(sizeof edge / sizeof *edge); i++) {
        WANT(load("reef", sum_mod(json, sizeof json, edge[i].from), err), "%s: %s", edge[i].from, err);
        WANT(whole(0, 5) == edge[i].is, "%s: %u", edge[i].from, whole(0, 5));
    }
    // each of these loads (says NULL) or tells what is wrong
    static const struct { const char *from, *says; } bad[] = {
        {"a -b-c", NULL}, {"nope", "is no value of this mod (values: a, b-c)"}, {"a-1", "a space on both sides of the -"},
        {"a +", "is missing"}, {"(a", "not closed"}, {"a b-c", "can't read it at \"b-c\""},
        {"ask.rank", "gives no \"rank\" with this question (it gives: box, bonus)"}, {"ask.", "is no value"},
        {"min(a)", "takes two"}, {"min", "takes two"}, {"max(a, 1, 2)", "takes two"}, {"a = 1", "can't read it"}, {"", "is missing"}, {"   ", "is missing"},
        {"flag:badge", "is no value"}, {"event.row", "is no value"}, {"-1", "is missing"}, {"A", "is missing"}, {"a\\\\", "can't read it"},
        {"((((((((a))))))))", NULL}, {"(((((((((a)))))))))", "more than 8 brackets"}, {"a % 2", "can't read it"},
        {"1+1+1+1+1+1+1+1+1+1+1+1+1", "more than 24"}, {"1+1+1+1+1+1+1+1+1+1+1+1", NULL}, {"99999999999", "is no number from 0 to 4294967295"}, {"5-3", "a space on both sides of the -"},
        {"ask.bonus-5", "a space on both sides of the -"}, {"a + -1", "write 0 - 1"}, {"min(a, 5", "a \")\" after them"},
        {"min(1,min(1,min(1,min(1,min(1,min(1,min(1,min(1,min(1,1)))))))))", "more than 8 brackets"},
        {"a < 1 < 2", "can't read it"}, {"0xffffffff + 1", NULL}};
    for (int i = 0; i < (int)(sizeof bad / sizeof *bad); i++) {
        const int ok = load("reef", sum_mod(json, sizeof json, bad[i].from), err) != 0;
        WANT(ok == !bad[i].says && (ok || (strstr(err, "answer \"chest-bonus\": ") && strstr(err, bad[i].says))), "\"%s\": %s", bad[i].from, ok ? "loaded" : err);
    }
    // a mod with the most values, the longest names: the hint is still there
    char *p = json + snprintf(json, sizeof json, "{\"values\": {");
    for (int i = 0; i < 12; i++) p += snprintf(p, sizeof json - (size_t)(p - json), "%s\"a-value-with-quite-a-long-name-%d\": {}", i ? ", " : "", i);
    snprintf(p, sizeof json - (size_t)(p - json), "}, \"answers\": {\"chest-bonus\": {\"from\": \"a-value-with-quite-a-long-name-3-1\"}}}");
    WANT(!load("reef", json, err) && strstr(err, "a space on both sides of the -"), "%s", err);
    // "from" twice: the last one alone counts, as before
    WANT(load("reef", "{\"values\": {\"a\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"ask.bonus + 7\", \"from\": \"a + 3\"}}}", err), "%s", err);
    WANT(ASK(0, 5) == 3 && mod_answer(BONUS) == 3, "the last \"from\": %u, ahead %u", ASK(0, 5), mod_answer(BONUS));
    // numbers waiting for brackets in brackets, a value with the name of something else, a sum through a table
    WANT(load("reef", sum_mod(json, sizeof json, "1+(1+(1+(1+(1+(1+(1+(1+1)))))))"), err) && ASK(0, 0) == 9, "9 deep: %s", err);
    WANT(load("reef", "{\"values\": {\"min\": {}, \"ask.box\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"min + ask.box\"}}, \"rules\": ["
                      "{\"on\": \"enemy.defeated\", \"do\": [\"set min 4\", \"set ask.box 5\"]}]}", err), "%s", err);
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(ASK(20, 20) == 9 && mod_answer(BONUS) == 9, "a value named min, one named ask.box: %u", ASK(20, 20));
    WANT(load("reef", "{\"tables\": {\"t\": [[0, 1], [10, 2], [50, 9]]}, \"answers\": {\"chest-bonus\": {\"through\": \"t\", \"from\": \"ask.bonus * 5\"}}}", err), "%s", err);
    WANT(ASK(0, 0) == 1 && ASK(0, 2) == 2 && ASK(0, 9) == 2 && ASK(0, 10) == 9, "through a table, with no value and no rule");
    drop_logic("reef");
}

// Mods that answer ahead and mods that are asked, the limit on the whole, a load, a mod off, the sum the docs show.
static void asked_now(void) {
    char err[300], json[900];
    WANT(ASK(1, 2) == 0 && mod_ask(-1, (const uint32_t[]){1, 2}) == 0 && mod_ask(MOD_QUESTIONS, (const uint32_t[]){1, 2}) == 0, "nobody answers, no question");
    WANT(load("reef", sum_mod(json, sizeof json, "a"), err) && load("shoal", sum_mod(json, sizeof json, "20 - ask.bonus"), err), "%s", err);
    fire(MOD_EV_ENEMY_DEFEATED, 7, 0, 0);
    WANT(mod_answer(BONUS) == 7 && ASK(1, 5) == 22, "ahead %u, asked %u", mod_answer(BONUS), ASK(1, 5));
    WANT(ASK(1, 90) == 7, "20 - 90 is 0, and takes nothing from the other mod: %u", ASK(1, 90));
    fire(MOD_EV_ENEMY_DEFEATED, 25, 0, 0);
    WANT(ASK(1, 0) == 30 && ASK(1, 19) == 26, "the limit is the whole's: %u %u", ASK(1, 0), ASK(1, 19));
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(mod_rules_script_answer("lua", "chest-bonus", 3) == 1 && ASK(1, 15) == 1 + 5 + 3, "with a script's: %u", ASK(1, 15));
    mod_rules_script_drop("lua");
    loads++;   // another save in place, its save.loaded not heard yet: the values are the last one's
    WANT(ASK(1, 15) == 0, "just after a load: %u", ASK(1, 15));
    mod_rules_update();
    WANT(ASK(1, 15) == 5, "after it: %u", ASK(1, 15));
    current = 0;
    WANT(ASK(1, 15) == mod_answer(BONUS), "a load under way");
    restamped = 1;
    WANT(ASK(1, 15) == 5, "the game moved its own save time: the same play");
    restamped = 0, current = 1;
    WANT(load("shoal", sum_mod(json, sizeof json, "a * 2"), err) && !(atomic_load(&answer_now[BONUS]) & ASKS), "an update that no longer asks");
    drop_logic("shoal");
    // docs/mod-logic.md, "Sums": the chain's points, up to 30 together with the game's own bonus
    WANT(load("reef", sum_mod(json, sizeof json, "min(a, max(30 - ask.bonus, 0))"), err), "%s", err);
    fire(MOD_EV_ENEMY_DEFEATED, 12, 0, 0);
    WANT(ASK(1, 0) == 12 && ASK(1, 25) == 5 && ASK(1, 40) == 0, "the docs' sum");
    drop_logic("reef");
    // the Mods tab: a mod that asks switched off, and its script with it
    static const char ASKS[] = "{\"logic\": {\"answers\": {\"chest-bonus\": {\"from\": \"ask.box\"}}}}";
    mods_on(2, (const char *const[]){"other", "asks"}, (const char *const[]){ASKS, ASKS});
    WANT(mod_rules_script_answer("asks", "chest-bonus", 2) == 1 && ASK(6, 0) == 14, "both on: %u", ASK(6, 0));
    mods_on(1, (const char *const[]){"other"}, (const char *const[]){ASKS});
    WANT(ASK(6, 0) == 6, "off, with its script, while another asks: %u", ASK(6, 0));
    mods_on(0, NULL, NULL);
    WANT(ASK(6, 0) == 0 && !atomic_load(&answer_now[BONUS]), "none: %u", ASK(6, 0));
    mod_rules_script_drop("asks");
}

// Off equals never: a second mod on for a stretch of a random run leaves no trace in the answers after it goes.
// Every other run the second mod is one the game has to ask.
static void off_is_never(void) {
    static const char ASKS[] = ANSWERS_N "{\"on\": \"enemy.defeated\", \"do\": [\"add n 1\"]}]}";
    char asks[sizeof ASKS + 40];
    const char *const rest = strstr(ASKS, "\"n\"}}") + 2;
    snprintf(asks, sizeof asks, "%.*s + ask.bonus%s", (int)(rest - ASKS), ASKS, rest);
    static uint32_t never[400], was[400];
    uint64_t seed = 99;
    int differ = 0, seen = 0;
    char err[300];
    for (int t = 0; t < 300; t++) {
        seed = mix(seed);
        const int from = (int)(seed % 200), off = from + (int)(seed >> 40) % 200;
        for (int with = 0; with < 2; with++) {
            uint64_t r = seed;
            loads++, mod_events_update();
            WANT(load("one", ADD1, err), "%s", err);
            for (int i = 0; i < 400; i++) {
                if (with && i == from) WANT(load("two", t & 1 ? asks : ADD1, err), "%s", err);
                if (with && i == off) drop_logic("two");
                r = mix(r);
                if (r % 40 == 0) loads++, mod_events_update();
                else fire(r % 5 ? MOD_EV_ENEMY_DEFEATED : MOD_EV_ZONE_MOVED, 1, 2, 3);
                (with ? was : never)[i] = ASK(1, 2) << 8 | mod_answer(BONUS);
            }
            drop_logic("two"), drop_logic("one");
        }
        for (int i = 0; i < 400; i++) {
            if (i >= from && i < off) seen += was[i] != never[i];
            else differ += was[i] != never[i];
        }
    }
    WANT(!differ && seen > 1000, "%d answers differ with the mod off, %d while it was on", differ, seen);
}

// One thread asks without a pause while the other turns a mod on and off, by turns one that answers ahead and one the game has
// to ask: each answer is one of a whole list of mods, and once a mod is off no ask that starts later has it.
static struct { atomic_int stop, gone, met, ahead, asked; uint32_t asks, wrong, late; } two;
static void *asker(void *unused) {
    (void)unused;
    while (!atomic_load(&two.stop)) {
        const int before = atomic_load(&two.gone);
        const uint32_t v = ASK(3, 4);
        atomic_store(&two.met, 1);
        two.asks++, two.ahead += v == 24, two.asked += v == 25;
        two.wrong += v != 5 && v != 24 && v != 25;
        two.late += before && atomic_load(&two.gone) == before && v != 5;
    }
    return NULL;
}
static void two_threads(void) {
    char err[300];
    WANT(mod_rules_script_answer("lua", "chest-bonus", 5) == 1, "set");
    pthread_t t;
    if (pthread_create(&t, NULL, asker, NULL)) { WANT(0, "no thread"); return; }
    while (!atomic_load(&two.met)) sched_yield();
    // on a busy PC the asker may get no turn while a mod is on: on until it has met both kinds
    for (int i = 1; i <= 20000 || ((atomic_load(&two.ahead) <= 10 || atomic_load(&two.asked) <= 10) && i < 500000); i++) {
        atomic_store(&two.gone, 0);
        load("reef", i & 1 ? "{\"values\": {\"n\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"min(n, 16) + (n > 0) * ask.bonus\"}}, \"rules\": ["
                             "{\"on\": \"enemy.defeated\", \"do\": [\"set n 20\"]}]}"
                           : ANSWERS_N "{\"on\": \"enemy.defeated\", \"do\": [\"set n 19\"]}]}", err);
        fire(MOD_EV_ENEMY_DEFEATED, 5, 6, 7);
        if (i % 63 == 0) sched_yield();   // of both kinds
        drop_logic("reef");
        atomic_store(&two.gone, i);
        if (i % 32 == 0) sched_yield();
    }
    atomic_store(&two.stop, 1);
    pthread_join(t, NULL);
    mod_rules_script_drop("lua");
    WANT(two.asks > 1000 && two.ahead > 10 && two.asked > 10, "the threads met: %u asks, %d ahead, %d asked", two.asks, atomic_load(&two.ahead), atomic_load(&two.asked));
    WANT(!two.wrong && !two.late, "%u answers of no list of mods, %u of a mod that was off", two.wrong, two.late);
}

// The same with one mod updated in place, from an answer given ahead to one the game asks for and back: always the old or the
// new one, here the same number.
static struct { atomic_int stop, met; _Atomic uint32_t asks; uint32_t wrong; } swapped;
static void *swap_asker(void *unused) {
    (void)unused;
    while (!atomic_load(&swapped.stop)) swapped.wrong += ASK(0, 5) != 20, swapped.asks++, atomic_store(&swapped.met, 1);
    return NULL;
}
static void updated_in_place(void) {
    char err[300];
    static const char *const both[] = {"{\"answers\": {\"chest-bonus\": {\"from\": \"20\"}}}", "{\"answers\": {\"chest-bonus\": {\"from\": \"15 + ask.bonus\"}}}"};
    WANT(load("reef", both[0], err), "%s", err);
    pthread_t t;
    if (pthread_create(&t, NULL, swap_asker, NULL)) { WANT(0, "no thread"); return; }
    while (!atomic_load(&swapped.met)) sched_yield();
    for (int i = 1; i <= 100000 || (swapped.asks <= 1000 && i < 500000); i++) load("reef", both[i & 1], err);
    atomic_store(&swapped.stop, 1);
    pthread_join(t, NULL);
    drop_logic("reef");
    WANT(swapped.asks > 1000, "the threads met: %u asks", swapped.asks);
    WANT(!swapped.wrong, "%u of %u answers neither the old nor the new one", swapped.wrong, swapped.asks);
}

// A mod's next version finds the kept values of the one before in the save: a new one starts at 0, a dropped one stays there,
// a lower "max" caps what is read and not what is kept, and the version before finds all of it again.
static void updated_values(void) {
#define COUNTS "\"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add kills 1\"]}]}"
    static const char V1[] = "{\"values\": {\"kills\": {\"keep\": \"save\"}, \"old\": {\"keep\": \"save\"}}, " COUNTS;
    static const char V2[] = "{\"values\": {\"new\": {\"keep\": \"save\"}, \"kills\": {\"keep\": \"save\", \"max\": 20}}, " COUNTS;
    static const char V3[] = "{\"values\": {\"kills\": {}}, " COUNTS;   // counted, no longer kept
    char err[300];
    uint32_t v = 0;
    mod_state_set_value("ledger", "logic/kills", 50), mod_state_set_value("ledger", "logic/old", 7);
    WANT(load("ledger", V1, err), "%s", err);
    loads++, mod_events_update();
    fire(MOD_EV_ENEMY_DEFEATED, 1, 2, 3);
    WANT(val("ledger", "kills") == 51 && val("ledger", "old") == 7, "the first version: %u, %u", val("ledger", "kills"), val("ledger", "old"));
    WANT(load("ledger", V2, err), "%s", err);   // in the middle of play: no load in between
    mod_events_update();
    fire(MOD_EV_ENEMY_DEFEATED, 1, 2, 3);
    WANT(val("ledger", "kills") == 20 && val("ledger", "new") == 0, "the next one: %u, %u", val("ledger", "kills"), val("ledger", "new"));
    WANT(mod_state_value("ledger", "logic/kills", &v) && v == 51, "a lower max leaves the kept value: %u", v);
    WANT(mod_state_value("ledger", "logic/old", &v) && v == 7, "a dropped value stays: %u", v);
    WANT(!mod_state_value("ledger", "logic/new", &v), "a new value is not kept before it changes");
    WANT(load("ledger", V3, err), "%s", err);
    loads++, mod_events_update();
    fire(MOD_EV_ENEMY_DEFEATED, 1, 2, 3);
    WANT(val("ledger", "kills") == 1 && mod_state_value("ledger", "logic/kills", &v) && v == 51, "no longer kept: the save's stays: %u", v);
    WANT(load("ledger", V1, err), "%s", err);   // back to the first version
    loads++, mod_events_update();
    WANT(val("ledger", "kills") == 51 && val("ledger", "old") == 7, "back: %u, %u", val("ledger", "kills"), val("ledger", "old"));
    drop_logic("ledger");
#undef COUNTS
}

// examples/mods/kill-chain-rules/mod.json, the file itself, against a model of what its page says (argument "example <file>").
static const char *file_text(const char *path) {
    static char text[16384];
    FILE *f = fopen(path, "rb");
    WANT(f, "no %s", path);
    text[f ? fread(text, 1, sizeof text - 1, f) : 0] = 0;
    if (f) fclose(f);
    return text;
}
static void example(const char *path) {
    const char *text = file_text(path);
    mods_on(1, (const char *const[]){"kill-chain-rules"}, (const char *const[]){text});
    WANT(nlogics == 1 && !nlines, "the example loads (%d, %d lines)", nlogics, nlines);
    WANT(strstr(text, "\"requires\": [\"mod-rules\", \"answer-chest-bonus\"]"), "it names what it needs");
    uint64_t r = 7;
    uint32_t chain = 0, kind = 0, top = 0, wrong = 0;
    for (int i = 0; i < 20000; i++) {
        r = mix(r);
        if (r % 100 == 0) {
            static const uint32_t moves[] = {MOD_EV_FAST_TRAVELED, MOD_EV_PARTY_WIPED, MOD_EV_ZONE_MOVED, MOD_EV_CITY_ENTERED};
            fire(moves[r / 100 % 4], 1, 2, 0), chain = 0;
        } else if (r % 400 == 1) loads++, mod_events_update(), chain = kind = 0;
        else {
            const uint32_t k = (r >> 32) % 32 ? 610 : 611;
            fire(MOD_EV_ENEMY_DEFEATED, 1, k, k);
            if (!chain || k != kind) chain = 0, kind = k;
            chain++;
        }
        wrong += mod_answer(BONUS) != (chain < 5 ? 0u : chain < 10 ? 5u : chain < 20 ? 10u : chain < 35 ? 15u : 20u);
        top = chain > top ? chain : top;
    }
    WANT(!wrong && top >= 35, "%u of 20000 answers wrong (longest chain %u)", wrong, top);
    // a notice with the count at 5, 10, 20 and 35 of a run, and no other; the same in the run after a move
    ModActionStats a, b;
    loads++, mod_events_update();
    for (int i = 1; i <= 80; i++) {
        const int n = i > 40 ? i - 40 : i;
        if (i == 41) fire(MOD_EV_FAST_TRAVELED, 0, 0, 0);
        mod_actions_frame(&cpu), mod_actions_stats(&a);   // room in the queue
        fire(MOD_EV_ENEMY_DEFEATED, 1, 9, 9);
        mod_actions_stats(&b);
        const int level = n == 5 || n == 10 || n == 20 || n == 35;
        WANT(b.queued - a.queued == (uint32_t)level && b.refused == a.refused, "defeat %d of a run: %u notices", n, b.queued - a.queued);
        char want[60];
        snprintf(want, sizeof want, "Kill Chain %d: better chest odds", n);
        const char *told = queue[(qtail - 1) % MOD_ACT_QUEUE].text;
        if (level) WANT(!strcmp(told, want), "the notice at %d: %s", n, told);
    }
    mods_on(0, NULL, NULL);
    WANT(mod_answer(BONUS) == 0, "off: 0");
}

// examples/mods/gold-chests/mod.json: the player's own defeats since the last gold chest, told as one drops (argument "gold <file>").
static void gold_chests(const char *path) {
    mods_on(1, (const char *const[]){"gold-chests"}, (const char *const[]){file_text(path)});
    WANT(nlogics == 1 && !nlines, "the example loads (%d, %d lines)", nlogics, nlines);
    loads++, mod_events_update();
    for (uint32_t i = 0; i < 9; i++) mod_event_fire(MOD_EV_ENEMY_DEFEATED, (const uint32_t[]){1, 610, 610, i % 3 != 0}, 4);   // three are another player's
    ModActionStats a, b;
    mod_actions_stats(&a);
    fire(MOD_EV_CHEST_DROPPED, 1, 2, 0), fire(MOD_EV_CHEST_DROPPED, 1, 3, 0);
    mod_actions_stats(&b);
    WANT(b.queued == a.queued && val("gold-chests", "defeats") == 6, "silver and bronze: %u notices, %u", b.queued - a.queued, val("gold-chests", "defeats"));
    fire(MOD_EV_CHEST_DROPPED, 1, 1, 0), fire(MOD_EV_CHEST_DROPPED, 1, 1, 0);   // two of one enemy: told once
    mod_actions_stats(&b);
    WANT(b.queued - a.queued == 1 && !strcmp(queue[(qtail - 1) % MOD_ACT_QUEUE].text, "A gold chest. Defeats it took: 6") && !val("gold-chests", "defeats"),
         "gold: %u notices, %s", b.queued - a.queued, queue[(qtail - 1) % MOD_ACT_QUEUE].text);
    mods_on(0, NULL, NULL);
}

// examples/mods/same-kind/mod.json: defeats of one family in a row, a partner's left out (argument "row <file>").
static void same_kind(const char *path) {
    mods_on(1, (const char *const[]){"same-kind"}, (const char *const[]){file_text(path)});
    WANT(nlogics == 1 && !nlines, "the example loads (%d, %d lines)", nlogics, nlines);
    loads++, mod_events_update();
    static const struct { uint32_t family, own, row, kept; } s[] = {
        {610, 1, 1, 610}, {610, 1, 2, 610}, {0, 0, 2, 610}, {610, 1, 3, 610},   // the third is a partner's
        {600, 1, 1, 600}, {600, 1, 2, 600}, {0, 1, 0, 0}, {0, 1, 0, 0}, {600, 1, 1, 600}};   // one the game counts under no family ends the row
    for (unsigned i = 0; i < sizeof s / sizeof *s; i++) {
        mod_event_fire(MOD_EV_ENEMY_DEFEATED, (const uint32_t[]){1, s[i].family, s[i].family, s[i].own}, 4);
        WANT(val("same-kind", "row") == s[i].row && val("same-kind", "family") == s[i].kept, "defeat %u: %u of %u", i, val("same-kind", "row"), val("same-kind", "family"));
    }
    fire(MOD_EV_PARTY_WIPED, 0, 0, 0);
    WANT(!val("same-kind", "row"), "a wipe ends the row");
    mods_on(0, NULL, NULL);
}

static uint32_t kc_longest, kc_gold, kc_taken;   // its two records since the last take, by the model
static int kill_chain_records(void) {   // 1 when the mod reported the same
    uint32_t add = 0, best = 0, no_add = 0, no_best = 0;
    const int l = mod_feats_take("kill-chain", "longest", loads, &no_add, &best), g = mod_feats_take("kill-chain", "top", loads, &add, &no_best);
    const int ok = l == !!kc_longest && g == !!kc_gold && best == kc_longest && add == kc_gold && !no_add && !no_best;
    kc_taken += kc_gold, kc_longest = kc_gold = 0;
    return ok;
}

// tools/data/builtin-mods/kill-chain/mod.json against a model of its page: the chain, its levels, what breaks it and what the counter
// is told, its records in Feats, in co-op too (argument "chain <file>").
static void kill_chain(const char *path) {
    mods_on(1, (const char *const[]){"kill-chain"}, (const char *const[]){file_text(path)});
    WANT(nlogics == 1 && !nlines, "the mod loads (%d, %d lines)", nlogics, nlines);
    loads++, mod_events_update();
    uint64_t r = 11;
    uint32_t chain = 0, kind = 0, breaks = 0, broke = 0, top = 0, wrong = 0, partners = 0, records = 0;
    for (int i = 0; i < 20000; i++) {
        r = mix(r);
        int asks = 0;
        chain_asked = 0;
        if (r % 100 == 0) {
            static const uint32_t moves[] = {MOD_EV_FAST_TRAVELED, MOD_EV_PARTY_WIPED, MOD_EV_ZONE_MOVED, MOD_EV_CITY_ENTERED};
            fire(moves[r / 100 % 4], 1, 2, 0);
            if (chain >= 5) breaks++, broke = chain;
            chain = 0;
        } else if (r % 400 == 1) records += !kill_chain_records(), loads++, mod_events_update(), chain = kind = breaks = broke = 0;   // a load ends it without the break
        else {
            const uint32_t own = (r >> 16) % 5 != 0, k = !own ? 0 : (r >> 32) % 32 ? 610 : 611;
            mod_event_fire(MOD_EV_ENEMY_DEFEATED, (const uint32_t[]){1, k, k, own}, 4);
            partners += !own;   // another player's: neither adds nor ends
            if (own && k != kind) {
                if (chain >= 5) breaks++, broke = chain;
                chain = 0, kind = k;
            }
            chain += own, asks = own && chain >= 5;   // for its tutorial, which opens once in a save
            kc_longest = own && chain > kc_longest ? chain : kc_longest;
        }
        const uint32_t rank = (r >> 40) % 8;   // a chest after some of them, a partner's enemy's and one after the chain's end too
        if (rank >= 1 && rank <= 3) fire(MOD_EV_CHEST_DROPPED, 1, rank, 0), kc_gold += rank == 1 && chain >= 35;
        wrong += mod_answer(BONUS) != (chain < 5 ? 0u : chain < 10 ? 5u : chain < 20 ? 10u : chain < 35 ? 15u : 20u) ||
                 val("kill-chain", "chain") != chain || val("kill-chain", "breaks") != breaks || val("kill-chain", "broke") != broke || chain_asked != asks;
        top = chain > top ? chain : top;
    }
    WANT(!wrong && top >= 35 && partners > 1000, "%u of 20000 wrong (longest chain %u, %u by a partner)", wrong, top, partners);
    records += !kill_chain_records();
    WANT(!records && kc_taken > 100, "records: wrong in %u saves, %u gold chests at the top", records, kc_taken);
    mods_on(0, NULL, NULL);
    WANT(mod_answer(BONUS) == 0, "off: 0");
}

// ---- 3. several mods at once: each its own values and order, one event heard by all; the limit
static void many(void) {
    char err[300];
    static const char *const owners[3] = {"alpha", "beta", "gamma"};
    for (int m = 0; m < 3; m++) {
        char json[300];
        snprintf(json, sizeof json, "{\"values\": {\"n\": {\"keep\": \"save\"}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add n %d\"]},"
                 " {\"on\": \"party.wiped\", \"if\": [\"n > %d\"], \"do\": [\"set n 0\"]}]}", m + 1, 10 * m);
        WANT(load(owners[m], json, err), "%s: %s", owners[m], err);
    }
    WANT(nlogics == 3, "three mods with rules");
    loads++, mod_events_update();
    for (int i = 0; i < 5; i++) fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(val("alpha", "n") == 5 && val("beta", "n") == 10 && val("gamma", "n") == 15, "each counts its own: %u %u %u",
         val("alpha", "n"), val("beta", "n"), val("gamma", "n"));
    fire(MOD_EV_PARTY_WIPED, 0, 0, 0);
    WANT(val("alpha", "n") == 0 && val("beta", "n") == 10 && val("gamma", "n") == 15, "each its own conditions (beta: 10 is not > 10): %u %u %u",
         val("alpha", "n"), val("beta", "n"), val("gamma", "n"));
    WANT(load("beta", "{\"values\": {\"m\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add m 7\"]}]}", err),
         "beta again: %s", err);
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(nlogics == 3 && val("beta", "m") == 7 && !mod_rules_value("beta", "n", NULL) && val("gamma", "n") == 18,
         "a mod loaded again replaces its own rules alone");
    for (int m = 0; m < 3; m++) drop_logic(owners[m]);
    // MOD_RULES_MODS mods load, one more is refused and names the limit
    for (int m = 0; m <= MOD_RULES_MODS; m++) {
        char owner[16];
        snprintf(owner, sizeof owner, "mod%02d", m);
        const int ok = load(owner, "{\"values\": {\"n\": {}}, \"rules\": [{\"on\": \"save.loaded\", \"do\": [\"add n 1\"]}]}", err);
        if (m < MOD_RULES_MODS) WANT(ok, "%s: %s", owner, err);
        else WANT(!ok && strstr(err, "more than 264 mods with rules") && nlogics == MOD_RULES_MODS, "past the limit: %s", err);
    }
    for (int m = 0; m < MOD_RULES_MODS; m++) {
        char owner[16];
        snprintf(owner, sizeof owner, "mod%02d", m);
        drop_logic(owner);
    }
    WANT(nlogics == 0, "all dropped");
}

// ---- 4. the proof: a chain of defeats as rules against a small C model of it
// The chain: a defeat of the same kind as the last one adds 1, another kind starts over at 1; a party wipe, a fast
// travel, a move into another zone and entering New LA end it; a load starts over at 0. Beside it a kept count of every
// defeat, capped, which a load must give back from the save. After every event the rules and the model must agree.
static const char CHAIN_RULES[] =
    "{\"values\": {\"kind\": {}, \"chain\": {}, \"best\": {\"keep\": \"save\"}, \"total\": {\"keep\": \"save\", \"max\": 5000}},"
    " \"rules\": ["
    "  {\"on\": \"enemy.defeated\", \"if\": [\"chain > 0\", \"kind == event.kind\"], \"do\": [\"add chain 1\"],"
    "   \"else\": [\"set kind event.kind\", \"set chain 1\"]},"
    "  {\"on\": \"enemy.defeated\", \"do\": [\"add total 1\"]},"
    "  {\"on\": \"enemy.defeated\", \"if\": [\"chain > best\"], \"do\": [\"set best chain\"]},"
    "  {\"on\": [\"party.wiped\", \"fast.traveled\", \"zone.moved\", \"city.entered\"], \"do\": [\"set chain 0\"]}"
    " ]}";
typedef struct { uint32_t kind, chain, best, total; } Model;
static void model_event(Model *m, uint32_t ev, uint32_t kind) {
    if (ev == MOD_EV_ENEMY_DEFEATED) {
        if (m->chain > 0 && m->kind == kind) m->chain++;
        else m->kind = kind, m->chain = 1;
        if (m->total < 5000) m->total++;
        if (m->chain > m->best) m->best = m->chain;
    } else if (ev == MOD_EV_PARTY_WIPED || ev == MOD_EV_FAST_TRAVELED || ev == MOD_EV_ZONE_MOVED || ev == MOD_EV_CITY_ENTERED) {
        m->chain = 0;
    }
}
static void proof(void) {
    char err[300];
    WANT(load("chain", CHAIN_RULES, err), "the chain rules: %s", err);
    loads++, mod_events_update();
    Model m = {0, 0, 0, 0};
    uint32_t rnd = 12345, compared = 0, mismatches = 0, top = 0, kind = 0, nloads = 0;
    static const uint32_t kinds[] = {0x10258, 0x10258, 0x10258, 0x10262, 0x1004d, 0x1004e, 0x102bc};
    for (int step = 0; step < 20000; step++) {
        rnd = rnd * 1103515245u + 12345u;
        const uint32_t r = rnd >> 8 & 1023;
        uint32_t ev;
        if (r < 900) {   // a defeat, in runs of one kind: another kind about one defeat in 40
            if (r % 40 == 0) kind = (rnd >> 20) % 7;
            ev = MOD_EV_ENEMY_DEFEATED;
            fire(ev, 2000 + r % 50, kinds[kind] & 0xffff, kinds[kind]);
        } else if (r < 1020) {   // a move that ends the chain
            static const uint32_t moves[] = {MOD_EV_FAST_TRAVELED, MOD_EV_PARTY_WIPED, MOD_EV_ZONE_MOVED, MOD_EV_CITY_ENTERED};
            ev = moves[r % 4];
            fire(ev, 1601, 1501, 0);
        } else {   // a load: the kept values come back from the save, the others start at 0
            ev = MOD_EV_SAVE_LOADED;
            loads++, nloads++, mod_events_update();
            m.kind = 0, m.chain = 0;
        }
        model_event(&m, ev, kinds[kind]);
        const uint32_t rc = val("chain", "chain"), rb = val("chain", "best"), rt = val("chain", "total");
        compared++;
        if (rc != m.chain || rb != m.best || rt != m.total) {
            if (mismatches++ < 5)
                printf("step %d: chain %u / rules %u, best %u / %u, total %u / %u\n", step, m.chain, rc, m.best, rb, m.total, rt);
        }
        top = m.chain > top ? m.chain : top;
    }
    WANT(!mismatches && compared == 20000 && top >= 35 && nloads > 5 && m.total == 5000,
         "the chain as rules: %u of %u events differ (longest chain %u, %u loads, total %u)", mismatches, compared, top, nloads,
         m.total);
    printf("proof: %u events compared, longest chain %u, %u loads, %u differ\n", compared, top, nloads, mismatches);
    drop_logic("chain");
}

// ---- 5. bench (argument "bench"; not part of the test): what an event costs on the thread that fires it, for the
// budgets in docs/mod-logic.md. The mutexes are stubs here (one uncontended lock in the game adds tens of ns).
#include <time.h>
static uint64_t ns_now(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
// ns per call of what(i), as the mean over n calls and the slowest mean of a batch of 64 calls
static void timed(const char *label, int n, void (*what)(int)) {
    for (int i = 0; i < n / 10; i++) what(i);   // warm
    uint64_t worst = 0;
    const uint64_t t0 = ns_now();
    for (int i = 0; i < n; i += 64) {
        const uint64_t b = ns_now();
        for (int k = 0; k < 64; k++) what(i + k);
        const uint64_t d = ns_now() - b;
        if (d > worst) worst = d;
    }
    const double mean = (double)(ns_now() - t0) / n;
    printf("bench %-44s %9.1f ns mean  %9.1f ns worst batch mean\n", label, mean, (double)worst / 64);
}
static void ev_defeat(int i) { fire(MOD_EV_ENEMY_DEFEATED, 2000 + (uint32_t)(i & 7), 610, 610 + (uint32_t)((i >> 5) & 1)); }
static volatile uint32_t asked;
static void ev_ask(int i) { (void)i; asked = mod_answer(MOD_Q_CHEST_BONUS); }
static void ev_ask_now(int i) { asked = ASK((uint32_t)i & 15, 5); }
static void ev_flag(int i) { (void)i; mod_action_flag("reef", "badge", 1); }
static void ev_drain(int i) {
    (void)i;
    for (int k = 0; k < 8; k++) mod_action_flag("reef", "badge", 1);
    mod_actions_frame(&cpu);
}
static void bench(void) {
    char err[300];
    const int n = 200000;
    timed("enemy.defeated, no mod", n, ev_defeat);
    static const char chain2[] =   // the chain alone: 2 rules, nothing kept
        "{\"values\": {\"kind\": {}, \"chain\": {}}, \"rules\": ["
        "  {\"on\": \"enemy.defeated\", \"if\": [\"chain > 0\", \"kind == event.kind\"], \"do\": [\"add chain 1\"],"
        "   \"else\": [\"set kind event.kind\", \"set chain 1\"]},"
        "  {\"on\": [\"party.wiped\", \"fast.traveled\", \"zone.moved\", \"city.entered\"], \"do\": [\"set chain 0\"]}]}";
    WANT(load("chain", chain2, err), "%s", err);
    timed("enemy.defeated, a chain as rules (2 rules)", n, ev_defeat);
    WANT(load("chain", CHAIN_RULES, err), "%s", err);
    timed("enemy.defeated, the proof's 4 rules, 2 kept", n, ev_defeat);
    drop_logic("chain");
    static char big[MOD_RULES_MODS][24000];
    for (int m = 0; m < MOD_RULES_MODS; m++) {   // the most a build takes: MOD_RULES_MODS mods of 64 rules, 8 ifs and 8 dos each
        char *p = big[m], *e = big[m] + sizeof big[m];
        p += snprintf(p, e - p, "{\"values\": {");
        for (int v = 0; v < 8; v++) p += snprintf(p, e - p, "%s\"v%d\": {\"max\": 4000000000}", v ? ", " : "", v);
        p += snprintf(p, e - p, "}, \"rules\": [");
        for (int r = 0; r < MOD_RULES_MAX; r++) {
            p += snprintf(p, e - p, "%s{\"on\": \"enemy.defeated\", \"if\": [", r ? ", " : "");
            for (int c = 0; c < MOD_RULE_CONDS; c++)
                p += snprintf(p, e - p, "%s\"%s\"", c ? ", " : "", c & 1 ? "event.family == 610" : "v1 < 4000000000");
            p += snprintf(p, e - p, "], \"do\": [");
            for (int a = 0; a < MOD_RULE_ACTS; a++) p += snprintf(p, e - p, "%s\"add v%d 1\"", a ? ", " : "", a);
            p += snprintf(p, e - p, "]}");
        }
        p += snprintf(p, e - p, "]}");
        char owner[16];
        snprintf(owner, sizeof owner, "big%02d", m);
        WANT(load(owner, big[m], err), "big mod %d: %s", m, err);
        if (m == 0) timed("enemy.defeated, 1 mod of 64 full rules", n / 20, ev_defeat);
    }
    char most[64];
    snprintf(most, sizeof most, "enemy.defeated, %d mods of 64 full rules", MOD_RULES_MODS);
    timed(most, n / 400, ev_defeat);
    for (int m = 0; m < MOD_RULES_MODS; m++) {
        char owner[16];
        snprintf(owner, sizeof owner, "big%02d", m);
        drop_logic(owner);
    }
    timed("a question read ahead (mod_answer)", n * 10, ev_ask);
    timed("a question asked, no mod answers", n * 10, ev_ask_now);
    WANT(load("reef", "{\"values\": {\"a\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"a\"}}}", err), "%s", err);
    timed("a question asked, one mod answers ahead", n * 10, ev_ask_now);
    WANT(load("reef", "{\"values\": {\"a\": {}}, \"answers\": {\"chest-bonus\": {\"from\": \"min(a + ask.box * 2, 30 - ask.bonus)\"}}}", err), "%s", err);
    timed("a question asked, one mod with a sum of 9 parts", n * 10, ev_ask_now);
    drop_logic("reef");
    timed("a flag action queued (the queue full: refused)", n, ev_flag);
    timed("8 flag actions queued and one frame's drain", n / 8, ev_drain);
}

// ---- 0. listening: with no rules nothing listens (the game watch behind the events stays idle); a logic listens to the
// kinds its rules name and to save.loaded, nothing else
static void listening_test(void) {
    mod_rules_update();
    for (uint32_t k = 1; k < MOD_EV_KINDS; k++) WANT(!mod_events_listened(k), "no rules: %s listened", mod_event_name(k));
    char err[300];
    WANT(load("one", "{\"values\": {\"n\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"add n 1\"]}]}", err), "%s", err);
    for (uint32_t k = 1; k < MOD_EV_KINDS; k++)
        WANT(mod_events_listened(k) == (k == MOD_EV_ENEMY_DEFEATED || k == MOD_EV_SAVE_LOADED), "an enemy.defeated logic: %s %s",
             mod_event_name(k), mod_events_listened(k) ? "listened" : "not listened");
    drop_logic("one");
}

// ---- 5b. the mod state from a game thread: a flag read once an event however many conditions name it, a kept value
// written once an event and only when it changed
static void state_calls(void) {
    char err[300];
    WANT(load("reef", "{\"values\": {\"kills\": {\"keep\": \"save\"}, \"seen\": {\"keep\": \"save\", \"max\": 1}}, \"rules\": ["
                      "{\"on\": \"enemy.defeated\", \"if\": [\"not flag:badge\", \"flag:badge == 0\", \"flag:badge < 1\"],"
                      " \"do\": [\"add kills 1\", \"add kills 1\", \"add seen 1\"]},"
                      "{\"on\": \"enemy.defeated\", \"if\": [\"flag:badge == 0\"], \"do\": [\"add kills 1\"]}]}", err), "%s", err);
    loads++, mod_events_update();
    badge_flag = 0;
    const uint32_t k0 = val("reef", "kills");   // kept from the vocabulary's saves
    int r0 = flag_reads, w0 = value_writes;
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(flag_reads - r0 == 1, "a flag read once an event: %d reads", flag_reads - r0);
    WANT(value_writes - w0 == 2 && val("reef", "kills") == k0 + 3, "two kept values changed: %d writes, kills %u from %u",
         value_writes - w0, val("reef", "kills"), k0);
    r0 = flag_reads, w0 = value_writes;
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(flag_reads - r0 == 1 && value_writes - w0 == 1, "seen at its max, unchanged: not written (%d writes)", value_writes - w0);
    r0 = flag_reads;
    fire(MOD_EV_PARTY_WIPED, 0, 0, 0);
    WANT(flag_reads == r0, "an event its rules don't run on reads nothing");
    drop_logic("reef");
}

// ---- 6. a mod.json whose logic is left out gets a line under its row in the Mods tab, with the rule the error is in;
// the line is set again for each save (mod state), and goes when the logic is fixed. A mod turned off takes its rules.
static void left_out_test(void) {
    folder_json[0].folder = "fine";
    folder_json[0].json = "\xEF\xBB\xBF{\"id\": \"fine\", \"logic\": {\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set z 1\"]}]}}";
    folder_json[1].folder = "rule-two";
    folder_json[1].json = "{\"logic\": {\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set z 1\"]}, "
                          "{\"do\": [\"set z 2\"]}]}}";
    folder_json[2].folder = "bad-value";
    folder_json[2].json = "{\"logic\": {\"values\": {\"Z\": {}}}}";
    folder_json[3].folder = "data-only";
    folder_json[3].json = "{\"id\": \"data-only\", \"note\": \"\\\"logic\\\": {}\"}";
    folder_json[4].folder = "rule-text";   // an error whose text has "rule 7" in it is in no rule
    folder_json[4].json = "{\"logic\": {\"rule 7\": 1}}";
    folder_json[5].folder = "bad-after";   // the logic reads, the file after it does not
    folder_json[5].json = "{\"logic\": {\"values\": {\"z\": {}}}, \"n\": ]}";
    folder_json[6].folder = "bare";   // any JSON number or bare token around it
    folder_json[6].json = "{\"n\": -1.5E+3, \"b\": true, \"logic\": {\"values\": {\"z\": {\"max\": 7}}}, \"e\": 1e5}";
    folder_json[7].folder = "twin";   // the id of a mod above it in the list: its rules would act as that mod
    folder_json[7].json = "{\"id\": \"fine\", \"logic\": {\"values\": {\"y\": {}}}}";
    folder_json[8].folder = "long-id";   // an id the mod state refuses
    folder_json[8].json = "{\"id\": \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\", \"logic\": {}}";
    folder_json[9].folder = "named";   // a folder whose mod.json names its id: the rules are the id's
    folder_json[9].json = "{\"id\": \"by-id\", \"logic\": {\"values\": {\"w\": {}}}}";
    nfolders = 10;
    generation++;
    mod_rules_update();
    int two = line_of("rule-two"), value = line_of("bad-value");
    WANT(line_of("fine") < 0 && line_of("data-only") < 0, "left out: a mod whose logic loads, or with none, has no line");
    WANT(mod_rules_value("fine", "z", NULL) == 0 && nlogics >= 1, "a mod.json that starts with a byte order mark");
    WANT(nlogics == 3, "left out: only the good logics loaded (%d)", nlogics);
    WANT(mod_rules_value("bare", "z", NULL) == 0 && line_of("bare") < 0, "any JSON number or bare token around the logic");
    int found = 0;
    mod_rules_value("fine", "y", &found);
    WANT(line_of("twin") >= 0 && !found, "left out: an id a mod above has");
    WANT(line_of("long-id") >= 0, "left out: an id the mod state refuses");
    mod_rules_value("by-id", "w", &found);
    WANT(found && line_of("named") < 0, "the rules are the mod.json id's, not the folder's");
    WANT(two >= 0 && lines[two].text == UI_MODS_STATUS_RULES_LEFT_OUT_RULE && lines[two].arg == 2,
         "left out: the line names rule 2");
    WANT(value >= 0 && lines[value].text == UI_MODS_STATUS_RULES_LEFT_OUT && lines[value].arg == -1,
         "left out: an error in no one rule has the line without a number");
    const int text = line_of("rule-text"), after = line_of("bad-after");
    WANT(text >= 0 && lines[text].text == UI_MODS_STATUS_RULES_LEFT_OUT && lines[text].arg == -1,
         "left out: \"rule 7\" in the error's text is no rule number");
    WANT(after >= 0 && lines[after].text == UI_MODS_STATUS_RULES_LEFT_OUT, "left out: a mod.json unreadable after its logic");
    // a mods switch that leaves a mod's logic as it was keeps its values (a switch is no load)
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    WANT(val("fine", "z") == 1, "fine ran");
    // what a mod's drawing reads: all values at once, -1 while they are not there, and the version moves when they come
    static ModRulesValues drawn;
    WANT(mod_rules_values("fine", &drawn) >= 1 && mod_rules_values("data-only", &drawn) == -1, "the values for a drawing");
    owner_off = "fine", generation++;
    logics[logic_of("fine")]->started = 0;
    mod_rules_update();
    WANT(mod_rules_values("fine", &drawn) == -1, "values before the mod state knows the mod");
    const uint32_t version_was = mod_rules_version();
    owner_off = NULL, start_when_ready(logics[logic_of("fine")], mod_state_save_loads());
    WANT(mod_rules_version() != version_was && mod_rules_values("fine", &drawn) >= 1, "they came and nothing said so");
    fire(MOD_EV_ENEMY_DEFEATED, 1, 0, 0);
    generation++;
    mod_rules_update();
    WANT(val("fine", "z") == 1 && nlogics == 3, "an unchanged logic keeps its values across a switch: %u", val("fine", "z"));
    const int before = lines_set;
    mod_rules_update();
    WANT(lines_set == before, "left out: nothing set again while nothing changed");
    loads++;
    mod_rules_update();
    WANT(lines_set == before + 6, "left out: every line set again for another save (%d)", lines_set - before);
    folder_json[1].json = "{\"logic\": {\"values\": {\"z\": {}}, \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"set z 1\"]}]}}";   // fixed
    generation++;
    mod_rules_update();
    WANT(line_of("rule-two") < 0 && line_of("bad-value") >= 0, "left out: a fixed mod's line goes");
    // the same logic in a mod.json larger than the game reads, and one byte within that
    const char *fixed = folder_json[1].json;
    static char large[(1 << 20) + 2];
    memset(large, ' ', sizeof large - 1), memcpy(large, fixed, strlen(fixed));
    folder_json[1].json = large, generation++;
    mod_rules_update();
    char why[300];
    WANT(line_of("rule-two") >= 0 && mod_rules_check("rule-two", why, sizeof why, NULL) == -1 && strstr(why, "larger than 1 MB"),
         "left out: a mod.json past 1 MB: %s", why);
    large[1 << 20] = 0, generation++;
    mod_rules_update();
    WANT(line_of("rule-two") < 0 && mod_rules_check("rule-two", why, sizeof why, NULL) == 1, "a mod.json of 1 MB: %s", why);
    folder_json[1].json = fixed, generation++;
    mod_rules_update();
    nfolders = 0;
    generation++;
    mod_rules_update();
    WANT(nlines == 0 && nlogics == 0, "left out: the lines and the rules go with the mods");
    // every enabled mod with rules, then one swapped for another: the one turned off goes first, so the new one fits
    static char names[ROMFS_MODS_MAX + 1][16], json[ROMFS_MODS_MAX + 1][128];
    for (int m = 0; m <= ROMFS_MODS_MAX; m++) {
        snprintf(names[m], sizeof names[m], "full%02d", m);
        snprintf(json[m], sizeof json[m], "{\"logic\": {\"values\": {\"n\": {}}, \"rules\": [{\"on\": \"save.loaded\", \"do\": [\"add n %d\"]}]}}", m + 1);
    }
    for (int m = 0; m < ROMFS_MODS_MAX; m++) folder_json[m].folder = names[m], folder_json[m].json = json[m];
    nfolders = ROMFS_MODS_MAX, generation++;
    mod_rules_update();
    WANT(nlogics == ROMFS_MODS_MAX && nlines == 0, "every enabled mod with rules: %d", nlogics);
    folder_json[7].folder = names[ROMFS_MODS_MAX], folder_json[7].json = json[ROMFS_MODS_MAX];
    generation++;
    mod_rules_update();
    WANT(nlogics == ROMFS_MODS_MAX && nlines == 0 && mod_rules_value(names[ROMFS_MODS_MAX], "n", NULL) == 0 &&
         !mod_rules_value(names[7], "n", NULL), "a swap at the limit: the new mod's rules load (%d, %d lines)", nlogics, nlines);
    nfolders = 0, generation++;
    mod_rules_update();
}

// ---- 4. feats: declared by "feats", counted by feat-add and feat-raise, gone with the logic (feats.c takes them from
// mod_feats.c; tests/feats_check.c covers that side)
#define RECORD(id, goals) "{\"id\": \"" id "\", \"name\": \"Tyrant hunter\", \"desc\": {\"en\": \"Defeats.\", \"de\": \"Siege.\"}, \"goals\": " goals "}"
static void feats_test(void) {
    static const struct { const char *json, *says; } bad[] = {
        {"{\"feats\": {\"records\": [" RECORD("kills", "[1, 2, 3, 4]") "]}}", "no \"title\" in English"},
        {"{\"feats\": {\"title\": \"T\", \"records\": []}}", "1 to 8 feats"},
        {"{\"feats\": {\"title\": \"T\", \"records\": [" RECORD("kills", "[1, 2, 2, 4]") "]}}", "rising"},
        {"{\"feats\": {\"title\": \"T\", \"records\": [" RECORD("kills", "[1, 2, 3]") "]}}", "4 whole numbers"},
        {"{\"feats\": {\"title\": \"T\", \"records\": [" RECORD("Kills", "[1, 2, 3, 4]") "]}}", "lower case"},
        {"{\"feats\": {\"title\": {\"de\": \"T\"}, \"records\": [" RECORD("kills", "[1, 2, 3, 4]") "]}}", "no \"title\" in English"},
        {"{\"feats\": {\"title\": \"T\", \"extra\": 1}}", "\"extra\" is not a part"},
        {"{\"feats\": {\"title\": \"T\", \"compact\": 1, \"records\": [" RECORD("kills", "[1, 2, 3, 4]") "]}}", "true or false"},
        {"{\"feats\": {\"title\": \"T\", \"compact\": \"true\", \"records\": [" RECORD("kills", "[1, 2, 3, 4]") "]}}", "true or false"},
        {"{\"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"feat-add kills 1\"]}]}", "\"kills\" is no feat of this mod"},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        char err[300];
        WANT(!load("bad", bad[i].json, err) && strstr(err, bad[i].says), "bad feats %u: told \"%s\", want \"%s\"", i, err, bad[i].says);
    }
    char err[300];
    static ModFeatSet set;
    char owner[65];
    const char *hunter =
        "{\"values\": {\"best\": {}},"
        " \"feats\": {\"title\": \"Hunter\", \"compact\": true, \"records\": [" RECORD("kills", "[1, 10, 25, 50]") ", " RECORD("run", "[3, 5, 8, 13]") "]},"
        " \"rules\": [{\"on\": \"enemy.defeated\", \"do\": [\"feat-add kills 1\", \"add best 1\", \"feat-raise run best\"]},"
        "  {\"on\": \"party.wiped\", \"do\": [\"set best 0\"]}]}";
    WANT(load("hunter", hunter, err), "hunter did not load: %s", err);
    int source = -1;
    WANT(mod_feats_get(0, owner, &set, &source) && !strcmp(owner, "hunter") && source == MOD_FEATS_JSON && set.n == 2 && set.compact == 1 &&
         set.feat[1].goals[3] == 13 && !strcmp(mod_feats_pick(&set.feat[0].desc, "de-CH"), "Siege."), "declared");
    loads++, mod_events_update();
    for (int i = 0; i < 3; i++) fire(MOD_EV_ENEMY_DEFEATED, 2000, 610, 610);
    fire(MOD_EV_PARTY_WIPED, 0, 0, 0);
    fire(MOD_EV_ENEMY_DEFEATED, 2000, 610, 610);
    uint32_t add = 0, best = 0;
    WANT(mod_feats_waiting(), "nothing waiting");
    WANT(mod_feats_take("hunter", "kills", loads, &add, &best) && add == 4 && !best, "kills: add %u best %u", add, best);
    WANT(mod_feats_take("hunter", "run", loads, &add, &best) && best == 3 && !add, "run: add %u best %u", add, best);
    WANT(!mod_feats_take("hunter", "run", loads, &add, &best), "taken twice");
    drop_logic("hunter");
    WANT(!mod_feats_get(0, owner, &set, &source) && !mod_feats_report("hunter", "kills", 0, 1), "feats left with the logic off");
}

int main(int argc, char **argv) {
    verbose = argc > 1 && argv[1][0] == 'v';
    if (argc > 1 && !strcmp(argv[1], "bench")) {
        bench();
        return fails != 0;
    }
    void (*const file)(const char *) = argc < 3 ? NULL : !strcmp(argv[1], "gold") ? gold_chests : !strcmp(argv[1], "row") ? same_kind : !strcmp(argv[1], "chain") ? kill_chain : !strcmp(argv[1], "example") ? example : NULL;
    if (file) {
        file(argv[2]);
        printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
        return fails != 0;
    }
    listening_test();
    errors();
    limits();
    vocabulary();
    starting();
    full_queue();
    answers();
    answers_and_loads();
    answers_and_the_mods_tab();
    off_is_never();
    two_threads();
    updated_in_place();
    updated_values();
    sums();
    asked_now();
    many();
    proof();
    state_calls();
    left_out_test();
    feats_test();
    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}

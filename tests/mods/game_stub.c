// The game side of the Lua host (runtime/mod_game.h) for its tests: with MOD_TEST_GAME set, four game events wait
// (a save.loaded, two enemy.defeated, one zone.entered) once a package listens for them; actions are printed. Each
// event has seq (per kind, from 1) and time (100 ms apart); save.loaded's saved_version is 0.0.9 for every package
// but "fresh".
#include "mod_game.h"
#include "../../runtime/mod_feats_text.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char declared[16][96];   // the feats declared, "<package>/<id>"
static int ndeclared;
static unsigned wanted;
static int taken;
int mod_game_kind(const char *name) {
    return !strcmp(name,"enemy.defeated")?1:!strcmp(name,"save.loaded")?2:!strcmp(name,"zone.entered")?3:
           !strcmp(name,"fast.traveled")?4:!strcmp(name,"party.wiped")?5:0;
}
void mod_game_want(int kind) { if (kind>0 && kind<MOD_GAME_KINDS) wanted|=1u<<kind; }
// MOD_TEST_GAME=fault: enemy.defeated rows 1, 2 and 3, with a save.loaded before row 3
// MOD_TEST_GAME=gap: enemy.defeated rows 1 and 3, seq 1 and 3 (the second was dropped)
static uint32_t seqs[MOD_GAME_KINDS], clock_ms;
static void stamp(ModGameEvent *e) { e->seq = ++seqs[e->kind]; clock_ms += 100; e->fired_ns = (uint64_t)clock_ms * 1000000u; }
static void defeated(ModGameEvent *e, uint32_t row) {
    memset(e, 0, sizeof *e); e->kind = 1; strcpy(e->name, "enemy.defeated"); e->n = 1; strcpy(e->field[0], "row"); e->value[0] = row; stamp(e);
}
static void loaded(ModGameEvent *e) { memset(e, 0, sizeof *e); e->kind = 2; strcpy(e->name, "save.loaded"); stamp(e); }
// MOD_TEST_GAME=bench:N: N enemy.defeated events instead, for the driver's timing (tests/mods/driver.c)
static long bench_left = -1;
int mod_game_take(ModGameEvent *out) {
    const char *g = getenv("MOD_TEST_GAME");
    if (!g) return 0;
    if (!strcmp(g, "fault")) {
        static int next = 1, load_done;
        if (next > 3 || !(wanted >> 1 & 1)) return 0;
        if (next == 3 && !load_done) { load_done = 1; loaded(out); return 1; }
        defeated(out, (uint32_t)next++);
        return 1;
    }
    if (!strcmp(g, "gap")) {
        static int next = 1;
        if (next > 3 || !(wanted >> 1 & 1)) return 0;
        defeated(out, (uint32_t)next);
        if (next == 1) seqs[1]++;   // the second defeat was dropped
        next += 2;
        return 1;
    }
    if (!strncmp(g, "bench:", 6)) {
        if (bench_left < 0) bench_left = atol(g + 6);
        if (!bench_left || !(wanted >> 1 & 1)) return 0;
        bench_left--;
        defeated(out, 2021 + (uint32_t)(bench_left & 7)); out->n = 3;
        strcpy(out->field[1], "family"); strcpy(out->field[2], "kind"); out->value[1] = 610; out->value[2] = 610;
        return 1;
    }
    if (!strcmp(g, "travel")) {   // for the example's feats: defeats, a fast travel, a wipe, a defeat
        static const struct { int kind; const char *name; } t[] = {{1,"enemy.defeated"},{1,"enemy.defeated"},{4,"fast.traveled"},
                                                                  {5,"party.wiped"},{1,"enemy.defeated"}};
        static int at;
        while (at < 5 && !(wanted >> t[at].kind & 1)) at++;
        if (at >= 5) return 0;
        memset(out, 0, sizeof *out); out->kind = t[at].kind; snprintf(out->name, sizeof out->name, "%s", t[at].name); at++;
        return 1;
    }
    static const struct { int kind; const char *name; uint32_t a,b,c; } script[]={{2,"save.loaded",0,0,0},{1,"enemy.defeated",2021,610,610},{3,"zone.entered",1501,0,0},{1,"enemy.defeated",2022,610,610}};
    while (taken<4 && !(wanted>>script[taken].kind&1)) taken++;
    if (taken>=4) return 0;
    memset(out,0,sizeof *out); out->kind=script[taken].kind; snprintf(out->name,sizeof out->name,"%s",script[taken].name);
    if (out->kind==1) { out->n=3; strcpy(out->field[0],"row"); strcpy(out->field[1],"family"); strcpy(out->field[2],"kind"); }
    else if (out->kind==3) { out->n=2; strcpy(out->field[0],"zone"); strcpy(out->field[1],"from"); }
    out->value[0]=script[taken].a; out->value[1]=script[taken].b; out->value[2]=script[taken].c; taken++; stamp(out);
    return 1;
}
// The clock of author mode's hold on events: 40 ms on at every look, so a held event is due after a few.
uint64_t mod_game_now_ns(void) { clock_ms += 40; return (uint64_t)clock_ms * 1000000u; }   // the clock events are stamped by
void (*test_wake)(void);
void mod_game_set_wake(void (*wake)(void)) { test_wake=wake; }
void mod_game_delivered(const ModGameEvent *e) { (void)e; }
// The game asks one question, "chest-bonus".
int mod_game_question(const char *name) { return !strcmp(name,"chest-bonus"); }
int mod_game_answer(const char *owner,const char *name,uint32_t value) { printf("game: %s answers %s = %u\n",owner,name,value); return mod_game_question(name)?1:-1; }
void mod_game_answers_drop(const char *owner) { printf("game: %s answers no more\n",owner); }
int mod_game_flag(const char *owner,const char *name,uint32_t value) { printf("game: %s flag %s = %u\n",owner,name,value); return 1; }
int mod_game_give(const char *owner,uint32_t type,uint32_t id,uint32_t count) { printf("game: %s give %u %u %u\n",owner,type,id,count); return 1; }
int mod_game_tutorial(const char *owner) { printf("game: %s tutorial\n",owner); return 1; }
int mod_game_toast(const char *owner,const char *text) { if (bench_left < 0) printf("game: %s toast %s\n",owner,text); return 1; }   // quiet in the bench
int test_there=1;   // tests/mods/switch_driver.c
int mod_game_features_known(void) { return 1; }
int mod_game_there(const char *owner) { return strcmp(owner,"slow") ? test_there : 0; }   // "slow": its rules never come in
int mod_game_loaded(ModGameEvent *e) { if (!getenv("MOD_TEST_LOADED")) return 0; memset(e,0,sizeof *e); e->kind=2; strcpy(e->name,"save.loaded"); return 1; }
// Feats: the declaration checked by the real rules (the store's own checks, mod_feats.c) and printed, counts printed.
int mod_game_feats_declare(const char *owner, const ModFeatSet *set, char *err, size_t cap) {
    if (!mod_feats_check(set, err, cap)) return 0;
    for (int i = 0; i < set->n; i++)
        printf("game: %s feat %s \"%s\" (fr \"%s\") \"%s\" goals %u %u %u %u in \"%s\"\n", owner, set->feat[i].id,
               mod_feats_pick(&set->feat[i].name, "en"), mod_feats_pick(&set->feat[i].name, "fr-CA"),
               mod_feats_pick(&set->feat[i].desc, "de"), set->feat[i].goals[0], set->feat[i].goals[1], set->feat[i].goals[2],
               set->feat[i].goals[3], mod_feats_pick(&set->title, "en"));
    for (int i = 0; i < set->n && ndeclared < 16; i++)
        snprintf(declared[ndeclared++], sizeof declared[0], "%s/%s", owner, set->feat[i].id);
    if (set->compact) printf("game: %s feats compact %d\n", owner, set->compact);
    return 1;
}
void mod_game_feats_drop(const char *owner) { printf("game: %s feats dropped\n", owner); }
int mod_game_feat(const char *owner, const char *id, int raise, uint32_t value) {
    char name[96];
    snprintf(name, sizeof name, "%s/%s", owner, id);
    for (int i = 0; i < ndeclared; i++)
        if (!strcmp(declared[i], name)) { printf("game: %s %s %u\n", name, raise ? "raise" : "add", value); return 1; }
    return 0;
}
// A mod.json package named "refused" is left out as a data mod.
int mod_game_let_in(const char *owner) { return strcmp(owner,"refused") != 0; }
uint32_t mod_game_let_in_generation(void) { return 1; }
// One declared flag ("badge", 7) for every package.
int mod_game_flag_get(const char *owner,const char *name,uint32_t *value) { (void)owner; if (strcmp(name,"badge")) return 0; *value=7; return 1; }
int mod_game_value_get(const char *owner,const char *name,uint32_t *value) { (void)owner; if (strcmp(name,"kills")) return 0; *value=3; return 1; }
int mod_game_saved_version(const char *owner,char *out,int cap) { if (!strcmp(owner,"fresh")) return 0; snprintf(out,(size_t)cap,"0.0.9"); return 1; }

// runtime/enemy_index.c on a stand-in info pane: which fields get "???" for an enemy, a Tyrant and a boss at each
// number of defeats. Built and run by tests/enemy_index_test.py.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static unsigned char game_data_pointer[8];
#define ENEMY_INDEX_GAME_DATA ((uint64_t)(uintptr_t)game_data_pointer)
#include "../runtime/enemy_index.c"

static int failures, feature = 1, calls;
#define CHECK(cond, what) do { if (!(cond)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); } } while (0)
#define AT(p) ((uint64_t)(uintptr_t)(p))

int mod_state_feature(const char *f, char *owner, size_t cap) {
    (void)owner; (void)cap;
    return feature && !strcmp(f, "enemy-index-stages");
}

static double enemies_option = -1, tyrants_option = -1;   // -1: the mod gives none
int mod_state_option(const char *f, const char *key, double *v, int cap) {
    CHECK(!strcmp(f, "enemy-index-stages") && cap == 1, "the feature's option");
    const double o = !strcmp(key, "enemies") ? enemies_option : !strcmp(key, "tyrants") ? tyrants_option : -2;
    CHECK(o != -2, key);
    if (o < 0) return -1;
    *v = o;
    return 1;
}

static _Alignas(16) unsigned char pane[0x400], data[RECORDS + 3001 * RECORD_SIZE];
static unsigned char enemies, stages, layouts[3];
enum { ENEMY = 10, TYRANT = 11, BOSS = 12, SPECIAL = 13, MISSION_TYRANT = 14 };
static struct { const char *column; int n[3]; } table[] = {   // a made-up table: not the game's numbers
    {"oLv", {0, 0, 0}}, {"oPlace", {0, 0, 0}}, {"oTime", {5, 1, 2}}, {"oWeather", {5, 1, 2}}, {"oExp", {2, 1, 1}},
    {"oKMei", {3, 1, 1}}, {"oKakuto", {3, 1, 1}}, {"oSMei", {3, 1, 1}}, {"oSyageki", {3, 1, 1}}, {"oHp", {2, 1, 1}},
    {"oSen", {3, 1, 1}}, {"oEva", {3, 1, 1}}, {"oResist", {4, 1, 1}},
};
enum { LIST = 1024 };
static char unknown[LIST], emptied[LIST], hidden[LIST], shown[LIST];   // node names, each followed by a space

static void add(char *list, const char *name) {
    size_t n = strlen(list);
    CHECK(snprintf(list + n, LIST - n, "%s ", name) < (int)(LIST - n), "room in the stand-in's list");
}
static int has(const char *list, const char *name) {
    char want[80];
    snprintf(want, sizeof want, "%s ", name);
    return strstr(list, want) != NULL;
}

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list ap;
    va_start(ap, n);
    uint64_t a0 = va_arg(ap, uint64_t), a1 = va_arg(ap, uint64_t), a2 = va_arg(ap, uint64_t);
    va_end(ap);
    const char *name = (const char *)(uintptr_t)a1;
    calls++;
    CHECK(n == 3, "three arguments");
    CHECK(c->sp == 0x10000 - 0x400, "the callee's frames are below the pane's");
    for (int i = 0; i < 31; i++) c->x[i] = 0xdead;   // a guest call keeps no promise about the registers
    c->nzcv = 7;
    if (fn == F_CELL && a0 == AT(&enemies))
        return (!strcmp(name, "Flag(Named)") && (a2 == TYRANT || a2 == MISSION_TYRANT)) || (!strcmp(name, "Flag(mBoss)") && a2 == BOSS) ||
               (!strcmp(name, "Flag(enBook)") && (a2 == SPECIAL || a2 == MISSION_TYRANT));
    if (fn == F_CELL) {
        CHECK(a0 == AT(&stages) && a2 >= 1 && a2 <= 3, "the stages table, rows 1 to 3");
        for (size_t i = 0; i < sizeof table / sizeof *table; i++)
            if (!strcmp(table[i].column, name)) return 0xabcd00u | (uint32_t)table[i].n[a2 - 1];   // a cell is its low byte
        CHECK(0, name);
        return 0;
    }
    CHECK(a0 == AT(&layouts[1]) || a0 == AT(&layouts[2]), "the page's layout");
    if (fn == F_SET_TEXT) { CHECK(a2 == AT(pane) + 0x130, "the game's ??? text"); add(unknown, name); }
    else if (fn == F_SET_STRING) { CHECK(!*(const char *)(uintptr_t)a2, "an empty string"); add(emptied, name); }
    else if (fn == F_SHOW) add(a2 ? shown : hidden, name);
    else CHECK(0, "an unknown game function");
    return 0;
}

static void page(int p, int entry, int enemy, uint32_t defeats) {
    static Cpu c;
    *unknown = *emptied = *hidden = *shown = 0;
    calls = 0;
    memset(&c, 0, sizeof c);
    for (int i = 0; i < 31; i++) c.x[i] = 100u + (unsigned)i;
    c.sp = 0x20000;
    c.nzcv = 3;
    uint64_t rec = AT(data) + RECORDS + (uint64_t)entry * RECORD_SIZE;
    if (entry <= 3000) *(uint32_t *)(uintptr_t)(rec + 4) = defeats;
    static unsigned char before[sizeof data];
    memcpy(before, data, sizeof data);
    enemy_index_page(&c, 0x10000, p, AT(&layouts[p]), AT(pane), 0x70000u | (uint32_t)entry, 0x50000u | (uint32_t)enemy);
    CHECK(!memcmp(before, data, sizeof data), "nothing is written to the game data");
    for (int i = 0; i < 31; i++) CHECK(c.x[i] == 100u + (unsigned)i, "the registers are kept");
    CHECK(c.sp == 0x20000 && c.nzcv == 3, "sp and the flags are kept");
}

int main(void) {
    *(uint64_t *)(void *)game_data_pointer = AT(data);
    *(uint64_t *)(void *)(pane + 0x70) = AT(&enemies);
    *(uint64_t *)(void *)(pane + 0xe0) = AT(&stages);

    feature = 0;   // no mod: not one call into the game
    page(1, 5, ENEMY, 0); CHECK(!calls, "off: page 1 untouched");
    page(2, 5, ENEMY, 0); CHECK(!calls, "off: page 2 untouched");
    feature = 1;

    page(1, 5, ENEMY, 0);
    CHECK(has(unknown, "rect_TextParamExp02") && has(emptied, "rect_TextParamExp01") && has(emptied, "rect_TextParamExpHyphen"), "EXP");
    CHECK(has(unknown, "rect_TextParamTime02") && has(unknown, "rect_TextParamWeather") && has(hidden, "rect_IconWeather"), "time, weather");
    CHECK(!has(unknown, "rect_TextParamLv01") && !has(emptied, "rect_TextParamLv02") && !has(unknown, "rect_TextParamLocation"), "0: always shown");
    CHECK(has(unknown, "mc_Addition/mc_AddSet01/rect_TextMaterial") && has(unknown, "mc_Addition/mc_AddSet08/rect_TextMaterial") &&
          has(hidden, "mc_Addition/mc_AddSet08/rect_IconDevice"), "materials");
    CHECK(!strstr(unknown, "PramRow") && !strstr(unknown, "ElementRow"), "page 1 only");
    page(2, 5, ENEMY, 0);
    CHECK(has(unknown, "mc_PramRow05/rect_TextParam01b") && has(emptied, "mc_PramRow05/rect_TextParam01a") &&
          has(emptied, "mc_PramRow05/rect_TextParam01Hyphen") && has(unknown, "mc_PramRow01/rect_TextParam01b") &&
          has(unknown, "mc_ElementRow06/mc_Row/rect_TextValue"), "stats and resistances");
    CHECK(!strstr(unknown, "kill") && !strstr(unknown, "Addition") && !strstr(unknown, "Exp"), "page 2 only, wins and losses stay");

    page(1, 5, ENEMY, 2);   // a field comes at its number, not after it
    CHECK(!has(unknown, "rect_TextParamExp02") && has(unknown, "rect_TextParamTime02"), "2 defeats: EXP");
    page(2, 5, ENEMY, 2);
    CHECK(!has(unknown, "mc_PramRow05/rect_TextParam01b") && has(unknown, "mc_PramRow07/rect_TextParam01b"), "2 defeats: HP alone");
    page(2, 5, ENEMY, 3);
    CHECK(!strstr(unknown, "PramRow") && has(unknown, "mc_ElementRow01/mc_Row/rect_TextValue"), "3 defeats: the stats");
    page(1, 5, ENEMY, 4);
    CHECK(has(unknown, "mc_Addition/mc_AddSet01/rect_TextMaterial"), "materials wait for the highest number");
    page(1, 5, ENEMY, 5);
    CHECK(!*unknown && !*hidden && has(shown, "mc_Addition/mc_AddSet01/rect_IconDevice"), "complete: hidden icons are back");
    page(1, 5, ENEMY, 5); CHECK(!*shown, "icons are shown again once");
    page(2, 5, ENEMY, 5); CHECK(!*unknown && !*emptied, "complete: page 2");

    table[0].n[0] = 1;   // a mod's number for the level: "???" in the node the game uses for an entry not met
    page(1, 5, ENEMY, 0);
    CHECK(has(unknown, "rect_TextParamLv01") && has(emptied, "rect_TextParamLv02") && has(emptied, "rect_TextParamLvHyphen"), "level");
    page(1, 5, ENEMY, 1); CHECK(!strstr(unknown, "ParamLv"), "level: earned");
    table[0].n[0] = 0;
    page(1, 5, ENEMY, 5);

    page(1, 6, TYRANT, 1); CHECK(!*unknown, "a Tyrant: its own row");
    page(1, 7, BOSS, 1); CHECK(has(unknown, "rect_TextParamTime02") && !has(unknown, "rect_TextParamExp02"), "a boss: its own row");
    page(1, 8, SPECIAL, 1); CHECK(has(unknown, "rect_TextParamTime02"), "a special entry: the bosses' row");

    // the options: which of the three steps show at a number of defeats (1 EXP and HP, 2 the stats, 4 time, weather, materials)
    static const struct { double option; int step[3]; } picks[] = {{0, {1, 1, 1}}, {1, {1, 2, 3}}, {2, {1, 3, 10}}};
    for (int kind = 0; kind < 2; kind++)
        for (size_t i = 0; i < sizeof picks / sizeof *picks; i++) {
            const int original = kind ? 0 : 1;
            if ((int)i == original) continue;   // the table's numbers, below
            *(kind ? &tyrants_option : &enemies_option) = picks[i].option;
            *(kind ? &enemies_option : &tyrants_option) = kind ? 0 : 2;   // the other row's choice doesn't reach this kind
            for (int d = 0; d <= 11; d++) {
                const int want = (d >= picks[i].step[0]) | (d >= picks[i].step[1]) << 1 | (d >= picks[i].step[2]) << 2;
                page(1, 5, kind ? TYRANT : ENEMY, (uint32_t)d);
                int got = !has(unknown, "rect_TextParamExp02") | !has(unknown, "rect_TextParamTime02") << 2;
                CHECK(has(unknown, "rect_TextParamTime02") == has(unknown, "rect_TextParamWeather") &&
                      has(unknown, "rect_TextParamTime02") == has(unknown, "mc_Addition/mc_AddSet01/rect_TextMaterial"), "step 3 together");
                CHECK(!has(unknown, "rect_TextParamLv01") && !has(unknown, "rect_TextParamLocation"), "the basics always show");
                page(2, 5, kind ? TYRANT : ENEMY, (uint32_t)d);
                CHECK(has(unknown, "mc_PramRow05/rect_TextParam01b") == !(got & 1), "EXP and HP together");
                CHECK(has(unknown, "mc_PramRow01/rect_TextParam01b") == has(unknown, "mc_ElementRow01/mc_Row/rect_TextValue"), "step 2 together");
                got |= !has(unknown, "mc_PramRow01/rect_TextParam01b") << 1;
                if (got != want) printf("kind %d choice %d defeats %d: steps %d, not %d\n", kind, (int)i, d, got, want);
                CHECK(got == want, "the choice's numbers");
            }
        }
    enemies_option = 1; tyrants_option = 0;   // the original's choices: a mod's table still counts
    page(1, 5, ENEMY, 3); CHECK(has(unknown, "rect_TextParamTime02"), "1 / 2 / 3 is the table's row");
    page(1, 5, ENEMY, 5); CHECK(!*unknown, "the table's row, complete");
    table[4].n[1] = 2;
    page(1, 6, TYRANT, 1); CHECK(has(unknown, "rect_TextParamExp02"), "1 is the Tyrants' table row");
    table[4].n[1] = 1;
    enemies_option = 2; tyrants_option = 2;   // bosses and special entries, a Tyrant among them, keep the table's
    page(1, 7, BOSS, 2); CHECK(!*unknown, "a boss: no setting");
    page(1, 8, SPECIAL, 2); CHECK(!*unknown, "a special entry: no setting");
    page(1, 9, MISSION_TYRANT, 1); CHECK(!*unknown, "a mission's Tyrant: no setting");
    page(1, 5, ENEMY, 4);   // a change of the choice: the same defeats, read anew
    CHECK(has(unknown, "rect_TextParamTime02"), "4 of 10");
    enemies_option = 0;
    page(1, 5, ENEMY, 4); CHECK(!*unknown && has(shown, "mc_Addition/mc_AddSet01/rect_IconDevice"), "4 of 1: complete");
    enemies_option = 7;
    page(1, 5, ENEMY, 4); CHECK(has(unknown, "rect_TextParamTime02"), "a choice this build doesn't know: the table's");
    enemies_option = tyrants_option = -1;

    page(1, 5, ENEMY, 0);
    feature = 0;   // the mod switched off with icons still hidden
    page(1, 5, ENEMY, 0);
    CHECK(has(shown, "mc_Addition/mc_AddSet01/rect_IconDevice") && !*unknown && !*hidden, "off: the icons come back");
    page(1, 5, ENEMY, 0); CHECK(!calls, "off again: untouched");
    feature = 1;

    page(1, 3001, ENEMY, 0); CHECK(has(unknown, "rect_TextParamExp02"), "an id past the records: 0 defeats");
    *(uint64_t *)(void *)game_data_pointer = 0;
    page(1, 5, ENEMY, 9); CHECK(has(unknown, "rect_TextParamExp02"), "no game data: 0 defeats");
    *(uint64_t *)(void *)(pane + 0xe0) = 0;
    page(1, 5, ENEMY, 0); CHECK(!calls, "no stages table: untouched");

    printf("enemy index: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}

// Enemy Index entries that fill in by defeats, as in the original release, a feature a mod switches on
// (docs/enemy-index-stages.md).
//
// The original release showed an enemy's entry in steps: some fields at the first encounter, others after one, two or
// three defeats. The Definitive Edition shows everything at the first encounter, but it kept both halves of the system:
//  - the game data still counts the defeats of each entry, in a 12 byte record per BTL_EnBook id (+0 u8 state: 0 not
//    met, 1 new, 2 looked at; +4 u32 defeats; +8 u32 losses), and
//  - BTL_EnBookOpen still says how many defeats each field asks for: a row for ordinary enemies, one for Tyrants and
//    one for bosses (the last two are alike). The game loads the table and never reads it.
// With the feature on, each field whose number is above the entry's defeats gets the game's own "???" right after the
// game drew the page. Nothing is written to the game data, so switching the mod off shows every entry as before, and an
// existing save starts from the defeats it already counted.
//
// Materials have no column: they ask for the row's highest number, so they come with the last of the other fields.
//
// The mod's options "enemies" and "tyrants" (Classic: Enemy Index feeds them from its settings page) pick the defeats an
// ordinary enemy and a Tyrant take. The choice that is the original's leaves the numbers to the game's table, so a mod that
// changes the table still counts; the others have numbers of their own. Bosses and the other special entries always go by
// the table, one defeat: most of them can't be fought again, so a higher number would leave them unfinished for good.
//
// Cost: nothing until an entry is picked in the Enemy Index; then a look at the mods for each of the two pages, and with
// the feature on up to about 90 calls into the game (table reads and text), once per pick.
#include "enemy_index.h"
#include "host.h"
#include "mod_state.h"
#include <stdio.h>
#include <string.h>

#define MAIN 0x7000000000ull
#ifndef ENEMY_INDEX_GAME_DATA            // the unit check has its own
#define ENEMY_INDEX_GAME_DATA (MAIN + 0x1dc1408)   // the game data object's pointer
#endif
#define RECORDS 0xa0754                 // the game data + this: the entries' records
#define RECORD_SIZE 12
#define RECORD_DEFEATS 4
#define RECORD_LAST 3000                // the game's own bound on an entry id
#define F_CELL (MAIN + 0x3ddbcc)        // x0 = table, x1 = column name, w2 = row -> the cell
#define F_SET_STRING (MAIN + 0x55f448)  // x0 = layout, x1 = node name, x2 = C string: the node's text
#define F_SET_TEXT (MAIN + 0x55f4b8)    // x0 = layout, x1 = node name, x2 = {text table, row}: the same from a table
#define F_SHOW (MAIN + 0x55f2c8)        // x0 = layout, x1 = node name, w2 = 1 show, 0 hide
#define PANE_ENEMIES 0x70               // the pane + this: CHR_EnList
#define PANE_STAGES 0xe0                // BTL_EnBookOpen
#define PANE_UNKNOWN 0x130              // {text table, row} of the game's "???"
#define MATERIALS 8                     // mc_AddSet01..08

enum { ROW_ENEMY = 1, ROW_TYRANT = 2, ROW_BOSS = 3 };

// What the options pick, by the order of the settings page's choices: the defeats of a field's step 1, 2 and 3.
static const uint8_t choices[][3] = {{1, 1, 1}, {1, 2, 3}, {1, 3, 10}};
enum { CHOICE_ENEMY = 1, CHOICE_TYRANT = 0 };   // the original's own: the game's table says the same

// A field: its page, its step in choices (0: only the table's number) and column, the node that gets "???" and the nodes
// of a range ("1 - 10") that are emptied.
typedef struct { int page, step; const char *column, *unknown, *empty[2]; } Field;
#define STAT(column, row, step) {2, step, column, "mc_PramRow" row "/rect_TextParam01b", \
                                 {"mc_PramRow" row "/rect_TextParam01a", "mc_PramRow" row "/rect_TextParam01Hyphen"}}
#define RESIST(row) {2, 2, "oResist", "mc_ElementRow" row "/mc_Row/rect_TextValue", {NULL, NULL}}
static const Field fields[] = {
    {1, 0, "oLv", "rect_TextParamLv01", {"rect_TextParamLv02", "rect_TextParamLvHyphen"}},   // as for an unmet entry
    {1, 0, "oPlace", "rect_TextParamLocation", {NULL, NULL}},
    {1, 3, "oTime", "rect_TextParamTime02", {"rect_TextParamTime01", "rect_TextParamTimeHyphen"}},
    {1, 3, "oWeather", "rect_TextParamWeather", {NULL, NULL}},
    {1, 1, "oExp", "rect_TextParamExp02", {"rect_TextParamExp01", "rect_TextParamExpHyphen"}},
    STAT("oKMei", "01", 2), STAT("oKakuto", "02", 2), STAT("oSMei", "03", 2), STAT("oSyageki", "04", 2),
    STAT("oHp", "05", 1), STAT("oSen", "06", 2), STAT("oEva", "07", 2),
    RESIST("01"), RESIST("02"), RESIST("03"), RESIST("04"), RESIST("05"), RESIST("06"),
};

// A guest call in the middle of the pane's function: every register is kept, and the callee's frames go well below the
// function's own.
static uint64_t inside(Cpu *c, uint64_t sp, uint64_t fn, uint64_t a0, const char *name, uint64_t a2) {
    uint64_t x[32], keep_sp = c->sp, nzcv = c->nzcv;
    __uint128_t v[32];
    _Static_assert(sizeof x <= sizeof c->x && sizeof v == sizeof c->v, "the register file");
    memcpy(x, c->x, sizeof x);
    memcpy(v, c->v, sizeof v);
    c->sp = (sp - 0x400) & ~15ull;
    uint64_t r = rt_call(c, fn, 3, a0, (uint64_t)(uintptr_t)name, a2);
    memcpy(c->x, x, sizeof x);
    memcpy(c->v, v, sizeof v);
    c->sp = keep_sp;
    c->nzcv = nzcv;
    return r;
}

static uint32_t cell(Cpu *c, uint64_t sp, uint64_t table, const char *column, uint32_t row) {
    return (uint32_t)inside(c, sp, F_CELL, table, column, row) & 0xff;
}

// The numbers the mod's option key picks, or NULL for the table's: no such option, one out of range, or the original's choice.
static const uint8_t *chosen(const char *key, int original) {
    double v = 0;
    if (mod_state_option(ENEMY_INDEX_FEATURE, key, &v, 1) != 1) return NULL;
    for (int i = 0; i < (int)(sizeof choices / sizeof *choices); i++)
        if (v == i) return i == original ? NULL : choices[i];
    return NULL;
}

// The defeats a field asks for.
static uint32_t asks(Cpu *c, uint64_t sp, uint64_t stages, const Field *f, uint32_t row, const uint8_t *own) {
    return own && f->step ? own[f->step - 1] : cell(c, sp, stages, f->column, row);
}

static uint32_t defeats_of(uint32_t entry) {
    uint64_t data = LD64(ENEMY_INDEX_GAME_DATA);
    return data && entry <= RECORD_LAST ? LD32(data + RECORDS + entry * RECORD_SIZE + RECORD_DEFEATS) : 0;
}

void enemy_index_page(Cpu *c, uint64_t sp, int page, uint64_t layout, uint64_t pane, uint32_t entry, uint32_t enemy) {
    static int icons_hidden;   // a material's icon stays hidden until it is shown again: the game never hides one
    int on = mod_state_feature(ENEMY_INDEX_FEATURE, NULL, 0);
    if (!on && !(icons_hidden && page == 1)) return;
    uint64_t enemies = LD64(pane + PANE_ENEMIES), stages = LD64(pane + PANE_STAGES);
    if (!enemies || !stages) return;
    enemy &= 0xffff;
    uint32_t defeats = defeats_of(entry & 0xffff), row = ROW_ENEMY, last = 0;
    const int special = cell(c, sp, enemies, "Flag(mBoss)", enemy) || cell(c, sp, enemies, "Flag(enBook)", enemy);
    if (cell(c, sp, enemies, "Flag(Named)", enemy)) row = ROW_TYRANT;
    else if (special) row = ROW_BOSS;
    // one Tyrant is a special entry too, met only in a mission: it keeps the table's number
    const uint8_t *own = !on || special ? NULL
                       : row == ROW_TYRANT ? chosen("tyrants", CHOICE_TYRANT) : chosen("enemies", CHOICE_ENEMY);

    const uint64_t empty = (uint64_t)(uintptr_t)"", unknown = pane + PANE_UNKNOWN;
    for (size_t i = 0; on && i < sizeof fields / sizeof *fields; i++) {
        const Field *f = &fields[i];
        if (f->page != page || asks(c, sp, stages, f, row, own) <= defeats) continue;
        for (int k = 0; k < 2; k++)
            if (f->empty[k]) inside(c, sp, F_SET_STRING, layout, f->empty[k], empty);
        inside(c, sp, F_SET_TEXT, layout, f->unknown, unknown);
        if (!strcmp(f->column, "oWeather")) inside(c, sp, F_SHOW, layout, "rect_IconWeather", 0);
    }
    if (page != 1) return;

    for (size_t i = 0; on && i < sizeof fields / sizeof *fields; i++) {   // the highest number of both pages' fields
        uint32_t n = asks(c, sp, stages, &fields[i], row, own);
        if (n > last) last = n;
    }
    int hide = on && defeats < last;
    for (int i = 1; (hide || icons_hidden) && i <= MATERIALS; i++) {
        char node[64];
        snprintf(node, sizeof node, "mc_Addition/mc_AddSet%02d/rect_IconDevice", i);
        inside(c, sp, F_SHOW, layout, node, !hide);
        if (!hide) continue;
        snprintf(node, sizeof node, "mc_Addition/mc_AddSet%02d/rect_TextMaterial", i);
        inside(c, sp, F_SET_TEXT, layout, node, unknown);
    }
    icons_hidden = hide;
}

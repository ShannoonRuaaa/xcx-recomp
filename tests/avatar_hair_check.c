// runtime/avatar_hair.c and runtime/creator_ui.c on a made-up creator UI object, grid, category list, skeletons and hair
// models, and the fit in the field on a made-up game data object and model controllers (tests/avatar_hair_check.py).
// Guest addresses are host addresses, so every game object is a host buffer; the game data pointer is mapped at its real
// address. With the argument "off" (XCX_HAIR_FIT=0 set by the caller) only the fit's off switch is checked.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "avatar_beard.h"
#include "avatar_beard_fit.h"
#include "avatar_hair.h"
#include "cfg.h"
#include "creator_fit.h"
#include "creator_ui.h"
#include "flag_store.h"
#include "host.h"
#include "player_model.h"
#include "plat_mutex_check.h"
#include "platform/platform.h"
#include "test_hooks.h"

static uint64_t ticks;
uint64_t frame_step_ticks(void) { return ticks; }
static int logs, kept_logs, skin_logs;   // every line, the "skeleton kept" ones (one per skeleton the pose hook keeps), the "skin ... is" ones
void rt_log(const char *fmt, ...) { logs++, kept_logs += strstr(fmt, "skeleton kept") != NULL, skin_logs += strstr(fmt, "skin %#llx is ") != NULL; }
const char *cfg_get(const char *name) { return getenv(name); }
int g_test_hooks;
int test_key_set(const char *name) { return !strcmp(name, "XCX_HAIR_TRACE"); }   // the field's trace is on: its skin lines count decisions
static int ui_page_gone;   // the page of the UI object's state word is given back (the creator closed)
// runtime/creator_ui.c hands each update to runtime/avatar_beard.c too (tests/avatar_beard_check.c covers it).
void avatar_beard_tick(uint64_t ui) { (void)ui; }
// runtime/avatar_beard_fit.c (the values mode of tests/avatar_beard_check.c covers it): one head, and what it was asked.
uint32_t avatar_beard_fit_heads;
static uint64_t beard_head;
static uint32_t beard_asked, beard_bone;
int avatar_beard_fit_ibind(__uint128_t m[4], uint64_t skin, uint32_t bone) {
    beard_asked++, beard_bone = bone;
    if (skin != beard_head) return 0;
    m[3] = 0;
    return 1;
}

// runtime/creator_fit.c (tests/creator_fit_check.c covers it): the values of one hairstyle on one face.
static struct { uint32_t face, item; CreatorFit v; } valued;   // item 0: none
static uint32_t value_changes;
int creator_fit_get(uint32_t face, uint32_t item, CreatorFit *out) {
    int has = valued.item && valued.face == face && valued.item == item;
    *out = has ? valued.v : (CreatorFit){100, 0, 0, 0, 0};
    return has;
}
uint32_t creator_fit_changes(void) { return value_changes; }
int creator_fit_any(void) { return valued.item != 0; }
static void values(uint32_t face, uint32_t item, int size, int x, int y, int z, int tilt) {   // item 0 takes them out
    valued.face = face, valued.item = item, value_changes++;
    valued.v = (CreatorFit){(int16_t)size, (int16_t)x, (int16_t)y, (int16_t)z, (int16_t)tilt};
}

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define A(p) ((uint64_t)(uintptr_t)(p))
static _Alignas(16) uint8_t ui[CREATOR_UI_CHAR + 0x10];
static _Alignas(16) uint8_t grid[0x900], other_grid[16], cats[0x4b0];

int plat_mem_state(uint64_t addr, uint64_t limit, uint64_t *end) {
    *end = limit;
    // the state word's page, not the object's first: ui is only 16-byte aligned, so the word may lie on the next page
    return ui_page_gone && addr == ((A(ui) + CREATOR_UI_STATE) & ~0xfffull) ? PLAT_MEM_FREE : PLAT_PROT_RW;
}

// runtime/memory.c reads a mapped page of the alias region; a controller in gone[] stands for one whose pages are not.
static uint64_t gone;
int mem_alias_read(uint64_t a, void *out, size_t n) {
    if (gone && a >= gone && a < gone + 0x1000) return 0;
    memcpy(out, (const void *)(uintptr_t)a, n);
    return 1;
}
// runtime/player_model.c: the answer for each controller, by address; every other one is not the player's.
static struct { uint64_t ctl; int answer; } answers[32];
static int questions;
static uint64_t watched, watched_at[16];   // the ticks at which the controller watched was asked about
static int watched_n;
static uint64_t interrupted;               // while this controller is asked about, the game's thread does interrupt()
static void (*interrupt)(void);
int player_model_is_players(uint64_t ctl) {
    questions++;
    if (ctl == watched && watched_n < 16) watched_at[watched_n++] = ticks;
    int a = PLAYER_MODEL_NO;
    for (int i = 0; i < 32; i++)
        if (answers[i].ctl == ctl) a = answers[i].answer;
    if (interrupted && ctl == interrupted) interrupted = 0, interrupt();
    return a;
}
static void answer(uint64_t ctl, int a) {
    for (int i = 0; i < 32; i++)
        if (answers[i].ctl == ctl || !answers[i].ctl) {
            answers[i].ctl = ctl, answers[i].answer = a;
            return;
        }
}

// runtime/mod_state.c: whether a mod names the feature. rt_call: the game's getters of a ResourceID and of a base
// face, the only calls the hooks make; it leaves the registers it may change changed.
static int feature_on = 1, feature_asked;
int mod_state_feature(const char *feature, char *owner, size_t cap) {
    (void)owner, (void)cap;
    feature_asked += !strcmp(feature, AVATAR_HAIR_FEATURE);
    return feature_on;
}
static uint32_t res_of(uint32_t row) {   // as the game's table: male and female ranges, one ResourceID a row
    if (row <= 56) return 72 + row;
    if (row <= 113) return 212 + row;
    return row >= 137 ? 230 + row : row == 133 ? 375 : 226 + row;
}
static int getter_calls;
static uint32_t table_face(uint32_t row);   // the face the game's table has the row on
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list ap;
    va_start(ap, n);
    uint64_t handle = va_arg(ap, uint64_t);
    va_end(ap);
    if (n != 1 || (c->sp & 15)) abort();
    memset(c->x, 0xa5, sizeof c->x), memset(c->v, 0xa5, sizeof c->v);
    c->nzcv = ~c->nzcv;
    if (fn == 0x70005464a0ull) return handle - 0x100;   // UI+0x7cc by value: BASE_OF below
    if (fn == 0x700054674cull) {   // the AvtChrID reader, its entry hook in front as in the game
        c->x[0] = handle;
        return avatar_hair_avt(c) ? c->x[0] : 0xabc0000u | table_face(*(const uint32_t *)(uintptr_t)handle);
    }
    if (fn != 0x70005466b4ull) abort();
    getter_calls++;
    return 0xabc0000u | res_of(*(const uint32_t *)(uintptr_t)handle);   // the callers use the low 16 bits
}

PlayerModelCounts player_model_counts(void) { PlayerModelCounts c = {0}; return c; }   // the trace's holder-search line
static void answers_reset(void) { memset(answers, 0, sizeof answers); }

static void put16(uint8_t *at, uint16_t v) { memcpy(at, &v, 2); }
static void put32(uint8_t *at, uint32_t v) { memcpy(at, &v, 4); }
static void put64(uint8_t *at, uint64_t v) { memcpy(at, &v, 8); }
static uint32_t get32(uint64_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }
static uint64_t get64(uint64_t a) { uint64_t v; memcpy(&v, (const void *)(uintptr_t)a, 8); return v; }
static uint16_t get16(uint64_t a) { uint16_t v; memcpy(&v, (const void *)(uintptr_t)a, 2); return v; }
static void set_face(uint32_t face) { put32(ui + CREATOR_UI_FACE, face); }

// The record loader's entry hook: from the constructor (a creator opens) or a later apply, with the UI's word for a base face
// and an avatar record with a hairstyle's ResourceID. The record's own face word is a model row and not in the order of the
// creator's faces, so it holds another face here. Every register must come back as it was.
static uint8_t rec[0x94];
#define BASE_OF(face) (0x100 + (face))
static void loader(int opens, uint32_t face, uint32_t res) {
    static Cpu c, was;
    memset(&c, 0x3c, sizeof c);
    put32(ui + 0x7cc, BASE_OF(face)), put16(rec + 0x44, (uint16_t)(58 + (face + 3) % 14)), put16(rec + 0x46, (uint16_t)res);
    c.x[0] = A(ui), c.x[1] = A(rec), c.x[30] = opens ? 0x70007683f8ull : 0x700076ab14ull;
    c.sp = 0x10000;
    was = c;
    avatar_hair_loaded(&c);
    CHECK(!memcmp(c.x, was.x, sizeof c.x) && !memcmp(c.v, was.v, sizeof c.v) && c.sp == was.sp && c.nzcv == was.nzcv,
          "the record loader's hook changed a register");
}

static int male_row(uint32_t r) { return (r >= 1 && r <= 56) || (r >= 134 && r <= 136); }
static int female_row(uint32_t r) { return (r >= 57 && r <= 113) || r == 133 || (r >= 137 && r <= 141); }

// The AvtChrID reader's hook for one row: the answer it leaves in x0, or -1 when the reader runs on.
static int64_t avt(uint32_t row) {
    uint32_t handle = row;
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(&handle);
    return avatar_hair_avt(&c) ? (int64_t)c.x[0] : -1;
}

// The set-cursor's hook for one call: the scroll flag it leaves; *item gets the item it leaves.
static uint32_t setcursor_at(void *g, uint32_t item_in, uint32_t flag, uint32_t *item) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(g);
    c.x[1] = item_in;
    c.x[2] = flag;
    avatar_hair_setcursor(&c);
    if (item) *item = (uint32_t)c.x[1];
    return (uint32_t)c.x[2];
}
static uint32_t setcursor(void *g, uint32_t flag) { return setcursor_at(g, 40, flag, NULL); }

// ---- the grid: the game builds one 12-byte item per listed row, in row order, flags = the gender word
static uint8_t items[160 * 12];
static uint32_t n_items;
static void build_items(uint32_t gender_word) {
    n_items = 0;
    for (uint32_t r = 1; r <= 141; r++) {
        if (!male_row(r) && !female_row(r)) continue;
        uint8_t *it = items + 12 * n_items++;
        memset(it, 0, 12);
        put16(it, 5);
        put32(it + 4, r);
        put16(it + 8, (uint16_t)gender_word);
    }
    put64(grid + 0x850, A(items));
    put64(grid + 0x858, A(items + 12 * n_items));
}
static uint32_t item_row(uint32_t i) { return get32(A(items) + 12 * i + 4); }
static uint32_t item_flags(uint32_t i) { return get16(A(items) + 12 * i + 8); }
static uint32_t row_order_pos(uint32_t row) {   // the record loader's position: among the listed rows, in row order
    uint32_t p = 0;
    for (uint32_t r = 1; r < row; r++) p += male_row(r) || female_row(r);
    return p;
}

static void check_grid(uint32_t face) {
    int fem = face >= 7;
    put32(ui + CREATOR_UI_GENDER, (uint32_t)fem);
    build_items((uint32_t)fem);
    uint32_t worn = fem ? 100 : 30, other = fem ? 40 : 133;
    put32(ui + CREATOR_UI_POSITION, row_order_pos(worn));
    loader(0, 14, 0);
    uint32_t pos = (uint32_t)avatar_hair_items(A(ui), row_order_pos(worn));
    uint32_t own_n = fem ? 63 : 59;
    CHECK(n_items == 122, "face %u: %u items", face, n_items);
    for (uint32_t i = 0; i < n_items; i++) {
        uint32_t r = item_row(i);
        int own = fem ? female_row(r) : male_row(r);
        CHECK(own == (i < own_n), "face %u: item %u (row %u) out of the gender order", face, i, r);
        if (i + 1 < n_items && (i + 1 != own_n)) CHECK(item_row(i + 1) > r, "face %u: items %u and %u not in row order", face, i, i + 1);
        CHECK(item_flags(i) == (own ? (uint32_t)fem : (uint32_t)!fem), "face %u: item %u (row %u) flags %u", face, i, r, item_flags(i));
    }
    CHECK(item_row(pos) == worn, "face %u: the loader's worn row %u is at item %u (row %u)", face, worn, pos, item_row(pos));
    CHECK(get32(A(ui) + CREATOR_UI_POSITION) == pos, "face %u: the position word is not the grid's", face);

    // a pick stores the grid's position; the next build finds the picked row from it
    uint32_t pick_at = 0;
    while (item_row(pick_at) != other) pick_at++;
    put32(ui + CREATOR_UI_POSITION, pick_at);
    avatar_hair_picked(A(ui), other);
    build_items((uint32_t)fem);
    pos = (uint32_t)avatar_hair_items(A(ui), pick_at);
    CHECK(item_row(pos) == other, "face %u: picked row %u came back at item %u (row %u)", face, other, pos, item_row(pos));

    // after a loader run the word counts in row order again
    put32(ui + CREATOR_UI_POSITION, row_order_pos(worn));
    loader(0, 14, 0);
    build_items((uint32_t)fem);
    pos = (uint32_t)avatar_hair_items(A(ui), row_order_pos(worn));
    CHECK(item_row(pos) == worn, "face %u: after a loader run row %u came back at item %u (row %u)", face, worn, pos, item_row(pos));

    // a pick, then the record loader's run (an apply writes the word in row order) and a reopened grid whose items are
    // still in the grid's order: the word is put back in the grid's order
    avatar_hair_picked(A(ui), other);
    put32(ui + CREATOR_UI_POSITION, row_order_pos(other));
    loader(0, 14, 0);
    for (uint32_t i = 0; i < n_items; i++) put16(items + 12 * i + 8, 0x7f);
    pos = (uint32_t)avatar_hair_items(A(ui), row_order_pos(other));
    CHECK(item_row(pos) == other && get32(A(ui) + CREATOR_UI_POSITION) == pos, "face %u: reopened grid: row %u at item %u (row %u)", face, other, pos, item_row(pos));
    CHECK(item_row(0) == (fem ? 57u : 1u) && item_flags(0) == (uint32_t)fem && item_flags(n_items - 1) == (uint32_t)!fem, "face %u: reopened grid: order or flags changed", face);

    // the same without the item loop: the reopened grid's set-cursor gets the loader's word
    avatar_hair_picked(A(ui), other);
    put32(ui + CREATOR_UI_POSITION, row_order_pos(other));
    loader(0, 14, 0);
    uint32_t item;
    setcursor_at(grid, row_order_pos(other), 0, &item);
    CHECK(item_row(item) == other && get32(A(ui) + CREATOR_UI_POSITION) == item, "face %u: set-cursor after a loader run: row %u at item %u (row %u)", face, other, item, item_row(item));
    setcursor_at(grid, 3, 0, &item);
    CHECK(item == 3, "face %u: a cursor move was changed to item %u", face, item);

    // items in neither order, or not the full list, are left alone
    build_items((uint32_t)fem);
    put32(items + 4, 2), put32(items + 16, 1);
    CHECK(avatar_hair_items(A(ui), 7) == 7 && item_row(0) == 2, "face %u: a shuffled grid was changed", face);
    build_items((uint32_t)fem);
    put64(grid + 0x858, A(items + 12 * (n_items - 1)));
    CHECK(avatar_hair_items(A(ui), 7) == 7 && item_row(0) == 1, "face %u: a short grid was changed", face);
}

// ---- the category list: 36-byte items, the Style row (kind 6) shows the worn hairstyle (icon kind 5)
static void check_cats(uint32_t face) {
    int fem = face >= 7;
    put32(ui + CREATOR_UI_GENDER, (uint32_t)fem);
    static const struct { uint16_t kind, icon; uint32_t row; } rows[] = {{6, 5, 30}, {7, 0, 100}, {10, 5, 100}, {6, 5, 100}, {6, 5, 120}};
    uint8_t *it = cats + 0x10;
    put64(cats + 0x498, A(it));
    put64(cats + 0x4a0, A(it + 36 * 5));
    for (int i = 0; i < 5; i++) {
        memset(it + 36 * i, 0, 36);
        put32(it + 36 * i + 4, rows[i].row);
        put16(it + 36 * i + 0xa, rows[i].kind);
        put16(it + 36 * i + 0xc, rows[i].icon);
        it[36 * i + 0xe] = (uint8_t)fem;
    }
    avatar_hair_cats(A(ui));
    uint8_t want[5] = {(uint8_t)fem, (uint8_t)fem, (uint8_t)fem, (uint8_t)fem, (uint8_t)fem};
    want[fem ? 0 : 3] = (uint8_t)!fem;   // the Style row of the other gender's hairstyle
    for (int i = 0; i < 5; i++) CHECK(it[36 * i + 0xe] == want[i], "face %u: category item %d flags %u", face, i, it[36 * i + 0xe]);
    // An end pointer far past the list is not a category list: nothing is read or written, so the items keep their flags
    // and an item-shaped Style row right after the list stays as it is.
    for (int i = 0; i < 5; i++) it[36 * i + 0xe] = (uint8_t)fem;
    uint8_t *past = it + 36 * 5;
    memset(past, 0, 36);
    put32(past + 4, fem ? 30 : 100), put16(past + 0xa, 6), put16(past + 0xc, 5), past[0xe] = 0x5a;
    uint8_t before[0x498];
    memcpy(before, cats, sizeof before);
    put64(cats + 0x4a0, A(it) + 36u * 100000u);
    avatar_hair_cats(A(ui));
    CHECK(!memcmp(before, cats, sizeof before), "face %u: a list past the cap was written to", face);
}

// ---- the fit: two skeletons and hair models made of translations only
#define RIG_BONES 120
typedef struct { const char *name; int parent; double x, y, z; } BoneDef;   // world positions
enum { HEAD = 1, FRONT, SIDE, TAIL };
static const double head_y[2] = {1.608, 1.643};
static BoneDef bones(int g, int i) {
    double h = head_y[g], up = g ? 0.0 : 0.05;   // the hair bones sit higher on the male skeleton
    switch (i) {
    case 0: return (BoneDef){"JU_root", -1, 0, 0, 0};
    case HEAD: return (BoneDef){"JU_head", 0, 0, h, 0};
    case FRONT: return (BoneDef){"DJ_hairF01", HEAD, 0, h + 0.10 + up, 0.08};
    case SIDE: return (BoneDef){"DJ_hairSL01", HEAD, 0.07, h + 0.06 + up, 0};
    default: return (BoneDef){NULL, 0, 0, 0.01 * i, 0};
    }
}
static uint8_t *make_rig_head(int g, double head) {
    uint8_t *r = calloc(1, 0x10000);
    uint32_t parents = 0x100, names = 0x400, locals = 0x1000, strings = 0x4000;
    put16(r, 0x4342);
    put32(r + 0x50, parents), put32(r + 0x58, RIG_BONES), put32(r + 0x60, names), put32(r + 0x70, locals);
    for (int i = 0; i < RIG_BONES; i++) {
        BoneDef b = bones(g, i), p = b.parent >= 0 ? bones(g, b.parent) : (BoneDef){0, 0, 0, 0, 0};
        put16(r + parents + 2 * i, (uint16_t)(int16_t)b.parent);
        put32(r + names + 16 * i, strings);
        if (b.name) strcpy((char *)r + strings, b.name);
        else snprintf((char *)r + strings, 16, "JU_bone%03d", i);
        strings += 16;
        float l[12] = {(float)(b.x - p.x), (float)(b.y - p.y), (float)(b.z - p.z), 0, 0, 0, 0, 1, 1, 1, 1, 0};
        if (i == HEAD) l[1] = (float)head;
        memcpy(r + locals + 48 * i, l, sizeof l);
    }
    return r;
}
static uint8_t *make_rig(int g) { return make_rig_head(g, head_y[g]); }

// Gives a skin a model file: the header's third word says where the bounding box is, and id is the box's first word, so two skins
// are of the same file when their ids are the same.
static void model_file(uint8_t *skin, uint32_t id) {
    static _Alignas(16) uint8_t files[16][0x60];
    if (id >= 16) {
        printf("fatal no model file %u\n", id);
        exit(2);
    }
    put32(files[id], 0x4d584d44), put32(files[id] + 8, 0x40), put32(files[id] + 0x40, id);
    put64(skin + 0x40, A(files[id]));
}

// A skin of a model whose bones are the listed bones of gender g's skeleton (plus one bone no skeleton has), each bound
// with the inverse of its world position there. A head model lists FC_face too.
static uint8_t *make_skin(int g, int head_model, uint8_t **table) {
    static const int list[] = {HEAD, FRONT, SIDE};
    uint8_t *tbl = calloc(1, 0x2000), *skin = calloc(1, 0x200);
    uint32_t strings = 0x1000;
    int k = 0;
    for (; k < 3 + 1 + head_model; k++) {
        uint8_t *el = tbl + 0xb8 * k;
        BoneDef b = k < 3 ? bones(g, list[k]) : k == 3 ? (BoneDef){"DJ_hairT99", HEAD, 0, head_y[g] - 0.2, -0.1} : (BoneDef){"FC_face", HEAD, 0, head_y[g], 0.1};
        put32(el, strings);
        strcpy((char *)tbl + strings, b.name);
        strings += 16;
        float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, (float)-b.x, (float)-b.y, (float)-b.z, 1};
        memcpy(el + 0x38, m, sizeof m);
    }
    put64(skin + 0x130, A(tbl));
    model_file(skin, 0);
    *table = tbl;
    return skin;
}
static uint64_t elem(uint8_t *tbl, int k) { return A(tbl + 0xb8 * k); }

// The palette builder's hook on one bone: the matrix it leaves (from the element's own).
static void ibind(uint8_t *skin, uint64_t el, float out[16]) {
    __uint128_t m[4];
    memcpy(m, (const void *)(uintptr_t)(el + 0x38), sizeof m);
    // as the site does (recomp/avatar_hair.py IBIND)
    if (avatar_hair_binds()) avatar_hair_ibind(m, A(skin), el, (uint32_t)((el - get64(A(skin + 0x130))) / 0xb8));
    memcpy(out, m, sizeof m);
}
static int unchanged(uint8_t *skin, uint64_t el) {
    float m[16];
    ibind(skin, el, m);
    return !memcmp(m, (const void *)(uintptr_t)(el + 0x38), sizeof m);
}
// diag(s) with translation t, within a tenth of a millimeter
static int is_scale_shift(const float m[16], double s, double tx, double ty, double tz) {
    double want[16] = {s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, tx, ty, tz, 1};
    for (int i = 0; i < 16; i++) if (fabs(m[i] - want[i]) > 1e-4) return 0;
    return 1;
}

static void pose(uint8_t *rig) {
    static _Alignas(16) uint8_t chr[0x308], skin[0x48], data[4];
    uint64_t sp = A(skin);
    put32(data, 0x4d584d44);
    put64(skin + 0x40, A(data));
    put64(chr + 0x300, A(rig));
    avatar_hair_pose(A(&sp), A(chr));
}

// The hairstyle on show: the grid's cursor on row while the grid has the focus.
static void show(uint32_t face, uint32_t row) {
    set_face(face);
    put32(ui + CREATOR_UI_GENDER, face >= 7);
    build_items(face >= 7);
    loader(0, 14, 0);
    avatar_hair_items(A(ui), 0);
    put16(ui + CREATOR_UI_TAB, CREATOR_TAB_HAIR), put32(ui + CREATOR_UI_CATEGORY, 0), put32(ui + CREATOR_UI_FOCUS, 1);
    uint32_t i = 0;
    while (item_row(i) != row) i++;
    put32(grid + 0xc, i);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(ui);
    creator_ui_tick(&c);
    avatar_hair_tick(A(ui));
}

static void check_fit(void) {
    uint8_t *rig[2] = {make_rig(0), make_rig(1)}, *ftbl, *mtbl, *htbl;
    uint8_t *fhair = make_skin(1, 0, &ftbl), *mhair = make_skin(0, 0, &mtbl), *head = make_skin(1, 1, &htbl);
    pose(rig[0]);
    pose(rig[1]);
    CHECK(kept_logs == 2, "%d skeletons kept, not the male and the female one", kept_logs);
    // a skeleton whose head joint height is NaN is no gender's body
    uint8_t *nan_rig = make_rig_head(0, NAN);
    pose(nan_rig);
    CHECK(kept_logs == 2, "a skeleton with a NaN head height was kept");

    // a male face with its own hairstyle on show: nothing to fit, every bone keeps its bind
    show(0, 30);
    for (int k = 0; k < 4; k++) CHECK(unchanged(fhair, elem(ftbl, k)), "male face, own hair on show: female hair bone %d changed", k);
    CHECK(!avatar_hair_binds(), "male face, own hair on show: the bind site calls its hook");

    // a female hairstyle on the male face: a female hair's bones take the male skeleton's binds
    show(0, 100);
    CHECK(avatar_hair_binds(), "male face, female hair on show: the bind site skips its hook");
    float m[16];
    double hm = head_y[0], hf = head_y[1];
    ibind(fhair, elem(ftbl, 1), m);   // the front bone: the male bind, no tune
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "front bone: %f %f %f", m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 2), m);   // a side lock: the male bind, 5 mm up and 4.3 cm back
    CHECK(is_scale_shift(m, 1, -0.07, -(hm + 0.11) + 0.005, -0.043), "side bone: %f %f %f", m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 0), m);   // the scalp cap: x1.06 about the head joint, 2.8 cm back
    CHECK(is_scale_shift(m, 1.06, 0, -1.06 * hm, -0.028), "cap bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 3), m);   // a bone no skeleton has: moves with the head joint
    CHECK(is_scale_shift(m, 1, 0, -(hf - 0.2) + hf - hm, 0.1), "tail bone: %f %f %f", m[12], m[13], m[14]);
    CHECK(unchanged(head, elem(htbl, 1)), "a head model's bone changed");
    CHECK(unchanged(mhair, elem(mtbl, 1)), "a male hair on the male face changed");

    // the feature off, the avatar wearing that hairstyle: its place counts the face's own rows and the kept one (1 to 8,
    // 100, 134), and it is fitted the same way
    feature_on = 0;
    Cpu tick;
    memset(&tick, 0, sizeof tick);
    tick.x[0] = A(ui);
    put32(ui + CREATOR_UI_FOCUS, 0);
    loader(1, 0, res_of(100));
    put32(ui + CREATOR_UI_POSITION, 8);
    creator_ui_tick(&tick), avatar_hair_tick(A(ui));
    ibind(fhair, elem(ftbl, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "off: the kept hairstyle's front bone: %f %f %f", m[12], m[13], m[14]);
    // the next creator, of an avatar with a hairstyle of its own: nothing is fitted
    loader(1, 0, res_of(3));
    put32(ui + CREATOR_UI_POSITION, 2);
    creator_ui_tick(&tick), avatar_hair_tick(A(ui));
    CHECK(unchanged(fhair, elem(ftbl, 1)), "off: a hair is fitted with nothing kept");
    feature_on = 1;
    loader(1, 0, res_of(100));
    show(0, 100);

    // back to a male hairstyle on the same face: a male hair is left alone, the female hair (by its shape) is still fitted
    show(0, 30);
    CHECK(unchanged(mhair, elem(mtbl, 0)) && unchanged(mhair, elem(mtbl, 2)), "a male hair changed after the female one");
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "the female hair lost its fit when its row left the screen");
    // another model loaded at the same addresses: a male hair's table in the female hair's place is judged afresh (its cap
    // keeps its own bind), not by the female hair's facts
    uint8_t saved[0x2000];
    memcpy(saved, ftbl, sizeof saved);
    CHECK(!unchanged(fhair, elem(ftbl, 0)), "the female hair's cap not fitted");
    memcpy(ftbl, mtbl, sizeof saved);
    CHECK(unchanged(fhair, elem(ftbl, 0)), "a male hair at the female hair's addresses took its fit");
    memcpy(ftbl, saved, sizeof saved);

    // a male hairstyle with a table entry on a female face: the female binds, then x1.12 about the middle of the skull,
    // 1.2 cm down and 4 mm forward (row 33)
    show(9, 33);
    ibind(mhair, elem(mtbl, 1), m);
    double hc = hf + 0.10;
    CHECK(is_scale_shift(m, 1.12, 0, -1.12 * hc + hc - 0.012 - (hf + 0.10), 0.004 - 0.08), "row 33 front bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    // one without an entry: the female binds only (row 40)
    show(9, 40);
    ibind(mhair, elem(mtbl, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hf + 0.10), -0.08), "row 40 front bone: %f %f %f", m[12], m[13], m[14]);

    // a face change forgets that a hairstyle of the other gender was on show
    show(12, 100);
    CHECK(unchanged(mhair, elem(mtbl, 1)), "a new face kept the other gender's fit before one was on show");

    // the creator gone: nothing is fitted
    show(3, 100);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "female hair on face 3 not fitted");
    put32(ui + CREATOR_UI_STATE, CREATOR_UI_QUESTION);
    ticks += CREATOR_UI_LIVE_TICKS;
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "question on screen: the female hair lost its fit");
    put32(ui + CREATOR_UI_STATE, 0);
    ticks += 1;
    CHECK(unchanged(fhair, elem(ftbl, 1)), "the creator gone: the female hair is still fitted");

    // with both skeletons kept and the creator closed, the pose hook does nothing: a changed male body is not read
    uint8_t *taller = make_rig_head(0, head_y[0] + 0.005);
    pose(taller);
    CHECK(kept_logs == 2, "the creator closed: the pose hook read a skeleton");
    // the close cleared the other gender's mark: a creator opened again on the same face with its own hairstyle on show
    // fits nothing, and the same other-gender hairstyle as before is fitted again
    ticks += 1;
    creator_ui_seen(A(ui));
    show(3, 30);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "reopened creator, own hairstyle: the female hair is fitted");
    show(3, 100);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "reopened creator: the female hair is not fitted");
    ticks += CREATOR_UI_LIVE_TICKS;
    CHECK(unchanged(fhair, elem(ftbl, 1)), "closed again: the female hair is still fitted");
    CHECK(!avatar_hair_binds(), "closed again: the bind site still calls its hook");
    ticks += 1;
    creator_ui_seen(A(ui));
    show(3, 100);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "reopened on the same face and hairstyle: the female hair is not fitted");
    // while the creator is up the pose hook reads again
    pose(taller);
    CHECK(kept_logs == 3, "creator up: the changed male body was not kept");
    // closed with no bind hook call in between: the pose hook clears the mark, so a creator opened again on the same face
    // with its own hairstyle on show fits nothing
    ticks += CREATOR_UI_LIVE_TICKS;
    pose(taller);
    ticks += 1;
    creator_ui_seen(A(ui));
    show(3, 30);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "closed, then only posed: the reopened creator fits the female hair");
    void *bufs[] = {rig[0], rig[1], nan_rig, taller, ftbl, mtbl, htbl, fhair, mhair, head};
    for (size_t i = 0; i < sizeof bufs / sizeof *bufs; i++) free(bufs[i]);
}

// ---- the field: the player's record in the game data object, and model controllers that hold skins

#define MAIN_BASE 0x7000000000ull
// AddressSanitizer keeps the game data pointer's address (in its shadow gap) for itself: built with it, the field's checks
// are left out, and a build without it runs them (tests/avatar_hair_check.py).
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define NO_FIELD 1
#endif
#endif
#ifndef NO_FIELD
#define NO_FIELD 0
#endif
static uint8_t *gd;   // the game data object; its pointer sits at main + GAME_DATA
static void map_game_data(void) {
    uint64_t at = (MAIN_BASE + GAME_DATA) & ~0xffffull;
#ifdef _WIN32
    void *p = VirtualAlloc((void *)(uintptr_t)at, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *p = mmap((void *)(uintptr_t)at, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) p = NULL;
#endif
    if (p != (void *)(uintptr_t)at) {
        printf("fatal cannot map the game data pointer's address\n");
        exit(2);
    }
    gd = calloc(1, 0x200);
    put64((uint8_t *)(uintptr_t)(MAIN_BASE + GAME_DATA), A(gd));
}
// The player's record: base face and hairstyle as rows of RSC_PcList (face 58 male, 65 female; hair 100 male, 232 female).
static void record(uint16_t face, uint16_t hair) {
    put16(gd + 0xf8 + 0x44, face), put16(gd + 0xf8 + 0x46, hair);
    ticks += 30;   // the field reads the record at most once every 30 ticks
}
// A model controller with flags (0xc the player's avatar or a male one, 0x14 another female avatar, 0x4 another model) whose first seven parts, 0x180
// bytes each, stand at the start of a block of 64: what follows them is another model's, as in the game. The eighth part, the
// hairstyle's Special piece, is the block's last. Part j holds a skin when
// its unit (+0xb0) does (+0x3e0).
typedef struct { uint8_t *ctl, *part, *units; } Ctl;
#define SPECIAL 63
// The runtime remembers controllers the game may have freed and reads them through mem_alias_read, so they come from a pool
// that stays: a freed one only loses its flags.
static Ctl make_ctl(uint32_t flags) {
    static _Alignas(16) uint8_t pool[512][0x300];
    static unsigned used;
    if (used == sizeof pool / sizeof *pool) {
        printf("fatal the controller pool is too small\n");
        exit(2);
    }
    Ctl c = {pool[used++], calloc(64, 0x180), calloc(64, 0x3e8)};
    put32(c.ctl + 0x2bc, flags);
    for (int k = 0; k < 8; k++) put64(c.ctl + 0x190 + 0x10 * k, A(c.part + 0x180 * (k < 7 ? k : SPECIAL)));
    return c;
}
static void hold(Ctl *c, int j, uint8_t *skin) {
    put64(c->part + 0xb0 + 0x180 * j, A(c->units + 0x3e8 * j));
    put64(c->units + 0x3e8 * j + 0x3e0, A(skin));
}
static void loop(Ctl *c) { avatar_hair_field_ctl(A(c->ctl)); }
// The game frees a model: its flags no longer say avatar. The hooks may still look at the address, which mem_alias_read answers
// for an unmapped page too, so the memory itself stays (reachable from freed).
static Ctl freed[512];
static void free_ctl(Ctl *c) {
    static size_t n;
    put32(c->ctl + 0x2bc, 0);
    if (n < sizeof freed / sizeof *freed) freed[n++] = *c;
}
// A skin of gender g's hair at the given place (so skins can sit side by side), with its own bone table.
static uint8_t *place_skin(uint8_t *at, int g, uint8_t **table) {
    uint8_t *tmp = make_skin(g, 0, table);
    memcpy(at, tmp, 0x200);
    free(tmp);
    return at;
}

// Makes a hair's bone table another file's: the tail bone's bind is cm centimeters further back.
static void other_file(uint8_t *tbl, int cm) {
    float z = 0.1f - 0.01f * (float)cm;
    memcpy(tbl + 0xb8 * 3 + 0x38 + 4 * 14, &z, 4);
}

static void check_field(void) {
    if (NO_FIELD) {
        printf("the field's checks left out: built with AddressSanitizer\n");
        return;
    }
    map_game_data();
    uint8_t *rig[2] = {make_rig(0), make_rig(1)};
    pose(rig[0]);
    pose(rig[1]);
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(creator_ui() == 0, "the creator is still up");
    // one block of skin objects, 0x300 apart as the game allocates skins
    uint8_t *block = calloc(1, 0x4000), *far_block = calloc(1, 0x4000), *ftbl, *ftbl2, *mtbl, *otbl, *ctbl, *ctbl2;
    uint8_t *fhair = place_skin(block, 1, &ftbl), *fhair2 = place_skin(block + 0x300, 1, &ftbl2);
    uint8_t *mhair = place_skin(block + 0x600, 0, &mtbl), *other = place_skin(far_block, 1, &otbl);
    uint8_t *copy_hair = place_skin(far_block + 0x2000, 1, &ctbl);
    memcpy(ctbl, ftbl, 0x2000);   // the copy's hair: the same file as the player's
    uint8_t *copy_other = place_skin(far_block + 0x3000, 1, &ctbl2);
    other_file(ctbl2, 1);
    Ctl player = make_ctl(0xc), hired = make_ctl(0xc), copy = make_ctl(0xc), npc = make_ctl(0x4);
    hold(&player, 6, fhair);
    // a companion's parts stand right after the player's: an avatar of the other gender, so its hair looks the same
    uint8_t *btbl, *beside = place_skin(far_block + 0x3800, 1, &btbl);
    other_file(btbl, 8);
    hold(&player, 7, beside);
    hold(&player, 41, beside);
    hold(&hired, 0, other);
    answer(A(player.ctl), PLAYER_MODEL_YES);
    answer(A(hired.ctl), PLAYER_MODEL_NO);
    answer(A(copy.ctl), PLAYER_MODEL_UNKNOWN);
    double hm = head_y[0];
    float m[16];

    // a male hairstyle on the male face: no question, nothing fitted
    record(58, 100);
    loop(&player), loop(&hired), loop(&npc);
    CHECK(questions == 0, "own-gender hairstyle: %d questions", questions);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "own-gender hairstyle: a hair was fitted");

    // a female hairstyle on the male face: the male avatars are asked, another model is not
    record(58, 232);
    loop(&player), loop(&hired), loop(&npc);
    CHECK(questions == 2, "female hairstyle: %d questions, not the two male avatars", questions);
    ibind(fhair, elem(ftbl, 1), m);   // the held mesh: male binds and the tune, as in the creator
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "field front bone: %f %f %f", m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 0), m);
    CHECK(is_scale_shift(m, 1.06, 0, -1.06 * hm, -0.028), "field cap bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    CHECK(unchanged(beside, elem(btbl, 1)), "the companion's hair, in the part after the player's, was fitted");
    CHECK(unchanged(fhair2, elem(ftbl2, 1)), "a hair of no kept model, next to the player's, was fitted");
    ticks += 30;   // a hair skin no controller held is asked again 30 ticks later
    CHECK(unchanged(beside, elem(btbl, 1)), "the companion's hair was fitted at the second ask");
    CHECK(unchanged(fhair2, elem(ftbl2, 1)), "a hair of no kept model, next to the player's, was fitted at the second ask");
    CHECK(unchanged(mhair, elem(mtbl, 1)), "a male hair next to the player's was fitted");
    CHECK(unchanged(other, elem(otbl, 1)), "the hired avatar's hair was fitted");

    // a hair the game puts in the player's part seconds after it is first drawn (after a map jump) is still found, also
    // one put there at +4000 ticks, after the asks at +30 ... +3840: the last ask is at +7200. One put there after that is
    // not. The palette builder draws each skin every few ticks.
    uint8_t *slow_block = calloc(1, 0x10000), *stbl, *stbl2, *stbl3;
    uint8_t *slow = place_skin(slow_block, 1, &stbl), *slow2 = place_skin(slow_block + 0x4000, 1, &stbl2);
    uint8_t *slow3 = place_skin(slow_block + 0x8000, 1, &stbl3);
    CHECK(unchanged(slow, elem(stbl, 1)) && unchanged(slow2, elem(stbl2, 1)) && unchanged(slow3, elem(stbl3, 1)), "hairs in no part were fitted");
    int drawn = 0;
    for (int t = 0; t < 8400; t += 10) {
        ticks += 10;
        if (t == 1000) hold(&player, 0, slow);
        if (t == 4000) hold(&player, 2, slow3);
        if (t == 7500) hold(&player, 1, slow2);
        int a = !unchanged(slow, elem(stbl, 1)), b = !unchanged(slow2, elem(stbl2, 1)), d = !unchanged(slow3, elem(stbl3, 1));
        if (t == 2000) CHECK(a, "a hair put in the player's part 1000 ticks late not fitted by +2000");
        if (t == 7210) CHECK(d, "a hair put in the player's part 4000 ticks late not fitted by +7210");
        if (t == 8390) CHECK(!b, "a hair put in the player's part after the asking stopped was fitted");
        drawn += a + b + d;
    }
    CHECK(drawn > 0, "no hair was fitted");
    for (int k = 0; k < 3; k++) put64(player.part + 0xb0 + 0x180 * k, 0);

    // a cutscene's copy (not known) wears the player's hairstyle: its hair of a file met on the player's model is fitted as
    // the player's, a hair of another file is not, and the palette builder does not ask about it
    loop(&copy);
    int q = questions;
    hold(&copy, 0, copy_hair);
    ibind(copy_hair, elem(ctbl, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "the copy's front bone: %f %f %f", m[12], m[13], m[14]);
    ibind(copy_hair, elem(ctbl, 0), m);
    CHECK(is_scale_shift(m, 1.06, 0, -1.06 * hm, -0.028), "the copy's cap bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    // the companion's copy stands right after the player's in a cutscene too
    uint8_t *mtbl2, *copy_beside = place_skin(far_block + 0x2800, 1, &mtbl2);
    other_file(mtbl2, 8);
    hold(&copy, 7, copy_beside);
    hold(&copy, 45, copy_beside);
    CHECK(unchanged(copy_beside, elem(mtbl2, 1)), "the companion's hair, in the part after the copy's, was fitted");
    // another avatar that is not known (a story character's copy) wears no file of the player's: not fitted
    Ctl unknown = make_ctl(0xc);
    answer(A(unknown.ctl), PLAYER_MODEL_UNKNOWN);
    loop(&unknown);
    hold(&unknown, 0, copy_other);
    CHECK(unchanged(copy_other, elem(ctbl2, 1)), "an unknown avatar's hair of another file was fitted");
    CHECK(questions == q + 1, "the palette builder asked about a controller (%d questions)", questions - q - 1);
    // the unknown avatar's hair next to the player's hair: still not the player's
    uint8_t *ntbl2, *copy_near = place_skin(block + 0x1200, 1, &ntbl2);
    other_file(ntbl2, 2);
    hold(&unknown, 1, copy_near);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "the player's hair is not fitted while copies are kept");
    CHECK(unchanged(copy_near, elem(ntbl2, 1)), "the unknown avatar's hair next to the player's hair was fitted");
    // the equipment screen's preview wears the player's file: fitted; a party member's preview another one: not
    Ctl preview = make_ctl(0xc);
    uint8_t *prev_block = calloc(1, 0x8000), *ptbl, *ptbl2;
    uint8_t *prev = place_skin(prev_block, 1, &ptbl), *prev_member = place_skin(prev_block + 0x4000, 1, &ptbl2);
    other_file(ptbl2, 4);
    answer(A(preview.ctl), PLAYER_MODEL_PREVIEW);
    loop(&preview);
    hold(&preview, 6, prev);
    CHECK(!unchanged(prev, elem(ptbl, 1)), "the preview's hair of the player's file was not fitted");
    hold(&preview, 6, prev_member);
    CHECK(unchanged(prev_member, elem(ptbl2, 1)), "the preview's hair of another file was fitted");
    answer(A(preview.ctl), PLAYER_MODEL_NO);   // the screen builds another model there: the place is given back
    loop(&preview);
    // the player's file on a model no kept controller holds (a hired avatar) keeps the game's bind
    CHECK(unchanged(other, elem(otbl, 1)), "the hired avatar's hair of the player's file was fitted");
    // the present's re-ask leaves it a copy
    ticks += 30;
    avatar_hair_present();
    CHECK(unchanged(copy_other, elem(ctbl2, 1)), "the present's re-ask fitted a copy that is still not known");
    CHECK(unchanged(copy_near, elem(ntbl2, 1)), "the present's re-ask fitted an unknown avatar's hair next to the player's");
    // the unknown avatar's loop asks again and the answer is now yes (its holder record is written): its hair is fitted
    answer(A(unknown.ctl), PLAYER_MODEL_YES);
    ticks += 30;
    loop(&unknown);
    ticks += 30;
    CHECK(!unchanged(copy_other, elem(ctbl2, 1)), "the copy known as the player's: its hair not fitted");

    // a controller whose pages are gone (freed) is passed over: a hair in its part is not fitted
    uint8_t *ltbl, *lone = place_skin(far_block + 0x1000, 1, &ltbl);
    gone = A(player.ctl);
    hold(&player, 5, lone);
    CHECK(unchanged(lone, elem(ltbl, 1)), "a gone controller's skin was fitted");
    gone = 0;
    put64(player.part + 0xb0 + 0x180 * 5, 0);
    // the game builds another model at the player's controller's address: dropped from the kept ones, so
    // neither its hair nor one the game puts where the player's hair was is taken for the player's
    put32(player.ctl + 0x2bc, 0x4);
    loop(&player);
    uint8_t *ntbl, *next_to = place_skin(block + 0xc00, 1, &ntbl);
    CHECK(unchanged(next_to, elem(ntbl, 1)), "a hair next to a dropped controller's was fitted");
    CHECK(unchanged(fhair, elem(ftbl, 1)), "the dropped controller's hair is still fitted");
    put32(player.ctl + 0x2bc, 0xc);
    loop(&player);

    // the creator up: its own fit runs, the field's does not
    creator_ui_seen(A(ui));
    show(0, 30);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "creator up with its own hairstyle: the field's hair was fitted");
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(creator_ui() == 0, "the creator is still up");
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "the creator closed: the field's fit did not come back");

    // the record's hairstyle back to a male one: nothing is fitted and the kept controllers are forgotten
    record(58, 100);
    loop(&player);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "own-gender hairstyle again: the hair is still fitted");
    q = questions;
    record(58, 232);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "female hairstyle again: fitted before a loop asked");
    loop(&player);
    CHECK(questions == q + 1 && !unchanged(fhair, elem(ftbl, 1)), "female hairstyle again: not asked or not fitted");
    // a clear followed by a bump is a new generation: an answer kept before the clear is not served again
    uint8_t *big = calloc(1, 0x40000), *gtbl, *gen_hair = place_skin(big + 0x20000, 1, &gtbl);
    record(58, 100), loop(&player), record(58, 232), loop(&player);
    hold(&player, 3, gen_hair);
    CHECK(!unchanged(gen_hair, elem(gtbl, 1)), "the generation test's hair of the player's model not fitted");
    put64(player.part + 0xb0 + 0x180 * 3, 0);
    record(58, 100), loop(&player), record(58, 232), loop(&player);
    CHECK(unchanged(gen_hair, elem(gtbl, 1)), "an answer kept before a clear was served in the new generation");

    // another hairstyle: the files met under the last one are not the player's any more. A copy drawn before the player's own
    // model is not fitted; once the player's model shows the file, the next ask (30 ticks on) fits it.
    uint8_t *etbl, *early = place_skin(big + 0x24000, 1, &etbl);
    Ctl first = make_ctl(0xc);
    answer(A(first.ctl), PLAYER_MODEL_UNKNOWN);
    record(58, 233);
    loop(&first);
    hold(&first, 6, early);
    CHECK(unchanged(early, elem(etbl, 1)), "a copy's hair met before the player's own was fitted");
    loop(&player);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "the next hairstyle: the player's hair not fitted");
    ticks += 30;
    CHECK(!unchanged(early, elem(etbl, 1)), "the copy's hair not fitted after the player's own was met");
    record(58, 232);
    loop(&player);

    // a model whose holder record is written later is a copy first, and the present's re-ask promotes it with no facial-hair
    // loop running at all (the loops stop a few ticks after a model load)
    uint8_t *late_tbl, *late_hair = place_skin(big + 0x28000, 1, &late_tbl);
    other_file(late_tbl, 3);   // a file not met on the player's model yet
    Ctl late = make_ctl(0xc);
    answer(A(late.ctl), PLAYER_MODEL_UNKNOWN);
    ticks += 30;
    loop(&late);
    hold(&late, 3, late_hair);
    // the loops are over: only the present's call runs. A copy that stays not known stays a copy, and is asked about at most
    // once every 30 ticks however often the present calls.
    avatar_hair_present();
    int q0 = questions;
    for (int k = 0; k < 29; k++) ticks += 1, avatar_hair_present();
    CHECK(questions == q0, "the present asked again within 30 ticks (%d questions)", questions - q0);
    ticks += 1;
    avatar_hair_present();
    CHECK(questions == q0 + 1, "the present did not ask once after 30 ticks (%d questions)", questions - q0);
    CHECK(unchanged(late_hair, elem(late_tbl, 1)), "a copy whose holder record is not written was fitted");
    answer(A(late.ctl), PLAYER_MODEL_YES);
    ticks += 30;
    avatar_hair_present();   // no loop of any controller runs
    CHECK(!unchanged(late_hair, elem(late_tbl, 1)), "a copy known as the player's model by the present's re-ask was not fitted");
    // the copy is the player's model now: nothing is kept as a copy, so the present asks no more
    q0 = questions;
    ticks += 100;
    avatar_hair_present();
    CHECK(questions == q0, "the present asked with no copy kept (%d questions)", questions - q0);

    // a copy that stays not known (a cutscene's) is asked on a skin's schedule: 30 ticks after it was kept, then after gaps
    // that double, the last 7200 ticks after it was kept, then never; a copy found to be the player's is asked no more
    Ctl stay = make_ctl(0xc), found_late = make_ctl(0xc);
    answer(A(stay.ctl), PLAYER_MODEL_UNKNOWN);
    answer(A(found_late.ctl), PLAYER_MODEL_UNKNOWN);
    loop(&stay), loop(&found_late);
    uint64_t kept_at = ticks;
    const uint64_t ages[] = {30, 60, 120, 240, 480, 960, 1920, 3840, 7200};
    watched = A(stay.ctl), watched_n = 0;
    int found_asks = 0;
    for (uint64_t t = 1; t <= 9000; t++) {
        ticks++;
        int q = questions, w = watched_n;
        avatar_hair_present();
        found_asks += t > 100 && questions - q > watched_n - w;   // a question that was not about stay: found_late's
        if (t == 100) answer(A(found_late.ctl), PLAYER_MODEL_YES);   // its third ask (age 120) makes it the player's
    }
    CHECK(watched_n == 9, "a copy not known was asked %d times in 9000 ticks, not 9", watched_n);
    for (int k = 0; k < watched_n && k < 9; k++)
        CHECK(watched_at[k] - kept_at >= ages[k] && watched_at[k] - kept_at < ages[k] + 30, "ask %d at age %llu, not %llu",
              k, (unsigned long long)(watched_at[k] - kept_at), (unsigned long long)ages[k]);
    CHECK(found_asks == 1, "the copy found to be the player's was asked %d times after it was found", found_asks);
    watched = 0;

    // the table evicts by when a skin was last served, not when it was decided: a hair drawn all the time stays while other
    // skins of its set pass through (its decision is logged once; evicted, it would be decided and logged again)
    uint8_t *vtbl, *victim = place_skin(big + 0x30000, 1, &vtbl), *col[5], *ctbl_[5];
    g_test_hooks = 1;   // the trace's skin lines are the count of decisions
    hold(&player, 3, victim);
    CHECK(!unchanged(victim, elem(vtbl, 1)), "the long-drawn hair of the player's model not fitted");
    int decided = skin_logs, found = 0;
    uint32_t vset = (uint32_t)((A(victim) >> 4) * 0x9e3779b1u) >> 24;   // skin_players' set of the address
    for (uint64_t off = 0x32000, last = 0; off + 0x200 <= 0x40000 && found < 5; off += 0x10)
        if ((uint32_t)(((A(big) + off) >> 4) * 0x9e3779b1u) >> 24 == vset && (!found || off >= last + 0x200))
            col[found] = place_skin(big + off, 1, &ctbl_[found]), last = off, found++;
    CHECK(found == 5, "found %d skins in the long-drawn hair's set", found);
    for (int k = 0; k < found; k++) {
        ticks += 10;
        CHECK(!unchanged(victim, elem(vtbl, 1)), "the long-drawn hair lost its fit");
        CHECK(unchanged(col[k], elem(ctbl_[k], 1)), "a far hair in the long-drawn hair's set was fitted");
    }
    CHECK(skin_logs == decided, "the long-drawn hair was decided again (%d lines)", skin_logs - decided);
    put64(player.part + 0xb0 + 0x180 * 3, 0);
    g_test_hooks = 0;

    // a ninth controller: the oldest copy is dropped, not the player's long-lived model, and the drop is logged
    record(58, 100), loop(&player), record(58, 232), loop(&player);
    Ctl nine[8];
    for (int k = 0; k < 8; k++) {
        nine[k] = make_ctl(0xc);
        answer(A(nine[k].ctl), k < 6 ? PLAYER_MODEL_UNKNOWN : PLAYER_MODEL_YES);
    }
    for (int k = 0; k < 7; k++) loop(&nine[k]);   // the player and seven more: every place is taken
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "the player's hair is not fitted with eight controllers kept");
    int dropped = logs;
    loop(&nine[7]);
    CHECK(logs > dropped, "the ninth controller's drop was not logged");
    ticks += 30;
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "the player's model was dropped for a ninth controller");

    // a model the game rebuilds while the creator is up (opened from the field) is kept and fitted once the creator has closed
    uint8_t *rb_tbl, *rb_hair = place_skin(big + 0x3c000, 1, &rb_tbl);
    Ctl rebuilt = make_ctl(0xc);
    answer(A(rebuilt.ctl), PLAYER_MODEL_YES);
    creator_ui_seen(A(ui));
    loop(&rebuilt);
    hold(&rebuilt, 4, rb_hair);
    CHECK(unchanged(rb_hair, elem(rb_tbl, 1)), "the field's hair was fitted while the creator is up");
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(creator_ui() == 0, "the creator is still up");
    CHECK(!unchanged(rb_hair, elem(rb_tbl, 1)), "a model kept while the creator was up is not fitted after it closed");

    // the wearer's skeleton is swapped (the pose hook keeps a new one while the creator is up): a skin decided with the
    // old one is decided again. A male skeleton whose head joint is 24 mm under the female hair's (under FAR_MIN) and whose
    // hair bones are named otherwise makes the female hair no other gender's hair for that wearer: SKIN_NO_HAIR; the
    // skeleton back makes it the player's again.
    uint8_t *rq_tbl, *rq_hair = place_skin(big + 0x38000, 1, &rq_tbl), *rq2_tbl, *rq2_hair = place_skin(big + 0x3a000, 1, &rq2_tbl);
    hold(&player, 3, rq_hair);
    hold(&player, 4, rq2_hair);
    CHECK(!unchanged(rq_hair, elem(rq_tbl, 1)), "the hair of the player's model not fitted before the skeleton swap");
    uint8_t *rig_near = make_rig_head(0, 1.619), *rig_back = make_rig_head(0, head_y[0]);
    strcpy((char *)rig_near + 0x4000 + 16 * FRONT, "JU_front"), strcpy((char *)rig_near + 0x4000 + 16 * SIDE, "JU_side");
    int kept_before = kept_logs;
    creator_ui_seen(A(ui)), pose(rig_near);
    CHECK(kept_logs == kept_before + 1, "the new skeleton was not kept (%d)", kept_logs - kept_before);
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(unchanged(rq_hair, elem(rq_tbl, 1)), "a hair kept as fitted for the old skeleton is still fitted for the new one");
    CHECK(unchanged(rq2_hair, elem(rq2_tbl, 1)), "a hair first met with the new skeleton is fitted");
    creator_ui_seen(A(ui)), pose(rig_back);
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(!unchanged(rq_hair, elem(rq_tbl, 1)), "the skeleton back: the first hair is not fitted");
    CHECK(!unchanged(rq2_hair, elem(rq2_tbl, 1)), "the skeleton back: a hair kept as no hair is not fitted");
    put64(player.part + 0xb0 + 0x180 * 3, 0), put64(player.part + 0xb0 + 0x180 * 4, 0);
    free(rig_near), free(rig_back);

    // The places after map jumps: the game frees the player's model at every jump and builds it again, so the eight places fill
    // with controllers of earlier maps that no longer read as avatars. Each kept place must be given back, and a model that
    // arrives as a copy (its holder record not written yet) must keep its place and be fitted once the record is there.
    answers_reset();
    uint8_t *eb = calloc(1, 0x20000), *real_tbl, *cut_tbl, *live_tbl, *real2_tbl;
    uint8_t *real_hair = place_skin(eb, 1, &real_tbl), *cut_hair = place_skin(eb + 0x4000, 1, &cut_tbl);
    uint8_t *live_hair = place_skin(eb + 0x8000, 1, &live_tbl), *real2_hair = place_skin(eb + 0xc000, 1, &real2_tbl);
    other_file(real_tbl, 4), other_file(cut_tbl, 5), other_file(real2_tbl, 6);   // files not met on the player's model yet
    Ctl stale[8], real = make_ctl(0xc), later = make_ctl(0xc), dead_copy = make_ctl(0xc), cut = make_ctl(0xc), mod = make_ctl(0xc),
        empty[6], real2 = make_ctl(0xc);
    // 1. eight models kept, then freed by a map jump
    record(58, 100), loop(&player), record(58, 232);
    for (int k = 0; k < 8; k++) {
        stale[k] = make_ctl(0xc);
        answer(A(stale[k].ctl), PLAYER_MODEL_YES);   // a freed model's holder record still says so
        loop(&stale[k]);
    }
    for (int k = 0; k < 8; k++) put32(stale[k].ctl + 0x2bc, 0x4);
    // the new model arrives as a copy, then another controller: the table is full of gone controllers, and the new model keeps its place
    answer(A(real.ctl), PLAYER_MODEL_UNKNOWN);
    loop(&real);
    hold(&real, 2, real_hair);
    answer(A(later.ctl), PLAYER_MODEL_YES);
    loop(&later);
    CHECK(unchanged(real_hair, elem(real_tbl, 1)), "a model whose holder record is not written was fitted");
    answer(A(real.ctl), PLAYER_MODEL_YES);   // its holder record is written
    ticks += 30;
    avatar_hair_present();
    CHECK(!unchanged(real_hair, elem(real_tbl, 1)), "the player's model, kept as a copy among eight gone controllers, was dropped: its hair is not fitted");
    // 2. a kept copy the game frees is given up: the present asks no more about it
    answer(A(dead_copy.ctl), PLAYER_MODEL_UNKNOWN);
    loop(&dead_copy);
    put32(dead_copy.ctl + 0x2bc, 0x4);
    ticks += 30;
    q = questions;
    avatar_hair_present();
    ticks += 30;
    avatar_hair_present();
    CHECK(questions == q, "the present asked about a copy the game freed (%d questions)", questions - q);
    // 3. every place alive: the player's model with hair and a cutscene's copy stay, an empty controller goes, the new model is kept
    record(58, 100), loop(&player), record(58, 232);
    answer(A(mod.ctl), PLAYER_MODEL_YES);
    loop(&mod);
    hold(&mod, 3, live_hair);
    answer(A(real2.ctl), PLAYER_MODEL_UNKNOWN);   // the new model, a copy until its holder record is written
    loop(&real2);
    hold(&real2, 3, real2_hair);
    answer(A(cut.ctl), PLAYER_MODEL_UNKNOWN);
    loop(&cut);
    hold(&cut, 3, cut_hair);
    for (int k = 0; k < 5; k++) {
        empty[k] = make_ctl(0xc);
        answer(A(empty[k].ctl), PLAYER_MODEL_UNKNOWN);
        loop(&empty[k]);
    }
    empty[5] = make_ctl(0xc);
    answer(A(empty[5].ctl), PLAYER_MODEL_UNKNOWN);
    loop(&empty[5]);   // the ninth controller: eight are taken, all alive. The oldest copy is the new model, but empty ones go first
    CHECK(!unchanged(live_hair, elem(live_tbl, 1)), "the model that holds hair was dropped for a new controller with every place alive");
    CHECK(unchanged(real2_hair, elem(real2_tbl, 1)), "a model whose holder record is not written was fitted");
    answer(A(real2.ctl), PLAYER_MODEL_YES);
    ticks += 30;
    avatar_hair_present();
    CHECK(!unchanged(real2_hair, elem(real2_tbl, 1)), "the new model, older than the empty controllers, was dropped for one of them: its hair is not fitted");
    CHECK(unchanged(cut_hair, elem(cut_tbl, 1)), "a live cutscene copy's hair was fitted under the table's pressure");
    for (int k = 0; k < 8; k++) free_ctl(&stale[k]);
    for (int k = 0; k < 6; k++) free_ctl(&empty[k]);
    Ctl more[] = {real, later, dead_copy, cut, mod, real2};
    for (size_t i = 0; i < sizeof more / sizeof *more; i++) free_ctl(&more[i]);
    free(eb), free(real_tbl), free(cut_tbl), free(live_tbl), free(real2_tbl);

    // a female face wearing a male hairstyle. The controller of a female player reads 0xc, as a male player's does (seen in
    // the game), so the wearer's body is the record's face's, not the flags'. A companion's controller reads 0x14.
    record(65, 100);
    answers_reset();
    Ctl woman = make_ctl(0xc), friend = make_ctl(0x14);
    uint8_t *wb = calloc(1, 0x8000), *wtbl, *frtbl;
    uint8_t *whair = place_skin(wb, 0, &wtbl), *fr_hair = place_skin(wb + 0x4000, 0, &frtbl);
    other_file(frtbl, 8);
    answer(A(woman.ctl), PLAYER_MODEL_YES);
    answer(A(friend.ctl), PLAYER_MODEL_UNKNOWN);
    hold(&woman, 6, whair);
    hold(&friend, 6, fr_hair);
    loop(&woman), loop(&friend);
    ibind(whair, elem(wtbl, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(head_y[1] + 0.10), -0.08), "a female player with a male hairstyle: front bone %f %f %f", m[12], m[13], m[14]);
    CHECK(unchanged(fr_hair, elem(frtbl, 1)), "the companion's male hair was fitted");
    // a cutscene's copy of the female avatar (not known) and the equipment screen's preview of it read 0xc too: fitted, as
    // they wear the file met on the player's model
    Ctl wcopy = make_ctl(0xc), wprev = make_ctl(0xc);
    uint8_t *wctbl, *wptbl;
    uint8_t *wc_hair = place_skin(wb + 0x2000, 0, &wctbl), *wp_hair = place_skin(wb + 0x6000, 0, &wptbl);
    answer(A(wcopy.ctl), PLAYER_MODEL_UNKNOWN);
    answer(A(wprev.ctl), PLAYER_MODEL_PREVIEW);
    hold(&wcopy, 6, wc_hair);
    hold(&wprev, 6, wp_hair);
    loop(&wcopy), loop(&wprev);
    CHECK(!unchanged(wc_hair, elem(wctbl, 1)), "a female avatar's cutscene copy: its male hair not fitted");
    CHECK(!unchanged(wp_hair, elem(wptbl, 1)), "a female avatar's equipment preview: its male hair not fitted");
    record(58, 232);
    q = questions;
    loop(&friend);
    CHECK(questions == q, "female hairstyle: a companion's controller (0x14) was asked");
    // no game data (the title screen): no question
    put64((uint8_t *)(uintptr_t)(MAIN_BASE + GAME_DATA), 0);
    ticks += 30;
    q = questions;
    loop(&player);
    CHECK(questions == q, "no game data: a question");
    put64((uint8_t *)(uintptr_t)(MAIN_BASE + GAME_DATA), A(gd));

    Ctl ctls[] = {woman, friend, wcopy, wprev, player, hired, copy, unknown, first, npc, late, rebuilt, nine[0], nine[1], nine[2], nine[3], nine[4], nine[5], nine[6], nine[7]};
    for (size_t i = 0; i < sizeof ctls / sizeof *ctls; i++) free_ctl(&ctls[i]);
    void *bufs[] = {big, gtbl, etbl, mtbl2, late_tbl, rq_tbl, rq2_tbl, rb_tbl, vtbl, ctbl_[0], ctbl_[1], ctbl_[2], ctbl_[3], ctbl_[4], rig[0], rig[1], block, far_block, ftbl, ftbl2, mtbl, otbl, btbl, ctbl, ctbl2, ltbl, ntbl, ntbl2, slow_block, stbl, stbl2, stbl3, wb, wtbl, frtbl, wctbl, wptbl};
    for (size_t i = 0; i < sizeof bufs / sizeof *bufs; i++) free(bufs[i]);
}

// ---- the player's own values (runtime/creator_fit.h), in the creator and in the field

// The bone k of a male hair (make_skin) with the values on it: the model scaled about the middle of the skull and moved,
// then the bone's own bind.
static int own_moved(const float m[16], int k, double s, double x, double y, double z) {
    BoneDef b = bones(0, k == 0 ? HEAD : k == 1 ? FRONT : SIDE);
    double hc = head_y[0] + 0.10;
    return is_scale_shift(m, s, x - b.x, (1 - s) * hc + y - b.y, z - b.z);
}

static void check_creator_values(void) {
    uint8_t *rig[2] = {make_rig(0), make_rig(1)}, *ftbl, *mtbl, *ctbl, *htbl;
    uint8_t *fhair = make_skin(1, 0, &ftbl), *mhair = make_skin(0, 0, &mtbl), *cloth = make_skin(0, 0, &ctbl), *head = make_skin(0, 1, &htbl);
    uint8_t *stbl, *special = make_skin(0, 0, &stbl);
    ticks += 100;
    creator_ui_seen(A(ui));
    pose(rig[0]), pose(rig[1]);
    static _Alignas(16) uint8_t holder[0x30], wrap[0x7f0];
    Ctl model = make_ctl(0xc);
    hold(&model, 0, cloth), hold(&model, 5, head), hold(&model, 6, mhair), hold(&model, SPECIAL, special);
    float m[16];
    uint32_t face, res;

    // values with no model yet: nothing to change, nothing read
    values(0, 101, 120, 10, -20, 30, 0);
    show(0, 31);
    CHECK(avatar_hair_worn(&face, &res) && face == 0 && res == 144, "row 31 on show: face %u hairstyle %u", face, res);
    values(0, res, 120, 10, -20, 30, 0);
    show(0, 31);
    CHECK(unchanged(mhair, elem(mtbl, 1)), "no model yet: a hair was changed");
    put64(ui + CREATOR_UI_CHAR, A(holder)), put64(holder + 0x28, A(wrap)), put64(wrap + 0x7e8, A(model.ctl));
    show(0, 31);
    // every bone of the hair takes the same move, the clothes and the head, with the same bones, none
    for (int k = 0; k < 3; k++) {
        ibind(mhair, elem(mtbl, k), m);
        CHECK(own_moved(m, k, 1.2, 0.010, -0.020, 0.030), "values, hair bone %d: %f %f %f %f", k, m[0], m[12], m[13], m[14]);
        CHECK(unchanged(cloth, elem(ctbl, k)), "values: the clothes' bone %d changed", k);
        ibind(special, elem(stbl, k), m);
        CHECK(own_moved(m, k, 1.2, 0.010, -0.020, 0.030), "values, the Special piece's bone %d: %f %f %f %f", k, m[0], m[12], m[13], m[14]);
    }
    CHECK(!unchanged(mhair, elem(mtbl, 3)), "values: the hair's own bone, which no skeleton has, did not move");
    CHECK(unchanged(head, elem(htbl, 1)), "values: the head's bone changed");
    CHECK(unchanged(fhair, elem(ftbl, 1)), "values: another model's hair changed");
    // forward tilts the top of the head to the front (+z)
    values(0, res, 100, 0, 0, 0, 10);
    show(0, 31);
    ibind(mhair, elem(mtbl, 1), m);
    CHECK(fabs(m[6] - sin(10 * M_PI / 180)) < 1e-5 && fabs(m[5] - cos(10 * M_PI / 180)) < 1e-5, "tilt: %f %f", m[5], m[6]);
    // the largest values are applied, not taken for a wrong match
    values(0, res, 150, 100, 100, 100, 0);
    show(0, 31);
    ibind(mhair, elem(mtbl, 1), m);
    CHECK(own_moved(m, 1, 1.5, 0.1, 0.1, 0.1), "largest values: %f %f %f %f", m[0], m[12], m[13], m[14]);
    // the game builds the avatar again: the new model's hair takes them at the next update, the old one's no more
    uint8_t *mtbl2, *mhair2 = make_skin(0, 0, &mtbl2);
    hold(&model, 6, mhair2);
    show(0, 31);
    CHECK(!unchanged(mhair2, elem(mtbl2, 1)) && unchanged(mhair, elem(mtbl, 1)), "the avatar built again: the values stayed with the old hair");
    hold(&model, 6, mhair);
    // another face, another hairstyle and no values at all: the game's own bones
    show(1, 31);
    CHECK(unchanged(mhair, elem(mtbl, 1)), "another face took the values");
    show(0, 30);
    CHECK(unchanged(mhair, elem(mtbl, 1)), "another hairstyle took the values");
    show(0, 31);
    CHECK(!unchanged(mhair, elem(mtbl, 1)), "the hairstyle back: no values");
    values(0, 0, 100, 0, 0, 0, 0);
    show(0, 31);
    CHECK(unchanged(mhair, elem(mtbl, 1)), "the values taken out: the hair is still moved");

    // a female hairstyle on the male face: the tuned hair moves as one piece, a bone's tune before the values
    show(0, 100);
    CHECK(avatar_hair_worn(&face, &res) && res == 314, "row 100 on show: hairstyle %u", res);
    hold(&model, 6, fhair);
    values(0, res, 120, 10, -20, 30, 0);
    show(0, 100);
    double hm = head_y[0], hc = hm + 0.10;
    ibind(fhair, elem(ftbl, 1), m);
    CHECK(is_scale_shift(m, 1.2, 0.010, -0.2 * hc - 0.020 - (hm + 0.15), 0.030 - 0.08), "values, front bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 0), m);
    CHECK(is_scale_shift(m, 1.2 * 1.06, 0.010, 1.2 * -0.06 * hm - 0.2 * hc - 0.020 - hm, 1.2 * -0.028 + 0.030), "values, cap bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    CHECK(unchanged(cloth, elem(ctbl, 1)), "values on the other gender's hair: the clothes changed");
    // the creator gone: nothing of it is left
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(unchanged(fhair, elem(ftbl, 1)) && unchanged(mhair, elem(mtbl, 1)), "the creator gone: a hair is still changed");
    values(0, 0, 100, 0, 0, 0, 0);
    put64(ui + CREATOR_UI_CHAR, 0);
    free_ctl(&model);
    void *bufs[] = {rig[0], rig[1], ftbl, mtbl, ctbl, htbl, stbl, mtbl2, fhair, mhair, cloth, head, special, mhair2};
    for (size_t i = 0; i < sizeof bufs / sizeof *bufs; i++) free(bufs[i]);
}

// The same with no mod on: the lists are the game's own, and the position word counts the face's rows (face 0: 1 to 8, 134).
static void check_creator_values_off(void) {
    uint8_t *rig[2] = {make_rig(0), make_rig(1)}, *ftbl, *mtbl;
    uint8_t *fhair = make_skin(1, 0, &ftbl), *mhair = make_skin(0, 0, &mtbl);
    static _Alignas(16) uint8_t holder[0x30], wrap[0x7f0];
    Ctl model = make_ctl(0xc);
    float m[16];
    uint32_t face, res;
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(ui);
    #define UPDATE() (creator_ui_tick(&c), avatar_hair_tick(A(ui)))
    ticks += 100;
    creator_ui_seen(A(ui));
    pose(rig[0]), pose(rig[1]);
    hold(&model, 6, mhair);
    put64(ui + CREATOR_UI_CHAR, A(holder)), put64(holder + 0x28, A(wrap)), put64(wrap + 0x7e8, A(model.ctl));
    feature_on = 0;
    set_face(0), put32(ui + CREATOR_UI_GENDER, 0), put32(ui + CREATOR_UI_FOCUS, 0);
    loader(1, 0, res_of(3)), put32(ui + CREATOR_UI_POSITION, 2);
    // no values: nothing is published, and the worn hairstyle is still known, so its first values can be set
    UPDATE();
    CHECK(!avatar_hair_fit_word && !avatar_hair_binds(), "off, no values: the word is %#llx", (unsigned long long)avatar_hair_fit_word);
    CHECK(avatar_hair_worn(&face, &res) && face == 0 && res == 74, "off, no values: face %u hairstyle %u", face, res);
    values(0, 74, 120, 10, -20, 30, 0);
    UPDATE();
    CHECK(avatar_hair_binds(), "off, values: the bind site skips its hook");
    for (int k = 0; k < 3; k++) {
        ibind(mhair, elem(mtbl, k), m);
        CHECK(own_moved(m, k, 1.2, 0.010, -0.020, 0.030), "off, values, hair bone %d: %f %f %f %f", k, m[0], m[12], m[13], m[14]);
    }
    CHECK(avatar_hair_worn(&face, &res) && res == 74, "off, values: hairstyle %u", res);
    // the grid previews another hairstyle of the face, which has none
    memset(items, 0, 24), put32(items + 4, 3), put32(items + 12 + 4, 4);
    put64(grid + 0x850, A(items)), put64(grid + 0x858, A(items + 24)), put32(grid + 0xc, 1);
    put16(ui + CREATOR_UI_TAB, CREATOR_TAB_HAIR), put32(ui + CREATOR_UI_CATEGORY, 0), put32(ui + CREATOR_UI_FOCUS, 1);
    UPDATE();
    CHECK(unchanged(mhair, elem(mtbl, 1)), "off: the previewed hairstyle took another one's values");
    CHECK(avatar_hair_worn(&face, &res) && res == 76, "off: the previewed hairstyle is %u", res);
    put32(ui + CREATOR_UI_FOCUS, 0);
    UPDATE();
    CHECK(!unchanged(mhair, elem(mtbl, 1)), "off: the hairstyle back: no values");
    // the next creator shows them from its first update
    loader(1, 0, res_of(3));
    CHECK(!avatar_hair_binds(), "off: a new creator starts with the last one's word");
    UPDATE();
    CHECK(!unchanged(mhair, elem(mtbl, 1)), "off: the next creator has no values");
    // the last values taken out: the game's own bones, and nothing of the word is left for the next hairstyle
    values(0, 0, 100, 0, 0, 0, 0);
    UPDATE();
    CHECK(unchanged(mhair, elem(mtbl, 1)) && !avatar_hair_fit_word, "off: the values taken out: the word is %#llx", (unsigned long long)avatar_hair_fit_word);
    put32(ui + CREATOR_UI_POSITION, 5);
    UPDATE();
    CHECK(avatar_hair_worn(&face, &res) && res == 82, "off, after the values: hairstyle %u", res);
    // a kept hairstyle of the other gender: its fit and its values
    loader(1, 0, res_of(100)), put32(ui + CREATOR_UI_POSITION, 8);
    hold(&model, 6, fhair);
    values(0, 314, 120, 10, -20, 30, 0);
    UPDATE();
    double hm = head_y[0], hc = hm + 0.10;
    ibind(fhair, elem(ftbl, 1), m);
    CHECK(is_scale_shift(m, 1.2, 0.010, -0.2 * hc - 0.020 - (hm + 0.15), 0.030 - 0.08), "off, a kept hairstyle's values: %f %f %f %f", m[0], m[12], m[13], m[14]);
    values(0, 0, 100, 0, 0, 0, 0);
    UPDATE();
    ibind(fhair, elem(ftbl, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "off, a kept hairstyle, values taken out: %f %f %f %f", m[0], m[12], m[13], m[14]);
    #undef UPDATE
    feature_on = 1;
    loader(1, 0, res_of(1));
    put64(ui + CREATOR_UI_CHAR, 0);
    free_ctl(&model);
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(unchanged(fhair, elem(ftbl, 1)), "off, the creator gone: a hair is still changed");
    void *bufs[] = {rig[0], rig[1], ftbl, mtbl, fhair, mhair};
    for (size_t i = 0; i < sizeof bufs / sizeof *bufs; i++) free(bufs[i]);
}

static void check_field_values(void) {
    if (NO_FIELD) return;
    answers_reset();
    uint8_t *block = calloc(1, 0x4000), *tbl[10], *skin[10];
    uint8_t heads[4][0x200] = {{0}}, *head = heads[0], *head_same = heads[1], *head_other = heads[2], *no_head = heads[3];
    model_file(head, 8), model_file(head_same, 8), model_file(head_other, 9);   // no_head: no model file
    enum { HAIR, HAT, COAT, HIRED_HAIR, COPY_HAIR, COPY_HAT, PREVIEW_HAIR, PIECE, WOMAN_HAIR, WOMAN_PIECE };
    for (int i = 0; i < 10; i++) skin[i] = place_skin(block + 0x300 * i, i >= WOMAN_HAIR, &tbl[i]);
    other_file(tbl[PIECE], 3), other_file(tbl[WOMAN_PIECE], 4);
    other_file(tbl[HAT], 1), other_file(tbl[COAT], 2), other_file(tbl[COPY_HAT], 1);
    Ctl player = make_ctl(0xc), hired = make_ctl(0xc), copy = make_ctl(0xc), preview = make_ctl(0xc);
    hold(&player, 0, skin[COAT]), hold(&player, 1, skin[HAT]), hold(&player, 6, skin[HAIR]), hold(&player, SPECIAL, skin[PIECE]);
    hold(&hired, 6, skin[HIRED_HAIR]);
    hold(&copy, 1, skin[COPY_HAT]), hold(&copy, 6, skin[COPY_HAIR]);
    hold(&preview, 6, skin[PREVIEW_HAIR]);
    hold(&player, 5, head), hold(&hired, 5, head_same), hold(&copy, 5, head_same), hold(&preview, 5, head_same);
    answer(A(player.ctl), PLAYER_MODEL_YES);
    answer(A(hired.ctl), PLAYER_MODEL_NO);
    answer(A(copy.ctl), PLAYER_MODEL_UNKNOWN);
    answer(A(preview.ctl), PLAYER_MODEL_PREVIEW);
    record(58, 100);
    int q = questions;
    loop(&player), loop(&hired), loop(&copy), loop(&preview);
    avatar_hair_present();
    CHECK(questions == q, "no values, own gender: %d questions", questions - q);
    for (int i = 0; i < 10; i++) CHECK(unchanged(skin[i], elem(tbl[i], 1)), "no values: skin %d changed", i);

    // values set with every model built and no loop left to run: the present asks about them
    uint32_t face, res;
    float m[16];
    CHECK(avatar_hair_worn(&face, &res) && face == 0 && res == 100, "the record's avatar: face %u hairstyle %u", face, res);
    values(0, 100, 120, 10, -20, 30, 0);
    avatar_hair_present();
    for (int k = 0; k < 3; k++) {
        ibind(skin[HAIR], elem(tbl[HAIR], k), m);
        CHECK(own_moved(m, k, 1.2, 0.010, -0.020, 0.030), "field values, hair bone %d: %f %f %f %f", k, m[0], m[12], m[13], m[14]);
        ibind(skin[PIECE], elem(tbl[PIECE], k), m);
        CHECK(own_moved(m, k, 1.2, 0.010, -0.020, 0.030), "field values, the Special piece's bone %d: %f %f %f %f", k, m[0], m[12], m[13], m[14]);
        CHECK(unchanged(skin[HAT], elem(tbl[HAT], k)), "field values: the hat's bone %d changed", k);
        CHECK(unchanged(skin[COAT], elem(tbl[COAT], k)), "field values: the coat's bone %d changed", k);
    }
    // a cutscene's copy and the equipment screen's preview wear the same file; another avatar in the same file is not theirs
    CHECK(!unchanged(skin[COPY_HAIR], elem(tbl[COPY_HAIR], 1)), "field values: the copy's hair not moved");
    CHECK(!unchanged(skin[PREVIEW_HAIR], elem(tbl[PREVIEW_HAIR], 1)), "field values: the preview's hair not moved");
    CHECK(unchanged(skin[COPY_HAT], elem(tbl[COPY_HAT], 1)), "field values: the copy's hat changed");
    CHECK(unchanged(skin[HIRED_HAIR], elem(tbl[HIRED_HAIR], 1)), "field values: another avatar's hair moved");
    // the preview shows a hired avatar: another face, or another hairstyle whose bone table is the same (72 and 84), or a head
    // that can't be read. A change of the preview is a new model, so its hair is asked about afresh
    static const struct { int head; uint32_t hair; int moved; const char *what; } wears[] = {
        {2, 0, 0, "another face"}, {1, 1, 0, "another hairstyle with the same bones"}, {2, 1, 0, "another face and hairstyle"},
        {3, 0, 0, "a head not read"}, {1, 0, 1, "the player's face and hairstyle"}};
    for (size_t i = 0; i < sizeof wears / sizeof *wears; i++) {
        hold(&preview, 5, wears[i].head == 3 ? no_head : heads[wears[i].head]), model_file(skin[PREVIEW_HAIR], wears[i].hair);
        hold(&copy, 5, wears[i].head == 3 ? no_head : heads[wears[i].head]), model_file(skin[COPY_HAIR], wears[i].hair);
        answer(A(preview.ctl), PLAYER_MODEL_NO), loop(&preview);
        answer(A(preview.ctl), PLAYER_MODEL_PREVIEW), loop(&preview);
        CHECK(unchanged(skin[PREVIEW_HAIR], elem(tbl[PREVIEW_HAIR], 1)) != wears[i].moved, "a preview with %s: %s", wears[i].what, wears[i].moved ? "no values" : "the player's values");
        CHECK(unchanged(skin[COPY_HAIR], elem(tbl[COPY_HAIR], 1)) != wears[i].moved, "a copy with %s: %s", wears[i].what, wears[i].moved ? "no values" : "the player's values");
        CHECK(!unchanged(skin[HAIR], elem(tbl[HAIR], 1)), "the player's hair lost its values beside a preview with %s", wears[i].what);
    }
    // a preview drawn before its head is in its part takes the values when it is asked about again
    hold(&preview, 5, no_head);
    answer(A(preview.ctl), PLAYER_MODEL_NO), loop(&preview);
    answer(A(preview.ctl), PLAYER_MODEL_PREVIEW), loop(&preview);
    CHECK(unchanged(skin[PREVIEW_HAIR], elem(tbl[PREVIEW_HAIR], 1)), "a preview without its head took the values");
    hold(&preview, 5, head_same);
    ticks += 30;
    CHECK(!unchanged(skin[PREVIEW_HAIR], elem(tbl[PREVIEW_HAIR], 1)), "a preview whose head came later has no values");
    // the next values show on the same model with no question asked
    q = questions;
    values(0, 100, 100, 0, 5, 0, 0);
    avatar_hair_present();
    ibind(skin[HAIR], elem(tbl[HAIR], 1), m);
    CHECK(own_moved(m, 1, 1, 0, 0.005, 0), "the next values: %f %f %f %f", m[0], m[12], m[13], m[14]);
    // values of another face or hairstyle are not the avatar's
    record(59, 100), loop(&player);
    CHECK(unchanged(skin[HAIR], elem(tbl[HAIR], 1)), "another face in the field took the values");
    record(58, 101), loop(&player);
    CHECK(unchanged(skin[HAIR], elem(tbl[HAIR], 1)), "another hairstyle in the field took the values");
    record(58, 100), loop(&player);
    CHECK(!unchanged(skin[HAIR], elem(tbl[HAIR], 1)), "the hairstyle back in the field: no values");
    // a model in the list that the game freed is not asked about
    values(0, 0, 100, 0, 0, 0, 0), avatar_hair_present();
    CHECK(unchanged(skin[HAIR], elem(tbl[HAIR], 1)), "the values taken out: the hair is still moved");
    gone = A(player.ctl);
    q = questions;
    values(0, 100, 120, 0, 0, 0, 0), avatar_hair_present();
    CHECK(unchanged(skin[HAIR], elem(tbl[HAIR], 1)), "a freed model's hair was moved");
    gone = 0;
    values(0, 0, 100, 0, 0, 0, 0), avatar_hair_present();
    // the player's loop runs again now and then: after more other models than the list holds it is still asked about
    enum { OTHERS = 20 };
    Ctl others[OTHERS];
    for (int i = 0; i < OTHERS; i++) {
        others[i] = make_ctl(0xc);
        loop(&others[i]);
        if (i == 9) loop(&player);
    }
    values(0, 100, 120, 0, 0, 0, 0), avatar_hair_present();
    CHECK(!unchanged(skin[HAIR], elem(tbl[HAIR], 1)), "the player's model dropped out of the list after %d others", OTHERS);
    for (int i = 0; i < OTHERS; i++) free_ctl(&others[i]);
    values(0, 0, 100, 0, 0, 0, 0), avatar_hair_present();

    // a female hairstyle on the male face: fitted without values, and with them the fitted hair moves as one piece
    hold(&player, 6, skin[WOMAN_HAIR]), hold(&player, SPECIAL, skin[WOMAN_PIECE]);
    record(58, 232), loop(&player);
    double hm = head_y[0], hc = hm + 0.10;
    ibind(skin[WOMAN_HAIR], elem(tbl[WOMAN_HAIR], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "other gender, no values: %f %f %f", m[12], m[13], m[14]);
    ibind(skin[WOMAN_PIECE], elem(tbl[WOMAN_PIECE], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "other gender, no values, the Special piece: %f %f %f", m[12], m[13], m[14]);
    values(0, 232, 120, 10, -20, 30, 0), avatar_hair_present();
    ibind(skin[WOMAN_HAIR], elem(tbl[WOMAN_HAIR], 1), m);
    CHECK(is_scale_shift(m, 1.2, 0.010, -0.2 * hc - 0.020 - (hm + 0.15), 0.030 - 0.08), "other gender, values: %f %f %f %f", m[0], m[12], m[13], m[14]);
    CHECK(unchanged(skin[HAT], elem(tbl[HAT], 1)), "other gender, values: the hat changed");
    // another avatar's copy in a female hair with the same bones: the fit, but not the values
    memcpy(tbl[COPY_HAIR], tbl[WOMAN_HAIR], 0x2000), model_file(skin[COPY_HAIR], 0), hold(&copy, 5, head_other);
    loop(&copy);
    ibind(skin[COPY_HAIR], elem(tbl[COPY_HAIR], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "other gender, a copy with another face: %f %f %f %f", m[0], m[12], m[13], m[14]);
    hold(&copy, 5, head_same);
    ticks += 30;
    ibind(skin[COPY_HAIR], elem(tbl[COPY_HAIR], 1), m);
    CHECK(is_scale_shift(m, 1.2, 0.010, -0.2 * hc - 0.020 - (hm + 0.15), 0.030 - 0.08), "other gender, the player's copy: %f %f %f %f", m[0], m[12], m[13], m[14]);
    values(0, 0, 100, 0, 0, 0, 0), avatar_hair_present();
    ibind(skin[WOMAN_HAIR], elem(tbl[WOMAN_HAIR], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "other gender, values taken out: %f %f %f", m[12], m[13], m[14]);
    record(58, 100), loop(&player);

    Ctl ctls[] = {player, hired, copy, preview};
    for (size_t i = 0; i < sizeof ctls / sizeof *ctls; i++) free_ctl(&ctls[i]);
    for (int i = 0; i < 10; i++) free(tbl[i]);
    free(block);
}

// The test plan's hair line: the Style grid's cursor goes to a hairstyle by its ResourceID.
// A head with facial hair to move goes to runtime/avatar_beard_fit.c, and only while there is one; every other skin comes here.
static void check_beard_head(void) {
    uint8_t *tbl, *skin = make_skin(0, 1, &tbl);
    float m[16];
    beard_head = A(skin);
    CHECK(unchanged(skin, elem(tbl, 1)) && !beard_asked, "no head has facial hair to move, but it was asked about");
    avatar_beard_fit_heads = 1, avatar_hair_need(AVATAR_HAIR_NEED_FACIAL, 1);
    ibind(skin, elem(tbl, 2), m);
    CHECK(beard_asked == 1 && beard_bone == 2 && !m[12] && !m[13], "the head's bone 2 was not handed on (asked %u times, bone %u)", beard_asked, beard_bone);
    beard_head = 0;
    CHECK(unchanged(skin, elem(tbl, 1)) && beard_asked == 2, "another skin's bone changed");
    avatar_beard_fit_heads = 0, avatar_hair_need(AVATAR_HAIR_NEED_FACIAL, 0);
    CHECK(!avatar_hair_binds(), "no head to move and no hair to fit: the bind site calls its hook");
    free(skin), free(tbl);
}

static void check_test_cursor(void) {
    ticks += 100;
    creator_ui_seen(A(ui));
    show(0, 30);
    CHECK(avatar_hair_test_cursor(A(ui), 232) == 1, "hairstyle 232 is not in the grid");
    uint32_t face, res;
    creator_ui_seen(A(ui)), avatar_hair_tick(A(ui));
    CHECK(avatar_hair_worn(&face, &res) && res == 232, "the cursor went to hairstyle %u, not 232", res);
    uint32_t at = get32(A(grid) + 0xc);
    CHECK(!avatar_hair_test_cursor(A(ui), 9999) && get32(A(grid) + 0xc) == at, "a hairstyle the grid does not hold moved the cursor");
    put32(ui + CREATOR_UI_CATEGORY, 1);
    CHECK(!avatar_hair_test_cursor(A(ui), 100), "another category's grid was used");
    // rows 2 to 8 of a list of 8: the first row shown is not Style
    uint8_t *it = cats + 0x10;
    put32(ui + CREATOR_UI_CATEGORY, 0), put16(it + CREATOR_ITEM_KIND, 7);
    CHECK(!avatar_hair_test_cursor(A(ui), 100), "the first row's grid was used for Style's");
    put16(it + CREATOR_ITEM_KIND, CREATOR_KIND_STYLE);
}

// ---- every other avatar
// Known by the file names of its parts (+0x20), the player's record in a hairstyle of its own gender.
static void part_file(Ctl *c, int j, const char *file) { snprintf((char *)c->part + 0x180 * j + 0x20, 0x40, "/chr/fc/%s.wimdo", file); }
static Ctl make_avatar(const char *head, const char *hair, uint8_t *skin) {
    Ctl c = make_ctl(0xc);   // a female partner's flags read 0xc too
    part_file(&c, 0, "pc000001"), part_file(&c, 5, head), part_file(&c, 6, hair);
    hold(&c, 6, skin);
    return c;
}
static void presents(int t) {
    for (int i = 0; i < t; i += 10) ticks += 10, avatar_hair_present();
}
static void check_others(void) {
    if (NO_FIELD) return;
    double hm = head_y[0], hw = head_y[1];
    float m[16];
    answers_reset();
    record(58, 100);
    Ctl me = make_ctl(0xc);
    loop(&me);
    presents(9000);   // whatever the checks before listed is let go
    CHECK(!avatar_hair_binds(), "nobody in a borrowed hairstyle: the bind site's gate is on");
    uint8_t *blk = calloc(1, 0x8000), *t1, *t2, *t2b, *t3, *t4;
    uint8_t *f1 = place_skin(blk, 1, &t1), *f2 = place_skin(blk + 0x300, 1, &t2);
    uint8_t *m1 = place_skin(blk + 0x600, 0, &t3), *late = place_skin(blk + 0x900, 1, &t4);

    // nothing to fit: own-gender hairstyles, a story character's head or hair, no head, another model
    Ctl plain[] = {make_avatar("fc111002", "fc122101", m1), make_avatar("fc211001", "fc612102", f1), make_avatar("fc181002", "fc212102", f1),
                   make_avatar("fc111002", "fc282102", f1), make_avatar("fc122101", "fc212102", f1), make_avatar("fc111002", "fc212102", f1)};
    put32(plain[5].ctl + 0x2bc, 0x4);
    for (int i = 0; i < 6; i++) loop(&plain[i]);
    int asked = questions;
    presents(60);
    CHECK(!avatar_hair_binds(), "avatars in their own gender's hairstyles: the bind site's gate is on");
    CHECK(questions == asked, "the present asked about a model (%d questions)", questions - asked);

    // a man in a women's cut, with the player in their own hair: the creator's fit, at the next present
    Ctl man = make_avatar("fc111002", "fc212102", f1);
    loop(&man);
    avatar_hair_present();
    CHECK(avatar_hair_binds(), "a partner in a borrowed hairstyle: the gate is off");
    ibind(f1, elem(t1, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "a partner's front bone: %f %f %f", m[12], m[13], m[14]);
    ibind(f1, elem(t1, 0), m);
    CHECK(is_scale_shift(m, 1.06, 0, -1.06 * hm, -0.028), "a partner's cap bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    CHECK(unchanged(f2, elem(t2, 1)) && unchanged(m1, elem(t3, 1)), "a hair of no listed avatar was fitted");
    // a woman in a men's cut, then in one with a fit of its own (fc122003, row 26: x1.07 and a tilt)
    Ctl woman = make_avatar("fc211001", "fc122101", m1);
    loop(&woman);
    avatar_hair_present();
    ibind(m1, elem(t3, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hw + 0.10), -0.08), "a woman's front bone in a men's cut: %f %f %f", m[12], m[13], m[14]);
    part_file(&woman, 6, "fc122003");
    presents(30);
    ibind(m1, elem(t3, 1), m);
    CHECK(fabs(m[0] - 1.07) < 1e-4 && fabs(m[5] - 1.07 * cos(4 * 3.14159265 / 180)) < 1e-4, "the fit of fc122003: scale %f, %f", m[0], m[5]);
    CHECK(!unchanged(f1, elem(t1, 1)), "the man's hair lost its fit when the woman came");

    // two avatars that share the file's bone table, each with a skin of its own: both fitted
    uint8_t *twin = place_skin(blk + 0xc00, 1, &t2b);
    put64(twin + 0x130, A(t1));
    Ctl man2 = make_avatar("fc131002", "fc212102", twin);
    loop(&man2);
    avatar_hair_present();
    for (int i = 0; i < 4; i++)
        CHECK(!unchanged(f1, elem(t1, i)) && !unchanged(twin, elem(t1, i)), "two avatars in the same hairstyle: bone %d not fitted", i);

    // the hair comes into its part later, on the asking schedule
    Ctl slow = make_avatar("fc111002", "fc212102", late);
    put64(slow.part + 0xb0 + 0x180 * 6, 0);
    loop(&slow);
    presents(100);
    CHECK(unchanged(late, elem(t4, 1)), "a hair in no part was fitted");
    hold(&slow, 6, late);
    presents(400);
    CHECK(!unchanged(late, elem(t4, 1)), "a hair put in its part late was not fitted");

    // another file loaded at the same table, before the next read: not fitted, then fitted as itself
    other_file(t4, 5);
    CHECK(unchanged(late, elem(t4, 3)), "another model's bone at a kept table was fitted");
    presents(30);
    CHECK(!unchanged(late, elem(t4, 3)), "the new file's bone was not fitted after the next read");

    // the player in a borrowed hairstyle too: both fitted, and a companion in her own is not
    uint8_t *t5, *t6, *mine = place_skin(blk + 0x1200, 1, &t5), *hers = place_skin(blk + 0x1500, 1, &t6);
    record(58, 232);
    answer(A(me.ctl), PLAYER_MODEL_YES);
    hold(&me, 6, mine);
    Ctl companion = make_avatar("fc211001", "fc212102", hers);
    loop(&me), loop(&companion);
    presents(30);
    CHECK(!unchanged(mine, elem(t5, 1)) && !unchanged(f1, elem(t1, 1)), "the player and a partner both in borrowed hairstyles: one is not fitted");
    CHECK(unchanged(hers, elem(t6, 1)), "a woman in a women's cut was fitted");
    record(58, 100);
    loop(&me);
    presents(30);
    CHECK(unchanged(mine, elem(t5, 1)) && !unchanged(f1, elem(t1, 1)), "the player back in their own hairstyle: the partner's fit went with it");

    // the creator up: the field's fit rests
    creator_ui_seen(A(ui));
    CHECK(unchanged(f1, elem(t1, 1)), "the field's fit ran with the creator up");
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(!unchanged(f1, elem(t1, 1)), "the field's fit did not come back after the creator");

    // the partners leave: freed controllers, one whose pages are gone, and the gate closes
    put32(man.ctl + 0x2bc, 0x4), put32(woman.ctl + 0x2bc, 0), put32(slow.ctl + 0x2bc, 0x4);
    presents(30);
    CHECK(unchanged(f1, elem(t1, 1)) && !unchanged(twin, elem(t1, 1)), "a partner that left is still fitted, or one that stayed is not");
    gone = A(man2.ctl);
    presents(30);
    gone = 0;
    CHECK(!avatar_hair_binds(), "every partner left: the gate is still on");
    // one comes back, more avatars than places around it: its place stays
    put32(man.ctl + 0x2bc, 0xc);
    loop(&man);
    avatar_hair_present();
    Ctl crowd[80];
    for (int i = 0; i < 80; i++) crowd[i] = make_avatar("fc111002", "fc122101", m1), loop(&crowd[i]);
    presents(60);
    CHECK(!unchanged(f1, elem(t1, 1)), "a partner that came back lost its fit in a crowd");
    put32(man.ctl + 0x2bc, 0x4);
    presents(9000);
    CHECK(!avatar_hair_binds(), "the gate is still on at the end");
    for (int i = 0; i < 80; i++) free_ctl(&crowd[i]);
    for (int i = 0; i < 6; i++) free_ctl(&plain[i]);
    Ctl all[] = {me, man, woman, man2, slow, companion};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) free_ctl(&all[i]);
    free(blk), free(t1), free(t2), free(t2b), free(t3), free(t4), free(t5), free(t6);
}

// The player's own values are the player's alone: another avatar in the same hairstyle gets the fit without them, whether the
// two hairs share a bone table or not, and one in a hairstyle that needs no fit keeps the game's bind.
static void check_others_values(void) {
    if (NO_FIELD) return;
    answers_reset();
    double hm = head_y[0], hc = hm + 0.10;
    float m[16];
    enum { MINE, HERS, SHARED, UNKNOWN, PLAIN_MINE, PLAIN, SKINS };
    uint8_t *blk = calloc(1, 0x300 * SKINS), *tbl[SKINS], *skin[SKINS], heads[2][0x200] = {{0}};
    for (int i = 0; i < SKINS; i++) skin[i] = place_skin(blk + 0x300 * i, i < PLAIN_MINE, &tbl[i]);
    put64(skin[SHARED] + 0x130, A(tbl[MINE]));
    model_file(heads[0], 8), model_file(heads[1], 9);
    Ctl me = make_avatar("fc111002", "fc212102", skin[MINE]), partner = make_avatar("fc111002", "fc212102", skin[HERS]);
    Ctl shares = make_avatar("fc131002", "fc212102", skin[SHARED]), unknown = make_avatar("fc121002", "fc212102", skin[UNKNOWN]);
    Ctl plain = make_avatar("fc111002", "fc122101", skin[PLAIN]);
    hold(&me, 5, heads[0]), hold(&partner, 5, heads[0]), hold(&shares, 5, heads[1]), hold(&unknown, 5, heads[1]), hold(&plain, 5, heads[0]);
    answer(A(me.ctl), PLAYER_MODEL_YES);
    answer(A(partner.ctl), PLAYER_MODEL_NO), answer(A(shares.ctl), PLAYER_MODEL_NO), answer(A(plain.ctl), PLAYER_MODEL_NO);
    answer(A(unknown.ctl), PLAYER_MODEL_UNKNOWN);   // a copy with another face
    Ctl *all[] = {&me, &partner, &shares, &unknown, &plain};

    // the same borrowed hairstyle on all of them, with values of the player's, asked in either order
    record(58, 232), values(0, 232, 120, 10, -20, 30, 0);
    for (int i = 0; i < 5; i++) loop(all[i]);
    presents(60);
    static const int order[] = {MINE, HERS, SHARED, UNKNOWN, SHARED, HERS, MINE, UNKNOWN};
    for (size_t i = 0; i < sizeof order / sizeof *order; i++) {
        int k = order[i];
        ibind(skin[k], elem(tbl[k == SHARED ? MINE : k], 1), m);
        if (k == MINE)
            CHECK(is_scale_shift(m, 1.2, 0.010, -0.2 * hc - 0.020 - (hm + 0.15), 0.030 - 0.08), "the player beside partners: %f %f %f %f", m[0], m[12], m[13], m[14]);
        else
            CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "partner %d in the player's hairstyle, not the plain fit: %f %f %f %f", k, m[0], m[12], m[13], m[14]);
    }
    CHECK(unchanged(skin[PLAIN], elem(tbl[PLAIN], 1)), "a partner in their own gender's hairstyle was changed");

    // the player's hairstyle is of their own gender and has values: a partner in the same one keeps the game's bind, and one in
    // a borrowed hairstyle the plain fit
    hold(&me, 6, skin[PLAIN_MINE]), part_file(&me, 6, "fc122101");
    record(58, 100), values(0, 100, 120, 10, -20, 30, 0);
    for (int i = 0; i < 5; i++) loop(all[i]);
    presents(60);
    ibind(skin[PLAIN_MINE], elem(tbl[PLAIN_MINE], 1), m);
    CHECK(own_moved(m, 1, 1.2, 0.010, -0.020, 0.030), "the player's own hairstyle beside partners: %f %f %f %f", m[0], m[12], m[13], m[14]);
    CHECK(unchanged(skin[PLAIN], elem(tbl[PLAIN], 1)), "a partner in the player's own-gender hairstyle took the values");
    ibind(skin[HERS], elem(tbl[HERS], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "a partner in a borrowed hairstyle, the player's own has values: %f %f %f %f", m[0], m[12], m[13], m[14]);

    values(0, 0, 100, 0, 0, 0, 0);
    for (int i = 0; i < 5; i++) free_ctl(all[i]);
    presents(9000);
    CHECK(!avatar_hair_binds(), "every avatar gone and no values: the gate is still on");
    for (int i = 0; i < SKINS; i++) free(tbl[i]);
    free(blk);
}

// Other avatars whose model player_model.c does not know at first are kept as copies of the player's: the no that comes later
// takes the player's values off them, and a copy whose files name another wearer or hairstyle is fitted by those.
static Ctl *turned;   // the copy that becomes the player's model while it is asked about
static void turn(void) { answer(A(turned->ctl), PLAYER_MODEL_YES), loop(turned); }
static void check_others_copies(void) {
    if (NO_FIELD) return;
    answers_reset();
    double hm = head_y[0], hw = head_y[1];
    float m[16];
    enum { MINE, TWIN, HERS, PIECE, MENS, MENS_TOO, MENS_PIECE, STORY, OWN_CUT, LATE, SKINS };
    uint8_t *blk = calloc(1, 0x300 * SKINS), *tbl[SKINS], *skin[SKINS], heads[2][0x200] = {{0}};
    for (int i = 0; i < SKINS; i++) skin[i] = place_skin(blk + 0x300 * i, i < MENS || i >= OWN_CUT, &tbl[i]);
    model_file(heads[0], 8), model_file(heads[1], 9), model_file(skin[MENS_TOO], 1), model_file(skin[MENS_PIECE], 2), model_file(skin[OWN_CUT], 3);
    Ctl me = make_avatar("fc111002", "fc212102", skin[MINE]), twin = make_avatar("fc111002", "fc212102", skin[TWIN]);
    Ctl woman = make_avatar("fc211001", "fc212102", skin[HERS]);
    hold(&me, 5, heads[0]), hold(&twin, 5, heads[0]), hold(&woman, 5, heads[1]);
    part_file(&twin, SPECIAL, "fc613102"), hold(&twin, SPECIAL, skin[PIECE]);   // a later hairstyle's Special piece with it
    answer(A(me.ctl), PLAYER_MODEL_YES), answer(A(twin.ctl), PLAYER_MODEL_UNKNOWN), answer(A(woman.ctl), PLAYER_MODEL_UNKNOWN);
    record(58, 232), values(0, 232, 120, 0, 0, 0, 0);
    loop(&me), loop(&twin), loop(&woman);
    avatar_hair_present();
    CHECK(!unchanged(skin[MINE], elem(tbl[MINE], 1)), "the player's hair is not fitted beside copies");
    ibind(skin[TWIN], elem(tbl[TWIN], 1), m);
    CHECK(fabs(m[0] - 1.2) < 1e-4, "a copy with the player's face and hairstyle, not known yet: size %f", m[0]);
    CHECK(unchanged(skin[HERS], elem(tbl[HERS], 1)), "a woman's copy in her own hairstyle took the fit of the man who borrowed it");
    answer(A(woman.ctl), PLAYER_MODEL_PREVIEW);   // the equipment screen shows her
    loop(&woman);
    CHECK(unchanged(skin[HERS], elem(tbl[HERS], 1)), "the preview of a woman in her own hairstyle took the fit of the man who borrowed it");
    Ctl own = make_avatar("fc111002", "fc122101", skin[OWN_CUT]);   // a man with the player's face, in a men's hairstyle
    hold(&own, 5, heads[0]), answer(A(own.ctl), PLAYER_MODEL_UNKNOWN), loop(&own);
    CHECK(unchanged(skin[OWN_CUT], elem(tbl[OWN_CUT], 1)), "a copy in a hairstyle of its own gender took the player's fit");
    answer(A(twin.ctl), PLAYER_MODEL_NO);
    presents(200);
    ibind(skin[TWIN], elem(tbl[TWIN], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "a copy that is another avatar's kept the player's values: %f %f %f %f", m[0], m[12], m[13], m[14]);
    ibind(skin[PIECE], elem(tbl[PIECE], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "the other avatar's Special piece: %f %f %f %f", m[0], m[12], m[13], m[14]);
    ibind(skin[MINE], elem(tbl[MINE], 1), m);
    CHECK(fabs(m[0] - 1.2) < 1e-4, "the player lost their values with the copy: size %f", m[0]);
    // a no that comes when the game's thread has just kept the address as the player's model
    Ctl late = make_avatar("fc111002", "fc212102", skin[LATE]);
    hold(&late, 5, heads[0]), answer(A(late.ctl), PLAYER_MODEL_UNKNOWN), loop(&late);
    answer(A(late.ctl), PLAYER_MODEL_NO), turned = &late, interrupt = turn, interrupted = A(late.ctl);
    presents(200);
    ibind(skin[LATE], elem(tbl[LATE], 1), m);
    CHECK(!interrupted && fabs(m[0] - 1.2) < 1e-4, "a late no took the player's values from their model: size %f", m[0]);

    // the player a woman in a men's cut with a fit of its own, a copy in one without, the bones the same
    values(0, 0, 100, 0, 0, 0, 0);
    hold(&me, 6, skin[MENS]), part_file(&me, 5, "fc211001"), part_file(&me, 6, "fc122003"), hold(&me, 5, heads[1]);
    hold(&woman, 6, skin[MENS_TOO]), part_file(&woman, 6, "fc122101");
    part_file(&woman, SPECIAL, "fc123101"), hold(&woman, SPECIAL, skin[MENS_PIECE]);
    Ctl story = make_avatar("fc181002", "fc182101", skin[STORY]);   // a man of the story, whose own hair is no borrowed one
    answer(A(story.ctl), PLAYER_MODEL_UNKNOWN);
    record(65, 132);
    loop(&me), loop(&woman), loop(&story);
    presents(60);
    ibind(skin[MENS], elem(tbl[MENS], 1), m);
    CHECK(fabs(m[0] - 1.07) < 1e-4, "the player's men's cut has not its own fit: %f", m[0]);
    ibind(skin[MENS_TOO], elem(tbl[MENS_TOO], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hw + 0.10), -0.08), "a copy in another men's cut took the player's: %f %f %f %f", m[0], m[12], m[13], m[14]);
    ibind(skin[MENS_PIECE], elem(tbl[MENS_PIECE], 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hw + 0.10), -0.08), "that copy's Special piece has another fit than its hair: %f %f %f %f", m[0], m[12], m[13], m[14]);
    CHECK(unchanged(skin[STORY], elem(tbl[STORY], 1)), "a story character's hair took the player's fit");
    record(58, 100);
    Ctl *all[] = {&me, &twin, &woman, &story, &own, &late};
    for (int i = 0; i < 6; i++) free_ctl(all[i]);
    presents(9000);

    // more hairs than are published: the rest keep the game's bind, nothing else happens to them
    enum { MANY = 40 };   // two hairs each
    Ctl many[MANY];
    uint8_t *mblk = calloc(1, 0x300 * 2 * MANY), *mt[2 * MANY];
    int fitted = 0;
    for (int i = 0; i < 2 * MANY; i++) place_skin(mblk + 0x300 * i, 1, &mt[i]);
    for (int i = 0; i < MANY; i++) {
        many[i] = make_avatar("fc111002", "fc212102", mblk + 0x600 * i);
        part_file(&many[i], SPECIAL, "fc213102"), hold(&many[i], SPECIAL, mblk + 0x600 * i + 0x300);
        loop(&many[i]);
    }
    presents(60);
    for (int i = 0; i < 2 * MANY; i++) fitted += !unchanged(mblk + 0x300 * i, elem(mt[i], 1));
    CHECK(fitted == 64, "%d of %d hairs fitted, not the 64 there is room for", fitted, 2 * MANY);
    for (int i = 0; i < MANY; i++) free_ctl(&many[i]);
    presents(9000);
    CHECK(!avatar_hair_binds(), "the crowd gone: the gate is still on");
    for (int i = 0; i < 2 * MANY; i++) free(mt[i]);
    for (int i = 0; i < SKINS; i++) free(tbl[i]);
    free(mblk), free(blk);
}

// ---- the feature off: the game's own lists, and the kept row
static const struct { uint32_t first, last, extra[2]; } own_rows[14] = {   // docs/character-creator.md, "Hairstyles per face"
    {1, 8, {134, 0}}, {9, 16, {135, 0}}, {17, 24, {136, 0}}, {25, 32, {0, 0}}, {33, 40, {0, 0}}, {41, 48, {0, 0}}, {49, 56, {0, 0}},
    {57, 64, {138, 140}}, {65, 72, {139, 0}}, {73, 80, {137, 0}}, {81, 88, {133, 141}}, {89, 97, {0, 0}}, {98, 105, {0, 0}}, {106, 113, {0, 0}}};
static int own_row(uint32_t face, uint32_t r) {
    return (r >= own_rows[face].first && r <= own_rows[face].last) || (r && (r == own_rows[face].extra[0] || r == own_rows[face].extra[1]));
}
static uint32_t moved_row, moved_to;   // a mod's table: this row is on another face than in the game's own (0: no such mod)
static uint32_t table_face(uint32_t row) {
    if (row && row == moved_row) return moved_to;
    for (uint32_t f = 0; f < 14; f++)
        if (own_row(f, row)) return f;
    return 32;
}
// The game's side with the hook in front: a row is on the face's list when the hook answers the face or leaves the face's own
// row to the reader.
static int listed_in_game(uint32_t face, uint32_t r) {
    int64_t a = avt(r);
    CHECK(a == -1 || a == face, "off: face %u: row %u answers %lld", face, r, (long long)a);
    return a == face || (a == -1 && own_row(face, r));
}
#define BUILT_FACE 0xbe0
// Runs the loader hook, then checks the face's whole list, the game's grid built from it, and the category list.
static void check_off(int opens, uint32_t face, uint32_t wears, uint32_t kept, const char *what) {
    set_face(face);
    int fem = face >= 7;
    put32(ui + CREATOR_UI_GENDER, (uint32_t)fem);
    loader(opens, face, wears ? res_of(wears) : 0);
    uint32_t n = 0, at = 0;
    for (uint32_t r = 1; r <= 141; r++) {
        int want = own_row(face, r) || r == kept;
        CHECK(listed_in_game(face, r) == want, "off, %s: face %u: row %u %s", what, face, r, want ? "is missing" : "is listed");
        CHECK(avatar_hair_listed(face, r) == want, "off, %s: face %u: avatar_hair_listed(%u)", what, face, r);
        if (!listed_in_game(face, r)) continue;
        if (r == wears) at = n;
        uint8_t *it = items + 12 * n++;
        memset(it, 0, 12);
        put16(it, 5), put32(it + 4, r), put16(it + 8, (uint16_t)fem);
    }
    put64(grid + 0x850, A(items)), put64(grid + 0x858, A(items + 12 * n));
    put32(ui + CREATOR_UI_POSITION, at);
    CHECK(avatar_hair_items(A(ui), at) == at && get32(A(ui) + CREATOR_UI_POSITION) == at, "off, %s: the position changed", what);
    for (uint32_t i = 0, was = 0; i < n; was = item_row(i++)) {
        uint32_t r = item_row(i);
        CHECK(r > was, "off, %s: the items were moved", what);
        CHECK(item_flags(i) == (uint32_t)(fem ? !male_row(r) : female_row(r)), "off, %s: row %u has flags %u", what, r, item_flags(i));
    }
    CHECK(setcursor(grid, 0) == 0, "off, %s: the scroll flag changed", what);
}

static void check_feature_off(void) {
    feature_on = 0;
    int asked = feature_asked;
    // no borrowed hairstyle: every face as in the game, whatever it wears of its own
    for (uint32_t f = 0; f < 14; f++) {
        put32(ui + BUILT_FACE, f);
        check_off(1, f, own_rows[f].first + 2, 0, "own hairstyle");
        if (own_rows[f].extra[0]) check_off(1, f, own_rows[f].extra[0], 0, "own late hairstyle");
        CHECK(get32(A(ui) + BUILT_FACE) == f, "off: face %u: the game's built list was dropped", f);
    }
    CHECK(feature_asked > asked, "off: the feature was never asked");
    // a story character's hair or none is on no list, as in the game
    check_off(1, 3, 0, 0, "no hairstyle");
    // a hairstyle of another face of the same gender, and of the other gender
    static const struct { uint32_t face, row; } worn[] = {{3, 1}, {0, 136}, {3, 100}, {6, 133}, {7, 40}, {13, 134}, {10, 57}, {9, 141}};
    for (size_t i = 0; i < sizeof worn / sizeof *worn; i++) {
        put32(ui + BUILT_FACE, worn[i].face);
        check_off(1, worn[i].face, worn[i].row, worn[i].row, "borrowed hairstyle");
        CHECK(get32(A(ui) + BUILT_FACE) == ~0u, "off: face %u: the game's built list still lacks row %u", worn[i].face, worn[i].row);
        // picked away (an apply runs the loader with the new hairstyle): still listed, and nothing to build again
        put32(ui + BUILT_FACE, worn[i].face);
        check_off(0, worn[i].face, own_rows[worn[i].face].first, worn[i].row, "picked away");
        check_off(0, worn[i].face, worn[i].row, worn[i].row, "picked again");
        CHECK(get32(A(ui) + BUILT_FACE) == worn[i].face, "off: face %u: an unchanged list is built again", worn[i].face);
    }
    // another avatar is loaded: its borrowed hairstyle takes the place of the first one's
    check_off(1, 3, 100, 100, "first avatar");
    check_off(0, 3, 9, 9, "second avatar, same face");
    CHECK(get32(A(ui) + BUILT_FACE) == ~0u, "off: the second avatar's list is not built again");
    check_off(0, 5, 41, 0, "third avatar, another face, own hairstyle");
    check_off(0, 3, 25, 9, "back to the first face");
    // the creator still shows the borrower's face when the avatar whose own hairstyle it is gets loaded: nothing is kept for it
    check_off(1, 3, 100, 100, "borrower");
    put32(ui + BUILT_FACE, 12);
    loader(0, 12, res_of(100)), set_face(12);
    CHECK(get32(A(ui) + BUILT_FACE) == 12 && avt(100) == -1, "off: a face's own hairstyle is kept after another face borrowed it");
    // a record of another face than the one the creator edits keeps nothing on the edited one
    set_face(4);
    loader(1, 5, res_of(100));
    CHECK(avt(100) == -1 && !avatar_hair_listed(4, 100), "off: a record of another face put its hairstyle on this one");
    // the next creator, at the same address and with nothing in between that saw this one close, starts afresh
    check_off(1, 3, 100, 100, "before the reopening");
    check_off(1, 3, 25, 0, "reopened at the same address");
    // the Style row's picture: the other gender's sheet for the kept hairstyle; untouched without one
    set_face(0), put32(ui + CREATOR_UI_GENDER, 0);
    uint8_t *it = cats + 0x10;
    memset(it, 0, 36);
    put32(it + 4, 100), put16(it + 0xa, 6), put16(it + 0xc, 5), it[0xe] = 0x5a;
    put64(cats + 0x498, A(it)), put64(cats + 0x4a0, A(it + 36));
    loader(1, 0, res_of(2));
    avatar_hair_cats(A(ui));
    CHECK(it[0xe] == 0x5a, "off: the category list changed with nothing kept");
    loader(0, 0, res_of(100));
    avatar_hair_cats(A(ui));
    CHECK(it[0xe] == 1, "off: the kept hairstyle's picture is not from its gender's sheet");
    // a mod's table that moves a hairstyle: the game's table decides, not the lists of the unchanged game
    moved_row = 3, moved_to = 5;
    loader(1, 0, res_of(3));
    CHECK(avt(3) == 0, "off: a hairstyle a mod moved off the face is not kept on it");
    loader(0, 0, res_of(3));
    CHECK(avt(3) == 0, "off: the moved hairstyle is not kept through a second load");
    loader(1, 5, res_of(3)), set_face(5);
    CHECK(avt(3) == -1, "off: a hairstyle a mod moved to the face is kept although the game lists it");
    moved_row = 0, set_face(0);
    // the feature is asked when a creator opens, not while it is up
    asked = feature_asked;
    feature_on = 1;
    loader(0, 0, res_of(2));
    CHECK(feature_asked == asked && avt(57) == -1, "the open creator's lists changed with the mod");
    loader(1, 0, res_of(2));
    CHECK(feature_asked == asked + 1 && avt(57) == 0, "the next creator does not list every hairstyle");
    // the feature on and a mod's table with another number of hairstyles (0, 1, 3 and 123): each creator row still takes its
    // gender's sheet, a row this port does not know keeps its own, and nothing is moved
    static const uint32_t counts[] = {0, 1, 3, 123};
    for (size_t k = 0; k < sizeof counts / sizeof *counts; k++) {
        uint32_t n = counts[k], rows[123], m = 0;
        for (uint32_t r = n > 100 ? 1 : 56; m < n; r++)
            if (male_row(r) || female_row(r) || r == 142) rows[m++] = r;
        for (uint32_t i = 0; i < n; i++) memset(items + 12 * i, 0, 12), put32(items + 12 * i + 4, rows[i]);
        put16(items + 12 * n + 8, 0x77);
        put64(grid + 0x850, A(items)), put64(grid + 0x858, A(items + 12 * n));
        CHECK(avatar_hair_items(A(ui), 7) == 7, "%u hairstyles: the position changed", n);
        for (uint32_t i = 0; i < n; i++)
            CHECK(item_row(i) == rows[i] && item_flags(i) == (uint32_t)female_row(rows[i]), "%u hairstyles: item %u: row %u, flags %u",
                  n, i, item_row(i), item_flags(i));
        CHECK(item_flags(n) == 0x77, "%u hairstyles: written past the last item", n);
    }
    CHECK(getter_calls <= 122, "%d calls into the game for 122 rows", getter_calls);
}

int main(int argc, char **argv) {
    put64(ui + CREATOR_UI_GRID, A(grid));
    put64(ui + CREATOR_UI_CATS, A(cats));
    if (argc > 1 && !strcmp(argv[1], "off")) {   // XCX_HAIR_FIT=0
        ticks = 1000;
        creator_ui_seen(A(ui));
        loader(1, 0, res_of(100));
        uint8_t *rig = make_rig(0), *tbl, *hair = make_skin(1, 0, &tbl);
        pose(rig);
        show(0, 100);
        for (int k = 0; k < 4; k++) CHECK(unchanged(hair, elem(tbl, k)), "fit off: bone %d changed", k);
        // the field: no question about any model
        ticks += CREATOR_UI_LIVE_TICKS + 1;
        if (!NO_FIELD) map_game_data(), record(58, 232);   // the fit is off: the record is not even read
        Ctl player = make_ctl(0xc);
        hold(&player, 0, hair);
        answer(A(player.ctl), PLAYER_MODEL_YES);
        loop(&player);
        CHECK(questions == 0 && unchanged(hair, elem(tbl, 1)), "fit off: the field asked or fitted");
        // the player's values are part of the fit: with it off they are not applied either
        values(0, 232, 120, 0, 0, 0, 0);
        avatar_hair_present(), loop(&player);
        CHECK(questions == 0 && unchanged(hair, elem(tbl, 1)), "fit off: the player's values were applied");
        free_ctl(&player);
        free(rig), free(tbl), free(hair);
        printf("%s: %d failures\n", failures ? "FAIL" : "ok", failures);
        return failures != 0;
    }
    static const uint32_t male[] = {1, 30, 56, 134, 135, 136};
    static const uint32_t female[] = {57, 100, 113, 133, 137, 141};
    static const uint32_t story[] = {114, 123, 132};
    static const uint32_t outside[] = {0, 142, 0xffff};
    static const uint32_t faces[] = {0, 3, 6, 7, 10, 13};

    // before the creator is seen nothing is answered
    set_face(0);
    CHECK(avt(1) == -1, "no creator yet: row 1 answered");
    CHECK(setcursor(grid, 0) == 0, "no creator yet: the scroll flag changed");

    // the record loader's entry makes the creator live before its first update
    ticks = 1000;
    creator_ui_seen(A(ui));
    CHECK(creator_ui() == A(ui), "the loader's UI is not the creator's");
    loader(1, 0, res_of(1));
    CHECK(feature_asked == 1, "the feature was asked %d times for one creator", feature_asked);

    for (size_t f = 0; f < sizeof faces / sizeof *faces; f++) {
        set_face(faces[f]);
        for (size_t i = 0; i < sizeof male / sizeof *male; i++)
            CHECK(avt(male[i]) == faces[f], "face %u: male row %u not listed", faces[f], male[i]);
        for (size_t i = 0; i < sizeof female / sizeof *female; i++)
            CHECK(avt(female[i]) == faces[f], "face %u: female row %u not listed", faces[f], female[i]);
        for (size_t i = 0; i < sizeof story / sizeof *story; i++)
            CHECK(avt(story[i]) == -1, "face %u: story row %u listed", faces[f], story[i]);
        for (size_t i = 0; i < sizeof outside / sizeof *outside; i++)
            CHECK(avt(outside[i]) == -1, "face %u: row %u outside the table listed", faces[f], outside[i]);
        check_grid(faces[f]);
        check_cats(faces[f]);
    }
    check_feature_off();
    static const uint32_t no_face[] = {14, 32, 0xffffffffu};
    for (size_t i = 0; i < sizeof no_face / sizeof *no_face; i++) {
        set_face(no_face[i]);
        CHECK(avt(1) == -1 && avt(57) == -1, "face word %u answered", no_face[i]);
        build_items(0);
        CHECK(avatar_hair_items(A(ui), 5) == 5 && item_row(0) == 1, "face word %u: the grid was changed", no_face[i]);
    }

    // the scroll flag: raised for the Hair grid only, and only from 0
    CHECK(setcursor(grid, 0) == 1, "hair grid: flag 0 not raised");
    CHECK(setcursor(grid, 1) == 1, "hair grid: flag 1 changed");
    CHECK(setcursor(other_grid, 0) == 0, "another grid: flag raised");
    CHECK(setcursor(NULL, 0) == 0, "no grid: flag raised");

    // the update keeps the creator live; without it for CREATOR_UI_LIVE_TICKS the hooks leave everything alone
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(ui);
    ticks += CREATOR_UI_LIVE_TICKS - 1;
    creator_ui_tick(&c);
    ticks += CREATOR_UI_LIVE_TICKS - 1;
    set_face(2);
    CHECK(avt(56) == 2, "just inside the window after the update: row 56 not listed");
    ticks += 1;
    CHECK(creator_ui() == 0, "a full window after the update the creator is still up");
    CHECK(avt(56) == -1, "creator gone: row 56 answered");
    CHECK(setcursor(grid, 0) == 0, "creator gone: the scroll flag changed");
    creator_ui_seen(0);
    CHECK(creator_ui() == 0, "a null UI made the creator live");

    // up, then down, then asked again: the object was dropped, so even a clock back inside the window reads nothing,
    // and a creator opened again at the same address is noted as a new one
    ticks -= 1;
    CHECK(creator_ui() == 0, "the closed creator's UI object was kept");
    CHECK(avt(56) == -1, "closed creator: row 56 answered");
    CHECK(setcursor(grid, 0) == 0, "closed creator: the scroll flag changed");
    int logged = logs;
    creator_ui_seen((uint64_t)(uintptr_t)ui);
    CHECK(creator_ui() == (uint64_t)(uintptr_t)ui, "the reopened creator is not up");
    CHECK(logs == logged + 1, "the reopened creator's UI object was not logged as new");

    // the update stops while the "Discard current edits" question is on screen: the creator stays up as long as the state
    // word says so, its page is there, and CREATOR_UI_QUESTION_TICKS have not passed
    put32(ui + CREATOR_UI_STATE, CREATOR_UI_QUESTION);
    ticks += CREATOR_UI_LIVE_TICKS;
    CHECK(creator_ui() == A(ui) && avt(56) == 2, "question on screen: the creator is not up");
    ui_page_gone = 1;
    ticks += 1;
    CHECK(creator_ui() == 0, "the UI object's page gone: the creator is still up");
    ui_page_gone = 0;
    CHECK(creator_ui() == 0, "the page came back after the creator was found gone: the creator is up again");
    creator_ui_seen(A(ui));
    ticks += CREATOR_UI_QUESTION_TICKS;
    CHECK(creator_ui() == 0, "question word left for longer than CREATOR_UI_QUESTION_TICKS: the creator is still up");
    creator_ui_seen(A(ui));
    put32(ui + CREATOR_UI_STATE, CREATOR_UI_QUESTION_EDIT);
    ticks += CREATOR_UI_LIVE_TICKS + 1;
    CHECK(creator_ui() == A(ui), "the question of an avatar being edited is on screen, the creator is gone");
    put32(ui + CREATOR_UI_STATE, 0);

    ticks += 100;
    creator_ui_seen(A(ui));
    check_fit();
    check_field();
    check_others();
    check_creator_values();
    check_creator_values_off();
    check_field_values();
    check_others_values();
    check_others_copies();
    check_beard_head();
    check_test_cursor();

    printf("%s: %d failures\n", failures ? "FAIL" : "ok", failures);
    return failures != 0;
}

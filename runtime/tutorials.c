// Tutorials of our own features and of mods in the game's tip window (runtime/tutorials.h; XCX DE 2.0.0 only, recomp/tutorials.py
// checks the build before the hooks exist).
//
// A tip is a row of the game's tip table: its tab, its layout, its title, its first and last page, and the byte of the
// save that says it was shown. A page is a row of the page table (picture name, text row), texts are rows of the tips'
// text table. The game finds its tables by name hash in three lists of (hash, table) pairs filled at start-up. Here each
// of the three tables gets a longer copy in our own memory: the game's rows as they are, then ours, and the list's pair
// points at the copy. The copies are made from what the game holds, so mods' rows and the game's language are in them,
// and nothing is written to disk. The tip rows have 0 as their place in the save, which the game's own code takes as
// "none", and the hooks answer for them from the mod state.
//
// Pictures: the window loads ui/stream/<language>/<name>.wilay, which is a 224-byte header and a JPEG of 704 x 400. The
// header is written here around our own JPEG, into <profile>/tutorials/, at boot or when a mod is turned on later.
#include "tutorials.h"
#include "cfg.h"
#include "host.h"
#include "mod_state.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char rt_game_name[];
#ifndef TUTORIALS_MAIN   // tests/tutorials_check.c puts the game's memory where it can
#define MAIN 0x7000000000ull
#else
#define MAIN TUTORIALS_MAIN
#endif
#define TABLE_LISTS (MAIN + 0x2705c80)      // TABLE_LIST_COUNT times {count, pointer to {first, last} of (hash, table) pairs}
#define TABLE_LIST_COUNT 3
#define GAME_DATA (MAIN + 0x1dc1408)        // pointer to the game data; its options start at +0xc
#define OPT_TIP_WINDOW 0x7e                 // Settings > New Tips Screen: 0 = a new tip is only listed, no window
#define UI_MANAGER (MAIN + 0x1dc1410)       // pointer to the object that opens the game's windows and screens
#define F_TIP_OPEN (MAIN + 0x9306b4)        // (manager, tip row): nothing while a tip is up
#define F_TIP_ENDED (MAIN + 0x9307a8)       // (manager): 1 when no tip is up
#define F_LIST_OPEN (MAIN + 0x9307e0)       // (manager, tip row): Gameplay Tips on that tip's tab, the cursor on it
#define F_LIST_UP (MAIN + 0x93085c)         // (manager): 1 while that screen is up

enum { T_TIPS, T_PAGES, T_TEXT, NT };
static const uint32_t table_hash[NT] = {0xBCB34762u, 0xA4204143u, 0xA72ADBD0u};
enum {   // column name hashes
    C_OPERATION = 0xEBCC210F, C_CATEGORY = 0x574B5FBE, C_LAYOUT = 0x79F23513, C_ORDER = 0xDE7868AF,
    C_TITLE = 0xE4ED1C77, C_FIRST = 0x3E139884, C_LAST = 0xA5F5679A,   // tips
    C_IMAGE = 0xC8C39214, C_CONTENT = 0x13D4F614,                      // pages
    C_STYLE = 0x554EE944, C_TEXT = 0xDBAF43F0,                         // texts
};
enum { STYLE_TITLE = 21, STYLE_PAGE = 128, ORDER_FIRST = 2000, ROW_LIMIT = 0x10000 };   // rows are referred to by u16

static const Tutorial *tuts[TUTORIALS_MAX];
static char key[TUTORIALS_MAX][96];   // "tutorial/<id>", the name of its marks in the mod state
static uint8_t here[TUTORIALS_MAX];   // the marks of this run, for when the mod state keeps nothing
static int ntuts;
static struct { char name[41]; size_t len; const unsigned char *jpeg; size_t n; int ok; char file[1100]; }
    pics[TUTORIALS_MAX * TUTORIAL_PAGES];
static int npics, pics_written;

static int tip_first = -1;              // the row of the first tutorial; -1 while the game's tables don't hold ours
static int made_for;                    // how many tutorials the copies hold: a feature turned on later adds its own
static int failed;                      // a table isn't laid out as expected: no tutorials in this run
static uint64_t slots[NT];              // where the game's lists keep each table's pointer
static uint64_t ours[NT], theirs[NT];   // the longer copies, and the tables they were made from

static int built_for(void) { return !strcmp(rt_game_name, "2.0.0"); }   // the build of these addresses

static int index_of(const char *id) {
    for (int i = 0; i < ntuts; i++)
        if (!strcmp(tuts[i]->id, id)) return i;
    return -1;
}

void tutorials_add(const Tutorial *t) {
    char k[sizeof key[0]];
    int w = t->id ? snprintf(k, sizeof k, "tutorial/%s", t->id) : -1;
    const char *why = NULL;
    if (ntuts == TUTORIALS_MAX) why = "no room";
    else if (!t->id || !t->id[0] || w <= 0 || (size_t)w >= sizeof k) why = "its id is empty or over 86 bytes";
    else if (index_of(t->id) >= 0) why = "its id is taken";
    else if (!t->owner || !t->title) why = "no owner or title";
    else if (t->category < TUTORIAL_COMBAT || t->category > TUTORIAL_SYSTEM) why = "not one of the four tabs";
    else if (t->npages < 1 || t->npages > TUTORIAL_PAGES) why = "too few or too many pages";
    for (int p = 0; !why && p < t->npages; p++)
        if (!t->page[p].text) why = "a page without text";
    if (why) {
        rt_log("tutorials: %s left out: %s", t->id ? t->id : "(no id)", why);
        return;
    }
    // its marks are kept under the owner (nothing new when the feature did it already); a mod is one by itself while it is on
    if (!t->folder) mod_state_owner(t->owner);
    memcpy(key[ntuts], k, (size_t)w + 1);
    tuts[ntuts++] = t;
}

// [a-z0-9_], 1 to 40 bytes, and not a name Windows keeps for a device.
static int picture_name_ok(const char *s, size_t n) {
    if (!n || n >= sizeof pics[0].name) return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_')) return 0;
    static const char *const device[] = {"con", "prn", "aux", "nul"};
    for (size_t i = 0; i < sizeof device / sizeof *device; i++)
        if (!strcmp(s, device[i])) return 0;
    return !(n == 4 && (!strncmp(s, "com", 3) || !strncmp(s, "lpt", 3)) && s[3] >= '1' && s[3] <= '9');
}

static int picture_write(int i);
void tutorials_picture(const char *name, const unsigned char *jpeg, size_t n) {
    size_t len = name ? strlen(name) : 0;
    const char *why = npics == (int)(sizeof pics / sizeof *pics) ? "no room"
                    : !picture_name_ok(name, len) ? "its name isn't [a-z0-9_], 1 to 40 bytes, or is a device name"
                    : !jpeg || !n ? "no bytes" : NULL;
    if (why) {
        rt_log("tutorials: picture %s left out: %s", name ? name : "(no name)", why);
        return;
    }
    memcpy(pics[npics].name, name, len + 1);
    pics[npics].len = len;
    pics[npics].jpeg = jpeg;
    pics[npics].n = n;
    if (pics_written) pics[npics].ok = picture_write(npics);
    __atomic_store_n(&npics, npics + 1, __ATOMIC_RELEASE);   // the game's file threads look for it (tutorials_file)
}

// A picture a page may name: registered and written. Any other name shows the game's "no image" frame.
static const char *picture_of(const char *name) {
    for (int i = 0; name && i < npics; i++)
        if (pics[i].ok && !strcmp(pics[i].name, name)) return name;
    return "";
}

// ---- the tables

typedef struct { uint32_t col, v; const char *s; } Cell;   // s: a string cell's text
typedef struct { uint32_t id; Cell cell[7]; int n; } Row;

static int cell_size(uint8_t t) {
    static const uint8_t size[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    return t < 14 ? size[t] : 0;
}

static uint32_t row_id(const char *id, int k) {   // the row's name hash: any value the game's tables don't have will do
    uint32_t h = 2166136261u;
    for (const char *p = id; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    return (h ^ (uint32_t)k) * 16777619u;
}

// t with the rows after its own; 0 when t isn't laid out as this expects (checked before anything is written), or when
// one of our row ids is one of the table's.
static uint64_t longer(uint64_t t, const Row *rows, int n) {
    const uint8_t *in = (const uint8_t *)(uintptr_t)t;
    uint32_t h[12];
    memcpy(h, in, sizeof h);
    uint32_t cc = h[2], rc = h[3], co = h[6], ho = h[7], ro = h[8], rl = h[9], so = h[10], sl = h[11];
    if (memcmp(in, "BDAT", 4) || h[1] != 0x3004 || co > ho || (uint64_t)co + 3 * (uint64_t)cc > ho || ho > ro ||
        ro + (uint64_t)rc * rl > so || cc == 0 || cc > 64)
        return 0;
    uint32_t nh = (ro - ho) / 8;   // the index from a row's id to its place, sorted by id
    if (nh != rc || in[co] != 9) return 0;
    uint32_t name[64], width = 0;
    for (uint32_t c = 0; c < cc; c++) {   // every column's size and name, against the row length and the strings
        uint16_t nm;
        memcpy(&nm, in + co + 3 * c + 1, 2);
        if (!cell_size(in[co + 3 * c]) || (uint32_t)nm + 4 > sl) return 0;
        memcpy(&name[c], in + so + nm, 4);
        width += (uint32_t)cell_size(in[co + 3 * c]);
    }
    if (width != rl) return 0;
    size_t extra = 0;
    for (int i = 0; i < n; i++)
        for (int k = 0; k < rows[i].n; k++) {
            uint32_t c = 1;
            while (c < cc && name[c] != rows[i].cell[k].col) c++;
            if (c == cc) return 0;   // a column the table doesn't have
            extra += rows[i].cell[k].s ? strlen(rows[i].cell[k].s) + 1 : 0;
        }
    uint32_t ro2 = ho + 8 * (nh + (uint32_t)n), so2 = (ro2 + (rc + (uint32_t)n) * rl + 3) & ~3u;
    size_t size = (size_t)so2 + sl + extra;
    uint8_t *out = mem_kernel_alloc(size, 16);   // zeroed: the columns we don't set are 0
    memcpy(out, in, ho + 8 * (size_t)nh);
    memcpy(out + ro2, in + ro, (size_t)rc * rl);
    memcpy(out + so2, in + so, sl);
    uint32_t end = sl;
    for (int i = 0; i < n; i++) {
        uint32_t *ix = (uint32_t *)(void *)(out + ho), at = nh + (uint32_t)i;
        for (; at && ix[2 * at - 2] > rows[i].id; at--) ix[2 * at] = ix[2 * at - 2], ix[2 * at + 1] = ix[2 * at - 1];
        if (at && ix[2 * at - 2] == rows[i].id) {
            mem_kernel_free(out, size);
            return 0;
        }
        ix[2 * at] = rows[i].id, ix[2 * at + 1] = rc + (uint32_t)i;
        uint8_t *r = out + ro2 + (size_t)(rc + (uint32_t)i) * rl;
        memcpy(r, &rows[i].id, 4);
        for (uint32_t c = 1, off = (uint32_t)cell_size(in[co]); c < cc; off += (uint32_t)cell_size(in[co + 3 * c]), c++)
            for (int k = 0; k < rows[i].n; k++) {
                if (rows[i].cell[k].col != name[c]) continue;
                uint32_t v = rows[i].cell[k].v;
                if (rows[i].cell[k].s) {
                    size_t len = strlen(rows[i].cell[k].s) + 1;
                    memcpy(out + so2 + end, rows[i].cell[k].s, len);
                    v = end;
                    end += (uint32_t)len;
                }
                memcpy(r + off, &v, (size_t)cell_size(in[co + 3 * c]));
            }
    }
    h[3] = rc + (uint32_t)n, h[8] = ro2, h[10] = so2, h[11] = end;
    memcpy(out, h, sizeof h);
    return (uint64_t)(uintptr_t)out;
}

// The address of the pointer to a table in the game's lists, 0 when it isn't there.
static uint64_t table_slot(uint32_t hash) {
    for (int l = 0; l < TABLE_LIST_COUNT; l++) {
        uint64_t list = LD64(TABLE_LISTS + 16 * (uint64_t)l) ? LD64(TABLE_LISTS + 16 * (uint64_t)l + 8) : 0;
        if (!list) continue;
        for (uint64_t p = LD64(list), e = LD64(list + 8); p < e; p += 16)
            if (LD32(p) == hash) return p + 8;
    }
    return 0;
}

// The game's lists hold our copies, made for every tutorial added so far.
static int tables_in(void) {
    if (tip_first < 0 || made_for != ntuts) return 0;
    for (int i = 0; i < NT; i++)
        if (LD64(slots[i]) != ours[i]) return 0;
    return 1;
}

static const char *words(const Tutorial *t, const char *s) {
    const char *w = t->tr ? t->tr(s) : NULL;
    return w ? w : s;
}

// Puts our rows in, again when the game has loaded a table anew or a tutorial was added. Game thread. When that fails,
// the game gets its own tables back and the tutorials stay out for the run.
void rt_tutorials_tables(void) {
    if (!ntuts || failed || !built_for() || tables_in()) return;
    uint64_t slot[NT], now[NT];
    for (int i = 0; i < NT; i++)
        if (!(slot[i] = table_slot(table_hash[i])) || !(now[i] = LD64(slot[i]))) return;
    for (int i = 0; i < NT; i++)
        if (now[i] == ours[i]) now[i] = theirs[i];   // only some were loaded anew: ours is made from the game's again
    uint32_t next[NT];   // the first row after the game's (and the mods')
    for (int i = 0; i < NT; i++) next[i] = LD32(now[i] + 0x10) + LD32(now[i] + 0xc);
    static Row row[NT][TUTORIALS_MAX * (TUTORIAL_PAGES + 1)];
    int n[NT] = {0};
    for (int i = 0; i < ntuts; i++) {
        const Tutorial *t = tuts[i];
        uint32_t title = next[T_TEXT] + (uint32_t)n[T_TEXT], first = next[T_PAGES] + (uint32_t)n[T_PAGES];
        row[T_TEXT][n[T_TEXT]++] = (Row){row_id(t->id, 0), {{C_STYLE, STYLE_TITLE, 0}, {C_TEXT, 0, words(t, t->title)}}, 2};
        for (int p = 0; p < t->npages; p++) {
            uint32_t text = next[T_TEXT] + (uint32_t)n[T_TEXT];
            row[T_TEXT][n[T_TEXT]++] =
                (Row){row_id(t->id, p + 1), {{C_STYLE, STYLE_PAGE, 0}, {C_TEXT, 0, words(t, t->page[p].text)}}, 2};
            row[T_PAGES][n[T_PAGES]++] =
                (Row){row_id(t->id, p + 1), {{C_IMAGE, 0, picture_of(t->page[p].picture)}, {C_CONTENT, text, 0}}, 2};
        }
        row[T_TIPS][n[T_TIPS]++] = (Row){row_id(t->id, 0),
            {{C_OPERATION, 0, 0}, {C_CATEGORY, (uint32_t)t->category, 0}, {C_LAYOUT, 0, 0},
             {C_ORDER, ORDER_FIRST + (uint32_t)i, 0}, {C_TITLE, title, 0}, {C_FIRST, first, 0},
             {C_LAST, first + (uint32_t)t->npages - 1, 0}}, 7};
    }
    uint64_t made[NT];
    for (int i = 0; i < NT; i++) {
        if (next[i] + (uint32_t)n[i] <= ROW_LIMIT && (made[i] = longer(now[i], row[i], n[i]))) continue;
        rt_log("tutorials: the game's table %08X isn't laid out as expected; no tutorials", table_hash[i]);
        for (int k = 0; k < NT; k++)   // the copies still in place refer to rows the game's new tables may lack
            if (slots[k] && LD64(slots[k]) == ours[k]) ST64(slots[k], theirs[k]);
        tip_first = -1, failed = 1;
        return;
    }
    // The copies made before are left as they are: a reader of the game's may still hold one, and the game reloads
    // these tables rarely, so the waste stays small.
    for (int i = 0; i < NT; i++) {
        slots[i] = slot[i];
        theirs[i] = now[i];
        ours[i] = made[i];
        ST64(slot[i], made[i]);
    }
    tip_first = (int)next[T_TIPS], made_for = ntuts;
    rt_log("tutorials: %d of ours after the game's %u tips (rows from %d)", ntuts, next[T_TIPS] - LD32(now[T_TIPS] + 0x10),
           tip_first);
}

// ---- the marks: bit 0 shown, bit 1 read in Gameplay Tips

// A mod that was turned off keeps its rows in the copies: to the game they are tips never shown, which it doesn't list.
static int there(int i) { return !tuts[i]->folder || mod_state_owner_on(tuts[i]->owner); }
int tutorial_there(const char *id) {
    const int i = index_of(id);
    return i >= 0 && there(i);
}

static uint32_t marks(int i) {
    uint32_t v = 0;
    if (!there(i)) return 0;
    mod_state_value(tuts[i]->owner, key[i], &v);
    return v | (mod_state_on() ? 0 : here[i]);
}

// The marks after adding bits; the mod state is written only when they change.
static uint32_t mark(int i, uint32_t bits) {
    if (!there(i)) return 0;
    uint32_t was = marks(i), v = was | bits;
    here[i] |= (uint8_t)bits;
    if (v == was) return v;
    if (v & ~was & 2) rt_log("tutorials: %s read in Gameplay Tips", tuts[i]->id);
    mod_state_set_value(tuts[i]->owner, key[i], v);
    return v;
}

// The four functions of recomp/tutorials.py: 1 when the tip is ours (the answer in x0). The tables are made here too,
// so the System row's red dot counts ours before Gameplay Tips was opened in this run.
int rt_tutorial_mark(Cpu *c, uint32_t bits, int set) {
    if (!ntuts) return 0;
    rt_tutorials_tables();
    if (!tables_in()) return 0;
    int i = (int)(uint32_t)c->x[0] - tip_first;
    if (i < 0 || i >= ntuts) return 0;
    c->x[0] = ((set ? mark(i, bits) : marks(i)) & bits) != 0;
    return 1;
}

// The marks are the save's: not during a load or before one (the mod state isn't the save's yet).
static int ready(void) { return built_for() && (!mod_state_on() || mod_state_current()); }

int tutorial_seen(const char *id) {
    int i = index_of(id);
    return i >= 0 && ready() && (marks(i) & 1);
}

// ---- opening. rt_call runs the game's code, which may change every caller-saved register: a hook's are put back.

static uint64_t manager_call(Cpu *c, uint64_t fn, uint64_t arg) {
    uint64_t x[19], lr = c->x[30], nzcv = c->nzcv, r;
    __uint128_t v[32];
    memcpy(x, c->x, sizeof x);
    memcpy(v, c->v, sizeof v);
    r = rt_call(c, fn, 2, LD64(UI_MANAGER), arg);
    memcpy(c->x, x, sizeof x);
    memcpy(c->v, v, sizeof v);
    c->x[30] = lr, c->nzcv = nzcv;
    return r;
}

int tutorial_showing(Cpu *c) { return built_for() && LD64(UI_MANAGER) && !(manager_call(c, F_TIP_ENDED, 0) & 1); }

static int open_tip(Cpu *c, int i) {
    rt_tutorials_tables();
    if (!tables_in() || !LD64(UI_MANAGER) || tutorial_showing(c)) return 0;
    manager_call(c, F_TIP_OPEN, (uint64_t)(tip_first + i));
    mark(i, 1);
    rt_log("tutorials: %s opened", tuts[i]->id);
    return 1;
}

// As the game's scripted tips do (main+0x9051b0): marked shown first, so Gameplay Tips lists it with its red dot, and
// the window only when the player's settings want it.
int tutorial_first(Cpu *c, const char *id) {
    int i = index_of(id);
    if (i < 0 || !ready() || !there(i) || (marks(i) & 1)) return 0;
    uint64_t gd = LD64(GAME_DATA);
    const char *off = !cfg_bool("XCX_TUTORIALS") ? "XCX_TUTORIALS=0"
                    : gd && !LD8(gd + OPT_TIP_WINDOW) ? "New Tips Screen is off" : NULL;
    if (!off) return open_tip(c, i);
    mark(i, 1);
    rt_log("tutorials: %s only listed (%s)", id, off);
    return 0;
}

// Not the screen's Filtered tab, where the game's own Related Tips open: it counts its uses in an array by the screen's
// group number without a limit, so a group of ours would count outside it.
int tutorial_list_open(Cpu *c, const char *id) {
    int i = index_of(id);
    if (i < 0 || !ready() || !there(i)) return 0;
    rt_tutorials_tables();
    if (!tables_in() || !LD64(UI_MANAGER)) return 0;
    mark(i, 1);   // the screen lists only tips that were shown
    manager_call(c, F_LIST_OPEN, (uint64_t)(tip_first + i));
    rt_log("tutorials: %s opened in Gameplay Tips", id);
    return 1;
}

int tutorial_list_showing(Cpu *c) { return built_for() && LD64(UI_MANAGER) && (manager_call(c, F_LIST_UP, 0) & 1); }

// ---- the pictures (a file an earlier run wrote is kept when it is the same)

static int picture_write(int i) {
    const RtConfig *cfg = rt_config();
    char dir[1000];
    int w = cfg && cfg->profile ? snprintf(dir, sizeof dir, "%s/tutorials", cfg->profile) : -1;
    if (w < 0 || (size_t)w >= sizeof dir) {
        rt_log("tutorials: picture %s left out: no profile folder, or its path is too long", pics[i].name);
        return 0;
    }
    enum { HEAD = 0xe0, W = 704, H = 400, SHOWN_H = 396 };
    uint8_t *f = calloc(1, HEAD + pics[i].n);
    if (!f) {
        rt_log("tutorials: picture %s left out: out of memory", pics[i].name);
        return 0;
    }
    uint32_t *h = (uint32_t *)(void *)f;
    float one = 1.0f, aspect = (float)H / W;
    memcpy(f, "LAHD", 4);
    h[1] = 10003;
    h[3] = 0x70, h[14] = 6, h[17] = 0xac;
    h[29] = W, h[31] = H;
    memcpy(&h[32], &one, 4), memcpy(&h[33], &aspect, 4);
    for (int k = 36; k <= 38; k++) memcpy(&h[k], &one, 4);
    h[43] = 200, h[44] = 1, h[45] = 1;
    h[50] = HEAD, h[51] = (uint32_t)pics[i].n;
    h[52] = W, h[53] = SHOWN_H, h[54] = W, h[55] = H;
    memcpy(f + HEAD, pics[i].jpeg, pics[i].n);
    snprintf(pics[i].file, sizeof pics[i].file, "%s/%s.wilay", dir, pics[i].name);
    uint64_t had_n = 0;
    uint8_t *had = plat_file_read(pics[i].file, &had_n);
    int ok = had && had_n == HEAD + pics[i].n && !memcmp(had, f, HEAD + pics[i].n);
    free(had);
    if (!ok) plat_file_mkdir_p(dir), ok = plat_file_write_atomic(pics[i].file, f, HEAD + pics[i].n);
    free(f);
    if (!ok) rt_log("tutorials: %s can't be written; its pages show no picture", pics[i].file);
    return ok;
}

// p with its first bytes compared to lit (lower case, '/'), the game's paths in any case and with either slash.
static int path_is(const char *p, const char *lit, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char a = p[i] == '\\' ? '/' : (char)tolower((unsigned char)p[i]);
        if (a != lit[i]) return 0;
    }
    return 1;
}

int tutorials_file(const char *path, char *out, size_t cap) {
    const int have = __atomic_load_n(&npics, __ATOMIC_ACQUIRE);
    if (!have || !path) return 0;
    const char *p = strchr(path, ':'), *name;
    p = p ? p + 1 : path;
    while (*p == '/' || *p == '\\') p++;
    if (strlen(p) < 10 || !path_is(p, "ui/stream/", 10)) return 0;
    name = p + 10;
    for (const char *q = name; *q; q++)
        if (*q == '/' || *q == '\\') name = q + 1;
    size_t n = strlen(name);
    for (int i = 0; i < have; i++) {
        if (!pics[i].ok || n != pics[i].len + 6 || !path_is(name, pics[i].name, pics[i].len) ||
            !path_is(name + pics[i].len, ".wilay", 6))
            continue;
        size_t len = strlen(pics[i].file);
        if (out && len >= cap) return 0;
        if (out) memcpy(out, pics[i].file, len + 1);
        return 1;
    }
    return 0;
}

static int claims(const char *key_) { return tutorials_file(key_, NULL, 0); }
void tutorials_init(void) {
    for (int i = 0; i < npics; i++) pics[i].ok = picture_write(i);
    pics_written = 1;
    romfs_mods_claim_also(claims);
}

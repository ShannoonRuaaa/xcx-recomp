// runtime/mod_state.c on its own, for tests/mod_state_test.py: the game's side (its flag test and set, the survey
// reward grant, the save's Commit and loads, the game data and the party's position) is played by a script on stdin,
// one command per line, and every answer is printed. The mods folder is XCX_MOD_DIR; the save folders are argv[1]
// (the committed save, a copy the test reads its files from) and argv[2] (the working copy, where the game reads its
// save and a Commit writes).
//
//   get <type> <id>          the flag test: "get <handled> <value>"
//   set <type> <id> <value>  the flag set: "set <handled> <old value>"
//   reward <index> <word>    the grant's claimed-mark test (mask 4): "reward <word>", then "claim <word>" from its claim
//   written <slot>           the game opened a slot's data file for writing
//   commit                   the save's Commit (the working copy's state files are then copied to the committed save)
//   read <slot>              the game read a slot's data file to its end
//   time <t>                 the game data's save time
//   title                    the title screen's files load (at boot and at each return to the title)
//   world                    the world's files load (after a load or a new game)
//   nogame                   the game data pointer is null (before the first load)
//   region <r>               the current region
//   leader <x> <y> <z>       the party leader's position
//   skell <0-3> <x> <y> <z>  a party Skell's place in the game data; "skells": all four (0,0,0: none)
//   walk <x> <y> <z>         the leader alone moves (the game data keeps the position it was loaded with)
//   interior <n>             the world the party is in (0: Mira)
//   land <0|1>               whether the map has land past the game's own (map_overlay_can_load); "asked": how often it
//                            was asked
//   mapasked <0|1>           whether the game has asked for the map yet (map_overlay_asked; 1 from the start)
//   moved                    "moved <mod_state_take_moved()>"
//   busy <0|1>               a save file is open for writing
//   present <n>              n presents, each 1/fps seconds on the clock mod_state.c reads
//   fps <n>                  the presents' rate (60 at the start)
//   sync                     prints "sync" (the test waits for it before it changes the mods folder)
//   reload                   the mods' files are read again, the enabled list as it was (romfs_mods_reload)
//   pos                      the party's positions in the game data: "pos x y z" (the first; all four must agree)
//   owner <id>               a runtime owner (mod_state_owner)
//   vset <owner> <name> <v>  a runtime value set (mod_state_set_value)
//   vget <owner> <name>      a runtime value: "vget <found> <value>"
//   has <owner>              "has <n>": entries the held save keeps for the owner (mod_state_has)
//   forget <owner>           "forget <n>": drops them (mod_state_forget)
//   data <slot> <text>       the slot's data file in the working copy (sts/game/<slot>) as the game has written it
//   slotneeds <slot | ->     "slotneeds <how many>" and a line "need <id> <version or -> <name>" for each
//                            (mod_state_slot_needs; -: the save in play)
//   running <id>             "running <id> <mod_state_mod_running>"
//   needed <id>              "needed <id> <mod_state_needed>"
//   luahost                  the Lua host starts (mod_ui_reset); before it, or a "lua" line, it hasn't
//   lua <id> <status>        the Lua host, started with the first of these, publishes the mod with this status
//                            (MOD_LOADED 1, ...)
//   missing <slot number>    "missing <slot> <needed> <not running>" and the ids of those (saves_need_of)
//   label <slot>             "label <slot> <text>" (saves_need_label)
//   count <id>...            "count <saves>" that need one of them (saves_need_count)
//   page <page>              the page of slots, 0-based
//   newest <time>            "newest <slot number>" (saves_need_continue_slot)
//   screenopens              a Save or Load screen opens
//   titlepad <pad> <choice> <1 when Continue is usable>   one frame of the title's row: "titlepad <pad> <choice, or - without a confirm>"
//   loadpad <row> <pad> [used] [Save screen]           one frame of the Load screen: "loadpad <pad>"
//   asking                   "asking <slot number or ->" (saves_need_asking)
//   reply <0|1>              saves_need_answer
//   begun                    "begun <n>": how often the safe start heard that a save loads (mod_safestart_save_loads)
//   feature <name>           "feature <found> <owner>" (mod_state_feature)
//   cap <name> <0|1>         registers or switches a capability: "cap <name> <on>" (mod_capability_set)
//   needs <folder>           "needs <unmet> <what it lacks, or ->" (mod_requires_unmet)
//   ready                    "ready <mod_capabilities_ready()>"
//   publish                  writes mods/capabilities.txt (mod_capabilities_publish): "publish"
//   loads                    "loads <mod_state_loads()> <mod_state_current()>"
//   saveloads                "saveloads <mod_state_save_loads()> <mod_state_switches()>"
//   play                     "play <mod_state_current()> <mod_state_same_play()>"
//   loadscreen <0|1>         the in-game menu's Load screen opens or ends (mod_state_load_screen)
//   option <feature> <key>   "option <count> <numbers...>" (mod_state_option: -1 not given, 0 null)
//   pageset <folder> <field> <v>  the Mods tab sets a field of a mod.json settings page (with XCX_TEST_MOD_SETTINGS)
// Answered and heard flags (mod_state.h): every hook the commands register prints "heard ..." when it hears a set.
//   answer <name> <v|->      registers an answer (mod_state_answer) that reads v ('-': declines, get returns 0)
//   hook <owner> <name> <v>  the flag hooks (mod_state_flag_hook, registered at the first) answer that flag v and
//                            take its sets ("heard hook ..."); hook2 the same with a second registration ("heard hook2")
//   hookn <k>                registers k more hooks that answer and take nothing: "hookn <1 or 0 each>"
//   gamehook <type> <id> <v|->  a game flag hook (mod_state_game_flag_hook) answering v ('-': listens only)
//   fset <owner> <name> <v>  "fset <declared>" (mod_state_set_flag)
//   site <n> <b0> <b1> <b2>  a FrontierNav site's 3 bytes in the game data (as the game's save holds them)
//   sites                    "sites <n>:<b0>.<b1>.<b2> ..." of every mod site number (110-143) not at fe.0.0
//   newgame                  the FrontierNav sites as a New Game has them (fe 00 00 each)
// The item box's collectible list (runtime/collect_box.c, which each present runs after mod_state_update):
//   boxreset                 the game points the list at its block in the game data (a load or a New Game does)
//   boxfill                  the block holds one of each of the game's 300 collectibles
//   boxput <row> <count>     a pickup: the row's entry in the list gets the count (a new entry in the first free
//                            one): "boxput <1 | 0 when the list is full>"
//   boxdrop <row>            a sale or use of all of them: the row's entry is emptied
//   box                      "box <capacity> <row>:<count> ..." of the list, then "block <row>:<count> ..." of
//                            the block
//   blockput <slot> <row> <count>  the block's entry in that slot (as a save's list holds it)
//   blockslot <slot>         "slot <slot> <row>:<count>" of the block (0:0 for an empty slot)
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <malloc.h>
#define usable_size _msize
#else
#include <malloc.h>
#define usable_size malloc_usable_size
#endif

// mod_state.c's realloc always moves the block and poisons the old one, so a pointer kept across a realloc fails here
// every time instead of only when the allocator happens to move the block.
static void *moving_realloc(void *p, size_t n) {
    void *q = malloc(n ? n : 1);
    if (!q) return NULL;
    if (p) {
        size_t old = usable_size(p);
        memcpy(q, p, old < n ? old : n);
        memset(p, 0xAA, old);
        free(p);
    }
    return q;
}
#define realloc moving_realloc
// The clock: mod_state.c's waits are in time, and the presents here move a clock of their own.
#define plat_now_ns test_now_ns
static uint64_t fake_ns = 1000000000ull, step_ns = 16666667ull;
uint64_t test_now_ns(void) { return fake_ns; }
#define plat_sleep_ms test_sleep_ms   // a wait for a file: letgo's countdown
void test_sleep_ms(uint32_t ms);
#define plat_file_read test_file_read   // holdfile's can't be read
#define plat_file_size test_file_size   // emptyfile's is empty
#include "saves_need.h"
#include "../runtime/mod_state.c"
#include "../runtime/mod_ids.c"
#include "../runtime/ui_text.h"
#define lock needs_lock   // each has its own
#include "../runtime/saves_need.c"
#undef lock
#undef realloc
#undef plat_now_ns
#undef plat_sleep_ms
#undef plat_file_read
#undef plat_file_size

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static uint32_t claim_word;
void collect_box_update(void);
void *mem_kernel_alloc(uint64_t size, uint64_t align) {   // the runtime's guest-visible memory: here host memory is
    (void)align;                                           // the guest's, as in the game
    return calloc(1, size);
}
static int busy;
static int t_page;
int save_pages_current(void) { return t_page; }
const char *ui_text(UiTextId id) { return id == UI_SAVE_NEEDS_MOD ? "Needs %s" : ""; }
const char *menu_text(UiTextId id) { (void)id; return ""; }   // mod_data_pages.c, notes about stored settings: then in English
static char committed[1100], working[1100];
// runtime/map_overlay.c's answer for a spot past the game's own land: "land <0|1>" (1: the map has it)
static int map_land, map_asked, game_asked = 1;
int map_overlay_asked(void) { return game_asked; }
int map_overlay_can_load(float x, float z) { (void)x, (void)z, map_asked++; return map_land; }

static int spy;   // spywrite: say whether a slot still counts as being written when its file is
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("log ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    if (spy && !strncmp(fmt, "mods: state of %s (save", 23)) {
        va_start(ap, fmt);
        const char *slot = va_arg(ap, const char *);
        printf("spywrite %d\n", mod_state_slot_writing(slot));
        if (spy > 1) mod_state_slot_written(slot);   // the game writes it again meanwhile
        va_end(ap);
    }
}
static char held_file[1300];   // holdfile: another program has this file open and shares it with nobody ("": none)
static int letgo;              // ... and closes it in the wait with this number (0: never)
static int held_empty;         // emptyfile: ... and has just made it empty, to write it
uint8_t *plat_file_read(const char *path, uint64_t *size);
int64_t plat_file_size(const char *path);
static int is_held(const char *path) {
    const size_t n = strlen(path), k = strlen(held_file);
    return k && n >= k && !strcmp(path + n - k, held_file);
}
uint8_t *test_file_read(const char *path, uint64_t *size) { return is_held(path) ? NULL : plat_file_read(path, size); }
int64_t test_file_size(const char *path) { return held_empty && is_held(path) ? 0 : plat_file_size(path); }
void test_sleep_ms(uint32_t ms) {
    (void)ms;
    if (letgo && !--letgo) held_file[0] = 0;
}
void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("fatal ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    exit(3);
}
static int saves_begun;
void mod_safestart_save_loads(void) { saves_begun++; }   // mod_safestart.c: a save loads
void rt_mods_shutdown(void) {}   // the platform layer's exit path
const char *cfg_get(const char *name) { return getenv(name); }
int fs_save_busy(void) { return busy; }
const char *romfs_mods_dir(void) { return getenv("XCX_MOD_DIR"); }
// runtime/mod_ids.c's profile (its records file) and bdat_merge.c's name hash
const RtConfig *rt_config(void) {
    static RtConfig c;
    c.profile = getenv("XCX_PROFILE_DIR");
    return &c;
}
uint32_t bdat_merge_name_hash(const char *s, size_t n) {
    uint32_t h = 0, k;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        memcpy(&k, s + i, 4);
        k *= 0xcc9e2d51u;
        k = (k << 15 | k >> 17) * 0x1b873593u;
        h ^= k;
        h = (h << 13 | h >> 19) * 5 + 0xe6546b64u;
    }
    k = 0;
    switch (n & 3) {
    case 3: k ^= (uint32_t)(uint8_t)s[i + 2] << 16; /* fall through */
    case 2: k ^= (uint32_t)(uint8_t)s[i + 1] << 8; /* fall through */
    case 1:
        k ^= (uint8_t)s[i];
        k *= 0xcc9e2d51u;
        k = (k << 15 | k >> 17) * 0x1b873593u;
        h ^= k;
    }
    h ^= (uint32_t)n;
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    return h ^ (h >> 16);
}
// romfs_mods.c's list of enabled mods, read the way it reads it (one id per line), and its generation: here a hash of
// the list file, so a changed file is a new generation as a rebuild would make it.
static char *list_text(void) {
    char path[1100];
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", getenv("XCX_MOD_DIR"));
    uint64_t n;
    return (char *)plat_file_read(path, &n);
}
int romfs_mods_enabled(char (*ids)[65], int cap) {
    char *t = list_text(), *save = NULL;
    int n = 0;
    for (char *l = t ? strtok_r(t, "\r\n", &save) : NULL; l && n < cap; l = strtok_r(NULL, "\r\n", &save))
        if (*l && *l != '#' && strlen(l) < 65 && !mod_requires_unmet(l, NULL, 0))   // as romfs_mods.c leaves them out
            snprintf(ids[n++], 65, "%s", l);
    free(t);
    return n;
}
int romfs_mods_numbered(char (*ids)[65], int cap) { return romfs_mods_enabled(ids, cap); }
static uint32_t set_folders[8];   // "setfolder": the set numbers the mods' files use
static int nset_folders;
int romfs_mods_set_folders(uint32_t *out, int cap) {
    int n = nset_folders < cap ? nset_folders : cap;
    memcpy(out, set_folders, (size_t)n * sizeof *out);
    return n;
}
// romfs_mods.c's reload, which a capability switched on or off asks for: a new generation, as its rebuild would make
static uint32_t reloads;
void romfs_mods_reload(void) { reloads++; }
uint32_t romfs_mods_generation(void) {
    char *t = list_text();
    uint32_t h = 2166136261u ^ reloads;
    for (const char *p = t ? t : ""; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    free(t);
    return h;
}
static int at_title = 1;
static uint32_t world_loads;
int romfs_mods_at_title(void) { return at_title; }
uint32_t romfs_mods_world_loads(void) { return world_loads; }
uint32_t romfs_mods_scene(void) { return world_loads * 2 + (at_title ? 1u : 0u); }
void romfs_mods_load_started(void) { at_title = 1; }
int rt_world_loaded(void) { return world_loads && !at_title; }

// The guest addresses mod_state.c reads: the game data pointer, the region pointer and the leader's position, in one
// mapping at their real addresses; the game data and the region object are host memory they point to.
#define LOW (GAMEDATA_PTR & ~0xffffull)
#define HIGH ((LEADER_POS + 0x10000) & ~0xffffull)
static uint8_t gamedata[0x9B000], region_obj[0x100];
static uint8_t world_obj[0x180];
static uint64_t world_ptr;
// The inventory collect_box.c reads (its pointer at main+0x1d55b58), mapped apart: the collectible list's record is
// the inventory's tenth 40-byte record (begin, end, a flag, a counter pointer, then the capacity and the entry size).
#define INVENTORY_SLOT (MAIN_BASE + 0x1d55b58ull)
#define BOX_LOW (INVENTORY_SLOT & ~0xffffull)
#define BOX_REC (inventory + 0x10 + 9 * 40 + 8)
#define BOX_BLOCK (gamedata + 0x6FF60)
static uint8_t inventory[0x400];

static void *map_at(uint64_t low, uint64_t size) {
#ifdef _WIN32
    void *p = VirtualAlloc((void *)(uintptr_t)low, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *p = mmap((void *)(uintptr_t)low, size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) p = NULL;
#endif
    return p;
}

static void box_reset(void) {
    uint64_t begin = (uint64_t)(uintptr_t)BOX_BLOCK;
    memcpy(BOX_REC, &begin, 8);
    memcpy(BOX_REC + 8, &(uint64_t){begin + 300 * 12}, 8);
    memcpy(BOX_REC + 0x20, &(uint16_t){300}, 2);
    memcpy(BOX_REC + 0x22, &(uint16_t){12}, 2);
}

static void box_print(const char *what, const uint8_t *list, uint32_t n) {
    printf("%s", what);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t w;
        memcpy(&w, list + i * 12, 4);
        if (w) printf(" %u:%u", w & 0x1fff, (w >> 19) & 0x3ff);
    }
    printf("\n");
}

static void map_guest(void) {
#ifdef _WIN32
    void *p = VirtualAlloc((void *)(uintptr_t)LOW, HIGH - LOW, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *p = mmap((void *)(uintptr_t)LOW, HIGH - LOW, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
                   -1, 0);
    if (p == MAP_FAILED) p = NULL;
#endif
    if (p != (void *)(uintptr_t)LOW || map_at(BOX_LOW, 0x10000) != (void *)(uintptr_t)BOX_LOW) {
        printf("fatal cannot map the guest addresses\n");
        exit(2);
    }
    *(uint64_t *)(uintptr_t)GAMEDATA_PTR = (uint64_t)(uintptr_t)gamedata;
    *(uint64_t *)(uintptr_t)REGION_PTR = (uint64_t)(uintptr_t)region_obj;
    world_ptr = (uint64_t)(uintptr_t)world_obj;
    *(uint64_t *)(uintptr_t)WORLD_GOT = (uint64_t)(uintptr_t)&world_ptr;
    *(uint64_t *)(uintptr_t)INVENTORY_SLOT = (uint64_t)(uintptr_t)inventory;
    box_reset();
}

static void copy_states(void) {   // the Commit's copy of the working copy's mods folder into the committed save
    char from[1300], to[1300];
    const char *slots[] = {"gamedata01", "gamedata02", "gamedata03", "gamedataa"};
    for (int i = 0; i < 4; i++) {
        snprintf(from, sizeof from, "%s/mods/state-%s.json", working, slots[i]);
        uint64_t n;
        uint8_t *d = plat_file_read(from, &n);
        if (!d) continue;
        snprintf(to, sizeof to, "%s/mods", committed);
        plat_file_mkdir_p(to);
        snprintf(to, sizeof to, "%s/mods/state-%s.json", committed, slots[i]);
        plat_file_write_atomic(to, d, n);
        free(d);
    }
}

// ---- the hooks the script registers
static struct { char name[64]; int answers; uint32_t v; } t_answers[16];
static int t_nanswers;
static int t_answer_get(const char *owner, const char *name, uint32_t *v, int which) {
    (void)owner, (void)name;
    if (!t_answers[which].answers) return 0;
    *v = t_answers[which].v;
    return 1;
}
static int t_answer_set(const char *owner, const char *name, uint32_t v, int which) {
    printf("heard answer %s %s/%s %u\n", t_answers[which].name, owner, name, v);
    return 1;
}
// one function pair per registration (the hooks get no context)
#define T_ANSWER(i) \
    static int t_get##i(const char *o, const char *n, uint32_t *v) { return t_answer_get(o, n, v, i); } \
    static int t_set##i(const char *o, const char *n, uint32_t v) { return t_answer_set(o, n, v, i); }
T_ANSWER(0) T_ANSWER(1) T_ANSWER(2) T_ANSWER(3)
static ModFlagGet t_gets[] = {t_get0, t_get1, t_get2, t_get3};
static ModFlagSet t_sets[] = {t_set0, t_set1, t_set2, t_set3};
static struct { char owner[64], name[96]; uint32_t v; } t_hooked[8];
static int t_nhooked;
static int t_hook_get(const char *owner, const char *name, uint32_t *v) {
    for (int i = 0; i < t_nhooked; i++)
        if (!strcmp(t_hooked[i].owner, owner) && !strcmp(t_hooked[i].name, name)) {
            *v = t_hooked[i].v;
            return 1;
        }
    return 0;
}
static int t_hook_set(const char *owner, const char *name, uint32_t v) {
    uint32_t ignored;
    if (!t_hook_get(owner, name, &ignored)) return 0;
    printf("heard hook %s/%s %u\n", owner, name, v);
    return 1;
}
static struct { char owner[64], name[96]; uint32_t v; } t_hooked2[8];
static int t_nhooked2;
static int t_hook2_get(const char *owner, const char *name, uint32_t *v) {
    for (int i = 0; i < t_nhooked2; i++)
        if (!strcmp(t_hooked2[i].owner, owner) && !strcmp(t_hooked2[i].name, name)) {
            *v = t_hooked2[i].v;
            return 1;
        }
    return 0;
}
static int t_hook2_set(const char *owner, const char *name, uint32_t v) {
    uint32_t ignored;
    if (!t_hook2_get(owner, name, &ignored)) return 0;
    printf("heard hook2 %s/%s %u\n", owner, name, v);
    return 1;
}
// declines, after writing *v (a hook may): the caller must not take that as the flag's value
static int t_none_get(const char *owner, const char *name, uint32_t *v) { (void)owner, (void)name, *v = 99; return 0; }
static int t_none_set(const char *owner, const char *name, uint32_t v) { (void)owner, (void)name, (void)v; return 0; }
static struct { uint32_t type, id, v; int answers; } t_game[24];
static int t_ngame;
static int t_game_get(uint32_t type, uint32_t id, uint32_t *v) {
    for (int i = 0; i < t_ngame; i++)
        if (t_game[i].type == type && t_game[i].id == id && t_game[i].answers) {
            *v = t_game[i].v;
            return 1;
        }
    return 0;
}
static int t_wanted(const char *id, void *ctx) {
    const char (*ids)[65] = ctx;
    for (int i = 0; i < 8; i++)
        if (!strcmp(ids[i], id) || !strcmp(ids[i], "*")) return 1;
    return 0;
}
static void t_game_set(uint32_t type, uint32_t id, uint32_t v) { printf("heard game %u:%u %u\n", type, id, v); }

// ---- a mod's store and what its parts share (runtime/mod_store.c)
#include "mod_store.h"
static ModStore *store_of(const char *id) {   // each open once, as by one part of the mod
    static struct { char id[65]; ModStore *s; } open[8];
    int i = 0;
    while (open[i].id[0] && strcmp(open[i].id, id)) i++;
    if (!open[i].id[0]) snprintf(open[i].id, sizeof open[i].id, "%s", id), open[i].s = mod_store_open(id);
    return open[i].s;
}
static uint32_t keep(const char *id, uint32_t what, const char *name, uint32_t value, const void *from, void *to, uint32_t n) {
    const WasmKeepAsk k = {.what = what, .side = WASM_MOD_SCRIPT, .len = (uint32_t)strlen(name), .value = value, .name = name, .from = from, .to = to, .n = n};
    uint32_t out = what == WASM_ASK_STORE_GET ? value : 0;
    mod_store_answer(store_of(id), &k, &out);
    return out;
}
// Two parts of a mod at once: each sets 1,500 keys of its own, and one shares blocks the other reads, all of one byte.
static uint32_t race_kept[2], race_torn;
static void race(void *part) {
    const int me = (int)(intptr_t)part;
    static uint8_t bytes[2][WASM_KEEP_BYTES];
    char name[32];
    for (int i = 0; i < 1500; i++) {
        snprintf(name, sizeof name, "race%d/%d", me, i);
        race_kept[me] += keep("isle", WASM_ASK_STORE_SET, name, (uint32_t)i, NULL, NULL, 0);
        if (!me) memset(bytes[0], i & 0xff, sizeof bytes[0]), keep("isle", WASM_ASK_SHARE, "race", 0, bytes[0], NULL, (uint32_t)(1000 + i));
        else {
            const uint32_t n = keep("isle", WASM_ASK_SHARED, "race", 0, NULL, bytes[1], sizeof bytes[1]);
            for (uint32_t k = 0; k < n; k++) race_torn += bytes[1][k] != (uint8_t)(n - 1000);
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(committed, sizeof committed, "%s", argv[1]);
    snprintf(working, sizeof working, "%s", argv[2]);
    map_guest();
    if (getenv("XCX_TEST_MOD_SETTINGS")) {   // "@setting:" options: the mods' settings files (runtime/mod_settings.c)
        extern void mod_settings_directory(const char *dir);
        extern void mod_data_pages_install(void);
        mod_settings_directory(getenv("XCX_TEST_MOD_SETTINGS"));
        mod_data_pages_install();
    }
    mod_state_set_save_dir(working);   // the game reads its save from the working copy
    char line[512];
    while (fgets(line, sizeof line, stdin)) {
        char cmd[32] = "", a[128] = "", b[128] = "";
        unsigned long u1 = 0, u2 = 0, u3 = 0;
        float f1, f2, f3;
        Cpu c;
        memset(&c, 0, sizeof c);
        if (sscanf(line, "%31s", cmd) != 1) continue;
        if (!strcmp(cmd, "get") && sscanf(line, "%*s %lu %lu", &u1, &u2) == 2) {
            c.x[0] = u1, c.x[1] = u2;
            int h = mod_flag_get(&c);
            printf("get %d %llu\n", h, (unsigned long long)c.x[0]);
        } else if (!strcmp(cmd, "set") && sscanf(line, "%*s %lu %lu %lu", &u1, &u2, &u3) == 3) {
            c.x[0] = u1, c.x[1] = u2, c.x[2] = u3;
            int h = mod_flag_set(&c);
            printf("set %d %llu\n", h, (unsigned long long)c.x[8]);
        } else if (!strcmp(cmd, "reward") && sscanf(line, "%*s %lu %lu", &u1, &u2) == 2) {
            uint64_t w = mod_reward_test(u1, u2, 4);
            printf("reward %llu\n", (unsigned long long)w);
            claim_word = (uint32_t)u2 | 0x100;   // the word at the store's address, apart from the tested word
            printf("claim %llu\n", (unsigned long long)mod_reward_claim(u2 | 4, (uint64_t)(uintptr_t)&claim_word));
        } else if (!strcmp(cmd, "cflag") && sscanf(line, "%*s %lu", &u1) == 1) {
            printf("cflag %llu\n", (unsigned long long)mod_collect_flag(u1));
        } else if (!strcmp(cmd, "cgame") && sscanf(line, "%*s %lu", &u1) == 1) {
            printf("cgame %llu %llu\n", (unsigned long long)mod_collect_flag_game_only(u1),
                   (unsigned long long)mod_collect_reward_flag_game_only(u1));
        } else if (!strcmp(cmd, "creward") && sscanf(line, "%*s %lu", &u1) == 1) {
            printf("creward %llu\n", (unsigned long long)mod_collect_reward_flag(u1));
        } else if (!strcmp(cmd, "written") && sscanf(line, "%*s %127s", a) == 1) {
            mod_state_slot_written(a);
        } else if (!strcmp(cmd, "commit")) {
            mod_state_before_commit(working);
            copy_states();
        } else if (!strcmp(cmd, "read") && sscanf(line, "%*s %127s", a) == 1) {
            mod_state_save_read(a);
        } else if (!strcmp(cmd, "time") && sscanf(line, "%*s %lu", &u1) == 1) {
            *(uint64_t *)(uintptr_t)GAMEDATA_PTR = (uint64_t)(uintptr_t)gamedata;
            memcpy(gamedata + GD_SAVE_TIME, &(uint32_t){(uint32_t)u1}, 4);
        } else if (!strcmp(cmd, "menuload")) {   // the in-game menu's Load request ended with a save loaded
            mod_state_menu_load();
        } else if (!strcmp(cmd, "begun")) {   // how often the safe start heard that a save loads
            printf("begun %d\n", saves_begun);
        } else if (!strcmp(cmd, "title")) {
            at_title = 1;
        } else if (!strcmp(cmd, "fresh")) {   // the game just started: no title or world file read yet
            at_title = 0;
            world_loads = 0;
        } else if (!strcmp(cmd, "world")) {
            if (at_title) world_loads++;
            at_title = 0;
        } else if (!strcmp(cmd, "nogame")) {
            *(uint64_t *)(uintptr_t)GAMEDATA_PTR = 0;
        } else if (!strcmp(cmd, "interior") && sscanf(line, "%*s %lu", &u1) == 1) {
            memcpy(world_obj + 0x140, &(uint32_t){(uint32_t)u1}, 4);
        } else if (!strcmp(cmd, "region") && sscanf(line, "%*s %lu", &u1) == 1) {
            memcpy(region_obj + 0xb0, &(uint32_t){(uint32_t)u1}, 4);
        } else if (!strcmp(cmd, "leader") && sscanf(line, "%*s %f %f %f", &f1, &f2, &f3) == 3) {
            float v[3] = {f1, f2, f3};
            memcpy((void *)(uintptr_t)LEADER_POS, v, sizeof v);
            for (int p = 0; p < 4; p++) memcpy(gamedata + GD_POSITION + 16 * p, v, sizeof v);
        } else if (!strcmp(cmd, "skell") && sscanf(line, "%*s %lu %f %f %f", &u1, &f1, &f2, &f3) == 4) {
            float v[3] = {f1, f2, f3};
            memcpy(gamedata + GD_POSITION + 16 * (4 + u1), v, sizeof v);
        } else if (!strcmp(cmd, "skells")) {
            printf("skells");
            for (int p = 4; p < 8; p++) {
                float v[3];
                memcpy(v, gamedata + GD_POSITION + 16 * p, sizeof v);
                printf(" %.0f,%.0f,%.0f", v[0], v[1], v[2]);
            }
            printf("\n");
        } else if (!strcmp(cmd, "walk") && sscanf(line, "%*s %f %f %f", &f1, &f2, &f3) == 3) {
            float v[3] = {f1, f2, f3};
            memcpy((void *)(uintptr_t)LEADER_POS, v, sizeof v);
        } else if (!strcmp(cmd, "land") && sscanf(line, "%*s %lu", &u1) == 1) {
            map_land = (int)u1;
        } else if (!strcmp(cmd, "mapasked") && sscanf(line, "%*s %lu", &u1) == 1) {
            game_asked = (int)u1;
        } else if (!strcmp(cmd, "asked")) {
            printf("asked %d\n", map_asked);
        } else if (!strcmp(cmd, "moved")) {
            printf("moved %d\n", mod_state_take_moved());
        } else if (!strcmp(cmd, "busy") && sscanf(line, "%*s %lu", &u1) == 1) {
            busy = (int)u1;
        } else if (!strcmp(cmd, "present") && sscanf(line, "%*s %lu", &u1) == 1) {
            for (unsigned long i = 0; i < u1; i++) {
                fake_ns += step_ns;
                mod_state_update();
                collect_box_update();
            }
        } else if (!strcmp(cmd, "fps") && sscanf(line, "%*s %lu", &u1) == 1 && u1) {
            step_ns = 1000000000ull / u1;
        } else if (!strcmp(cmd, "labels") && sscanf(line, "%*s %127s", a) == 1) {   // as the merge takes them
            int n = 0;
            BdatId *ids = mod_ids_of(a, &n);
            for (int i = 0; i < n; i++)
                if (ids[i].label[0]) printf("label %s %s %d\n", ids[i].name, ids[i].label, ids[i].label_taken);
            free(ids);
        } else if (!strcmp(cmd, "answers") && sscanf(line, "%*s %127s", a) == 1) {   // flags' answers, as the merge takes them
            int n = 0;
            BdatId *ids = mod_ids_of(a, &n);
            for (int i = 0; i < n; i++)
                if (ids[i].kind == BDAT_ID_FLAG) printf("answers %s %s\n", ids[i].name, ids[i].answer ? ids[i].answer : "-");
            free(ids);
        } else if (!strcmp(cmd, "idof") && sscanf(line, "%*s %127s", a) == 1) {
            char id[64];
            int is = mod_ids_id_of(a, id);
            printf("idof %s %d \"%s\"\n", a, is, id);
        } else if (!strcmp(cmd, "site") && sscanf(line, "%*s %lu %127s", &u1, a) == 2) {
            unsigned v[3];
            if (u1 <= MOD_SITE_LAST && sscanf(line, "%*s %*u %u %u %u", &v[0], &v[1], &v[2]) == 3)
                for (int k = 0; k < 3; k++) gamedata[GD_FN_SITES + 3 * u1 + k] = (uint8_t)v[k];
        } else if (!strcmp(cmd, "sites")) {
            printf("sites");
            for (unsigned n = MOD_SITE_FIRST; n <= MOD_SITE_LAST; n++) {
                const uint8_t *b = gamedata + GD_FN_SITES + 3 * n;
                if (b[0] != 0xfe || b[1] || b[2]) printf(" %u:%u.%u.%u", n, b[0], b[1], b[2]);
            }
            printf("\n");
        } else if (!strcmp(cmd, "newgame")) {
            for (unsigned n = 0; n <= MOD_SITE_LAST; n++) {
                gamedata[GD_FN_SITES + 3 * n] = 0xfe;
                gamedata[GD_FN_SITES + 3 * n + 1] = gamedata[GD_FN_SITES + 3 * n + 2] = 0;
            }
        } else if (!strcmp(cmd, "reload")) {   // the mods' files are read again, the enabled list as it was
            romfs_mods_reload();
        } else if (!strcmp(cmd, "sync")) {
            printf("sync\n");
        } else if (!strcmp(cmd, "owner") && sscanf(line, "%*s %127s", a) == 1) {
            mod_state_owner(a);
        } else if (!strcmp(cmd, "vset") && sscanf(line, "%*s %127s %127s %lu", a, b, &u1) == 3) {
            mod_state_set_value(a, b, (uint32_t)u1);
        } else if (!strcmp(cmd, "sget") && sscanf(line, "%*s %127s %127s %lu", a, b, &u1) == 3) {
            printf("sget %u\n", keep(a, WASM_ASK_STORE_GET, b, (uint32_t)u1, NULL, NULL, 0));
        } else if (!strcmp(cmd, "sset") && sscanf(line, "%*s %127s %127s %lu", a, b, &u1) == 3) {
            printf("sset %u\n", keep(a, WASM_ASK_STORE_SET, b, (uint32_t)u1, NULL, NULL, 0));
        } else if (!strcmp(cmd, "sfill") && sscanf(line, "%*s %127s %lu", a, &u1) == 2) {   // so many keys k/0, k/1...: how many were taken
            uint32_t kept = 0;
            for (unsigned long i = 0; i < u1; i++) snprintf(b, sizeof b, "k/%lu", i), kept += keep(a, WASM_ASK_STORE_SET, b, (uint32_t)i, NULL, NULL, 0);
            printf("sfill %u\n", kept);
        } else if (!strcmp(cmd, "share") && sscanf(line, "%*s %127s %127s %lu %lu", a, b, &u1, &u2) == 4) {   // so many bytes of this value
            static uint8_t bytes[2 * WASM_KEEP_BYTES];
            memset(bytes, (int)u2, sizeof bytes);
            const uint32_t before = mod_store_shares();
            const uint32_t did = keep(a, WASM_ASK_SHARE, b, 0, bytes, NULL, (uint32_t)u1);
            printf("share %u %u\n", did, mod_store_shares() - before);
        } else if (!strcmp(cmd, "shared") && sscanf(line, "%*s %127s %127s %lu", a, b, &u1) == 3) {   // into room for so many: how many, the last one, the one after it
            static uint8_t bytes[WASM_KEEP_BYTES + 1];
            memset(bytes, 0xee, sizeof bytes);
            const uint32_t n = keep(a, WASM_ASK_SHARED, b, 0, NULL, bytes, (uint32_t)u1);
            printf("shared %u %u %u\n", n, n ? bytes[n - 1] : 0, bytes[n]);
        } else if (!strcmp(cmd, "sclose") && sscanf(line, "%*s %127s", a) == 1) {   // its only part ends, and another starts
            ModStore *s = store_of(a);
            mod_store_close(s);
            printf("sclose %d\n", mod_store_open(a) == s);
        } else if (!strcmp(cmd, "race")) {
            store_of("isle");
            PlatThread *t[2];
            for (int i = 0; i < 2; i++) t[i] = plat_thread_new(race, (void *)(intptr_t)i, "part");
            for (int i = 0; i < 2; i++) plat_thread_join(t[i]);
            printf("race %u %u\n", race_kept[0] + race_kept[1], race_torn);
        } else if (!strcmp(cmd, "saved") && sscanf(line, "%*s %127s", a) == 1) {   // save.loaded's saved_version
            char v[32] = "-";
            int ok = mod_state_saved_version(a, v, sizeof v);
            printf("saved %d %s\n", ok, ok ? v : "-");
        } else if (!strcmp(cmd, "vget") && sscanf(line, "%*s %127s %127s", a, b) == 2) {
            uint32_t v = 0;
            int ok = mod_state_value(a, b, &v);
            printf("vget %d %u\n", ok, v);
        } else if (!strcmp(cmd, "has") && sscanf(line, "%*s %127s", a) == 1) {
            printf("has %d\n", mod_state_has(a));
        } else if (!strcmp(cmd, "forget") && sscanf(line, "%*s %127s", a) == 1) {
            const uint32_t before = mod_state_forgets();
            printf("forget %d\n", mod_state_forget(a));
            printf("forgets %u\n", mod_state_forgets() - before);
        } else if (!strcmp(cmd, "data") && sscanf(line, "%*s %23s %127s", a, b) == 2) {
            char path[1300];
            snprintf(path, sizeof path, "%s/sts/game", working);
            plat_file_mkdir_p(path);
            snprintf(path, sizeof path, "%s/sts/game/%s", working, a);
            plat_file_write(path, b, strlen(b));
        } else if (!strcmp(cmd, "slotneeds") && sscanf(line, "%*s %127s", a) == 1) {
            ModNeed list[8];
            int n = mod_state_slot_needs(strcmp(a, "-") ? a : NULL, list, 8);
            printf("slotneeds %d\n", n);
            for (int i = 0; i < n && i < 8; i++)
                printf("need %s %s %s\n", list[i].id, list[i].version[0] ? list[i].version : "-", list[i].name);
        } else if (!strcmp(cmd, "running") && sscanf(line, "%*s %127s", a) == 1) {
            printf("running %s %d\n", a, mod_state_mod_running(a));
        } else if (!strcmp(cmd, "needed") && sscanf(line, "%*s %127s", a) == 1) {
            printf("needed %s %d\n", a, mod_state_needed(a));
        } else if (!strcmp(cmd, "luahost")) {
            mod_ui_reset("");
        } else if (!strcmp(cmd, "missing") && sscanf(line, "%*s %lu", &u1) == 1) {
            ModNeed list[8];
            int all = saves_need_of((int)u1, 0, list, 8), n = saves_need_of((int)u1, 1, list, 8);
            printf("missing %lu %d %d", u1, all, n);
            for (int i = 0; i < n && i < 8; i++) printf(" %s", list[i].id);
            printf("\n");
        } else if (!strcmp(cmd, "count")) {   // saves that need one of the mods named ("*": any)
            char ids[8][65] = {{0}};
            sscanf(line, "%*s %64s %64s %64s", ids[0], ids[1], ids[2]);
            printf("count %d\n", saves_need_count(t_wanted, ids));
        } else if (!strcmp(cmd, "label") && sscanf(line, "%*s %127s", a) == 1) {
            char text[160];
            saves_need_label(a, text, sizeof text);
            printf("label %s %s\n", a, text);
        } else if (!strcmp(cmd, "page") && sscanf(line, "%*s %lu", &u1) == 1) {
            t_page = (int)u1;
        } else if (!strcmp(cmd, "newest") && sscanf(line, "%*s %lu", &u1) == 1) {
            printf("newest %d\n", saves_need_continue_slot((uint32_t)u1));
        } else if (!strcmp(cmd, "titlepad") && sscanf(line, "%*s %lu %lu %lu", &u1, &u2, &u3) == 3) {
            static uint8_t menu[0x200];
            menu[0x151] = (uint8_t)u3;
            const uint32_t pad = rt_saves_ask_title_pad((uint32_t)u1);   // the game looks at the choice after a confirm only
            if (pad & 4) printf("titlepad %u %u\n", pad, rt_saves_ask_title_choice((uint64_t)(uintptr_t)menu, (uint32_t)u2));
            else printf("titlepad %u -\n", pad);
        } else if (!strcmp(cmd, "loadpad")) {
            static uint8_t scene[0x438 + 4 * 0xc5b0];
            unsigned long row = 0, pad = 0, used = 1, saves = 0;
            sscanf(line, "%*s %lu %lu %lu %lu", &row, &pad, &used, &saves);
            scene[0] = (uint8_t)saves;
            *(int32_t *)(scene + 0x168) = (int32_t)row;
            scene[0x438 + row * 0xc5b0 + 9] = (uint8_t)used;
            printf("loadpad %u\n", rt_saves_ask_load((uint64_t)(uintptr_t)scene, (uint32_t)pad));
        } else if (!strcmp(cmd, "asking")) {
            int slot;
            if (saves_need_asking(&slot)) printf("asking %d\n", slot);
            else printf("asking -\n");
        } else if (!strcmp(cmd, "letgo") && sscanf(line, "%*s %lu", &u1) == 1) {
            letgo = (int)u1;
        } else if (!strcmp(cmd, "spywrite")) {
            spy = strstr(line, "again") ? 2 : 1;
        } else if (!strcmp(cmd, "slotwriting") && sscanf(line, "%*s %127s", a) == 1) {
            printf("slotwriting %d\n", mod_state_slot_writing(a));
        } else if (!strcmp(cmd, "holdfile") || !strcmp(cmd, "emptyfile")) {   // the end of its path; none: let go
            held_empty = cmd[0] == 'e';
            if (sscanf(line, "%*s %1299s", held_file) != 1) held_file[0] = 0;
        } else if (!strcmp(cmd, "screenopens")) {
            saves_need_screen_opens();
        } else if (!strcmp(cmd, "titlemove") && sscanf(line, "%*s %lu", &u1) == 1) {
            printf("titlemove %u\n", rt_saves_ask_title_move((uint32_t)u1));
        } else if (!strcmp(cmd, "reply") && sscanf(line, "%*s %lu", &u1) == 1) {
            saves_need_answer((int)u1);
        } else if (!strcmp(cmd, "lua") && sscanf(line, "%*s %64s %lu", a, &u1) == 2) {
            if (!mod_ui_host_started()) mod_ui_reset("");
            static ModView v;
            snprintf(v.id, sizeof v.id, "%s", a);
            v.status = (int)u1;
            mod_ui_publish(&v);
        } else if (!strcmp(cmd, "cap") && sscanf(line, "%*s %127s %lu", a, &u1) == 2) {
            mod_capability_set(a, (int)u1);
            printf("cap %s %d\n", a, mod_capability_on(a));
        } else if (!strcmp(cmd, "capstate") && sscanf(line, "%*s %127s", a) == 1) {
            printf("capstate %s %d\n", a, mod_capability_state(a));
        } else if (!strcmp(cmd, "ready")) {
            printf("ready %d\n", mod_capabilities_ready());
        } else if (!strcmp(cmd, "publish")) {
            mod_capabilities_publish();
            printf("publish\n");
        } else if (!strcmp(cmd, "needs") && sscanf(line, "%*s %127s", a) == 1) {
            char why[200];
            int unmet = mod_requires_unmet(a, why, sizeof why);
            printf("needs %d %s\n", unmet, unmet && why[0] ? why : "-");
        } else if (!strcmp(cmd, "option") && sscanf(line, "%*s %127s %127s", a, b) == 2) {
            double v[MOD_OPTION_VALUES];
            int n = mod_state_option(a, b, v, MOD_OPTION_VALUES);
            printf("option %d", n);
            for (int i = 0; i < n; i++) printf(" %g", v[i]);
            printf("\n");
        } else if (!strcmp(cmd, "pageset") && sscanf(line, "%*s %127s %127s %lu", a, b, &u1) == 3) {
            // the Mods tab changes a field of a mod.json settings page (runtime/mod_data_pages.c)
            extern int mod_data_page_set(const char *folder, const char *field, int value, int done);
            printf("pageset %d\n", getenv("XCX_TEST_MOD_SETTINGS") ? mod_data_page_set(a, b, (int)u1, 1) : 0);
        } else if (!strcmp(cmd, "answer") && sscanf(line, "%*s %127s %127s", a, b) == 2) {
            int i = t_nanswers < 4 ? t_nanswers : 3;
            snprintf(t_answers[i].name, sizeof t_answers[i].name, "%s", a);
            t_answers[i].answers = strcmp(b, "-") != 0;
            t_answers[i].v = (uint32_t)strtoul(b, NULL, 10);
            int ok = mod_state_answer(a, t_gets[i], t_sets[i]);
            if (ok && t_nanswers < 4) t_nanswers++;
            printf("answer %d\n", ok);
        } else if (!strcmp(cmd, "hook") && sscanf(line, "%*s %63s %95s %lu", a, b, &u1) == 3 && t_nhooked < 8) {
            if (!t_nhooked) mod_state_flag_hook(t_hook_get, t_hook_set);
            snprintf(t_hooked[t_nhooked].owner, 64, "%s", a);
            snprintf(t_hooked[t_nhooked].name, 96, "%s", b);
            t_hooked[t_nhooked++].v = (uint32_t)u1;
        } else if (!strcmp(cmd, "hook2") && sscanf(line, "%*s %63s %95s %lu", a, b, &u1) == 3 && t_nhooked2 < 8) {
            if (!t_nhooked2) mod_state_flag_hook(t_hook2_get, t_hook2_set);
            snprintf(t_hooked2[t_nhooked2].owner, 64, "%s", a);
            snprintf(t_hooked2[t_nhooked2].name, 96, "%s", b);
            t_hooked2[t_nhooked2++].v = (uint32_t)u1;
        } else if (!strcmp(cmd, "hookn") && sscanf(line, "%*s %lu", &u1) == 1) {
            int r[8], k = u1 < 8 ? (int)u1 : 8;   // registered first: a refusal logs a line of its own
            for (int i = 0; i < k; i++) r[i] = mod_state_flag_hook(t_none_get, t_none_set);
            printf("hookn");
            for (int i = 0; i < k; i++) printf(" %d", r[i]);
            printf("\n");
        } else if (!strcmp(cmd, "gamehook") && sscanf(line, "%*s %lu %lu %127s", &u1, &u2, a) == 3 && t_ngame < 24) {
            t_game[t_ngame].type = (uint32_t)u1, t_game[t_ngame].id = (uint32_t)u2;
            t_game[t_ngame].answers = strcmp(a, "-") != 0;
            t_game[t_ngame].v = (uint32_t)strtoul(a, NULL, 10);
            int ok = mod_state_game_flag_hook((uint32_t)u1, (uint32_t)u2, t_game_get, t_game_set);
            if (ok) t_ngame++;
            printf("gamehook %d\n", ok);
        } else if (!strcmp(cmd, "fset") && sscanf(line, "%*s %127s %127s %lu", a, b, &u1) == 3) {
            printf("fset %d\n", mod_state_set_flag(a, b, (uint32_t)u1));
        } else if (!strcmp(cmd, "feature") && sscanf(line, "%*s %127s", a) == 1) {
            char o[64] = "-";
            int ok = mod_state_feature(a, o, sizeof o);
            printf("feature %d %s\n", ok, o);
        } else if (!strcmp(cmd, "places")) {   // the regions' places in the lists (mod_ids_regions)
            ModIdRegion r[64];
            int n = mod_ids_regions(r, 64);
            for (int i = 0; i < n; i++)
                printf("place %u %s %s %s %s\n", r[i].number, r[i].mod, r[i].name,
                       r[i].spot[0] ? (r[i].before ? "before" : "after") : "-", r[i].spot[0] ? r[i].spot : "-");
        } else if (!strcmp(cmd, "enable")) {   // the Mods tab: these mods on, highest first, and no others
            char path[1100];
            snprintf(path, sizeof path, "%s/romfs-enabled.txt", getenv("XCX_MOD_DIR"));
            FILE *f = fopen(path, "wb");
            for (char *save = NULL, *m = strtok_r(line + 6, " \r\n", &save); m; m = strtok_r(NULL, " \r\n", &save))
                fprintf(f, "%s\n", m);
            fclose(f);
        } else if (!strcmp(cmd, "start")) {   // the game reads its first data table
            mod_ids_sets_start();
        } else if (!strcmp(cmd, "keptsets")) {   // the regions' sets as the game started with them, and their owners
            ModIdRegion r[64];
            int n = mod_ids_region_sets(r, 64);
            for (int i = 0; i < n; i++) {
                char f[65], name[MOD_ID_NAME];
                int ok = mod_ids_set_of(r[i].set_number, f, sizeof f, name, sizeof name);
                printf("kept %u %s %u %s/%s\n", r[i].number, r[i].set, r[i].set_number, ok ? f : "-", ok ? name : "-");
            }
        } else if (!strcmp(cmd, "sets")) {   // the regions' sets (mod_ids_regions), each as its number's owner has it
            ModIdRegion r[64];
            int n = mod_ids_regions(r, 64);
            for (int i = 0; i < n; i++) {
                char f[65] = "-", name[MOD_ID_NAME] = "-";
                if (!mod_ids_set_of(r[i].set_number, f, sizeof f, name, sizeof name)) strcpy(f, "-"), strcpy(name, "-");
                printf("set %s/%s %s %u %s/%s\n", r[i].mod, r[i].name, r[i].set[0] ? r[i].set : "-", r[i].set_number, f,
                       name);
            }
        } else if (!strcmp(cmd, "setfolder") && sscanf(line, "%*s %lu", &u1) == 1) {   // a mod's gimmick/<number>/
            if (nset_folders < 8) set_folders[nset_folders++] = (uint32_t)u1;
        } else if (!strcmp(cmd, "waiting") && sscanf(line, "%*s %127s", a) == 1) {   // mod_ids_rows_waiting
            uint32_t t[64];
            int n = mod_ids_rows_waiting(a, t, 64);
            printf("waiting %s", a);
            for (int i = 0; i < n; i++) printf(" %08X", t[i]);
            printf("\n");
        } else if (!strcmp(cmd, "rowend") && sscanf(line, "%*s %lx %lu", &u1, &u2) == 2) {   // mod_ids_rows_end
            uint32_t t = (uint32_t)u1, e = (uint32_t)u2;
            mod_ids_rows_end(&t, &e, 1, romfs_mods_generation());
        } else if (!strcmp(cmd, "declares") && sscanf(line, "%*s %127s %lx", a, &u1) == 2) {   // mod_ids_declares_rows
            printf("declares %s %d\n", a, mod_ids_declares_rows(a, (uint32_t)u1));
        } else if (!strcmp(cmd, "folder") && sscanf(line, "%*s %127s", a) == 1) {   // mod_ids_folder
            char f[65];
            int ok = mod_ids_folder(a, f, sizeof f);
            printf("folder %d %s\n", ok, ok ? f : "-");
        } else if (!strcmp(cmd, "boxreset")) {
            box_reset();
        } else if (!strcmp(cmd, "boxfill")) {
            for (uint32_t i = 0; i < 300; i++)
                memcpy(BOX_BLOCK + i * 12, &(uint32_t){(i + 1) | 27u << 13 | 1u << 19}, 4);
        } else if ((!strcmp(cmd, "boxput") && sscanf(line, "%*s %lu %lu", &u1, &u2) == 2) ||
                   (!strcmp(cmd, "boxdrop") && sscanf(line, "%*s %lu", &u1) == 1)) {
            uint64_t begin;
            uint16_t cap;
            memcpy(&begin, BOX_REC, 8);
            memcpy(&cap, BOX_REC + 0x20, 2);
            uint8_t *list = (uint8_t *)(uintptr_t)begin, *e = NULL, *free_e = NULL;
            for (uint32_t i = 0; i < cap; i++) {
                uint32_t w;
                memcpy(&w, list + i * 12, 4);
                if (w && (w & 0x1fff) == u1) e = list + i * 12;
                if (!w && !free_e) free_e = list + i * 12;
            }
            if (!strcmp(cmd, "boxdrop")) {
                if (e) memset(e, 0, 12);
                continue;
            }
            if (!e) e = free_e;
            if (e) {
                memcpy(e, &(uint32_t){(uint32_t)u1 | 27u << 13 | (uint32_t)u2 << 19}, 4);
                memcpy(e + 4, &(uint32_t){0x50 + (uint32_t)u1}, 4);   // the entry's other words, to see them kept
            }
            printf("boxput %d\n", e != NULL);
        } else if (!strcmp(cmd, "blockput") && sscanf(line, "%*s %lu %lu %lu", &u1, &u2, &u3) == 3 && u1 < 300) {
            memcpy(BOX_BLOCK + u1 * 12, &(uint32_t){(uint32_t)u2 | 27u << 13 | (uint32_t)u3 << 19}, 4);
        } else if (!strcmp(cmd, "blockslot") && sscanf(line, "%*s %lu", &u1) == 1 && u1 < 300) {
            uint32_t w;
            memcpy(&w, BOX_BLOCK + u1 * 12, 4);
            printf("slot %lu %u:%u\n", u1, w & 0x1fff, (w >> 19) & 0x3ff);
        } else if (!strcmp(cmd, "box")) {
            uint64_t begin;
            uint16_t cap;
            memcpy(&begin, BOX_REC, 8);
            memcpy(&cap, BOX_REC + 0x20, 2);
            char head[32];
            snprintf(head, sizeof head, "box %u", cap);
            box_print(head, (const uint8_t *)(uintptr_t)begin, cap);
            box_print("block", BOX_BLOCK, 300);
        } else if (!strcmp(cmd, "loads")) {
            printf("loads %u %d\n", mod_state_loads(), mod_state_current());
        } else if (!strcmp(cmd, "saveloads")) {
            printf("saveloads %u %u\n", mod_state_save_loads(), mod_state_switches());
        } else if (!strcmp(cmd, "play")) {
            printf("play %d %d\n", mod_state_current(), mod_state_same_play());
        } else if (!strcmp(cmd, "loadscreen") && sscanf(line, "%*s %lu", &u1) == 1) {
            mod_state_load_screen((int)u1);
        } else if (!strcmp(cmd, "pos")) {
            float v[4][3];
            for (int p = 0; p < 4; p++) memcpy(v[p], gamedata + GD_POSITION + 16 * p, sizeof v[p]);
            int same = 1;
            for (int p = 1; p < 4; p++) same &= !memcmp(v[p], v[0], sizeof v[0]);
            printf("pos %.1f %.1f %.1f%s\n", v[0][0], v[0][1], v[0][2], same ? "" : " (party apart)");
        } else {
            printf("fatal unknown command: %s", line);
            return 2;
        }
    }
    return 0;
}

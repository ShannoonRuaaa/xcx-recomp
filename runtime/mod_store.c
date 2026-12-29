// A mod's own numbers and the blocks its parts share (mod_store.h).
#include "mod_store.h"
#include "host.h"
#include "mod_state.h"
#include "platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STORES = 96 };   // mods with a part that runs at once: more than the runtime's 64 scripts and 16 that draw
enum { SAID_KEY = 1, SAID_FULL = 2, SAID_EARLY = 4, SAID_BLOCK = 8, SAID_BLOCKS = 16, SAID_MEMORY = 32, SAID_OFF = 64 };
typedef struct { char name[MOD_STORE_KEY + 1]; uint32_t n; uint8_t bytes[MOD_STORE_BLOCK]; } Block;
struct ModStore {
    char id[65];
    int users;
    Block *blocks;                 // MOD_STORE_BLOCKS of them, from the first share on; one without a name is free
    uint32_t loads, shares;        // the save the blocks are of (mod_state_save_loads)
    uint32_t keys, keys_loads;     // how many the store holds, counted in this state (mod_state_loads)
    unsigned said;                 // what the log has said of this mod
};
static ModStore stores[STORES];
static PlatMutex lock = PLAT_MUTEX_INIT;        // stores, their blocks
static PlatMutex keys_lock = PLAT_MUTEX_INIT;   // a set: two parts at once must not both take the last place
static uint32_t shares;

ModStore *mod_store_open(const char *id) {
    ModStore *s = NULL, *room = NULL;
    plat_mutex_lock(&lock);
    for (int i = 0; i < STORES && !s; i++) {
        if (stores[i].users && !strcmp(stores[i].id, id)) s = &stores[i];
        else if (!stores[i].users && !room) room = &stores[i];
    }
    if (!s && (s = room)) {
        memset(s, 0, sizeof *s);
        snprintf(s->id, sizeof s->id, "%s", id);
    }
    if (s) s->users++;
    plat_mutex_unlock(&lock);
    return s;
}

void mod_store_close(ModStore *s) {
    if (!s) return;
    plat_mutex_lock(&lock);
    if (!--s->users) free(s->blocks), s->blocks = NULL;
    plat_mutex_unlock(&lock);
}

uint32_t mod_store_shares(void) { return __atomic_load_n(&shares, __ATOMIC_ACQUIRE); }
uint32_t mod_store_shares_of(const ModStore *s) { return s ? __atomic_load_n(&s->shares, __ATOMIC_ACQUIRE) : 0; }

static void say(ModStore *s, unsigned what, const char *line) {
    if (!(__atomic_fetch_or(&s->said, what, __ATOMIC_RELAXED) & what)) rt_log("mod store: %s: %s", s->id, line);
}

// The key or name, ended by a 0. 0: not one.
static int named(const WasmKeepAsk *k, char out[MOD_STORE_KEY + 1]) {
    if (!k->len || k->len > MOD_STORE_KEY) return 0;
    for (uint32_t i = 0; i < k->len; i++) {
        const char c = k->name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '/')) return 0;
        out[i] = c;
    }
    out[k->len] = 0;
    return 1;
}

// ---- The store
// A save is in play, and what is read is its own. While the game moves its save time on a fast travel it still is: a get that said "none"
// then would have the mod write its first values over the player's. The mods start before the game has said what it can do, and asking the
// mod state then would settle that too early (mod_wasm.c, answer). At the title the mod state can already hold a save while the player still
// picks another: a set there would end up in that one.
static int in_play(void) { return mod_capabilities_ready() && rt_world_loaded() && mod_state_same_play(); }

// Else said, once: what a get and a set find then.
static int usable(ModStore *s) {
    if (!mod_state_on()) return say(s, SAID_OFF, "its store does nothing: the mod state is off (XCX_MOD_STATE=0)"), 0;
    if (!in_play()) return say(s, SAID_EARLY, "asks for its store while no save is in play: a get gives what it names for none, a set is refused (wait for on_save_loaded)"), 0;
    if (!mod_state_owner_on(s->id)) return say(s, SAID_OFF, "its store does nothing: the mod is off, or its mod.json was not read"), 0;
    return 1;
}

static void get(ModStore *s, const char *name, uint32_t *out) {
    uint32_t v;
    if (usable(s) && mod_state_value(s->id, name, &v)) *out = v;
}

static uint32_t set(ModStore *s, const char *name, uint32_t v) {
    uint32_t was;
    if (!usable(s)) return 0;
    int kept = 1;
    plat_mutex_lock(&keys_lock);
    if (!mod_state_value(s->id, name, &was)) {
        const uint32_t loads = mod_state_loads();
        if (s->keys_loads != loads) s->keys = (uint32_t)mod_state_count_values(s->id, "store/"), s->keys_loads = loads;
        kept = s->keys < MOD_STORE_KEYS;
        s->keys += (uint32_t)kept;
    }
    if (kept) mod_state_set_value(s->id, name, v);
    plat_mutex_unlock(&keys_lock);
    if (!kept) say(s, SAID_FULL, "its store is full (2,048 keys): a new key is refused");
    return (uint32_t)kept;
}

// ---- The blocks (lock held)
static void of_this_save(ModStore *s) {
    const uint32_t loads = mod_state_save_loads();
    if (s->loads != loads && s->blocks) memset(s->blocks, 0, MOD_STORE_BLOCKS * sizeof *s->blocks);
    s->loads = loads;
}

static Block *block_of(ModStore *s, const char *name) {
    for (int i = 0; s->blocks && i < MOD_STORE_BLOCKS; i++)
        if (!strcmp(s->blocks[i].name, name)) return &s->blocks[i];
    return NULL;
}

// 0 shared, else why not.
static unsigned share(ModStore *s, const char *name, const WasmKeepAsk *k) {
    of_this_save(s);
    Block *b = block_of(s, name);
    if (!k->n && !b) return 0;
    if (!s->blocks && !(s->blocks = calloc(MOD_STORE_BLOCKS, sizeof *s->blocks))) return SAID_MEMORY;
    if (!b && !(b = block_of(s, ""))) return SAID_BLOCKS;
    if (b->name[0] && b->n == k->n && !memcmp(b->bytes, k->from, k->n)) return 0;
    snprintf(b->name, sizeof b->name, "%s", k->n ? name : "");   // no bytes: the name is free again
    memcpy(b->bytes, k->from, k->n), b->n = k->n;
    if (k->side != WASM_MOD_DRAWS) __atomic_add_fetch(&s->shares, 1, __ATOMIC_RELEASE), __atomic_add_fetch(&shares, 1, __ATOMIC_RELEASE);
    return 0;
}

void mod_store_answer(void *store, const WasmKeepAsk *k, uint32_t *out) {
    ModStore *s = store;
    char name[6 + MOD_STORE_KEY + 1] = "store/", *own = name + 6;
    if (!s) return;
    if (!named(k, own)) {
        say(s, SAID_KEY, "a key or a block's name is 1 to 48 bytes of a-z, 0-9, '.', '_', '-' and '/': another one is refused");
        return;
    }
    if (k->what == WASM_ASK_STORE_GET) get(s, name, out);
    else if (k->what == WASM_ASK_STORE_SET) *out = set(s, name, k->value);
    else if (k->what == WASM_ASK_SHARE) {
        if (k->n > MOD_STORE_BLOCK) {
            say(s, SAID_BLOCK, "a block it shares has more than 4,096 bytes: refused");
            return;
        }
        plat_mutex_lock(&lock);
        const unsigned why = share(s, own, k);
        plat_mutex_unlock(&lock);
        if (why == SAID_BLOCKS) say(s, why, "it shares 8 blocks: a ninth is refused");
        if (why == SAID_MEMORY) say(s, why, "no memory for what it shares");
        *out = !why;
    } else if (k->what == WASM_ASK_SHARED) {
        plat_mutex_lock(&lock);
        of_this_save(s);
        const Block *b = block_of(s, own);
        const uint32_t n = !b ? 0 : b->n < k->n ? b->n : k->n;
        if (n) memcpy(k->to, b->bytes, n);
        plat_mutex_unlock(&lock);
        *out = n;
    }
}

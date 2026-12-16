// Layout nodes that outlive their layout file (XCX DE 2.0.0; recomp/layout_files.py adds the hooks for that build alone).
//
// The game's file cache counts references per entry (the cache at x0 of main+0x924af0, entries of 0x128 bytes from
// +0x388: the file's memory at +0x110, the count at +0x120, a nonzero byte at +0x125 while the file is loaded). When
// main+0x924af0 takes the last reference away, the entry goes on a list with a countdown and its memory is freed on the
// seventh cache update after that (main+0x924c80, from the cache's per-frame update main+0x927e10). A layout node
// (vtable main+0x1c94318, set up by main+0xa2f7ec) takes no reference of its own: it keeps the file's address at +0xe0,
// and its resource (+0x340) and +0x428 point into the file, which every draw reads (main+0xa310a0; main+0xa31e20 on the
// first draw sizes the node's per-frame buffers by the file's record count). The reference belongs to the load request.
// Normally it outlives the nodes it made; a request let go early drops it in its destructor (main+0x91bf54), and its
// nodes are destroyed with it. When a press lands at the wrong moment during character creation, two nodes of such a
// request stay alive, hidden, and first draw a minute later in the scene after the name box: their file was freed long
// before, and the game crashes writing their matrices through a pointer made from the next file's bytes
// (main+0xa2ab38, main+0xa2c710, main+0xa31e20). What keeps those two nodes alive was not traced; this file does not
// depend on it.
//
// The fix gives such nodes the reference they never took: the release that would take a file's last reference while
// live nodes use the file is kept back, and the cache's per-frame update makes it, through the game's own function,
// once the last of them is destroyed. Files of requests that end normally are not affected (their nodes are gone first).
//
// The count of a file's live nodes is read at the entry of main+0x924af0, before the lock the game takes there. Two
// threads that each drop one of a file's last two references at once both see two and both go ahead: that file is then
// freed as the game would free it, without this protection, which is no worse than the game and needs two releases of
// one file in the same instant. A node freed without its destructor (none was seen) would
// keep its file counted, and such a file is held until the cache's release of every entry. Objects set up through
// main+0xa375e0, which reads +0xe0 and shares the node's initialization (main+0xa2fcd0), are not counted.
//
// Cost: a hash table insert at each node's setup and a removal at its destruction, two loads from the entry at every
// release, a lookup and a look through the held files (at most 256) at each release of a last reference and when a
// file's first node is set up or its last destroyed, and one atomic load per frame while no held file is due.

#include <stdint.h>
#include <string.h>

#include "host.h"
#include "nvn_hmap.h"
#include "platform/platform.h"

#define MAIN 0x7000000000ull
#define F_RELEASE (MAIN + 0x924af0)
#define OWNER_CACHE 0xe8              // main+0x927e10's owner (x0) keeps its cache here
#define NODE_FILE 0xe0                // the layout file
#define ENTRIES 0x388
#define ENTRY_SIZE 0x128
#define ENTRY_DATA 0x110
#define ENTRY_REFS 0x120
#define ENTRY_LOADED 0x125
#define HELD_MAX 256
#define LOGGED 8

typedef struct { uint64_t cache, file; int entry, due; } Held;   // due: no live node uses the file any more

static nvn_hmap nodes = {.klen = 8}, users = {.klen = 8};   // node -> its file; file -> its live nodes (absent: none)
static Held held[HELD_MAX];
static int n_held, n_due, logged, held_full, peak;
static unsigned kept, let_go;
static PlatMutex lock = PLAT_MUTEX_INIT;

// Holding lock. The held file, else -1.
static int held_of(uint64_t file) {
    for (int i = 0; i < n_held; i++)
        if (held[i].file == file) return i;
    return -1;
}

// Holding lock. Forget held file h (swaps the last one into its place).
static void drop(int h) {
    if (held[h].due) __atomic_sub_fetch(&n_due, 1, __ATOMIC_RELEASE);
    held[h] = held[--n_held];
}

// Holding lock. One live node more (add) or less (!add) uses file.
static void use(uint64_t file, int add) {
    uintptr_t n = (uintptr_t)nvn_hm_get(&users, &file);
    n = add ? n + 1 : n - 1;
    if (n) nvn_hm_put(&users, &file, (void *)n);
    else nvn_hm_del(&users, &file);
    int h = n <= 1 && n_held ? held_of(file) : -1;
    if (h < 0) return;
    if (!n && !held[h].due) held[h].due = 1, __atomic_add_fetch(&n_due, 1, __ATOMIC_RELEASE);
    else if (n && held[h].due) held[h].due = 0, __atomic_sub_fetch(&n_due, 1, __ATOMIC_RELEASE);   // used again
}

// main+0xa2f7ec: the node (x0) has its layout file at +0xe0. A node set up again may have another file.
void rt_layout_files_setup(Cpu *c) {
    uint64_t node = c->x[0];
    if (!node) return;
    uint64_t file = LD64(node + NODE_FILE);
    plat_mutex_lock(&lock);
    uint64_t old = (uint64_t)(uintptr_t)nvn_hm_get(&nodes, &node);
    if (old != file) {
        if (old) use(old, 0);
        if (file) nvn_hm_put(&nodes, &node, (void *)(uintptr_t)file), use(file, 1);
        else nvn_hm_del(&nodes, &node);
    }
    plat_mutex_unlock(&lock);
}

// main+0xa2fac0: the node (x0) is destroyed. The last node of a held file makes its reference due.
void rt_layout_files_destroy(Cpu *c) {
    uint64_t node = c->x[0];
    if (!node) return;
    plat_mutex_lock(&lock);
    uint64_t file = (uint64_t)(uintptr_t)nvn_hm_del(&nodes, &node);
    if (file) use(file, 0);
    plat_mutex_unlock(&lock);
}

// main+0x924af0: the cache (x0) lets go of a reference to entry w1, or of every entry (w1 = -1). Nonzero: kept back, the
// call does nothing.
int rt_layout_files_release(Cpu *c) {
    uint64_t cache = c->x[0];
    int entry = (int)(uint32_t)c->x[1];
    if (entry == -1) {   // the game frees every entry, whatever its count: the held ones go with them
        plat_mutex_lock(&lock);
        for (int i = n_held; i-- > 0;)
            if (held[i].cache == cache) drop(i);
        plat_mutex_unlock(&lock);
        return 0;
    }
    uint64_t e = cache + ENTRIES + (uint64_t)entry * ENTRY_SIZE;
    if (entry < 0 || !LD8(e + ENTRY_LOADED) || LD32(e + ENTRY_REFS) != 1) return 0;
    uint64_t file = LD64(e + ENTRY_DATA);
    uintptr_t n = 0;
    int keep = 0, full = 0, log = 0, new_peak = 0;
    unsigned k, g;
    plat_mutex_lock(&lock);
    int h = held_of(file);
    if (h >= 0) drop(h);   // a release more than the game took: the reference kept for it goes, as in the game
    else if ((n = (uintptr_t)nvn_hm_get(&users, &file)) > 0) {
        if (n_held < HELD_MAX) {
            held[n_held++] = (Held){cache, file, entry, 0};
            keep = 1;
            kept++;
            log = logged < LOGGED && ++logged;
            if (n_held > peak) peak = n_held, new_peak = peak >= 16 && (peak & (peak - 1)) == 0;
        } else full = !held_full++;
    }
    k = kept, g = let_go;
    plat_mutex_unlock(&lock);
    if (full) rt_log("layout files: %d files held already; a last release goes ahead under a live node", HELD_MAX);
    if (log) rt_log("layout files: the last reference to file entry %d is kept while %d live node(s) use it", entry, (int)n);
    if (new_peak) rt_log("layout files: %d files held at once; %u kept so far, %u let go", peak, k, g);
    return keep;
}

// main+0x927e10, once a frame: held files of this owner's cache whose nodes are all gone are let go, through the game's
// release, on the thread that updates that cache. That release
// passes the hook in main+0x924af0 again: the record is gone and no node uses the file, so it goes ahead; a node set
// up for the file in between holds it again.
void rt_layout_files_update(Cpu *c) {
    if (!__atomic_load_n(&n_due, __ATOMIC_ACQUIRE)) return;
    uint64_t cache = c->x[0] + OWNER_CACHE;
    Held done[HELD_MAX];
    int n = 0;
    plat_mutex_lock(&lock);
    for (int i = n_held; i-- > 0;)
        if (held[i].due && held[i].cache == cache) done[n++] = held[i], drop(i);
    let_go += (unsigned)n;
    plat_mutex_unlock(&lock);
    uint64_t x[31];
    __uint128_t v[32];
    uint64_t nzcv = c->nzcv;
    memcpy(x, c->x, sizeof x);
    memcpy(v, c->v, sizeof v);
    for (int i = 0; i < n; i++) {
        uint64_t e = done[i].cache + ENTRIES + (uint64_t)done[i].entry * ENTRY_SIZE;
        if (LD64(e + ENTRY_DATA) != done[i].file || !LD8(e + ENTRY_LOADED) || !LD32(e + ENTRY_REFS)) continue;
        rt_call(c, F_RELEASE, 2, done[i].cache, (uint64_t)(uint32_t)done[i].entry);
    }
    memcpy(c->x, x, sizeof x);
    memcpy(c->v, v, sizeof v);
    c->nzcv = nzcv;
}

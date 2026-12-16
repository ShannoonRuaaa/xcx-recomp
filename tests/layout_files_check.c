// runtime/layout_files.c on a stand-in file cache and layout nodes: which last releases are kept back, and when the
// update makes them. Built and run by tests/layout_files_test.py.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/layout_files.c"

static int failures, logged_lines, full_lines, peak_lines, calls, reentered;
static uint64_t call_cache, call_entry, between_node, between_file;
void rt_log(const char *fmt, ...) {
    logged_lines++;
    full_lines += strstr(fmt, "held already") != NULL;
    peak_lines += strstr(fmt, "at once") != NULL;
}
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }

#define CHECK(cond, what) do { if (!(cond)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); } } while (0)
#define AT(p) ((uint64_t)(uintptr_t)(p))
#define N_ENTRIES 300

static _Alignas(16) unsigned char cache[ENTRIES + N_ENTRIES * ENTRY_SIZE], cache2[ENTRIES + N_ENTRIES * ENTRY_SIZE];
static unsigned char *cur = cache;   // the cache the helpers below work on
static _Alignas(16) unsigned char files[N_ENTRIES][16], node_mem[4][0x100];
static _Alignas(16) unsigned char arena[100000 * 0x40 + 0x100];   // stand-in nodes at many addresses (+0xe0 is read)
#define NODE(i) (AT(arena) + (uint64_t)(i) * 0x40)
static Cpu cpu;

static uint64_t entry_at(int i) { return AT(cur) + ENTRIES + (uint64_t)i * ENTRY_SIZE; }
static void load(int i, uint32_t refs) {   // entry i holds files[i] with refs references
    ST64(entry_at(i) + ENTRY_DATA, AT(files[i]));
    *(uint32_t *)(uintptr_t)(entry_at(i) + ENTRY_REFS) = refs;
    *(uint8_t *)(uintptr_t)(entry_at(i) + ENTRY_LOADED) = 1;
}
static uint32_t refs(int i) { return *(uint32_t *)(uintptr_t)(entry_at(i) + ENTRY_REFS); }

// The game's release, as far as this file sees it: one reference less (or every entry, at -1).
static void game_release(uint64_t c, int entry) {
    if (entry < 0) {
        for (int i = 0; i < N_ENTRIES; i++) *(uint8_t *)(uintptr_t)(c + ENTRIES + (uint64_t)i * ENTRY_SIZE + ENTRY_LOADED) = 0;
        return;
    }
    uint32_t *r = (uint32_t *)(uintptr_t)(c + ENTRIES + (uint64_t)entry * ENTRY_SIZE + ENTRY_REFS);
    if (*r) --*r;
}
// What the generated main+0x924af0 does: the hook, then the body unless the hook kept the call back.
static int release(int entry) {
    cpu.x[0] = AT(cur), cpu.x[1] = (uint32_t)entry;
    if (rt_layout_files_release(&cpu)) return 1;
    game_release(AT(cur), entry);
    return 0;
}
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list ap;
    va_start(ap, n);
    call_cache = va_arg(ap, uint64_t), call_entry = va_arg(ap, uint64_t);
    va_end(ap);
    calls++;
    if (fn != F_RELEASE || n != 2) failures++, printf("FAIL: rt_call(%llx, %d)\n", (unsigned long long)fn, n);
    if (between_node) {   // another thread sets up a node of the file between the update's look and its call
        ST64(between_node + NODE_FILE, between_file);
        Cpu other = {0};
        other.x[0] = between_node;
        rt_layout_files_setup(&other);
        between_node = 0;
    }
    c->x[0] = call_cache, c->x[1] = call_entry, c->x[5] = 0xdead, c->v[3] = 0, c->nzcv = 0;
    if (rt_layout_files_release(c)) reentered++;   // the game's function passes its entry hook
    else game_release(call_cache, (int)call_entry);
    return 0;
}
static void setup(uint64_t node, uint64_t file) { ST64(node + NODE_FILE, file); cpu.x[0] = node; rt_layout_files_setup(&cpu); }
static uintptr_t users_now(uint64_t file) { return (uintptr_t)nvn_hm_get(&users, &file); }
static void destroy(uint64_t node) { cpu.x[0] = node; rt_layout_files_destroy(&cpu); }
static void update_of(unsigned char *which) {   // the update of the cache's owner
    cpu.x[0] = AT(which) - OWNER_CACHE, cpu.x[5] = 5, cpu.v[3] = 7, cpu.nzcv = 0x20000000;
    rt_layout_files_update(&cpu);
}
static void update(void) { update_of(cache); }

int main(void) {
    uint64_t a = AT(node_mem[0]), b = AT(node_mem[1]), d = AT(node_mem[2]);

    load(0, 1);
    CHECK(!release(0) && refs(0) == 0, "a file no node uses goes as the game decides");

    load(1, 1);   // three nodes of one file
    setup(a, AT(files[1])), setup(b, AT(files[1])), setup(d, AT(files[1]));
    load(2, 2);
    setup(AT(node_mem[3]), AT(files[2]));
    CHECK(!release(2) && refs(2) == 1, "a release that is not the last goes as the game decides");
    CHECK(release(1) && refs(1) == 1, "the last reference of a file live nodes use is kept");
    update();
    CHECK(calls == 0, "nothing is due while the nodes live");
    destroy(a), destroy(b), update();
    CHECK(calls == 0 && refs(1) == 1, "two of three nodes gone: still kept");
    destroy(d);
    CHECK(refs(1) == 1, "the destructor itself releases nothing");
    update();
    CHECK(calls == 1 && call_entry == 1 && call_cache == AT(cache) && refs(1) == 0, "the update lets it go after the last");
    CHECK(reentered == 0, "and the hook lets that release go");
    CHECK(cpu.x[5] == 5 && cpu.x[0] == AT(cache) - OWNER_CACHE && cpu.v[3] == 7 && cpu.nzcv == 0x20000000,
          "the update's registers are as the game left them");
    update();
    CHECK(calls == 1, "and only once");

    load(3, 1);   // a node set up again with another file
    setup(a, AT(files[3]));
    CHECK(release(3), "kept for the node");
    setup(a, AT(files[4]));
    update();
    CHECK(calls == 2 && call_entry == 3 && refs(3) == 0, "the node's new file makes the old one due");
    destroy(a);

    load(5, 1);   // used again before the update
    setup(a, AT(files[5]));
    CHECK(release(5), "kept");
    destroy(a), setup(b, AT(files[5])), update();
    CHECK(calls == 2 && refs(5) == 1, "a new node of a due file keeps it");
    destroy(b), update();
    CHECK(calls == 3 && refs(5) == 0, "until that node goes too");

    load(6, 1);   // the game frees every entry
    setup(a, AT(files[6]));
    CHECK(release(6), "kept");
    CHECK(!release(-1), "a release of every entry goes ahead");
    load(6, 1);   // the same file comes back at the same address, for a new owner
    destroy(a), update();
    CHECK(calls == 3 && refs(6) == 1, "the new owner's reference is not taken");

    load(7, 1);   // a release more than the game took
    setup(a, AT(files[7]));
    CHECK(release(7), "kept");
    CHECK(!release(7) && refs(7) == 0, "a second last release goes ahead");
    load(7, 1);
    destroy(a), update();
    CHECK(calls == 3 && refs(7) == 1, "and the reference kept for it is forgotten");

    load(8, 1);   // the entry was reloaded with another file meanwhile
    setup(a, AT(files[8]));
    CHECK(release(8), "kept");
    ST64(entry_at(8) + ENTRY_DATA, AT(files[9]));
    destroy(a), update();
    CHECK(calls == 3, "an entry with another file is not released");

    load(20, 1);   // a node set up between the update's look and its release holds the file again
    setup(a, AT(files[20]));
    CHECK(release(20), "kept");
    destroy(a);
    between_node = b, between_file = AT(files[20]);
    update();
    CHECK(calls == 4 && reentered == 1 && refs(20) == 1, "the release is kept back again for the new node");
    destroy(b), update();
    CHECK(calls == 5 && refs(20) == 0, "and made after it");

    load(21, 1);   // the update skips an entry that is no longer loaded, or has no reference left
    load(22, 1);
    setup(a, AT(files[21])), setup(b, AT(files[22]));
    CHECK(release(21) && release(22), "both kept");
    *(uint8_t *)(uintptr_t)(entry_at(21) + ENTRY_LOADED) = 0;
    *(uint32_t *)(uintptr_t)(entry_at(22) + ENTRY_REFS) = 0;
    destroy(a), destroy(b), update();
    CHECK(calls == 5, "neither is released");

    load(23, 1);   // an entry that is not loaded is the game's
    *(uint8_t *)(uintptr_t)(entry_at(23) + ENTRY_LOADED) = 0;
    setup(a, AT(files[23]));
    CHECK(!release(23), "a release of an unloaded entry goes ahead");
    destroy(a);

    load(24, 1);   // the release of every entry forgets only that cache's files
    setup(a, AT(files[24]));
    CHECK(release(24), "kept in the first cache");
    cur = cache2;
    load(24, 1);
    CHECK(!release(-1), "the second cache lets go of every entry");
    cur = cache;
    destroy(a), update();
    CHECK(calls == 6 && call_cache == AT(cache) && refs(24) == 0, "the first cache's file is still held, and let go");
    CHECK(!release(-2), "an entry below -1 is the game's");
    cur = cache2;   // each cache's update lets go of its own held files only
    load(26, 1);
    setup(a, AT(files[26]));
    CHECK(release(26), "kept in the second cache");
    cur = cache;
    destroy(a), update();
    CHECK(calls == 6, "the first cache's update leaves it");
    update_of(cache2);
    CHECK(calls == 7 && call_cache == AT(cache2) && call_entry == 26, "the second cache's update lets it go");

    uint64_t nodes_before = nodes.n;   // setup and destroy exits
    cpu.x[0] = 0, rt_layout_files_setup(&cpu), rt_layout_files_destroy(&cpu);
    destroy(d);
    CHECK(nodes.n == nodes_before, "a null node, and a node never set up, change nothing");
    setup(a, AT(files[25])), setup(a, AT(files[25]));
    CHECK(nodes.n == nodes_before + 1 && users_now(AT(files[25])) == 1, "set up twice with one file: one node");
    setup(a, 0);
    CHECK(nodes.n == nodes_before && users_now(AT(files[25])) == 0, "set up again without a file: forgotten");

    int before = logged_lines;
    for (int i = 10; i < 10 + HELD_MAX + 1; i++) load(i, 1), setup(NODE(i), AT(files[i]));
    int held_now = 0, last = 0;
    for (int i = 10; i < 10 + HELD_MAX + 1; i++) held_now += last = release(i);
    CHECK(held_now == HELD_MAX && !last, "past the limit a last release goes ahead");
    CHECK(full_lines == 1, "and the log says so once");
    CHECK(peak_lines >= 1 && logged_lines > before, "the number held at once is logged");
    for (int i = 10; i < 10 + HELD_MAX + 1; i++) destroy(NODE(i));
    update();
    CHECK(calls == 7 + HELD_MAX, "all held files go in one update");

    destroy(AT(node_mem[3]));
    for (int round = 0; round < 5; round++) {   // nodes come and go at new addresses: nothing stays behind
        for (int i = 0; i < 20000; i++) setup(NODE(round * 20000 + i), AT(files[i % 3]));
        for (int i = 0; i < 20000; i++) destroy(NODE(round * 20000 + i));
    }
    CHECK(nodes.n == 0 && users.n == 0 && n_held == 0 && n_due == 0, "no node, file or held entry is left");
    CHECK(logged <= LOGGED, "at most eight files are named in the log");

    printf("layout files: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}

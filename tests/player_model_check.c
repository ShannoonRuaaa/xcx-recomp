// runtime/player_model.c on a made-up alias region (tests/player_model_check.py): holder records and requests written
// into one mapping at a fixed low address, with pages marked mapped or not. mem_alias_runs, mem_alias_read and
// plat_mem_read are stood in for over that mapping, as runtime/memory.c and the platform layer give them.
//
//   player_model_check
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "host.h"
#include "player_model.h"
#include "platform/platform.h"

#define BASE 0x340000000ull
#define SIZE (144ull << 20)
#define PAGES (SIZE >> 12)
#define MIB (1ull << 20)
static uint8_t mapped[PAGES];

// ---- stand-ins for the runtime

static char logbuf[1 << 14];
void rt_log(const char *fmt, ...) {
    size_t n = strlen(logbuf);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(logbuf + n, sizeof logbuf - n, fmt, ap);
    va_end(ap);
    n = strlen(logbuf);
    if (n + 1 < sizeof logbuf) strcpy(logbuf + n, "\n");
}
static uint64_t now_ns = 1000000000ull;
uint64_t plat_now_ns(void) { return now_ns; }
#define MS 1000000ull
#include "plat_mutex_check.h"   // the locks are checked: none is taken twice or released unheld

static int all_mapped(uint64_t a, uint64_t n) {
    if (a < BASE || n > SIZE || a - BASE > SIZE - n) return 0;
    for (uint64_t p = (a - BASE) >> 12; p <= (a + n - 1 - BASE) >> 12; p++)
        if (!mapped[p]) return 0;
    return 1;
}
int plat_mem_read(uint64_t a, void *out, size_t n) {
    if (!all_mapped(a, n)) return 0;
    memcpy(out, (const void *)(uintptr_t)a, n);
    return 1;
}
int mem_alias_read(uint64_t a, void *out, size_t n) { return plat_mem_read(a, out, n); }
void mem_alias_runs(uint64_t lo, uint64_t hi, void (*fn)(void *ctx, uint64_t a, uint64_t n), void *ctx) {
    lo = lo < BASE ? BASE : lo & ~0xfffull;
    hi = hi > BASE + SIZE ? BASE + SIZE : hi & ~0xfffull;
    for (uint64_t p = lo, q; p < hi; p = q) {
        for (q = p; q < hi && mapped[(q - BASE) >> 12]; q += 0x1000) {}
        if (q > p) fn(ctx, p, q - p);
        else q += 0x1000;
    }
}

// ---- the made-up region

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void put64(uint64_t a, uint64_t v) { memcpy((void *)(uintptr_t)a, &v, 8); }

static uint64_t next_request = BASE;   // requests fill the region's first pages, 0x80 bytes each
static uint64_t request(const char *name, uint64_t vtbl) {
    uint64_t r = next_request;
    next_request += 0x80;
    put64(r, vtbl);
    memcpy((void *)(uintptr_t)(r + 0x20), name, strlen(name) + 1);
    return r;
}
#define VTBL 0x7001c4a368ull

// A holder record for ctl in the page at page (its controller word 0xb28 into the page).
static void holder(uint64_t page, uint64_t ctl, uint64_t req) {
    put64(page + 0xb28, ctl);
    put64(page + 0xb30, 0x0000010100000008ull);
    put64(page + 0xb28 - 96, req);
}
static void unhold(uint64_t page) {
    put64(page + 0xb28, 0);
    put64(page + 0xb30, 0);
}

static int ask(uint64_t ctl) { return player_model_is_players(ctl); }

int main(void) {
#ifdef _WIN32
    void *p = VirtualAlloc((void *)(uintptr_t)BASE, SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *p = mmap((void *)(uintptr_t)BASE, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) p = NULL;
#endif
    if (p != (void *)(uintptr_t)BASE) {
        printf("fatal cannot map the made-up region\n");
        return 2;
    }
    memset(mapped, 1, sizeof mapped);

    // the player on foot, in a cockpit, a party member: holders a few MiB after (or before) their controllers
    uint64_t on_foot = BASE + 36 * MIB + 0x410, cockpit = BASE + 37 * MIB + 0xc10, member = BASE + 40 * MIB + 0x810;
    holder(BASE + 36 * MIB + 0x41000, on_foot, request("myAvatar", VTBL));
    holder(BASE + 37 * MIB + 0xc81000, cockpit, request("cockpit_myAvatar", VTBL));
    holder(BASE + 37 * MIB, member, request("presetpc0011", VTBL));
    // a holder too far below its controller to be looked at with it, a holder whose request is not one, one not mapped
    uint64_t distant = BASE + 115 * MIB + 0x10, wrong = BASE + 50 * MIB, gone = BASE + 51 * MIB;
    holder(BASE + 49 * MIB, distant, request("myAvatar", VTBL));
    holder(BASE + 50 * MIB + 0x2000, wrong, request("myAvatar", VTBL + 8));
    holder(BASE + 51 * MIB + 0x3000, gone, request("myAvatar", VTBL));
    mapped[(51 * MIB + 0x3000) >> 12] = 0;
    uint64_t none = BASE + 60 * MIB;   // no holder at all

    // too far: not found from its own controller; found once a look near another controller finds it
    CHECK(ask(distant) == PLAYER_MODEL_UNKNOWN, "a holder 66 MiB below was found");
    PlayerModelCounts c = player_model_counts();
    CHECK(c.questions == 1 && c.looks == 1 && c.holders == 0, "too far: %u questions, %u looks, %u holders", c.questions, c.looks, c.holders);

    CHECK(ask(on_foot) == PLAYER_MODEL_YES, "on foot: not the player's");
    c = player_model_counts();
    CHECK(c.looks == 1 && c.holders == 4 && c.players == 3, "one look: %u looks, %u holders, %u the player's", c.looks, c.holders, c.players);
    CHECK(c.far_kib == (0x41000 + 0xb28 - 0x410) / 1024, "the farthest holder: %u KiB", c.far_kib);

    // the holders the first look found answer without another look
    CHECK(ask(cockpit) == PLAYER_MODEL_YES, "cockpit: not the player's");
    CHECK(ask(member) == PLAYER_MODEL_NO, "party member: the player's");
    CHECK(ask(distant) == PLAYER_MODEL_YES, "too far, found by another look: not the player's");
    c = player_model_counts();
    CHECK(c.questions == 3 && c.looks == 0, "answered from the list: %u questions, %u looks", c.questions, c.looks);

    // no holder, a request that is not one, a holder not mapped: a look each, not known
    const uint64_t unknown[3] = {none, wrong, gone};
    for (int i = 0; i < 3; i++) CHECK(ask(unknown[i]) == PLAYER_MODEL_UNKNOWN, "model %d: answered", i);
    c = player_model_counts();
    CHECK(c.looks == 3 && c.holders == 4, "not known: %u looks, %u holders", c.looks, c.holders);

    // a model built again at the same address, for someone else: its old holder is gone, its new one is found
    unhold(BASE + 36 * MIB + 0x41000);
    holder(BASE + 36 * MIB + 0x99000, on_foot, request("presetpc0099", VTBL));
    CHECK(ask(on_foot) == PLAYER_MODEL_NO, "built again for someone else: still the player's");
    c = player_model_counts();
    CHECK(c.looks == 1 && c.holders == 4 && c.players == 2, "built again: %u looks, %u holders, %u the player's", c.looks, c.holders, c.players);

    // a holder whose page is no longer mapped is not trusted
    mapped[(37 * MIB) >> 12] = 0;
    CHECK(ask(member) == PLAYER_MODEL_UNKNOWN, "a holder in a page no longer mapped answered");
    mapped[(37 * MIB) >> 12] = 1;

    // more holders near a controller than one look keeps: logged, the rest left out. The controller asked about has its
    // holder after all 70 others in address order, and keeps it
    uint64_t crowd = BASE + 8 * MIB, npc = request("presetnpc", VTBL);
    for (int i = 0; i < 70; i++) holder(BASE + 8 * MIB + (uint64_t)i * 0x1000, crowd + 0x100 + (uint64_t)i * 8, npc);
    holder(BASE + 8 * MIB + 70 * 0x1000, crowd, request("myAvatar", VTBL));
    CHECK(ask(crowd) == PLAYER_MODEL_YES, "in a crowd of 70 holders: its own holder was left out");
    CHECK(strstr(logbuf, "too many holder records near"), "a look past its cap was not logged");

    // more holders over several looks than the list keeps: logged, the list starts again and still answers. Group g's
    // 60 holders open the window of a look from its first controller, 64 MiB above them; the groups are asked last to
    // first, so no look has kept the controller asked for (a look keeps the first holders of the next group too).
    const uint64_t groups = 5, per = 60, at = BASE + 2 * MIB, step = 256 << 10;
    for (uint64_t g = 0; g < groups; g++)
        for (uint64_t i = 0; i < per; i++) holder(at + g * step + i * 0x1000, at + 64 * MIB + g * step + i * 8, npc);
    player_model_counts();
    for (uint64_t g = groups; g-- > 0;) CHECK(ask(at + 64 * MIB + g * step) == PLAYER_MODEL_NO, "group %d: answered wrong", (int)g);
    c = player_model_counts();
    CHECK(c.looks == groups, "%u looks for %d groups", c.looks, (int)groups);
    CHECK(strstr(logbuf, "holder records kept: the list starts again"), "a full list was not logged");
    c = player_model_counts();
    CHECK(c.holders > 0 && c.holders < 256, "after the list started again: %u holders", c.holders);
    CHECK(ask(at + 64 * MIB) == PLAYER_MODEL_NO, "group 0 after the list started again: answered wrong");

    // A model freed without clearing its holder, and another model built at its controller's address: the old holder
    // stays in the list for LIST_KEEP_NS (1 s); a later question looks, finds two holders and answers not known.
    // The new holder is below the old one, so a look that kept the last holder it read would answer with the old one.
    now_ns += 10000 * MS;
    uint64_t freed = BASE + 14 * MIB + 0x10;
    holder(BASE + 16 * MIB, freed, request("myAvatar", VTBL));
    CHECK(ask(freed) == PLAYER_MODEL_YES, "the player's model before it is freed: not the player's");
    holder(BASE + 15 * MIB, freed, request("presetpc0012", VTBL));   // the old holder at 16 MiB is left as it was
    now_ns += 999 * MS;
    CHECK(ask(freed) == PLAYER_MODEL_YES, "within 1 s of its look: the kept holder did not answer");
    now_ns += 2 * MS;
    player_model_counts();
    CHECK(ask(freed) == PLAYER_MODEL_UNKNOWN, "two holders for one controller: answered");
    c = player_model_counts();
    CHECK(c.looks == 1 && c.clashes == 1, "two holders: %u looks, %u controllers with two holders", c.looks, c.clashes);
    now_ns += 2000 * MS;
    CHECK(ask(freed) == PLAYER_MODEL_UNKNOWN, "two holders for one controller, asked again: answered");

    // The same, met by a look for another controller that finds the new holder and not the old one: the list's entry
    // for the old one goes at once, before its second is up.
    now_ns += 10000 * MS;
    uint64_t moved = BASE + 22 * MIB + 0x10, other = BASE + 90 * MIB + 0x10;
    holder(BASE + 20 * MIB, moved, request("myAvatar", VTBL));
    CHECK(ask(moved) == PLAYER_MODEL_YES, "the player's model before it is freed: not the player's");
    holder(BASE + 88 * MIB, moved, request("presetpc0013", VTBL));   // 66 MiB above moved; 68 MiB above the old holder
    holder(BASE + 91 * MIB, other, request("presetpc0014", VTBL));   // a look from other reaches down to 26 MiB
    player_model_counts();
    CHECK(ask(other) == PLAYER_MODEL_NO, "another model near the new holder: answered wrong");
    c = player_model_counts();
    CHECK(c.clashes == 1, "the look near the new holder: %u controllers with two holders", c.clashes);
    CHECK(ask(moved) == PLAYER_MODEL_UNKNOWN, "a kept holder with a second holder found elsewhere: answered");
    unhold(BASE + 20 * MIB);   // the game clears the old holder after all: the new one answers
    now_ns += 2000 * MS;
    CHECK(ask(moved) == PLAYER_MODEL_NO, "the old holder cleared: the new one did not answer");

    // A controller not known is not looked for again for 100 ms. Another controller still gets its look, a holder
    // another look finds within the 100 ms answers at once, and answers from the list are not held back.
    now_ns += 10000 * MS;
    uint64_t lone = BASE + 100 * MIB + 0x10, lone2 = BASE + 101 * MIB + 0x10, beside = BASE + 104 * MIB + 0x10;
    player_model_counts();
    for (int i = 0; i < 3; i++) CHECK(ask(lone) == PLAYER_MODEL_UNKNOWN, "no holder, question %d: answered", i);
    c = player_model_counts();
    CHECK(c.questions == 3 && c.looks == 1 && c.unknowns == 2, "three questions in a row: %u questions, %u looks, %u without a look", c.questions, c.looks, c.unknowns);
    now_ns += 99 * MS;
    CHECK(ask(lone) == PLAYER_MODEL_UNKNOWN, "no holder, 99 ms later: answered");
    CHECK(ask(lone2) == PLAYER_MODEL_UNKNOWN, "another controller with no holder: answered");
    c = player_model_counts();
    CHECK(c.looks == 1 && c.unknowns == 1, "99 ms later and another controller: %u looks, %u without a look", c.looks, c.unknowns);
    now_ns += 2 * MS;
    CHECK(ask(lone) == PLAYER_MODEL_UNKNOWN, "no holder, 101 ms later: answered");
    c = player_model_counts();
    CHECK(c.looks == 1 && c.unknowns == 0, "101 ms later: %u looks, %u without a look", c.looks, c.unknowns);
    holder(BASE + 102 * MIB, lone, request("myAvatar", VTBL));
    holder(BASE + 104 * MIB + 0x1000, beside, request("presetpc0015", VTBL));
    CHECK(ask(beside) == PLAYER_MODEL_NO, "a model beside it: answered wrong");
    CHECK(ask(lone) == PLAYER_MODEL_YES, "its holder found by another look within the 100 ms: still not known");
    player_model_counts();
    CHECK(ask(lone) == PLAYER_MODEL_YES && ask(beside) == PLAYER_MODEL_NO, "kept answers: changed");
    c = player_model_counts();
    CHECK(c.looks == 0 && c.unknowns == 0, "kept answers: %u looks, %u without a look", c.looks, c.unknowns);

    // The player's model freed without clearing its holder and built again at the same address for the player, as after
    // a cutscene or an area load: two "myAvatar" holders for one controller, the old one kept in the list and a new one.
    // They give the same answer, so it answers. (The freed model's two holders from above are cleared first, so the
    // looks below meet no other controller with two holders.)
    unhold(BASE + 15 * MIB);
    unhold(BASE + 16 * MIB);
    now_ns += 10000 * MS;
    uint64_t rebuilt = BASE + 44 * MIB + 0x10;
    holder(BASE + 45 * MIB, rebuilt, request("myAvatar", VTBL));
    CHECK(ask(rebuilt) == PLAYER_MODEL_YES, "the player's model before it is built again: not the player's");
    holder(BASE + 43 * MIB, rebuilt, request("myAvatar", VTBL));   // the old holder at 45 MiB is left as it was
    now_ns += 1001 * MS;
    player_model_counts();
    CHECK(ask(rebuilt) == PLAYER_MODEL_YES, "two holders that both name the player's model: not the player's");
    c = player_model_counts();
    CHECK(c.looks == 1 && c.clashes == 0, "two holders that agree: %u looks, %u controllers with two that differ", c.looks, c.clashes);
    CHECK(ask(rebuilt) == PLAYER_MODEL_YES, "two holders that agree, asked again: not the player's");

    // The same with both holders met for the first time in one look.
    now_ns += 10000 * MS;
    uint64_t twice = BASE + 46 * MIB + 0x10;
    holder(BASE + 47 * MIB, twice, request("myAvatar", VTBL));
    holder(BASE + 48 * MIB + 0x5000, twice, request("myAvatar", VTBL));
    player_model_counts();
    CHECK(ask(twice) == PLAYER_MODEL_YES, "two holders that agree in one look: not the player's");
    c = player_model_counts();
    CHECK(c.looks == 1 && c.clashes == 0, "two holders that agree in one look: %u looks, %u controllers with two that differ", c.looks, c.clashes);

    // An entry another controller's look found, older than LIST_KEEP_NS, does not answer after a look that does not
    // find its holder again (here: the holder is out of reach from its own controller, 66 MiB below it). The finder's
    // look starts above the crowd of 70 holders, which would fill it.
    now_ns += 10000 * MS;
    uint64_t remote = BASE + 141 * MIB + 0x10, finder = BASE + 76 * MIB + 0x20;
    holder(BASE + 75 * MIB, remote, request("myAvatar", VTBL));
    holder(BASE + 76 * MIB, finder, request("presetpc0016", VTBL));
    CHECK(ask(finder) == PLAYER_MODEL_NO, "the model whose look finds the far holder: answered wrong");
    CHECK(ask(remote) == PLAYER_MODEL_YES, "a far holder found by another look, within its second: not the player's");
    now_ns += 1001 * MS;
    CHECK(ask(remote) == PLAYER_MODEL_UNKNOWN, "a far holder found by another look more than a second ago: answered");

    // The tag word's top two bytes vary in the game (0x3f7f, 0x3f80, 0x0404 were read in holders of "cockpit_myAvatar"
    // and of the creator's preview models): such a holder is found and still holds when those bytes change.
    // The lowest byte varies too: 8 with most gear, 2 when the avatar wears survival goggles. A word that differs in between is no holder.
    now_ns += 10000 * MS;
    uint64_t marked = BASE + 24 * MIB + 0x10, marked_page = BASE + 26 * MIB + 0x7000, other_tag = BASE + 28 * MIB + 0x10;
    holder(marked_page, marked, request("cockpit_myAvatar", VTBL));
    put64(marked_page + 0xb30, 0x3f7f010100000008ull);
    holder(BASE + 29 * MIB, other_tag, request("myAvatar", VTBL));
    put64(BASE + 29 * MIB + 0xb30, 0x3f7f010100000102ull);
    CHECK(ask(marked) == PLAYER_MODEL_YES, "a holder with 0x3f7f in its tag word's top bytes: not the player's");
    put64(marked_page + 0xb30, 0x0404010100000008ull);
    player_model_counts();
    CHECK(ask(marked) == PLAYER_MODEL_YES, "the top bytes changed within its second: not the player's");
    c = player_model_counts();
    CHECK(c.looks == 0, "the top bytes changed within its second: %u looks", c.looks);
    CHECK(ask(other_tag) == PLAYER_MODEL_UNKNOWN, "a word ending in 0x0101_00000102 was taken for a holder");
    uint64_t goggles = BASE + 32 * MIB + 0x10, goggles_page = BASE + 33 * MIB;
    holder(goggles_page, goggles, request("myAvatar", VTBL));
    put64(goggles_page + 0xb30, 0x0000010100000002ull);
    CHECK(ask(goggles) == PLAYER_MODEL_YES, "the player's model with goggles on: not the player's");
    put64(goggles_page + 0xb30, 0x3f80010100000008ull);
    player_model_counts();
    CHECK(ask(goggles) == PLAYER_MODEL_YES && player_model_counts().looks == 0, "its lowest byte changed within its second: asked again");

    // whose model in a play session: another player's name ends in the party entry; no other name is one
    static const struct { const char *name; int entry, players; } names[] = {
        {"netpc000001", 1, PLAYER_MODEL_NO}, {"netpc000003", 3, PLAYER_MODEL_NO}, {"cockpit_netpc000002", 2, PLAYER_MODEL_NO},
        {"netpc000000", 0, PLAYER_MODEL_NO}, {"netpc000004", 0, PLAYER_MODEL_NO}, {"netpc000013", 0, PLAYER_MODEL_NO},
        {"netpc0000011", 0, PLAYER_MODEL_NO}, {"netpc00001", 0, PLAYER_MODEL_NO}, {"neterrpc000001", 0, PLAYER_MODEL_NO},
        {"rentpc000001", 0, PLAYER_MODEL_NO}, {"pc000001", 0, PLAYER_MODEL_NO}, {"dummypc000001", 0, PLAYER_MODEL_NO},
        {"myAvatar", 0, PLAYER_MODEL_YES}, {"cockpit_myAvatar", 0, PLAYER_MODEL_YES},
    };
    now_ns += 10000 * MS;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        uint64_t named = BASE + 30 * MIB + i * 0x1000 + 0x10;
        holder(BASE + 31 * MIB + i * 0x1000, named, request(names[i].name, VTBL));
        int cockpit = 7, entry = player_model_party_entry(named, &cockpit);
        CHECK(entry == names[i].entry && cockpit == (entry && names[i].name[0] == 'c'), "%s: entry %d, cockpit %d", names[i].name, entry, cockpit);
        CHECK(ask(named) == names[i].players, "%s: %d", names[i].name, ask(named));
        unhold(BASE + 31 * MIB + i * 0x1000);
    }
    int cab;
    CHECK(player_model_party_entry(none, &cab) == -1, "a model with no holder has a party entry");
    // Two records for one controller, neither the player's, that differ in whose it is: not the player's all the same,
    // and the party entry is not known. In one look, and with one of them in the list.
    static const char *const pairs[][2] = {{"rentpc000001", "netpc000003"}, {"netpc000002", "netpc000003"}, {"netpc000002", "cockpit_netpc000002"}};
    for (int late = 0; late < 2; late++)
        for (size_t i = 0; i < 3; i++) {
            uint64_t named = BASE + 30 * MIB + i * 0x1000 + 0x410, first = BASE + 31 * MIB + 0x20000, second = first + 0x5000;
            now_ns += 10000 * MS;
            holder(first, named, request(pairs[i][0], VTBL));
            if (late) player_model_party_entry(named, &cab), now_ns += 2000 * MS;
            holder(second, named, request(pairs[i][1], VTBL));
            CHECK(ask(named) == PLAYER_MODEL_NO && player_model_party_entry(named, &cab) == -1, "%s and %s: %d, entry %d",
                  pairs[i][0], pairs[i][1], ask(named), player_model_party_entry(named, &cab));
            unhold(first), now_ns += 2000 * MS;
            CHECK(player_model_party_entry(named, &cab) == (i == 2 ? 2 : 3), "%s alone: entry %d", pairs[i][1], player_model_party_entry(named, &cab));
            unhold(second);
        }
    now_ns += 10000 * MS;
    player_model_counts();

    // The window: from 64 MiB below a controller's page up to (not including) 128 MiB above it, where the holders were
    // measured. Each question comes 2 s after the last, so it looks again instead of answering from an older look.
    struct { uint64_t ctl, holder_page; int answer; const char *what; } edge[] = {
        {BASE + 142 * MIB + 0x410, BASE + 78 * MIB - 0x1000, PLAYER_MODEL_UNKNOWN, "one page past 64 MiB below"},
        {BASE + 141 * MIB + 0x410, BASE + 71 * MIB, PLAYER_MODEL_UNKNOWN, "70 MiB below"},
        {BASE + 7 * MIB + 0x410, BASE + 135 * MIB, PLAYER_MODEL_UNKNOWN, "128 MiB above"},
        {BASE + 143 * MIB + 0x410, BASE + 79 * MIB, PLAYER_MODEL_YES, "64 MiB below"},
        {BASE + 140 * MIB + 0x410, BASE + 95 * MIB, PLAYER_MODEL_YES, "45 MiB below, as on Linux"},
        {BASE + 5 * MIB + 0x410, BASE + 105 * MIB, PLAYER_MODEL_YES, "100 MiB above"},
        {BASE + 6 * MIB + 0x410, BASE + 134 * MIB - 0x1000, PLAYER_MODEL_YES, "the last page below 128 MiB above"},
    };
    for (int i = 0; i < 7; i++) holder(edge[i].holder_page, edge[i].ctl, request("myAvatar", VTBL));
    for (int i = 0; i < 7; i++) {
        now_ns += 2000 * MS;
        CHECK(ask(edge[i].ctl) == edge[i].answer, "a holder %s: answered %d", edge[i].what, ask(edge[i].ctl));
    }

    // the equipment screen's preview: an answer of its own, not counted as the player's
    now_ns += 2000 * MS;
    uint64_t preview = BASE + 41 * MIB + 0x810;
    holder(BASE + 41 * MIB + 0x9000, preview, request("uiavatar11831592960", VTBL));
    int kept_players = (int)player_model_counts().players, answer = ask(preview);
    CHECK(answer == PLAYER_MODEL_PREVIEW, "the equipment screen's preview: answered %d", answer);
    CHECK((int)player_model_counts().players == kept_players, "the equipment screen's preview was counted as the player's");

    printf("%s player_model: %d failures\n", failures ? "FAIL" : "ok", failures);
    return failures != 0;
}

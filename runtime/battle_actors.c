// The game's loaded characters, read from memory without calling game code or writing anything (XCX DE 2.0.0).
//
// The actor registry is the static object at [main+0x1d557a8] (main+0x1f5750 collects its handles for the battle AI's
// natives): 32 group pointers from +0x70. A group has its kind mask at +0x84 (one bit, 1 << its index: 0x04 party
// members on foot, 0x10 Skells, 0x20 enemies) and its actor handles in a ring list at +0x20 (a sentinel node; a node's
// next at +0, the handle at +0x10). A handle resolves through the handle table at [main+0x1d55130] as main+0x1a2dc
// does: index = handle >> 19, 0x18 bytes an entry from +0x10 (the object, then the serial, handle & 0x7ffff, at +0x20);
// a handle with bit 31 set takes 12 index bits and the table's second block, 0x1a028 bytes in. An actor's position is
// at +0x50; its current target is the handle at +0x138 (main+0x4e13c, which the AI's target natives use; 0 none); bit
// 5 of the halfword at +0xb6 is set while it is in a fight.
// Where its body is: *(actor+0xa0) is its model part, whose *(+0x1f0) keeps two world points that follow the model: the
// top of the body at +0x30 (a person 1.6 to 1.9 m over the feet, a Skell 7.5 m) and its middle at +0x50 (1.0 and 4.1 m;
// 0.3 to 10 m on the 12 kinds of enemy read on 2026-12-11).
// The body part an attacker goes for (what the HUD's reticle names: a head, a leg): its number at +0x2a8, from 1, 0 none
// (set by main+0x1ef5fc; main+0x417bac draws the reticle from it). An enemy's parts: the object at its +0x208, with the
// enemy's own handle at +8, the records at +0xd0 and their count at +0xd8; a record is 0x4f0 bytes, with the model's bone
// at +0x20 (-1: nowhere) and the part's world matrix at +0x4b0, whose position is at +0x4e0 (main+0x1c5b20).
// The party: four slots of 0x14 bytes at [main+0x1d55110] +0xc, the leader's first: the member's actor handle, their
// Skell's at +4 (0 without one; it stays there while they are out of it), and the byte at +0xa is 1 while they are on foot.
// What it is: the row of its table (an enemy's CHR_EnList, a member's DEF_PcList) is the halfword at +0x28c. The byte at
// +0xb4 is 5 for an enemy, whose family is the halfword at +0x3d66 of its *(actor+0x200): the play statistic, 512 to 1023,
// that the game counts its defeat under (main+0x83b5c reads both as it counts one).
// Its arts: *(actor+0x1e0) holds them, *(+0x12b8) of that the records, 0x130 bytes each, the palette's eight first: the
// art's id at +0x38 (-1 none), the seconds left at +0x48, the charge at +0x4c (main+0x3d58c0, the AI's GetRecastState).
// *(actor+0x1e0)'s *(+0x28) is what the pad drives (main+0x1eefc4): the palette's cursor at +0xc, 0 to 7 a slot, 8 the
// ring in the middle (main+0x2054c0 steps it on, main+0x2055d0 back, both over empty slots).
// Its battle part, *(actor+0x200), is the same for all kinds of fighter: the HP at +0x250 and their maximum at +0x254
// (main+0x1cc92c, main+0x1cc978), the TP at +0x268 (main+0x1cca9c), and from +0x368 one slot of 0x88 bytes for each of the
// 63 classes of buffs (main+0x1ce934, main+0x57334): the BTL_BuffList row at +4 (0 none), the level at +0xc, the seconds
// left at +0x14, and +0x28 not 0 without a time limit. Up to four effects follow from +0x2c, 12 bytes each: the kind, then
// its value at +4. A Decoy keeps the hits it still takes there, 6 at level V, counted down.
// Overdrive: [main+0x1dfc988], four entries of 0x30 bytes from +8 by party position (main+0x8b54c): 1 at +0 while it
// runs, the hits counted at +4, the seconds left at +0x18.
// Morale: the soul voices' object at [[main+0x1d55738]], the level at +0x10a8 (0 to 3), its seconds left at +0x10ac
// (main+0x97dfc raises it). A party member's soul voices are at +8 of it (main+0x95b64), 0x410 bytes a place in the party
// (the halfword at +0x28e of the actor), 16 voices of 0x28 bytes from +0x3c: +0 the cue, +0x20 the state (0 and 4 idle).
// One at a time is out.
// The button challenges: while one is up, bit 0x20 of the byte at +0xb0 of the input object at [[main+0x1d55ec0]] is set,
// and X and Y do nothing in the fight, while the D-pad and A work (tried in game). The ring is an object of 0x160 bytes
// inside its screen's, at +0x78, and that screen's +0x1d8 points at it while it exists. Screens are found as the game
// tells them of a challenge (main+0x50cee4): [[main+0x1d54e40]] +0x94d80 is the hub of the interface's screens, with the
// list of their listeners at +8 (begin, end), and a listener is at +0x1e0 of its screen (main+0x7871bc, main+0x505f80).
// The ring (made by main+0x5c56c4, run by main+0x5c6208): the kind at +0x10c, the result at +0x110 (-1 none yet), 1 at
// +0x118 while it is on the screen, the time left at +0x11c, what a 30th of a second takes off it at +0x120, 2 at +0x158
// while it comes in (the time stands, B does nothing).
#include "battle_actors.h"
#include "host.h"
#include "platform/platform.h"
#include <math.h>
#include <string.h>

extern const char rt_game_name[];

#define MAIN 0x7000000000ull
#define REGISTRY_GOT 0x1d557a8u
#define HANDLES_GOT 0x1d55130u
#define PARTY_GOT 0x1d55110u
#define OVERDRIVE 0x1dfc988u
#define SOUL_GOT 0x1d55738u
#define INPUT_GOT 0x1d55ec0u
#define SCREENS_GOT 0x1d54e40u
#define GROUPS 32
#define PER_GROUP 512   // a group's ring is walked this far at most (a torn list mid-change cannot loop)

static int rd(uint64_t a, void *out, uint64_t n) { return a && a < RT_ADDRESS_LIMIT && plat_mem_read(a, out, n); }
static uint64_t rd64(uint64_t a) {
    uint64_t v = 0;
    return rd(a, &v, 8) ? v : 0;
}
static uint32_t rd32(uint64_t a) {
    uint32_t v = 0;
    return rd(a, &v, 4) ? v : 0;
}

int battle_actors_available(void) { return !strcmp(rt_game_name, "2.0.0"); }

static uint64_t handles(void) { return battle_actors_available() ? rd64(MAIN + HANDLES_GOT) : 0; }

// Each read is a system call (about 0.25 us on Windows), so the ones below take whole blocks: an entry's object and
// serial in one read, an actor's position, flags and target in one, a ring node's next and handle in one.
// The actor of a handle, 0 for one that is gone or no handle. 0, and out untouched, when the entry cannot be read.
static int look_up(uint64_t table, uint32_t h, uint64_t *out) {
    if (!table) return 0;
    if (!(h & 0x7ffffu)) return *out = 0, 1;
    uint64_t e = h & 0x80000000u ? table + 0x1a028 + (uint64_t)((h >> 19) & 0xfff) * 0x18
                                 : table + (uint64_t)(h >> 19) * 0x18;
    struct { uint64_t obj; uint32_t pad[2], serial; } en;   // entry +0x10: the object, +0x20: the serial
    if (!rd(e + 0x10, &en, 0x14)) return 0;
    *out = en.serial == (h & 0x7ffffu) ? en.obj : 0;
    return 1;
}

static uint64_t resolve(uint64_t table, uint32_t h) {
    uint64_t act = 0;
    look_up(table, h, &act);
    return act;
}

static int read_actor(uint64_t table, uint32_t h, uint32_t side, BattleActor *a) {
    uint8_t b[0xec];   // the actor's +0x50..+0x13c
    uint64_t act = resolve(table, h);
    if (!act || !rd(act + 0x50, b, sizeof b)) return 0;
    uint16_t fl;
    memcpy(a->pos, b, 12), memcpy(&fl, b + 0x66, 2), memcpy(&a->target, b + 0xe8, 4);
    a->act = act, a->handle = h, a->side = side, a->fighting = (fl >> 5) & 1;
    return isfinite(a->pos[0]) && isfinite(a->pos[1]) && isfinite(a->pos[2]);
}

int battle_actor_pilots(BattlePilot out[BATTLE_PARTY]) {
    uint64_t party = battle_actors_available() ? rd64(MAIN + PARTY_GOT) : 0;
    uint8_t b[BATTLE_PARTY * 0x14];
    int n = 0;
    if (!party || !rd(party + 0xc, b, sizeof b)) return 0;
    for (int i = 0; i < BATTLE_PARTY; i++) {
        uint32_t h[2];   // the member, their Skell
        memcpy(h, b + i * 0x14, sizeof h);
        const int foot = b[i * 0x14 + 0xa] != 0;
        if (h[0] && h[1]) out[n++] = (BattlePilot){h[foot ? 0 : 1], h[foot ? 1 : 0], !foot};
    }
    return n;
}

uint64_t battle_actor_leader(void) {
    uint64_t table = handles(), party = table ? rd64(MAIN + PARTY_GOT) : 0;
    uint8_t foot = 0;
    return party && rd(party + 0x16, &foot, 1) ? resolve(table, rd32(party + (foot ? 0xc : 0x10))) : 0;
}

int battle_actor_target(uint64_t act, uint64_t *out) {
    uint32_t h;
    return act && rd(act + 0x138, &h, 4) && look_up(handles(), h, out);
}

int battle_actor_aim(uint64_t act, uint32_t *out) { return act && rd(act + 0x2a8, out, 4); }

// The way from a's feet to b's on the ground, in x and z.
static int way(uint64_t a, uint64_t b, float *x, float *z) {
    float p[3], q[3];
    if (!a || !b || !rd(a + 0x50, p, sizeof p) || !rd(b + 0x50, q, sizeof q)) return 0;
    *x = q[0] - p[0], *z = q[2] - p[2];
    return isfinite(*x) && isfinite(*z);
}

int battle_actor_dist(uint64_t a, uint64_t b, float *out) {
    float x, z;
    return way(a, b, &x, &z) && (*out = hypotf(x, z), 1);
}

int battle_actor_yaw(uint64_t a, uint64_t b, float *out) {
    float x, z;
    return way(a, b, &x, &z) && (*out = atan2f(x, z) * 57.29578f, 1);
}

int battle_actor_row(uint64_t act, uint32_t *out) {
    uint16_t row = 0;
    if (!act || !rd(act + 0x28c, &row, 2) || !row) return 0;
    *out = row;
    return 1;
}

int battle_actor_family(uint64_t act, uint32_t *out) {
    uint8_t type;
    uint16_t family;
    if (!act || !rd(act + 0xb4, &type, 1)) return 0;
    if (type != 5) return *out = 0, 1;
    // an enemy taken away between these reads can give another's family for one look: a light on or off for a tenth of a second
    const uint64_t part = rd64(act + 0x200);
    if (!part || !rd(part + 0x3d66, &family, 2)) return 0;
    *out = family >= 512 && family < 1024 ? family : 0;
    return 1;
}

int battle_actor_art(uint64_t act, uint32_t art, uint32_t *out) {
    enum { PALETTE = 8, ART = 0x130 };
    const uint64_t holder = act ? rd64(act + 0x1e0) : 0, arts = holder ? rd64(holder + 0x12b8) : 0;
    uint8_t b[PALETTE * ART];   // at once, so an id and its charge belong together
    if (!arts || !art || !rd(arts, b, sizeof b)) return 0;
    for (int i = 0; i < PALETTE; i++)
        if (!memcmp(b + i * ART + 0x38, &art, 4)) return memcpy(out, b + i * ART + 0x4c, 4), 1;
    return 0;
}

int battle_actor_cursor(uint64_t act, uint32_t *art) {
    const uint64_t holder = act ? rd64(act + 0x1e0) : 0, pad = holder ? rd64(holder + 0x28) : 0;
    const uint64_t arts = holder ? rd64(holder + 0x12b8) : 0;
    uint32_t at;
    int32_t id = 0;
    if (!pad || !arts || !rd(pad + 0xc, &at, 4) || at > 8) return 0;
    if (at < 8 && !rd(arts + 0x38 + (uint64_t)at * 0x130, &id, 4)) return 0;
    *art = id > 0 ? (uint32_t)id : 0;
    return 1;
}

int battle_actor_hp(uint64_t act, uint32_t *hp, uint32_t *max) {
    const uint64_t part = act ? rd64(act + 0x200) : 0;
    int32_t v[2];
    if (!part || !rd(part + 0x250, v, sizeof v) || v[0] < 0 || v[1] <= 0) return 0;
    *hp = (uint32_t)v[0], *max = (uint32_t)v[1];
    return 1;
}

int battle_actor_tp(uint64_t act, uint32_t *out) {
    const uint64_t part = act ? rd64(act + 0x200) : 0;
    return part && rd(part + 0x268, out, 4);
}

int battle_actor_buffs(uint64_t act, BattleBuff out[BATTLE_BUFFS]) {
    enum { SLOT = 0x88 };
    const uint64_t part = act ? rd64(act + 0x200) : 0;
    uint8_t b[BATTLE_BUFFS * SLOT];
    int n = 0;
    if (!part || !rd(part + 0x368, b, sizeof b)) return -1;
    for (int i = 0; i < BATTLE_BUFFS; i++) {
        const uint8_t *s = b + i * SLOT;
        BattleBuff f = {0, s[0xc], 0, 0};
        memcpy(&f.row, s + 4, 4), memcpy(&f.left, s + 0x14, 4), memcpy(&f.value, s + 0x30, 4);
        if (s[0x28]) f.left = INFINITY;
        if (f.row) out[n++] = f;
    }
    return n;
}

int battle_overdrive(uint32_t *hits, float *left) {
    const uint64_t table = battle_actors_available() ? rd64(MAIN + OVERDRIVE) : 0;
    struct { uint32_t on, hits, pad[4]; float left; } e;   // the leader's entry, the first
    if (!table || !rd(table + 8, &e, sizeof e)) return 0;
    *hits = e.on ? e.hits : 0, *left = e.on ? e.left : 0;
    return 1;
}

int battle_morale(uint32_t *level, float *left) {
    const uint64_t soul = battle_actors_available() ? rd64(rd64(MAIN + SOUL_GOT)) : 0;
    struct { uint32_t level; float left; } m;
    if (!soul || !rd(soul + 0x10a8, &m, sizeof m) || m.level > 3 || !isfinite(m.left)) return 0;
    *level = m.level, *left = m.level ? m.left : 0;
    return 1;
}

int battle_soul_cue(uint64_t act, uint32_t *out) {
    const uint64_t soul = battle_actors_available() ? rd64(rd64(MAIN + SOUL_GOT)) : 0;
    struct { uint16_t cue, pad[15]; uint32_t state, rest; } v[16];
    _Static_assert(sizeof v[0] == 0x28, "a soul voice");
    uint16_t place;
    if (!soul || !act || !rd(act + 0x28e, &place, 2) || place > 3 || !rd(soul + 8 + place * 0x410ull + 0x3c, v, sizeof v)) return 0;
    *out = 0;
    for (int i = 0; i < 16 && !*out; i++)
        if (v[i].state & ~4u) *out = v[i].cue;
    return 1;
}

// The ring on the screen, 0 without one. The hub has every screen of the interface; only a challenge's points at a ring
// inside itself.
static uint64_t challenge_ring(void) {
    enum { HUB = 0x94d80, SCREEN = 0x1e0, RING = 0x78, RING_AT = 0x1d8, SHOWN = 0x118, MAX = 512 };
    const uint64_t screens = rd64(rd64(MAIN + SCREENS_GOT));
    struct { uint64_t begin, end; } list;
    uint64_t who[MAX];
    if (!screens || !rd(screens + HUB + 8, &list, sizeof list) || list.begin >= list.end) return 0;
    uint64_t n = (list.end - list.begin) / 8;
    if (n > MAX) n = MAX;
    if (!rd(list.begin, who, n * 8)) return 0;
    for (uint64_t i = 0; i < n; i++) {
        const uint64_t screen = who[i] > SCREEN ? who[i] - SCREEN : 0;
        uint8_t shown = 0;
        if (screen && rd64(screen + RING_AT) == screen + RING && rd(screen + RING + SHOWN, &shown, 1) && shown)
            return screen + RING;
    }
    return 0;
}

int battle_challenge(BattleChallenge *out) {
    const uint64_t input = battle_actors_available() ? rd64(rd64(MAIN + INPUT_GOT)) : 0;
    uint8_t flags;
    if (!input || !rd(input + 0xb0, &flags, 1)) return 0;
    *out = (BattleChallenge){.up = (flags & 0x20) != 0, .result = -1};
    struct { int32_t kind, result, over, shown; float left, step; uint32_t pad[13], coming; } r;   // +0x10c..+0x15c
    _Static_assert(sizeof r == 0x50, "the ring from +0x10c to +0x15c");
    const uint64_t ring = out->up ? challenge_ring() : 0;   // the buttons come back ten updates after the result
    if (!ring || !rd(ring + 0x10c, &r, sizeof r) || r.kind < 1 || r.kind > CHALLENGE_SOUL || !isfinite(r.left) ||
        !isfinite(r.step) || r.result > CHALLENGE_PERFECT)
        return 1;
    out->kind = r.kind, out->result = r.result < 0 ? -1 : r.result, out->left = r.left, out->step = r.step;
    out->closing = r.result < 0 && !r.coming && r.left >= 0;
    return 1;
}

int battle_actor_fighting(uint64_t act, uint32_t *out) {
    uint16_t fl;
    if (!act || !rd(act + 0xb6, &fl, 2)) return 0;
    *out = (fl >> 5) & 1;
    return 1;
}

int battle_actor_fights(uint64_t act) {
    uint32_t on;
    return battle_actor_fighting(act, &on) && on;
}

int battle_actor_read(uint32_t handle, uint32_t side, BattleActor *out) {
    return read_actor(handles(), handle, side, out);
}

// A quarter of the way from the middle to the top: a person's chest (1.2 m), a Skell's (5 m). Three reads. A point that
// cannot be read or is nowhere near the feet (a model still loading) gives the height a person or a Skell would have.
void battle_actor_body(const BattleActor *a, float out[3]) {
    const uint64_t model = rd64(a->act + 0xa0), points = model ? rd64(model + 0x1f0) : 0;
    float b[11];   // the top at 0, the middle at 8
    if (points && rd(points + 0x30, b, sizeof b)) {
        float p[3];
        for (int i = 0; i < 3; i++) p[i] = b[8 + i] + 0.25f * (b[i] - b[8 + i]);
        const float dx = p[0] - a->pos[0], dy = p[1] - a->pos[1], dz = p[2] - a->pos[2];
        if (dx * dx + dy * dy + dz * dz < 200.0f * 200.0f) {   // false for a NaN too
            memcpy(out, p, sizeof p);
            return;
        }
    }
    out[0] = a->pos[0], out[1] = a->pos[1] + (a->side == ACTOR_SKELL ? 5.0f : 1.2f), out[2] = a->pos[2];
}

// Six reads with a part, one without.
int battle_actor_part(const BattleActor *a, const BattleActor *t, float out[3]) {
    const uint32_t part = t->side == ACTOR_ENEMY ? rd32(a->act + 0x2a8) : 0;
    const uint64_t parts = part ? rd64(t->act + 0x208) : 0;
    struct { uint64_t rec; uint32_t count; } list;   // +0xd0, +0xd8
    if (!parts || rd32(parts + 8) != t->handle || !rd(parts + 0xd0, &list, 12) || part > list.count) return 0;
    const uint64_t rec = list.rec + (uint64_t)(part - 1) * 0x4f0;
    int32_t bone = -1;
    float p[3];
    if (!list.rec || !rd(rec + 0x20, &bone, 4) || bone == -1 || !rd(rec + 0x4e0, p, sizeof p)) return 0;
    const float dx = p[0] - t->pos[0], dy = p[1] - t->pos[1], dz = p[2] - t->pos[2];
    if (!(dx * dx + dy * dy + dz * dz < 200.0f * 200.0f)) return 0;   // true for a NaN too
    memcpy(out, p, sizeof p);
    return (int)part;
}

int battle_actors(BattleActor *out, int max, int fighting) {
    static int told;
    uint64_t table = handles(), reg = table ? rd64(MAIN + REGISTRY_GOT) : 0, grps[GROUPS];
    if (!reg || !rd(reg + 0x70, grps, sizeof grps)) return 0;
    int n = 0;
    for (int g = 0; g < GROUPS && n < max; g++) {
        uint32_t side = grps[g] ? rd32(grps[g] + 0x84) : 0;
        if (!(side & (ACTOR_PARTY | ACTOR_SKELL | ACTOR_ENEMY))) continue;
        uint64_t head = rd64(grps[g] + 0x20);
        int k = 0;
        struct { uint64_t next, pad; uint32_t handle; } node;   // +0: the next node, +0x10: the handle
        for (uint64_t nd = head ? rd64(head) : 0; nd && nd != head && k < PER_GROUP && n < max; nd = node.next, k++) {
            if (!rd(nd, &node, 0x14)) break;
            if (read_actor(table, node.handle, side, &out[n]) && (out[n].fighting || !fighting)) n++;
        }
        if (k == PER_GROUP && !told)
            told = 1, rt_log("battle actors: a group's list reached %d; any past them are left out", PER_GROUP);
    }
    return n;
}

int battle_actors_refresh(const BattleActor *list, int n, BattleActor *out) {
    uint64_t table = handles();
    int kept = 0;
    for (int i = 0; i < n; i++)
        if (read_actor(table, list[i].handle, list[i].side, &out[kept]) && out[kept].fighting) kept++;
    return kept;
}

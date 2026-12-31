// Which models in the field are the player's own avatar (player_model.h).
//
// Every avatar model the game builds has a holder record: the model controller's address, then a word whose bits
// 8 to 47 are 0x0101000000 (the lowest byte and the top two vary: HOLDER_TAG_MASK), and 96 bytes before the
// controller's address a pointer to the request the model was built from. The request's first word is the vtable at
// main+0x1c4a368 and its name is inline at +0x20: "myAvatar" for the player on foot, "cockpit_myAvatar" in a Skell's
// cockpit, "uiavatar<number>" for the equipment screen's preview, another name for a party member or a hired avatar.
// Each holder record sits 0xb28 bytes into a 4 KiB page of the alias region, up to about 112 MiB after its controller or
// 50 MiB before it (docs/character-creator-beards.md, "The field", has the distances measured). Nothing points from a controller to its holder, so a controller not known
// yet is looked for by reading that word of the mapped pages from NEAR_BELOW below it to NEAR_ABOVE above it
// (mem_alias_runs: the memory lock is held for a few thousand pages at a time, so the game cannot unmap a page while it
// is read, and never waits long). A holder farther away is not found: that model is not known, and keeps the game's own
// look.
//
// Every holder found is kept, the player's and the others', sorted by controller, and is read again before it answers
// (it still holds that controller and the same request: a model built later at the same address has a holder of its
// own). A model the game frees without clearing its holder leaves that holder naming the controller, so a kept holder
// answers only for LIST_KEEP_NS after the look that found it, and two holders for one controller that give different
// answers answer nothing (drop_clashes). Two that agree answer: the game frees the player's model and builds it again
// at the same address after a cutscene or an area load, which leaves two "myAvatar" holders. Nothing ties a holder to
// its model, so a freed model's holder that a look meets on its own (the new model's holder not written yet) still
// answers, and gets a fresh LIST_KEEP_NS.
#include "player_model.h"
#include "host.h"
#include "platform/platform.h"
#include <stdlib.h>
#include <string.h>

#define MAIN_BASE 0x7000000000ull
#define REQUEST_VTBL (MAIN_BASE + 0x1c4a368)
#define HOLDER_TAG 0x0000010100000000ull
// The top two bytes of the tag word are not part of the tag: 0, 0x3f7f, 0x3f80 and 0x0404 were read there in the game,
// also in holders of the player's model ("cockpit_myAvatar"). A compare of the whole word missed those holders, so
// their controllers stayed not known and their hair kept the game's bind (docs/character-creator-beards.md, "The field").
// Nor is the lowest byte, whose meaning is not known: 8 in every holder read but those of an avatar built wearing survival
// goggles, where it is 2 ("myAvatar", "cockpit_myAvatar", "netpc000003" and the equipment screen's preview). A compare
// with 8 left those models not known: the player's own mustache and beard were gone in the field. The request's vtable
// and name still have to be right.
#define HOLDER_TAG_MASK 0x0000ffffffffff00ull
#define HOLDER_IN_PAGE 0xb28               // the controller word of a holder record, in its 4 KiB page
#define HOLDER_REQUEST 96                  // the request pointer sits this far before the controller word
#define REQUEST_NAME 0x20
#define NAME_BYTES 40
#define PLAYER_NAME "myAvatar"             // in both of the player's request names
#define NET_NAME "netpc"                   // another player's character in a play session: its party entry follows, six digits
                                           // (main+0xc3b4c), after "cockpit_" in a cockpit
// In a Holder's answer: another player's, plus the party entry (1 to 3) and NET_COCKPIT. NET_ENTRY itself: not the
// player's, and not known whose (drop_clashes).
#define NET_ENTRY 0x10
#define NET_COCKPIT 4
#define PREVIEW_NAME "uiavatar"            // the equipment screen's previews: a number follows
// A look reads from this far below the controller to this far above it. Over 20 map jumps on two Windows PCs every
// holder sat between 12.5 MiB below and 112 MiB above its controller (the on-foot "myAvatar" up to 72 MiB above, the
// cockpit copy's "cockpit_myAvatar" 37 to 84 MiB above); on Linux a third of the holders found below their controller
// lay 34 to 49.7 MiB below it (docs/character-creator-beards.md). The window leaves 14 MiB below and 16 MiB above the
// farthest seen, at about 3 times the pages of 32 MiB on either side. A holder past it is not found and its model keeps
// the game's look; the trace logs the farthest found, so a change shows.
#define NEAR_BELOW (64ull << 20)
#define NEAR_ABOVE (128ull << 20)
#define LOOK_MAX 64                        // holder records one look keeps
#define ASKED_MAX 2                        // of them kept for the controller asked about, whatever comes first
#define HOLDERS_MAX 256                    // holder records the list keeps
// How long a kept holder answers before a question about its controller looks again. A model built at a freed model's
// address and asked about later than this after the old holder was found gets a look, which meets the old holder and
// the new one together (drop_clashes); within it the old holder still answers. A look costs 0.2 to 2.9 ms (on the
// laptop 0.53 ms on average over three runs of 20 map jumps, about 35,600 pages), and in the field
// the questions came 3 or 4 a run of about a minute, each from a model being set up (docs/character-creator-beards.md).
#define LIST_KEEP_NS 1000000000ull
// How long a controller found not known is answered not known without another look: 100 ms, six 60 Hz ticks. A male
// avatar model with no holder near it (a cutscene's copy of the avatar, a holder outside the window) asks again at each
// of its facial-hair loops, and without this each question is a look (0.2 to 2.9 ms, as above). It holds back no real
// answer: the list is asked first, so a holder another look found answers at once, and a holder that appears with no
// other look is found at most 100 ms late. Only not known is kept here; a YES or NO answers from the list as before.
#define UNKNOWN_KEEP_NS 100000000ull
#define UNKNOWNS 16                        // controllers kept as not known, the oldest replaced first

typedef struct { uint64_t ctl, holder, req, found; int players; } Holder;   // found: plat_now_ns of its look; players: the answer

static Holder list[HOLDERS_MAX];          // under list_lock, sorted by ctl
static int list_n;
static PlatMutex list_lock = PLAT_MUTEX_INIT;
static struct { uint64_t ctl, at; } unknowns[UNKNOWNS];   // under list_lock; at: plat_now_ns of the look
static PlayerModelCounts counts;

static void count(uint32_t *c, uint32_t n) { __atomic_fetch_add(c, n, __ATOMIC_RELAXED); }

static int by_ctl(const void *a, const void *b) {
    uint64_t x = ((const Holder *)a)->ctl, y = ((const Holder *)b)->ctl;
    return x < y ? -1 : x > y;
}

// Whose model the request at req names (PLAYER_MODEL_YES, _PREVIEW, _NO or NET_ENTRY + a party entry); -1 when req is
// not a request. A read that fails instead of faulting: the request may sit outside the alias region.
static int request_players(uint64_t req) {
    uint8_t buf[REQUEST_NAME + NAME_BYTES];
    uint64_t vtbl;
    count(&counts.reads, 1);
    if (!req || (req & 7) || req >= RT_ADDRESS_LIMIT || !plat_mem_read(req, buf, sizeof buf)) return -1;
    memcpy(&vtbl, buf, sizeof vtbl);
    if (vtbl != REQUEST_VTBL) return -1;
    char name[NAME_BYTES + 1];
    memcpy(name, buf + REQUEST_NAME, NAME_BYTES);
    name[NAME_BYTES] = 0;
    if (strstr(name, PLAYER_NAME)) return PLAYER_MODEL_YES;
    int cockpit = !strncmp(name, "cockpit_", 8);
    const char *net = name + (cockpit ? 8 : 0);
    if (!strncmp(net, NET_NAME "00000", 10) && net[10] >= '1' && net[10] <= '3' && !net[11])
        return NET_ENTRY + net[10] - '0' + (cockpit ? NET_COCKPIT : 0);
    return strncmp(name, PREVIEW_NAME, strlen(PREVIEW_NAME)) ? PLAYER_MODEL_NO : PLAYER_MODEL_PREVIEW;
}

// The pages are read in address order and the requests only afterwards, so a crowd of other models' holders below the
// one asked about would fill the look before it is reached: the controller asked about has ASKED_MAX places of its own,
// every other controller shares the rest.
typedef struct { Holder *out; uint64_t asked; int n, asked_n, others, over; } Finds;

static void find_run(void *ctx, uint64_t a, uint64_t n) {   // under the memory lock: a run of mapped pages
    Finds *f = ctx;
    uint64_t end = a + n;
    count(&counts.pages, (uint32_t)(n / 0x1000));
    for (uint64_t at = a + HOLDER_IN_PAGE; at + 16 <= end; at += 0x1000) {   // runs start on a page
        if ((LD64(at + 8) & HOLDER_TAG_MASK) != HOLDER_TAG) continue;
        uint64_t ctl = LD64(at);
        if (!ctl || (ctl & 7) || ctl >= RT_ADDRESS_LIMIT) continue;
        int *kept = ctl == f->asked ? &f->asked_n : &f->others;
        if (*kept == (ctl == f->asked ? ASKED_MAX : LOOK_MAX - ASKED_MAX)) {
            f->over++;
            continue;
        }
        ++*kept;
        f->out[f->n++] = (Holder){ctl, at, LD64(at - HOLDER_REQUEST), 0, 0};
    }
}

// The holder records from NEAR_BELOW below ctl to NEAR_ABOVE above it whose request is one. Requests are read once the
// memory lock is let go.
static int look(uint64_t ctl, Holder *out, uint64_t now) {
    uint64_t page = ctl & ~0xfffull, lo = page > NEAR_BELOW ? page - NEAR_BELOW : 0;
    Finds f = {out, ctl, 0, 0, 0, 0};
    mem_alias_runs(lo, page + NEAR_ABOVE, find_run, &f);
    if (f.over) rt_log("player model: too many holder records near %#llx: %d kept, %d left out", (unsigned long long)ctl, f.n, f.over);
    int n = 0;
    for (int i = 0; i < f.n; i++) {
        int p = request_players(out[i].req);
        if (p < 0) continue;
        out[i].players = p;
        out[i].found = now;
        out[n++] = out[i];
        if (out[i].ctl == ctl) {
            uint64_t d = out[i].holder > ctl ? out[i].holder - ctl : ctl - out[i].holder;
            uint32_t kib = (uint32_t)(d >> 10), was = __atomic_load_n(&counts.far_kib, __ATOMIC_RELAXED);
            while (kib > was && !__atomic_compare_exchange_n(&counts.far_kib, &was, kib, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
        }
    }
    return n;
}

static int lookup(uint64_t ctl, Holder *out);
static int holder_holds(const Holder *h);

// What an answer says to player_model_is_players.
static int is_whose(int answer) { return answer >= NET_ENTRY ? PLAYER_MODEL_NO : answer; }

// Leaves out of a look's holders every controller that has two that give different answers (one names the player's
// model, the other not): two in the look, or one in the look and another, still holding it, in the list. One of the two
// is left from a model the game freed without clearing its holder and nothing tells which, so that controller is not
// known (clash[] gets it, for add to drop from the list). Two that agree give the same answer whichever is the live
// one: the first of them in the look is kept, and it replaces the list's entry in add. Two that are both not the player's
// and differ in whose they are agree on that much: the controller is not the player's, and its party entry is not known.
// Returns the rest.
static int drop_clashes(Holder *h, int n, uint64_t *clash, int *nc) {
    *nc = 0;
    for (int i = 0; i < n; i++) {
        Holder old;
        int differ = lookup(h[i].ctl, &old) && old.holder != h[i].holder && old.players != h[i].players
                     && holder_holds(&old);
        int two = differ && is_whose(old.players) != is_whose(h[i].players);
        for (int j = 0; j < n && !two; j++) {
            if (j == i || h[j].ctl != h[i].ctl || h[j].players == h[i].players) continue;
            differ = 1, two = is_whose(h[j].players) != is_whose(h[i].players);
        }
        if (differ && !two) h[i].players = NET_ENTRY;
        int seen = 0;
        for (int c = 0; c < *nc; c++) seen |= clash[c] == h[i].ctl;
        if (two && !seen) clash[(*nc)++] = h[i].ctl;
    }
    int k = 0;
    for (int i = 0; i < n; i++) {
        int out = 0;
        for (int c = 0; c < *nc; c++) out |= clash[c] == h[i].ctl;
        for (int j = 0; j < k && !out; j++) out = h[j].ctl == h[i].ctl;   // a second holder that agrees
        if (!out) h[k++] = h[i];
    }
    return k;
}

// Into the list, each replacing its controller's, after the clashing controllers' entries are dropped. A list that could
// fill up with them starts again first, so one look's holders are all kept (n is at most LOOK_MAX, well under
// HOLDERS_MAX).
static void add(const Holder *h, int n, const uint64_t *clash, int nc) {
    plat_mutex_lock(&list_lock);
    for (int c = 0; c < nc; c++) {
        Holder key = {clash[c], 0, 0, 0, 0};
        Holder *at = bsearch(&key, list, (size_t)list_n, sizeof list[0], by_ctl);
        if (!at) continue;
        memmove(at, at + 1, sizeof list[0] * (size_t)(list + list_n - at - 1));
        list_n--;
    }
    if (list_n + n > HOLDERS_MAX) {
        rt_log("player model: %d holder records kept: the list starts again", list_n);
        list_n = 0;
    }
    for (int i = 0; i < n; i++) {
        Holder *at = bsearch(&h[i], list, (size_t)list_n, sizeof list[0], by_ctl);
        if (at) {
            *at = h[i];
            continue;
        }
        int k = list_n;
        while (k > 0 && list[k - 1].ctl > h[i].ctl) k--;
        memmove(list + k + 1, list + k, sizeof list[0] * (size_t)(list_n - k));
        list[k] = h[i];
        list_n++;
    }
    plat_mutex_unlock(&list_lock);
}

static int lookup(uint64_t ctl, Holder *out) {
    Holder key = {ctl, 0, 0, 0, 0};
    plat_mutex_lock(&list_lock);
    const Holder *h = bsearch(&key, list, (size_t)list_n, sizeof list[0], by_ctl);
    if (h) *out = *h;
    plat_mutex_unlock(&list_lock);
    return h != NULL;
}

static int holder_holds(const Holder *h) {   // the record still holds its controller and its request
    uint64_t rec[HOLDER_REQUEST / 8 + 2];
    if (!mem_alias_read(h->holder - HOLDER_REQUEST, rec, sizeof rec)) return 0;
    return rec[0] == h->req && rec[HOLDER_REQUEST / 8] == h->ctl && (rec[HOLDER_REQUEST / 8 + 1] & HOLDER_TAG_MASK) == HOLDER_TAG;
}

static int unknown_kept(uint64_t ctl, uint64_t now) {
    int kept = 0;
    plat_mutex_lock(&list_lock);
    for (int i = 0; i < UNKNOWNS; i++) kept |= unknowns[i].ctl == ctl && now - unknowns[i].at < UNKNOWN_KEEP_NS;
    plat_mutex_unlock(&list_lock);
    return kept;
}

static void unknown_keep(uint64_t ctl, uint64_t now) {
    plat_mutex_lock(&list_lock);
    int k = 0;
    for (int i = 0; i < UNKNOWNS; i++) {
        if (unknowns[i].ctl == ctl) {
            k = i;
            break;
        }
        if (unknowns[i].at < unknowns[k].at) k = i;
    }
    unknowns[k].ctl = ctl;
    unknowns[k].at = now;
    plat_mutex_unlock(&list_lock);
}

// The answer of the holder of ctl, PLAYER_MODEL_UNKNOWN without one.
static int answer(uint64_t ctl) {
    count(&counts.questions, 1);
    uint64_t t0 = plat_now_ns(), clash[LOOK_MAX];
    Holder h, close_by[LOOK_MAX];
    if (lookup(ctl, &h) && t0 - h.found < LIST_KEEP_NS && holder_holds(&h)) return h.players;
    if (unknown_kept(ctl, t0)) {
        count(&counts.unknowns, 1);
        return PLAYER_MODEL_UNKNOWN;
    }
    int nc, n = drop_clashes(close_by, look(ctl, close_by, t0), clash, &nc);
    add(close_by, n, clash, nc);
    count(&counts.clashes, (uint32_t)nc);
    count(&counts.looks, 1);
    count(&counts.look_us, (uint32_t)((plat_now_ns() - t0) / 1000));
    // Only an entry this look found (or a later one) answers: an entry from another controller's older look was too old
    // for the first question above, and this look did not find its holder again.
    if (lookup(ctl, &h) && h.found >= t0 && holder_holds(&h)) return h.players;
    unknown_keep(ctl, t0);
    return PLAYER_MODEL_UNKNOWN;
}

int player_model_is_players(uint64_t ctl) {
    return is_whose(answer(ctl));
}

int player_model_party_entry(uint64_t ctl, int *cockpit) {
    int a = answer(ctl);
    *cockpit = a > NET_ENTRY && (a - NET_ENTRY) & NET_COCKPIT;
    if (a == PLAYER_MODEL_UNKNOWN || a == NET_ENTRY) return -1;
    return a > NET_ENTRY ? (a - NET_ENTRY) & ~NET_COCKPIT : 0;
}

PlayerModelCounts player_model_counts(void) {
    PlayerModelCounts c;
    c.questions = __atomic_exchange_n(&counts.questions, 0, __ATOMIC_RELAXED);
    c.looks = __atomic_exchange_n(&counts.looks, 0, __ATOMIC_RELAXED);
    c.look_us = __atomic_exchange_n(&counts.look_us, 0, __ATOMIC_RELAXED);
    c.pages = __atomic_exchange_n(&counts.pages, 0, __ATOMIC_RELAXED);
    c.reads = __atomic_exchange_n(&counts.reads, 0, __ATOMIC_RELAXED);
    c.clashes = __atomic_exchange_n(&counts.clashes, 0, __ATOMIC_RELAXED);
    c.unknowns = __atomic_exchange_n(&counts.unknowns, 0, __ATOMIC_RELAXED);
    c.far_kib = __atomic_load_n(&counts.far_kib, __ATOMIC_RELAXED);
    plat_mutex_lock(&list_lock);
    c.holders = (uint32_t)list_n;
    c.players = 0;
    for (int i = 0; i < list_n; i++) c.players += list[i].players == PLAYER_MODEL_YES;
    plat_mutex_unlock(&list_lock);
    return c;
}

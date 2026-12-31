// A co-op partner's mustache and beard (coop_facial.h).
//
// Which model is whose: in a play session the game builds the model of another player's character under the name
// "netpc" and the number of its party entry (main+0xc3b4c), which player_model.c reads, and coop_players.c knows whose
// player it gave that entry. Nothing is matched by its looks, so two members with one face and hair are no question, and a
// hired avatar, a companion or a citizen is not dressed: their models have other names or no such entry.
//
// The game runs a model's facial-hair loop when it builds the model, which can be before the member's message, and before
// the record that names the model is written. So every male avatar's controller whose loop ran is listed, and the update
// has a model that draws something else than it should run its loop again.
//
// The game frees models without a word: at a map jump, when a member changes gear or leaves. So nothing is written to a
// controller on the list's word alone. The models of an entry are forgotten as soon as nobody stands in it, the newest
// model is asked about first and takes the place of an older one of the same kind, and whose model it is is asked again
// before each redraw. Once nobody stood in an entry, which is so when a member leaves and when the game takes its
// character out for other looks or gear, no model listed until then is taken for a member's there (not_after). What is
// left are models freed while the character stays: until the new model's loop has run, a record left behind can still
// answer for the freed one, and the write then needs a male avatar's flags there.
#include "coop_facial.h"

#include <string.h>

#include "avatar_beard.h"
#include "coop_players.h"
#include "coop_wire.h"
#include "host.h"
#include "platform/platform.h"
#include "player_model.h"

enum {
    STATIONS = COOP_MAX_PEERS, ENTRIES = 4,
    MODELS = 64,            // controllers listed: a member has two at most (on foot, in a cockpit), then the other avatars around
    ASK_MS = 250,           // a model nothing is known of yet is asked about again after this, then after twice as long
    ASKS = 7,               // and so on, this many questions in all: about 16 seconds
    CHECK_MS = 1500,        // every answer is checked once: until a second after its look a record left behind by a freed
                            // model answers for a new one at the same address (player_model.c)
    AGAIN_MS = 250,         // a loop within this after a redraw was asked for is that redraw's, and no model is asked to
                            // redraw twice within it
    LOOPS = 2,              // the loops the game begins for one redraw; only one of them sets the pieces
    CROWD = MODELS / 2,     // with this many not asked about, they are asked about before anyone tells a style: a full list
                            // drops one, and that can be a member's
    LOGGED = 64,            // lines a session about models that were dressed: a peer can change its styles all the time
    REDRAWS = 8,            // tries for one change: the game clears the request with others now and then
};
typedef struct {
    uint8_t style[2];       // [0] Mustache, [1] Beard
    uint64_t styles;        // the hash of the list these are numbers of
} Told;
typedef struct {
    uint64_t ctl, due;      // due: plat_now_ms() of the next question, 0 for none
    uint64_t again;         // plat_now_ms() when its loop was last asked for here
    uint32_t seq;           // counts the loops of all models: a model whose loop ran again is another one
    uint16_t draws;         // what its last loop drew: Mustache | Beard << 8
    uint16_t asked;         // what the redraws were asked for
    uint8_t entry, cockpit; // the party entry it is of, 0 not known or none, and which of that member's models
    uint8_t asks, checked;  // questions without an answer, and none is redrawn meanwhile; answered: 1, and 2 when asked again after CHECK_MS
    uint8_t loops, tries;   // loops still to come of the last redraw; redraws asked for `asked`
} Model;

static Told told[STATIONS + 1];         // the controller's thread
static int telling;                     // same: the others were told something in this session
static int on;                          // atomic: a session, what the hooks read first
static PlatMutex lock;                  // models, wants, loops, not_after and dropped; nothing else is called while it is held
static Model models[MODELS];
static uint16_t wants[ENTRIES];         // by party entry: what the member's model there is to draw
static uint32_t loops;
static uint32_t not_after[ENTRIES];     // by party entry: loops when its last character was taken out; no model from before is of the next
static unsigned waiting, said;          // the controller's thread: listed models nothing is known of yet, at the last update; lines logged
static int dropped;                     // 1 when a model made room that was not asked about or a member's, 2 when said
static unsigned stands[ENTRIES];        // the controller's thread: the station whose player stood there at the last update
static unsigned leaves;                 // same: the entries whose character was being taken out at the last update

static void clear(void) {
    memset(told, 0, sizeof told);
    memset(stands, 0, sizeof stands);
    telling = 0, leaves = 0, waiting = said = 0;
    plat_mutex_lock(&lock);
    dropped = 0;
    memset(models, 0, sizeof models);
    memset(wants, 0, sizeof wants);
    memset(not_after, 0, sizeof not_after);
    loops = 0;
    plat_mutex_unlock(&lock);
}
void coop_facial_start(void) {
    clear();
    __atomic_store_n(&on, 1, __ATOMIC_RELEASE);
}
void coop_facial_stop(void) {
    __atomic_store_n(&on, 0, __ATOMIC_RELEASE);
    clear();
}

// ---- the messages
size_t coop_facial_own(uint8_t out[COOP_FACIAL_BYTES]) {
    uint32_t style[2] = {0, 0};
    uint64_t styles = 0;
    // once told, a mod that was turned off is told as "none", so the others take the styles off
    if (!avatar_beard_picked(style, &styles) && !telling) return 0;
    telling = 1;
    memset(out, 0, COOP_FACIAL_BYTES);
    out[0] = (uint8_t)style[0], out[1] = (uint8_t)style[1];
    for (int i = 0; i < 8; i++) out[4 + i] = (uint8_t)(styles >> 8 * i);
    return COOP_FACIAL_BYTES;
}

int coop_facial_given(unsigned station, const uint8_t *fields, size_t size) {
    if (station < 1 || station > STATIONS || size < COOP_FACIAL_BYTES || fields[0] > AVATAR_BEARD_MAX_MUSTACHES ||
        fields[1] > AVATAR_BEARD_MAX_BEARDS || fields[2] || fields[3])
        return 0;
    Told t = {{fields[0], fields[1]}, 0};
    for (int i = 0; i < 8; i++) t.styles |= (uint64_t)fields[4 + i] << 8 * i;
    told[station] = t;
    return 1;
}

void coop_facial_left(unsigned station) {
    if (station >= 1 && station <= STATIONS) told[station] = (Told){{0, 0}, 0};
}

// ---- the models
// What the member at station is to be drawn with here, where styles are n[0] mustaches and n[1] beards: nothing when it told
// nothing, or styles of another list.
static uint16_t want_of(unsigned station, const uint32_t n[2], uint64_t styles) {
    if (!station || station > STATIONS) return 0;
    const Told *t = &told[station];
    if (!(t->style[0] | t->style[1]) || !styles || styles != t->styles || t->style[0] > n[0] || t->style[1] > n[1]) return 0;
    return (uint16_t)(t->style[0] | t->style[1] << 8);
}

// Which of two listed models makes room: one with nothing more to ask, then one whose answer (no member's) is still to be
// checked, then one not known yet, then a member's; the one listed the longest time ago first.
static int rank(const Model *m) { return m->entry ? 3 : !m->due ? 0 : m->checked ? 1 : 2; }
static int goes_first(const Model *a, const Model *b) {
    int x = rank(a), y = rank(b);
    return x != y ? x < y : (int32_t)(a->seq - b->seq) < 0;
}

void coop_facial_loop(uint64_t ctl) {
    if (!__atomic_load_n(&on, __ATOMIC_ACQUIRE) || !ctl) return;
    plat_mutex_lock(&lock);
    uint64_t now = plat_now_ms();
    int at = -1;
    for (int i = 0; i < MODELS && at < 0; i++)
        if (models[i].ctl == ctl) at = i;
    if (at >= 0 && models[at].loops && now - models[at].again < AGAIN_MS) {
        // the same model, as the update asked; its answer is checked again all the same, in case another was built there
        models[at].loops--;
        models[at].checked = 0, models[at].due = 1;
    } else {
        for (int i = 0; i < MODELS && at < 0; i++)
            if (!models[i].ctl) at = i;
        if (at < 0) {
            at = 0;
            for (int i = 1; i < MODELS; i++)
                if (goes_first(&models[i], &models[at])) at = i;
            if (!dropped && rank(&models[at]) > 1) dropped = 1;
        }
        models[at] = (Model){.ctl = ctl, .due = 1, .seq = ++loops};
    }
    plat_mutex_unlock(&lock);
}

int coop_facial_worn(uint64_t ctl, int can, uint32_t style[2]) {
    if (!__atomic_load_n(&on, __ATOMIC_ACQUIRE)) return 0;
    uint16_t w = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < MODELS; i++)
        if (models[i].ctl == ctl) {
            w = can && models[i].entry ? wants[models[i].entry] : 0;      // not known yet: the update asks, and has it draw again
            models[i].draws = w;
            break;
        }
    plat_mutex_unlock(&lock);
    if (!w) return 0;
    style[0] = w & 0xff, style[1] = w >> 8;
    return 1;
}

// Under the lock: a newer model than m is of the same member and kind, so m is freed, or about to be. sure: only one whose
// answer was checked counts.
static int newer_than(const Model *m, int sure) {
    for (int i = 0; i < MODELS; i++) {
        const Model *o = &models[i];
        if (o->ctl && o->entry == m->entry && o->cockpit == m->cockpit && (int32_t)(o->seq - m->seq) > 0 && (!sure || o->checked == 2)) return 1;
    }
    return 0;
}

// Under the lock: what the question about m found. entry: 1 to 3, 0 for no member's, -1 for not known.
static void answered(Model *m, int entry, int cockpit, uint64_t now) {
    // a record of one who is not there (any more), or of a character that was taken out
    if (entry > 0 && (entry >= ENTRIES || !stands[entry] || (not_after[entry] && (int32_t)(m->seq - not_after[entry]) <= 0))) entry = -1;
    if (entry < 0) {
        m->entry = 0, m->checked = 0;
        m->due = ++m->asks < ASKS ? now + ((uint64_t)ASK_MS << (m->asks - 1)) : 0;
        return;
    }
    if (!m->checked || m->entry != entry || m->cockpit != cockpit) m->checked = 1, m->due = now + CHECK_MS;
    else if (m->checked == 1 && now >= m->due) m->checked = 2, m->due = 0;
    m->entry = (uint8_t)entry, m->cockpit = (uint8_t)cockpit, m->asks = 0;
    if (!entry || m->checked < 2) return;       // a wrong first answer takes no other model off the list
    for (int i = 0; i < MODELS; i++) {
        Model *o = &models[i];
        if (o->ctl && o->entry == entry && o->cockpit == m->cockpit && (int32_t)(o->seq - m->seq) < 0) memset(o, 0, sizeof *o);
    }
}

// One question an update at most, since one can cost a look of a millisecond or two (player_model.c).
void coop_facial_update(void) {
    uint16_t now_wants[ENTRIES] = {0};
    int any = 0, somebody = 0, at = -1, redraw = 0, full = 0;
    unsigned gone = 0, out = 0, not_asked = 0;
    uint32_t n[2] = {0, 0};
    uint64_t styles = 0;
    if (!avatar_beard_installed(n, &styles)) styles = 0;
    for (unsigned e = 1; e < ENTRIES; e++) {
        int leaving;
        unsigned s = coop_players_station_in(e, &leaving);
        if (s != stands[e]) gone |= 1u << e;
        // also as long as it leaves, up to the first update that finds it gone: a redraw asked for before can still run its
        // loop, which lists the old model again
        if (leaving || (!s && (stands[e] || leaves & 1u << e))) out |= 1u << e;
        leaves = leaving ? leaves | 1u << e : leaves & ~(1u << e);
        stands[e] = s;
        somebody |= s != 0;
        any |= now_wants[e] = want_of(s, n, styles);
    }
    any |= somebody && styles && waiting > CROWD;
    plat_mutex_lock(&lock);
    uint64_t now = plat_now_ms();
    memcpy(wants, now_wants, sizeof wants);
    for (unsigned e = 1; e < ENTRIES; e++)
        if (out & 1u << e) not_after[e] = loops;
    for (int i = 0; i < MODELS; i++) {
        Model *m = &models[i];
        if (!m->ctl) continue;
        if (m->entry && gone & 1u << m->entry) {        // its character is taken out, and a new one's model runs its own loop
            memset(m, 0, sizeof *m);
            continue;
        }
        not_asked += m->due && !m->checked;
        if (redraw) continue;
        uint16_t want = m->entry ? now_wants[m->entry] : 0;
        if (want == m->draws) m->tries = 0;
        else if (want != m->asked) m->tries = 0, m->asked = want;
        if (want != m->draws && !m->asks && m->tries < REDRAWS && (!m->again || now - m->again >= AGAIN_MS) &&
            !(m->entry && newer_than(m, 0)))
            at = i, redraw = 1;
        else if ((any || m->draws) && m->due && now >= m->due && (at < 0 || (int32_t)(m->seq - models[at].seq) > 0)) at = i;
    }
    waiting = not_asked;
    if (dropped == 1) full = somebody && styles, dropped = full ? 2 : 0;
    Model m = at >= 0 ? models[at] : (Model){0};
    plat_mutex_unlock(&lock);
    if (full) rt_log("coop: more than %d avatars listed: a member's mustache and beard may be missing until its model is built again", MODELS);
    if (at < 0) return;

    int cockpit = 0, entry = player_model_party_entry(m.ctl, &cockpit);
    plat_mutex_lock(&lock);
    Model *l = &models[at];
    int same = l->ctl == m.ctl && l->seq == m.seq;      // else its loop ran meanwhile, for another model
    if (same) answered(l, entry, cockpit, now);
    if (same && l->entry && newer_than(l, 1)) memset(l, 0, sizeof *l);
    same = same && l->ctl;
    redraw = redraw && same && entry >= 0 && l->entry == m.entry;   // else it may be freed, or is to draw something else
    if (redraw) l->again = now, l->loops = LOOPS, l->tries++;       // before the loop can run
    plat_mutex_unlock(&lock);
    if (!redraw) return;
    if (avatar_beard_redraw(m.ctl)) {
        if (!m.tries && said < LOGGED && ++said)
            rt_log("coop: the model %#llx of party entry %u%s draws Mustache %u, Beard %u", (unsigned long long)m.ctl, m.entry,
                   cockpit ? " in a cockpit" : "", m.asked & 0xffu, m.asked >> 8);
        return;
    }
    plat_mutex_lock(&lock);                 // the game freed it
    if (l->ctl == m.ctl && l->seq == m.seq) memset(l, 0, sizeof *l);
    plat_mutex_unlock(&lock);
}

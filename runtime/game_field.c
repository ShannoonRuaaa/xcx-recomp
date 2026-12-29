// What features that draw on the field or count what happens there share (game_field.h): Feats, the mods' toast cards, their boxes and
// enemy.defeated. The hooks are recomp/field.py's; the addresses are game version 2.0.0's, and on another build nothing
// here runs.
#include "cfg.h"
#include "feats.h"
#include "game_field.h"
#include "game_watch.h"
#include "host.h"
#include "mod_draw.h"
#include "mod_events.h"
#include "mod_tutorials.h"
#include <stdatomic.h>

// What hides the field's HUD:
// - the game's map or main menu: its screen mode, [main+0x1fefb70] + 0xb0, is 4 (0 on
//   the field). Other values seen: 7 while a window of the game's holds the player (a shop, the battle spoils
//   window), and for a moment after each defeat whether that window shows or not; 32 once while the save loads. The
//   notices stay for those, and a mod's box goes away once 7 has stayed (field_busy).
// - a cutscene (the game's event state main+0x1fefaf4 is 2 or more, as frame_rate.c reads it) or a movie
enum { SCREEN_OBJ = 0x1fefb70, SCREEN_MODE = 0xb0, SCREEN_MENU = 4, EVENT_STATE = 0x1fefaf4, EVENT_TALK = 1, EVENT_CUTSCENE = 2 };
enum { SCREEN_HELD = 7, HELD_MS = 500, HELD_FRAMES = 10 };   // a 7 that stays this long is a window's, not a defeat's; the frames for a hitch
static atomic_int away, busy;
static atomic_uint presents;
int field_hud_away(void) { return atomic_load(&away); }
int field_busy(void) { return atomic_load(&busy); }
const char *field_hud_why(uint32_t mode, uint32_t event, int movie) {
    return mode == SCREEN_MENU ? "map or menu" : event >= EVENT_CUTSCENE ? "cutscene" : movie ? "movie" : NULL;
}

void rt_field_update(void) {
    static uint64_t base, held;   // held: since when the mode is 7, and for how many presents
    static unsigned held_frames;
    atomic_fetch_add(&presents, 1);
    if (!(feats_on() || mod_toast_pending() || mod_draw_boxes() || mod_tutorials_waiting()) || !rt_world_loaded()) {   // nobody asks; 0 on another game build
        atomic_store(&away, 0), atomic_store(&busy, 0), held = 0;
        return;
    }
    if (!base) {
        const RtLoaded *m = ldr_module(0);
        if (!m) return;
        base = m->base;
    }
    const uint64_t so = LD64(base + SCREEN_OBJ);
    const uint32_t mode = so ? LD32(so + SCREEN_MODE) : 0;
    const uint32_t event = LD32(base + EVENT_STATE);
    const uint64_t now = kern_now_ns() / 1000000;
    if (mode != SCREEN_HELD) held = 0;
    else if (!held) held = now, held_frames = 0;
    else held_frames++;
    const int window = held && now - held >= HELD_MS && held_frames >= HELD_FRAMES, was = atomic_exchange(&busy, window ? 2 : event == EVENT_TALK);
    if (window != (was == 2)) rt_log("field: %s", window ? "a window holds the player (a shop, the battle spoils)" : "the window is closed");
    const char *why = field_hud_why(mode, event, movie_playing());
    if ((why != NULL) == atomic_load(&away)) return;
    atomic_store(&away, why != NULL);
    rt_log("field: %s%s", why ? why : "back on the field", why ? ": the HUD is away" : "");
}

// The game's own top-left notices (titles, achievements, division news) are one window, main+0x8ec808 its update while it
// works through them: x0 + 0x6a is its state (0 = nothing up), + 0x58 how many wait. The time it was last busy says
// whether one is up, and the presents since then: after a hitch the time alone has run out before the game had a frame to
// say it is still busy.
enum { NOTICE_STATE = 0x6a, NOTICE_WAITING = 0x58, NOTICE_HOLD_MS = 300, NOTICE_HOLD_FRAMES = 6 };
typedef struct { _Atomic uint64_t ms; atomic_uint present; } Seen;
static Seen notice, spoils;
static void see(Seen *s) { atomic_store(&s->present, atomic_load(&presents)), atomic_store(&s->ms, kern_now_ns() / 1000000); }
static int lately(const Seen *s) {
    const uint64_t at = atomic_load(&s->ms);
    return at && (kern_now_ns() / 1000000 < at + NOTICE_HOLD_MS || atomic_load(&presents) - atomic_load(&s->present) < NOTICE_HOLD_FRAMES);
}
void rt_field_notice(Cpu *c) {
    if (LD16(c->x[0] + NOTICE_STATE) || LD64(c->x[0] + NOTICE_WAITING))
        see(&notice);
}
int field_notice_up(void) { return lately(&notice); }

// The Battle Spoils window, told at each of its steps the same way (battle_spoils.c, rt_battle_spoils_step).
void field_spoils_seen(void) { see(&spoils); }
int field_spoils_up(void) { return lately(&spoils); }

// The game reported a defeated enemy (w1 = its CHR_EnList row). Its kind is the family, or the row for an enemy the game
// counts under none. In a session the report also comes for the other players' defeats, which the game does not count, nor one
// whose striker is gone or that nobody struck (a fall): none of these is this player's. With no session on every defeat is.
void rt_field_defeat(Cpu *c) {
    int counted;
    const uint32_t enemy = (uint32_t)c->x[1], family = game_watch_family_take(&counted);   // noted when it was counted (game_watch.c)
    const uint32_t own = counted || !session_answers_on();
    if (own) feats_defeat(c, enemy);
    const uint32_t fam = family >= 512 && family < 1024 ? family : 0;
    const uint32_t ev[4] = {enemy, fam, fam ? fam : 0x10000u | enemy, own};
    mod_event_fire(MOD_EV_ENEMY_DEFEATED, ev, 4);
}

// A defeated enemy leaves a chest: the game rolled its rank (1 gold, 2 silver, 3 bronze) and is about to record it.
void rt_field_chest(uint32_t enemy, uint32_t rank) {
    if (rank < 1 || rank > 3) return;   // a code patch took out the game's own test for no rank
    const uint32_t ev[2] = {enemy, rank};
    mod_event_fire(MOD_EV_CHEST_DROPPED, ev, 2);
}

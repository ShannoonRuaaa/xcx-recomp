// Battle results (XCX_BATTLE_RESULTS, the Game tab's row): original | streamlined. Streamlined shows the EXP gained for
// a second after the last enemy falls, then the Battle Spoils window, and the Rank Up, Art and Skill notices once that
// is closed. The game's own order opens the window on top of the EXP when the fight has no notices, and after the last
// of them when it has.
//
// The battle manager (*(main+0x1e0cc38)) has a step at +0x2e8, run by main+0x68c00 through a jump table: 1 fighting,
// 2-10 the battle's end, 11-12 from the moment the Battle Spoils window is asked for until it is closed, 0 no battle.
// Step 9's case (main+0x6941c) stores 10, calls an empty function and runs on into step 10's case (main+0x6947c),
// which stores 11 and asks for the window through the listeners' slot +0x50 (main+0x69838) in the same call, so 10 is
// never seen from outside. Step 8 waits until two menu pieces show no more notice: the Art / Skill Acquired notices
// (asked through main+0x92ddb0) and the Rank Up banner (main+0x92e1b0). The hooks (recomp/battle_results.py) answer
// those two questions themselves, "yes" until DELAY_US after the battle's end began and "no" from then on, and skip the
// updates of those two pieces from the battle's end until the window is closed, so none starts that the window would
// then cover. They keep their queue and go on after it. A notice already on screen then is not saved: what shows it
// goes on without the update, which moves it with its character and frees it when it is done. The name cards (the EXP
// gained, Class Rank Up) are left alone: they play as in the game, and what is not done when the window opens plays
// under it.
// What the notices announce is given by the game, not by the notice.
//
// A fight that left no spoils has no window and is the game's own throughout. Whether this fight left spoils is the
// spoils count rising above what it was outside a fight (step 0), not the count alone: spoils a fight leaves and nobody
// takes stay counted after step 0 (the chapter 5 boss, whose end goes into a story scene, leaves 4 or 5 groups through
// the scenes), and the game erases an emptied group (main+0x1a55f8 to main+0x1a561c) when the player's choice in the
// window closes it, a frame before step 0. So the answer is kept from the first look in a battle's end until the step
// falls below 2.
//
// Battle spoils at Streamlined (battle_spoils.c, rt_battle_spoils_on) leaves no window to wait for, so a battle's end
// that has spoils does not wait for the notices either, whatever this setting is: both questions answer "no" at once,
// and the notices play as in the game (no holds; nothing covers them). Without that, step 8 holds the character still
// for as long as they take, ~5 s with a rank-up. A battle's end without spoils stays as this setting has it.
#include "cfg.h"
#include "host.h"
#include <stdint.h>
#include <string.h>

extern const char rt_game_name[];

enum {
    BATTLE = 0x1e0cc38,             // the battle manager's pointer
    STEP = 0x2e8,                   // in it, u32
    GROUPS = 0x1f7ac48 + 0x14508,   // the spoils manager's count of enemies that left something, u32
    NOTICE_DONE = 0x148,            // u8 in either piece: what its update returns
    DELAY_US = 1000000,
};

static int on;               // streamlined
static uint64_t base;        // main's, set before on
static int64_t end_us;       // world clock when the battle's end began, plus 1; 0 while there is none
static uint32_t idle_groups = UINT32_MAX;   // the spoils count last seen at step 0; UINT32_MAX = not seen while on
static int spoils;           // this battle's end left spoils: kept until the step falls below 2
static unsigned cfg_seen = ~0u;

int rt_battle_results_available(void) { return !strcmp(rt_game_name, "2.0.0"); }   // the build the hooks are for

// Every present: the setting, read again when the settings change.
void rt_battle_results_update(void) {
    if (!base) {
        const RtLoaded *m = rt_battle_results_available() ? ldr_module(0) : NULL;
        if (!m) return;
        base = m->base;
    }
    // A hook already past its look at on can store these after a switch to Original, so this is every present's. Off,
    // the hooks look at nothing, so what they last saw is forgotten and Streamlined starts again without it.
    if (!__atomic_load_n(&on, __ATOMIC_RELAXED) && !rt_battle_spoils_on()) {
        __atomic_store_n(&end_us, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&spoils, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&idle_groups, UINT32_MAX, __ATOMIC_RELAXED);
    }
    unsigned v = cfg_version();
    if (v == cfg_seen) return;
    cfg_seen = v;
    int want = !strcmp(cfg_value("XCX_BATTLE_RESULTS"), "streamlined");
    if (want == on) return;
    rt_log("battle results: %s", want ? "streamlined" : "original");
    __atomic_store_n(&on, want, __ATOMIC_RELEASE);
}

// The rest runs in the hooks, on the game's threads. Which ones was not traced and does not matter: all they share is
// end_us, spoils and idle_groups. Two hooks that start, or clear and start, the second at the same moment differ by a
// frame at most; idle_groups is only written at step 0 and spoils only set from it, both from the same count.

// 1 = a battle's end that left spoils. The banner and the notices exist all through a fight and outside one, so a hook
// here sees step 0 between fights (the count to compare with) and step 1 or 0 before the next battle's end (which
// forgets the last one). The count rises during step 1, once for each enemy that drops something. Turned on when no
// step 0 has been seen yet, any count above 0 counts, as the game's window would show it.
static int at_end(void) {
    if (!__atomic_load_n(&on, __ATOMIC_ACQUIRE) && !rt_battle_spoils_on()) return 0;
    uint64_t b = *(volatile uint64_t *)(base + BATTLE);
    uint32_t groups = *(volatile uint32_t *)(base + GROUPS);
    uint32_t step = b ? *(volatile uint32_t *)(b + STEP) : 0;
    if (step < 2) {
        __atomic_store_n(&end_us, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&spoils, 0, __ATOMIC_RELAXED);
        if (step == 0) __atomic_store_n(&idle_groups, groups, __ATOMIC_RELAXED);
        return 0;
    }
    if (__atomic_load_n(&spoils, __ATOMIC_RELAXED)) return 1;
    uint32_t idle = __atomic_load_n(&idle_groups, __ATOMIC_RELAXED);
    if (!groups || (idle != UINT32_MAX && groups <= idle)) return 0;
    __atomic_store_n(&spoils, 1, __ATOMIC_RELAXED);
    return 1;
}

// Counted in game time (frame_step_world_us steps once a present, at most 1/15 s), so a suspend or a hitch does not use
// the second up.
static int delay_over(void) {
    int64_t t = __atomic_load_n(&end_us, __ATOMIC_RELAXED), w = frame_step_world_us();
    if (w < 0) return 1;   // no clock: no delay
    if (!t) __atomic_store_n(&end_us, t = w + 1, __ATOMIC_RELAXED);
    return w + 1 - t >= DELAY_US;
}

// The two questions: 1 = answered here (bit 0 of w0: a notice is still up, keep waiting).
int rt_battle_results_ask(Cpu *c) {
    if (!at_end()) return 0;
    c->x[0] = rt_battle_spoils_on() ? 0 : !delay_over();
    return 1;
}

// The update of the Rank Up banner or of the Acquired notices: 1 = skipped this frame.
int rt_battle_results_hold(Cpu *c) {
    if (!at_end() || rt_battle_spoils_on()) return 0;
    delay_over();   // the second starts with the battle's end, not with step 8
    c->x[0] = *(volatile uint8_t *)(c->x[0] + NOTICE_DONE);
    return 1;
}

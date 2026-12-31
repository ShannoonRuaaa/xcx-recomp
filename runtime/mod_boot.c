// A start without mods: see mod_boot.h.
#include "mod_boot.h"

#include "coop_couch.h"
#include "host.h"
#include "mod_journal.h"
#include "mod_library.h"
#include "mod_safestart.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "test_hooks.h"

#include <string.h>

// ui/menu.h's (it pulls in Vulkan): the overlay's open state and the swapchain's present mode, any thread
int menu_is_open(void);
void menu_toggle(void);
const char *gfx_window_present_mode(void);
void menu_fonts_again(void);
int gfx_window_ask(int (*waits)(void));   // gfx_window_ask.c

#define KEY_HOLD_MS 500      // Shift still down after this long: held on purpose, not left over from typing
#define PAD_WAIT_MS 8000     // L and R count when they are down within this long of the game's first look at the controller
#define PAD_HOLD_MS 700
#define PAD_L_R (1ull << 6 | 1ull << 7)   // nn::hid's bits of L and R

static int g_why;
static volatile int32_t g_box;      // mod_boot_box_due's answer for this box
static int g_safe_offered;          // the safe start had something to say in this start
static volatile int32_t g_refused;
static int g_shared;                // mod_boot_shared
static int g_pad_done = 1;          // game's input thread; 0 only while the controller is looked at
static uint64_t g_pad_first, g_pad_since;

int mod_boot_decide(int wish, int no_mods, int key) {
    if (wish) return wish == MOD_WISH_WITHOUT ? MOD_BOOT_WISH : MOD_BOOT_NORMAL;
    return no_mods ? MOD_BOOT_ARG : key ? MOD_BOOT_KEY : MOD_BOOT_NORMAL;
}

// Left Shift, not right: Windows opens Filter Keys when right Shift is held for eight seconds. A start with no key down
// waits for nothing.
static int key_held(void) {
    if (TEST_HOOKS_ON()) return 0;   // a test boot takes nothing from the keyboard: somebody can be typing at that PC
    for (int ms = 0; ms <= KEY_HOLD_MS; ms += 25) {
        if (!plat_left_shift_down()) return 0;
        plat_sleep_ms(25);
    }
    return 1;
}

// ---- the question after a start that hung. The main thread draws it and waits; nothing of the game runs yet.
static volatile int32_t g_ask;   // 1 while it waits, then 2 without mods or 3 as usual
int mod_boot_asks(void) { return __atomic_load_n(&g_ask, __ATOMIC_SEQ_CST) == 1; }
void mod_boot_answer(int without) {
    int32_t was = 1;
    __atomic_compare_exchange_n(&g_ask, &was, without ? 2 : 3, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
#define ASK_TEST_MS 60000
static uint64_t g_ask_since;
static int ask_waits(void) {
    if (mod_boot_asks() && !menu_is_open()) mod_boot_answer(0);   // Esc, F1, or the overlay could not start
    if (TEST_HOOKS_ON() && plat_now_ms() - g_ask_since > ASK_TEST_MS) mod_boot_answer(0);   // nobody is there to answer a test boot
    return mod_boot_asks();
}
static int ask_hung(void) {   // 1: without mods
    const char *gpu = rt_config()->gpu;
    if (gpu && !strcmp(gpu, "null")) return 0;
    rt_log("mods: the start before this one hung until it was ended: asking whether to start without mods");
    g_ask_since = plat_now_ms();
    __atomic_store_n(&g_ask, 1, __ATOMIC_SEQ_CST);
    if (!menu_is_open()) menu_toggle();
    if (!gfx_window_ask(ask_waits)) mod_boot_answer(0);
    if (menu_is_open()) menu_toggle();
    menu_fonts_again();   // made before the game's files were there
    const int without = __atomic_load_n(&g_ask, __ATOMIC_SEQ_CST) == 2;
    rt_log("mods: the answer: %s", without ? "without mods" : "as usual");
    return without;
}

// Opens the F1 overlay on the box a moment after the window's first frames, as the safe start does for its own.
static void open_box(void *arg) {
    (void)arg;
    for (int shown = 0; shown < 3;) {
        plat_sleep_ms(500);
        const char *mode = gfx_window_present_mode();
        shown = mode && mode[0] ? shown + 1 : 0;
    }
    if (__atomic_load_n(&g_box, __ATOMIC_SEQ_CST) == 2 && !menu_is_open()) menu_toggle();
}

void mod_boot_begin(int no_mods, int driven) {
    const int second = g_shared = rt_second_copy() || coop_couch_guest();   // the second player's game shares the first one's mods
    const char *path = second ? NULL : mod_safestart_state_path();
    const int wish = path ? mod_safestart_wish_take(path) : 0;
    g_why = mod_boot_decide(wish, no_mods, !wish && !no_mods && !driven && key_held());
    if (path && g_why == MOD_BOOT_NORMAL && !wish && !driven && mod_safestart_hung() && ask_hung()) g_why = MOD_BOOT_HUNG;
    // Mods that change places (mod_journal.h), before anything reads the mods folder: a change a start was cut off in is finished in
    // every kind of run, a new one begins only in a player's usual start. After a crash too: it was asked for since then, so it is one of
    // the changes that give the setup another chance (mod_safestart.c, changed_since).
    const char *mods = romfs_mods_dir();
    if (mods && !second) {
        mod_journal_good(mod_safestart_ran_good);
        mod_journal_whole(modlib_version_whole);
        const int usual = g_why == MOD_BOOT_NORMAL && wish != MOD_WISH_GOOD && !driven && (!TEST_HOOKS_ON() || test_key_set("XCX_SAFE_START"));
        mod_journal_start(mods, usual, modlib_placed);
        modlib_put_back();
    }
    if (!driven && !second &&
        mod_safestart_check(g_why != MOD_BOOT_NORMAL ? SAFESTART_WITHOUT
                             : wish == MOD_WISH_GOOD ? SAFESTART_GOOD : wish ? SAFESTART_WITH : SAFESTART_USUAL))
        g_why = MOD_BOOT_CRASHES;
    if (mods) mod_journal_runs(mods);
    if (g_why == MOD_BOOT_NORMAL) {
        SafeStartOffer offer;
        g_safe_offered = mod_safestart_offer(&offer);
        if (!driven) rt_start_watch();   // not in a start without mods: the next one has nothing to ask about it
        g_pad_done = driven || wish || second;   // after "Restart with mods" a hand still on L and R means nothing
        return;
    }
    static const char *const word[] = {"", "asked for in the run before", "--no-mods", "left Shift was held", "the last starts crashed",
                                       "the answer, as the start before hung"};
    mod_boot_off_now = 1;
    rt_log("mods: this start runs without mods (%s); the lists, settings and saves stay as they are", word[g_why]);
    if (driven || second) return;   // nothing to choose here: the first copy has the mods, and its own box
    if (g_why == MOD_BOOT_HUNG) {   // the player has just chosen it: no second box in one start
        mod_boot_box_answered();
        return;
    }
    __atomic_store_n(&g_box, 2, __ATOMIC_SEQ_CST);
    if (!plat_thread_spawn(open_box, NULL, "no mods box", PLAT_STACK_MIN)) rt_log("mods: the box's thread could not start");
}

int mod_boot_shared(void) { return g_shared; }

int mod_boot_wish(int wish) {
    if (g_shared) return !wish;   // the next start is the first copy's, which asked for nothing
    const char *path = mod_safestart_state_path();
    if (path && mod_safestart_wish_set(path, wish)) return 1;
    rt_log("mods: the wish for the next start (%d) could not be written", wish);
    return 0;
}

int mod_boot_restart(int without) {
    if (!mod_boot_wish(without ? MOD_WISH_WITHOUT : MOD_WISH_WITH)) return 0;
    if (rt_restart_game()) return 1;
    mod_boot_wish(0);
    return 0;
}

int mod_boot_box(int *why) {
    *why = g_why;
    return __atomic_load_n(&g_box, __ATOMIC_SEQ_CST) == 2;
}
void mod_boot_box_answered(void) { __atomic_store_n(&g_box, 1, __ATOMIC_SEQ_CST); }
int mod_boot_box_due(void) {
    SafeStartOffer offer;
    const int box = __atomic_load_n(&g_box, __ATOMIC_SEQ_CST);
    return box ? box : !g_safe_offered ? 0 : mod_safestart_offer(&offer) ? 2 : 1;
}

void mod_boot_pad(uint64_t buttons) {
    if (g_pad_done) return;
    const uint64_t now = plat_now_ms();
    if (!g_pad_first) g_pad_first = now;
    if ((buttons & PAD_L_R) != PAD_L_R) {
        g_pad_since = 0;
        if (now - g_pad_first > PAD_WAIT_MS) g_pad_done = 1;
        return;
    }
    if (!g_pad_since) g_pad_since = now;
    if (now - g_pad_since < PAD_HOLD_MS) return;
    g_pad_done = 1;
    rt_log("mods: L and R held at the start: the game starts again without mods");
    mod_boot_restart(1);
}

void mod_boot_save_refused(void) { __atomic_store_n(&g_refused, 1, __ATOMIC_SEQ_CST); }
int mod_boot_take_save_refused(void) {
    return __atomic_load_n(&g_refused, __ATOMIC_RELAXED) && __atomic_exchange_n(&g_refused, 0, __ATOMIC_SEQ_CST);
}

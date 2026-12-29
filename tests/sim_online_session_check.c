// Host check of the squad session (runtime/sim_online.c: online_session, online_ext_session, online_ext_on): whose
// squad each reports, above all with both on (Hybrid); of the load's online prompt (sim_prompt_answer): which mode
// each choice sets with and without a Hybrid row and a co-op add-on; of the squad screen's first card in Co-op
// (sim_squad_card stores the card the adapter picks); and of the answers to the game's "connected?" (rt_sim_connected)
// per object asked and caller. Run by tests/sim_online_session_test.py. No game files.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/sim_online.c"

// ---- stubs for what sim_online.c reaches
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}
// The boot and routing calls (sim_online_init, the hooked functions): the check calls none of them.
uint64_t hostfn_register(const char *name, GuestFn fn) { (void)name, (void)fn; return 0; }
// The main module: NULL, or one whose base puts the online manager's holder (main+ONLINE_GLOBAL) on fake_global.
static const RtLoaded *module;
const RtLoaded *ldr_module(int i) { (void)i; return module; }
static int route_reads;
static int owner = OWN_GAME;
int online_owner(int opt) { (void)opt; return owner; }
static unsigned first_card;
unsigned rt_native_ui_first_card(void) { return first_card; }   // native_ui_adapter.c: its own test covers the rule
void rt_native_ui_route_read(void) { route_reads++; }   // native_ui_adapter.c: the card hooks read the route again
static int mode_set, applied, coop, reads;
int online_route_apply(void) { applied = mode_set; return mode_set != ONLINE_OFF; }
static int addon_serves_all;   // the add-on serves every option simulated online answers: Co-op turns the set off
int online_mode_uses_sim(int m) { return m != ONLINE_OFF && !(m == ONLINE_COOP && addon_serves_all); }
void online_route_close(void) {}
int rt_patch_set(const char *name) { (void)name; return -1; }
static int set_on;       // the sim_online set is on this run; 0 keeps the squad's own poll work off
int rt_patch_enabled(int set) { (void)set; return set_on; }
static int answers_held;
int session_answers_on(void) { return online_ext_on() || answers_held; }
void rt_patch_switch(int set, int on) { (void)set, (void)on; }
static uint8_t page[0x1000];
void *rt_patch_page(void) { return page; }
static int world;
int rt_world_loaded(void) { return world; }
static int menu_loading;   // a load from the game's menu runs
int romfs_mods_menu_loading(void) { return menu_loading; }
int test_key_set(const char *name) { (void)name; return 0; }
const char *test_key(const char *name) { (void)name; return NULL; }
void session_answers_log(void) {}
void party_slots_reset(void) {}
static int titles;       // times the co-op add-on was told of the return to the title
void coop_addon_title(void) { titles++; }
// The squad's BLADEs (sim_roster.c, sim_build.c, sim_looks.c): the Player List records, which the check never fills.
int sim_roster_squad(const char **names, int *divs, int *ids, int cap) { (void)names, (void)divs, (void)ids, (void)cap; return 0; }
void sim_roster_look_key(int id, uint64_t *key, int *sex_hint) { (void)id, *key = 0, *sex_hint = 0; }
int sim_build_level(int id) { (void)id; return 1; }
void sim_build_init(Cpu *c) { (void)c; }
void sim_build_put(uint8_t *block, uint64_t key) { (void)block, (void)key; }
void sim_looks_init(Cpu *c) { (void)c; }
void squad_local_poll(Cpu *c) { (void)c; }
void sim_look_put(uint8_t *avatar, uint64_t key, int sex_hint) { (void)avatar, (void)key, (void)sex_hint; }
int sim_looks_ready(void) { return 1; }
int sim_build_ready(void) { return 1; }
static int env_set, saves;
static unsigned ver;
static char set_to[16];
int online_coop_available(void) { return coop; }
static int kept_out;   // a mod that is not for co-op runs
int online_kept_out(int mode) { return kept_out && (mode == ONLINE_COOP || mode == ONLINE_HYBRID); }
int online_mode_setting(void) { reads++; return mode_set; }
int online_mode(void) { return applied; }
void cfg_set(const char *name, const char *value) {
    if (!strcmp(name, "XCX_ONLINE_MODE")) snprintf(set_to, sizeof set_to, "%s", value);
}
int cfg_save(void) { return ++saves; }
int cfg_from_env(const char *name) { (void)name; return env_set; }
unsigned cfg_version(void) { return ver; }
static int refreshed;
void sim_text_refresh(void) { refreshed++; }
void sim_text_poll(void) {}
int sim_text_tried(void) { return 0; }
int sim_text_prompt_ready(void) { return 0; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
_Noreturn void rt_fatal(const char *fmt, ...) { puts(fmt); exit(1); }

// The prompt's answer: x20 the choice (1-based) as the box gives it; returns the mode set ("" none), and in game the
// answer in x0 (1 online, 2 offline), which the site moves to x20.
static const char *answer(unsigned pick, int hybrid_row, int with_coop, uint64_t *game) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[20] = pick;
    coop = with_coop;
    mode_set = hybrid_row ? ONLINE_HYBRID : ONLINE_OFF;
    prompt_page();
    memcpy(page + PROMPT_HYBRID_SHOWN, page + PROMPT_HYBRID, 4);   // as the box's build stores it
    set_to[0] = 0;
    sim_prompt_answer(&c);
    *game = c.x[0];
    if (c.x[20] != pick) set_to[0] = '?';   // a callee-saved register: the generated caller would not see it change
    return set_to;
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// ---- "connected?" (rt_sim_connected)
// The manager's chain as main+0x46014c reads it: *(main+ONLINE_GLOBAL) = global, *(global+0x78) = mgr,
// mgr+0xce0 = the squad, mgr+0xcf0 = the room.
static _Alignas(16) uint8_t fake_mgr[0x1000], fake_global[0x100], squad_obj[0x40], room_obj[0x40], room_obj2[0x40],
    other_obj[0x40];
static uint64_t fake_holder;   // main+ONLINE_GLOBAL
static RtLoaded fake_module;
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }
static void manager_up(uint8_t *room) {
    fake_holder = (uint64_t)(uintptr_t)fake_global;
    put64(fake_global + 0x78, (uint64_t)(uintptr_t)fake_mgr);
    put64(fake_mgr + 0xce0, (uint64_t)(uintptr_t)squad_obj);
    put64(fake_mgr + 0xcf0, (uint64_t)(uintptr_t)room);
}
// The callers: main+0x45ea58's call (an ordinary caller of the room) and the two in room_no_callers.
enum { ORDINARY_RET = 0x45ea6c, ROOM_STATE_CHECK_RET = 0x1197c8, MODE_COND_CHECK_RET = 0xc8e40 };
#define OBJ(o) ((uint64_t)(uintptr_t)(o))
// The hook's answer: 1 yes, 0 no, -1 the game's own (x0 must then be as the caller left it).
static int ask(uint64_t receiver, uint64_t ret) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = receiver;
    c.x[30] = (module ? module->base : 0) + ret;
    if (!rt_sim_connected(&c)) return c.x[0] == receiver ? -1 : -2;   // -2: fell through with x0 changed
    return c.x[0] == 0 || c.x[0] == 1 ? (int)c.x[0] : -3;
}
static int fails_connected(void);

int main(void) {
    CHECK(online_session() == SESSION_NONE && !online_ext_on());

    // The return to the title is told to the co-op add-on once.
    sim_online_poll();
    world = 1;
    sim_online_poll();
    sim_online_poll();
    CHECK(!titles);
    world = 0;
    sim_online_poll();
    sim_online_poll();
    CHECK(titles == 1);

    // The add-on's session alone.
    online_ext_session(1);
    CHECK(online_session() == SESSION_EXT && online_ext_on() == 1);
    online_ext_session(0);
    CHECK(online_session() == SESSION_NONE && !online_ext_on());

    // The generation moves when a session begins, not when it is told again or ends.
    unsigned gen = online_ext_generation();
    online_ext_session(1);
    CHECK(online_ext_generation() == gen + 1);
    online_ext_session(1);
    online_ext_session(5);
    CHECK(online_ext_generation() == gen + 1);
    online_ext_session(0);
    CHECK(online_ext_generation() == gen + 1);
    online_ext_session(0);
    online_ext_session(1);
    CHECK(online_ext_generation() == gen + 2);
    online_ext_session(0);

    // Hybrid: Quick Assignment's squad joined, then the add-on's session. Ours is reported first; the add-on's
    // still shows.
    join("check");
    CHECK(online_session() == SESSION_SIM && !online_ext_on());
    online_ext_session(1);
    CHECK(online_session() == SESSION_SIM && online_ext_on() == 1);
    online_ext_session(0);
    CHECK(online_session() == SESSION_SIM && !online_ext_on());

    // Leaving our squad leaves the add-on's session as it is.
    online_ext_session(7);   // any non-zero is on
    leave("check");
    CHECK(online_session() == SESSION_EXT && online_ext_on() == 1);

    // The load prompt. Three rows (no Hybrid): Simulated, Co-op, Offline.
    uint64_t x20;
    CHECK(!strcmp(answer(1, 0, 1, &x20), "simulated") && x20 == 1);
    CHECK(!strcmp(answer(2, 0, 1, &x20), "coop") && x20 == 1);
    CHECK(!strcmp(answer(3, 0, 1, &x20), "") && x20 == 2);   // the row is Off already: xcx.ini left as it is
    // Four rows while the row says Hybrid: Simulated, Co-op, Hybrid, Offline.
    CHECK(!strcmp(answer(3, 1, 1, &x20), "") && x20 == 1);   // Hybrid again: the row stays Hybrid
    CHECK(!strcmp(answer(4, 1, 1, &x20), "off") && x20 == 2);
    // Without a co-op add-on Co-op and Hybrid are grayed; were one picked anyway, it loads offline.
    CHECK(!strcmp(answer(2, 0, 0, &x20), "") && x20 == 2);
    CHECK(!strcmp(answer(3, 1, 0, &x20), "off") && x20 == 2);
    // The row on Hybrid without an add-on runs as Simulated already: picking Simulated keeps the player's row.
    CHECK(!strcmp(answer(1, 1, 0, &x20), "") && x20 == 1);
    // An answer the box can't give (0: canceled) changes nothing.
    CHECK(!strcmp(answer(0, 0, 1, &x20), "") && x20 == 0);
    // The environment sets the mode: the row is left; the game still gets an online or offline answer.
    env_set = 1;
    CHECK(!strcmp(answer(1, 0, 1, &x20), "") && x20 == 1);
    CHECK(!strcmp(answer(3, 0, 1, &x20), "") && x20 == 2);
    env_set = 0;

    // A change of the row while in a squad waits, reads the row once (not at every poll), and applies after leaving.
    online_ext_session(0);   // the checks above leave the add-on's session on
    sim_set = 0, applied = mode_set = ONLINE_OFF;
    sim_online_poll();
    join("check");
    mode_set = ONLINE_SIMULATED, ver++, reads = 0;
    for (int i = 0; i < 100; i++) sim_online_poll();
    CHECK(applied == ONLINE_OFF && sim_online_pending() && reads <= 2);
    leave("check");
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && !sim_online_pending());
    // In the world in Simulated, no squad: it waits too, for the title; from Off a change in the world is taken at once.
    world = 1;
    mode_set = ONLINE_OFF, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && sim_online_pending() == 1);
    world = 0;
    sim_online_poll();
    CHECK(applied == ONLINE_OFF && !sim_online_pending());
    world = 1;
    mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && !sim_online_pending());
    world = 0;
    mode_set = ONLINE_OFF, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_OFF && !sim_online_pending());
    // Once the game holds a stand-in session, turning the set off (Off) waits for the next start, even after leaving;
    // a change that keeps it on (Simulated to Hybrid's stand-in, here Simulated again) is still taken.
    mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED);
    SET(handed_out, 1);
    mode_set = ONLINE_OFF, ver++;
    for (int i = 0; i < 10; i++) sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && sim_online_pending() == 2);
    mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && !sim_online_pending());
    // Co-op keeps the set on while simulated online serves an option there: taken now. It waits for the next start only
    // with an add-on that serves them all.
    coop = 1, addon_serves_all = 1;
    mode_set = ONLINE_COOP, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && sim_online_pending() == 2);
    addon_serves_all = 0, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_COOP && !sim_online_pending());
    coop = 0, mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && !sim_online_pending());
    // Every switch also has the squad screen's card hooks read the route again; a change that waits doesn't.
    int r0 = route_reads;
    SET(handed_out, 0);
    mode_set = ONLINE_OFF, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_OFF && route_reads == r0 + 1);
    SET(joined, 1);
    mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_OFF && route_reads == r0 + 1);
    leave("check");
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && route_reads == r0 + 2);
    // At the load's prompt the world's files are read already, and the title has asked "logged in?": the pick is taken at
    // once from every mode to every other, and then holds until the title. Nothing asked before it sticks: from Off a
    // change in the world is taken.
    static const int all[] = {ONLINE_OFF, ONLINE_SIMULATED, ONLINE_COOP, ONLINE_HYBRID};
    Cpu lc = {0};
    int set_was = set_on;
    owner = OWN_SIM, calls[0] = 3;   // 3: past the calls that are logged, which need the main module
    coop = 1, world = 1;
    for (int from = 0; from < 4; from++)
        for (int to = 0; to < 4; to++) {
            if (from == to) continue;
            world = 1, applied = all[from], set_on = applied != ONLINE_OFF;
            sim_logged_in(&lc);
            mode_set = all[to];
            CHECK(apply_mode("check", 1) && applied == all[to] && !sim_online_pending());
            set_on = applied != ONLINE_OFF;
            sim_logged_in(&lc);
            mode_set = all[from], ver++;
            for (int i = 0; i < 3; i++) sim_logged_in(&lc), sim_online_poll();
            CHECK(applied == (all[to] == ONLINE_OFF ? all[from] : all[to]));
            CHECK(sim_online_pending() == (all[to] == ONLINE_OFF ? 0 : 1));
            // A load from the game's menu reads the world again: still held. Back at the title it applies, though the
            // title asks on every frame.
            world = 0, menu_loading = 1;
            for (int i = 0; i < 3; i++) sim_logged_in(&lc), sim_online_poll();
            CHECK(sim_online_pending() == (all[to] == ONLINE_OFF ? 0 : 1));
            menu_loading = 0;
            for (int i = 0; i < 3; i++) sim_logged_in(&lc), sim_online_poll();
            CHECK(applied == all[from] && !sim_online_pending());
        }
    // The prompt's answer to the game: Co-op picked (the row already says Co-op: kept) loads online.
    applied = mode_set = ONLINE_COOP, world = 1;
    Cpu pc = {0};
    pc.x[20] = 2;
    memset(page + PROMPT_HYBRID_SHOWN, 0, 4);
    sim_prompt_answer(&pc);
    CHECK(pc.x[0] == 1);
    world = 0, owner = OWN_GAME, set_on = set_was, applied = mode_set = ONLINE_SIMULATED;
    sim_online_poll();
    coop = 0;
    sim_set = -1;

    // A mod that is not for co-op: Co-op and Hybrid are grayed as without an add-on, and a pick is taken as it is. It starts and ends in
    // play too: the poll then brings the box's page word and message up to date, once.
    uint64_t got;
    kept_out = 1;
    CHECK(!strcmp(answer(2, 0, 1, &got), "") && got == 2);
    CHECK(!strcmp(answer(1, 1, 1, &got), "simulated") && got == 1);   // not kept as Hybrid: with the add-on there it is a change
    coop = 1, sim_set = 0;
    uint32_t grayed = 7;
    for (int is = 0; is < 3; is++) {
        kept_out = is & 1;
        sim_online_poll();
        refreshed = 0;
        kept_out = !kept_out;
        sim_online_poll();
        memcpy(&grayed, page + PROMPT_NO_COOP, 4);
        CHECK(grayed == (uint32_t)kept_out && refreshed == 1);
        sim_online_poll();
        CHECK(refreshed == 1);
    }
    coop = kept_out = 0, sim_set = -1;

    // The squad screen's constructor: the hook does the store it replaced, with the card the adapter picks.
    static uint8_t screen[0x100];
    Cpu sc = {0};
    sc.x[19] = (uint64_t)(uintptr_t)screen;
    uint32_t sel;
    for (unsigned want = 0; want < 3; want++) {
        first_card = want;
        memset(screen + 0x90, 0xff, 4);   // the constructor's object is not zeroed yet
        sim_squad_card(&sc);
        memcpy(&sel, screen + 0x90, 4);
        if (sel != want) printf("FAIL squad screen first card: %u, want %u\n", sel, want), fails++;
    }
    // The squad screen an online choice at the prompt opens is the load's (its Start button keeps Start Game); the next
    // one built, and one built after an Offline choice, is not.
    static uint8_t later[0x100];
    Cpu lc2 = {0};
    lc2.x[19] = (uint64_t)(uintptr_t)later;
    for (unsigned pick = 2; pick <= 4; pick += 2) {
        coop = 1, applied = mode_set = ONLINE_COOP, world = 1;
        Cpu ac = {0};
        ac.x[20] = pick;
        memset(page + PROMPT_HYBRID_SHOWN, 0, 4);
        sim_prompt_answer(&ac);
        sim_squad_card(&sc);
        CHECK(sim_online_load_squad() == (pick == 2 ? (uint64_t)(uintptr_t)screen : 0));
        sim_squad_card(&lc2);
        CHECK(sim_online_load_squad() == 0);
    }
    world = 0, owner = OWN_GAME, set_on = set_was, applied = mode_set = ONLINE_SIMULATED;
    sim_online_poll();
    coop = 0;

    online_ext_session(0);
    fails_connected();

    if (fails) return 1;
    printf("ok: sim_online.c squad session, load prompt and the switch in the run\n");
    return 0;
}

static int fails_connected(void) {
    const uint64_t squad = OBJ(squad_obj), room = OBJ(room_obj), other = OBJ(other_obj);
    const uint64_t rets[] = {ORDINARY_RET, ROOM_STATE_CHECK_RET, MODE_COND_CHECK_RET};
    sim_set = 0;   // this build has the set (sim_online_init is not run here); set_on says whether it is on
    fake_module.base = (uint64_t)(uintptr_t)&fake_holder - ONLINE_GLOBAL;
    module = &fake_module;
    manager_up(room_obj);
    leave("check");
    CHECK(online_session() == SESSION_NONE && !online_ext_on());

    // The set off (Online mode Off, or every option an add-on's): the game's code for every object and caller.
    set_on = 0;
    join("check");
    for (size_t i = 0; i < 3; i++) {
        CHECK(ask(squad, rets[i]) == -1);
        CHECK(ask(room, rets[i]) == -1);
        CHECK(ask(other, rets[i]) == -1);
        CHECK(ask(0, rets[i]) == -1);
    }
    leave("check");

    // Simulated, not in a squad: no, but the room hears the game's own answer.
    set_on = 1, applied = ONLINE_SIMULATED;
    CHECK(ask(squad, ORDINARY_RET) == 0);
    CHECK(ask(room, ORDINARY_RET) == -1);
    CHECK(ask(other, ORDINARY_RET) == 0);
    CHECK(ask(0, ORDINARY_RET) == 0);
    CHECK(ask(room, ROOM_STATE_CHECK_RET) == 0 && ask(room, MODE_COND_CHECK_RET) == 0);

    // Simulated, in a squad: the squad (and any other object) is connected, the room is the game's to answer, and
    // the barracks and the Mode condition hear no whatever object they ask about.
    join("check");
    CHECK(ask(squad, ORDINARY_RET) == 1);
    CHECK(ask(other, ORDINARY_RET) == 1);
    CHECK(ask(0, ORDINARY_RET) == 1);
    CHECK(ask(room, ORDINARY_RET) == -1);
    for (size_t i = 1; i < 3; i++) {
        CHECK(ask(room, rets[i]) == 0);
        CHECK(ask(squad, rets[i]) == 0);
        CHECK(ask(other, rets[i]) == 0);
        CHECK(ask(0, rets[i]) == 0);
    }
    // only the exact return addresses
    CHECK(ask(room, ROOM_STATE_CHECK_RET + 4) == -1 && ask(squad, MODE_COND_CHECK_RET - 4) == 1);

    // The room is read afresh: a new room object is the room, the old one another object.
    manager_up(room_obj2);
    CHECK(ask(OBJ(room_obj2), ORDINARY_RET) == -1);
    CHECK(ask(room, ORDINARY_RET) == 1);
    manager_up(room_obj);

    // No manager yet, at each link of the chain: no object can be told apart, so the squad's answer (in a squad: yes),
    // with the two callers' no.
    fake_holder = 0;
    CHECK(ask(room, ORDINARY_RET) == 1 && ask(room, MODE_COND_CHECK_RET) == 0);
    manager_up(room_obj);
    put64(fake_global + 0x78, 0);
    CHECK(ask(room, ORDINARY_RET) == 1 && ask(room, ROOM_STATE_CHECK_RET) == 0);
    manager_up(room_obj);

    // Hybrid: while an add-on's session is on, or its room still closing (held), the room hears what the squad
    // hears; the two callers still hear no. Both orders of joining and leaving.
    applied = ONLINE_HYBRID;
    CHECK(ask(room, ORDINARY_RET) == -1);
    online_ext_session(1);   // ours first, then the add-on's
    CHECK(ask(room, ORDINARY_RET) == 1 && ask(squad, ORDINARY_RET) == 1);
    CHECK(ask(other, ORDINARY_RET) == 1 && ask(0, ORDINARY_RET) == 1);
    CHECK(ask(room, MODE_COND_CHECK_RET) == 0 && ask(room, ROOM_STATE_CHECK_RET) == 0);
    CHECK(ask(other, MODE_COND_CHECK_RET) == 0 && ask(0, ROOM_STATE_CHECK_RET) == 0);
    leave("check");          // the add-on's alone
    CHECK(online_session() == SESSION_EXT);
    CHECK(ask(room, ORDINARY_RET) == 1 && ask(squad, ORDINARY_RET) == 1 && ask(room, MODE_COND_CHECK_RET) == 0);
    online_ext_session(0);
    answers_held = 1;        // the add-on's room is still closing
    CHECK(ask(room, ORDINARY_RET) == 0);   // held: what the squad hears (no squad: no)
    answers_held = 0;
    CHECK(ask(room, ORDINARY_RET) == -1);
    online_ext_session(1);   // the add-on's first, then ours
    join("check");
    CHECK(ask(room, ORDINARY_RET) == 1);
    online_ext_session(0);
    CHECK(ask(room, ORDINARY_RET) == -1 && ask(squad, ORDINARY_RET) == 1);
    leave("check");

    // Online mode Co-op with the set on: the room hears what the squad hears; the two callers still hear no.
    applied = ONLINE_COOP;
    join("check");
    CHECK(ask(room, ORDINARY_RET) == 1 && ask(squad, ORDINARY_RET) == 1);
    CHECK(ask(other, ORDINARY_RET) == 1 && ask(0, ORDINARY_RET) == 1);
    CHECK(ask(room, MODE_COND_CHECK_RET) == 0 && ask(room, ROOM_STATE_CHECK_RET) == 0);
    leave("check");
    CHECK(ask(room, ORDINARY_RET) == 0);

    // More callers than the log notes: every one still answered, the log says once that it stops.
    applied = ONLINE_SIMULATED;
    join("check");
    for (uint64_t r = 0x100000; r < 0x100000 + 4 * (CONNECTED_SEEN + 50); r += 4) CHECK(ask(squad, r) == 1);
    CHECK(connected_full_said == 1);
    CHECK(ask(room, MODE_COND_CHECK_RET) == 0 && ask(room, ORDINARY_RET) == -1);
    leave("check");

    // No main module: the game's code.
    applied = ONLINE_SIMULATED;
    module = NULL;
    CHECK(ask(room, ORDINARY_RET) == -1 && ask(squad, ORDINARY_RET) == -1);
    set_on = 0;
    return fails;
}

// runtime/mod_tutorials.c on its own, for tests/mod_tutorials_test.py: which mods' tutorials are read, when one opens, and that
// the field is held exactly while it is up. The game, the tutorials and the mods are played here. mods/ is argv[1].
#include <stdarg.h>
#define MOD_TUTORIALS_TESTING
#include "../runtime/cpu.h"
static void hold_player(Cpu *c, int hold);
static void hold_groups(Cpu *c, int hold);
static int player_held(void);
#include "../runtime/mod_tutorials.c"

static int fails, warp_ok = 1, fights, free_hud = 1, showing, held, opened, only_listed, not_ready, game_holds, groups_now, session;
static int player_held(void) { return game_holds; }
static void hold_player(Cpu *c, int hold) { (void)c, held += hold ? 1 : -1; }
static void hold_groups(Cpu *c, int hold) { (void)c, groups_now += hold ? 1 : -1; }
int session_answers_on(void) { return session; }
static uint32_t gen = 1, switches = 1, loads;
static uint64_t now_ms = 1000;
static const char *on[8] = {"ours", "rules", "none", "starts"}, *root;
static char seen[TUTORIALS_MAX][72], log_[4096];
static int nseen;
#define WANT(x, ...) do { if (!(x)) fails++, printf("line %d: %s: ", __LINE__, #x), printf("" __VA_ARGS__), puts(""); } while (0)

void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(log_ + strlen(log_), sizeof log_ - strlen(log_), fmt, a);
    va_end(a);
}
uint64_t kern_now_ns(void) { return now_ms * 1000000; }
const char *romfs_mods_dir(void) { return root; }
uint32_t romfs_mods_generation(void) { return gen; }
uint32_t mod_state_switches(void) { return switches; }
uint32_t mod_state_save_loads(void) { return loads; }
int romfs_mods_enabled(char (*out)[65], int cap) {
    int n = 0;
    for (; n < cap && n < 8 && on[n]; n++) snprintf(out[n], 65, "%s", on[n]);
    return n;
}
static int is_on(const char *id) {
    for (int i = 0; i < 8 && on[i]; i++) if (!strcmp(on[i], id)) return 1;
    return 0;
}
int mod_state_owner_on(const char *o) { return is_on(o); }
int builtin_mods_ours(const char *id) { return !strncmp(id, "ours", 4); }   // "ours" has code in the game, "ours-rules" only rules
int mod_ids_id_of(const char *folder, char out[64]) { return snprintf(out, 64, "%s", folder), 1; }
static int reads, ours_read;
int tutorials_from_folder(const char *f, const char *o, int *at_start) {
    WANT(strcmp(f, "ours") && strcmp(f, "none") && !strcmp(f, o), "%s", f);
    ours_read += !strcmp(f, "ours-rules");
    reads++, *at_start = !strcmp(f, "starts");
    return strcmp(f, "broken") != 0;
}
int tutorial_there(const char *id) { return strcmp(id, "mod.none") && strcmp(id, "mod.broken") && is_on(id + 4); }
int tutorial_seen(const char *id) {
    for (int i = 0; i < nseen; i++) if (!strcmp(seen[i], id)) return 1;
    return 0;
}
int tutorial_first(Cpu *c, const char *id) {
    c->x[3] = 99, c->x[30] = 99;   // the game's code leaves its own in them
    WANT(!tutorial_seen(id), "%s", id);
    if (not_ready) return 0;   // the save's marks aren't in
    snprintf(seen[nseen++], sizeof seen[0], "%s", id);
    if (only_listed) return 0;
    return showing = 1, opened++, 1;
}
int tutorial_showing(Cpu *c) { return c->x[4] = 98, showing; }
static uint64_t leader = 5;
uint64_t battle_actor_leader(void) { return leader; }
int battle_actor_fights(uint64_t a) { return (void)a, fights; }
// Three enemies near the reader (actor 5): each may be in a fight or not, and has a target. An actor's handle is its number too. The
// reader has a Skell: seated they are the Skell and 6 is the pilot inside, on foot 6 is the parked Skell. 7 is the partner.
static struct { int fights; uint64_t target; } enemy[3];
static int seated;
int battle_actor_pilots(BattlePilot out[BATTLE_PARTY]) {
    out[0] = (BattlePilot){8, 9, 1};   // a companion in theirs
    out[1] = (BattlePilot){5, 6, seated};
    return 2;
}
int battle_actor_read(uint32_t h, uint32_t side, BattleActor *out) { return *out = (BattleActor){.act = h, .handle = h, .side = side}, 1; }
int battle_actors(BattleActor *out, int max, int fighting) {
    int n = 0;
    for (int i = 0; i < 3 && n < max; i++)
        if (enemy[i].fights || !fighting) out[n++] = (BattleActor){.act = 100 + (uint64_t)i, .side = ACTOR_ENEMY, .target = (uint32_t)enemy[i].target, .fighting = enemy[i].fights};
    if (n < max && (fights || !fighting)) out[n++] = (BattleActor){.act = 5, .side = ACTOR_PARTY, .fighting = fights};
    return n;
}
int battle_actor_target(uint64_t a, uint64_t *out) { return *out = a >= 100 ? enemy[a - 100].target : 0, 1; }
int field_hud_away(void) { return !free_hud; }
int field_busy(void) { return 0; }
int menu_is_open(void) { return 0; }
int field_notice_up(void) { return 0; }
int game_watch_jumping(void) { return 0; }
int rt_spoils_list_live(void) { return 0; }
int rt_world_loaded(void) { return warp_ok; }
void rt_mods_shutdown(void) {}   // plat_exit

static void play(int ms) {
    Cpu c = {0};
    for (int i = 0; i < 31; i++) c.x[i] = (uint64_t)i;
    for (int t = 0; t < ms; t += 16, now_ms += 16) mod_tutorials_frame(&c);
    for (int i = 0; i < 31; i++) WANT(c.x[i] == (uint64_t)i, "x%d not put back", i);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    root = argv[1];
    play(3000);
    WANT(!opened && reads == 2, "before a save: %d opened, %d read", opened, reads);
    WANT(!mod_tutorials_ask("rules"), "asked before a save");
    loads = 1, play(1000);
    WANT(!opened, "too soon");
    play(1000);
    WANT(opened == 1 && held == 1 && !strcmp(seen[0], "mod.starts"), "opens at the start: %d", opened);
    WANT(mod_tutorials_ask("rules") && mod_tutorials_ask("rules"), "asked while one is up");
    play(5000);
    WANT(opened == 1 && held == 1, "over the other");
    showing = 0, play(200);
    WANT(held == 1, "let go before the button is up");
    play(200);
    WANT(!held && opened == 1, "not let go");
    fights = 1, play(5000);
    WANT(opened == 1, "in a fight");
    fights = 0, play(1000), free_hud = 0, play(100), free_hud = 1, play(1000);
    WANT(opened == 1, "the calm starts anew");
    play(1000);
    WANT(opened == 2 && held == 1 && !strcmp(seen[1], "mod.rules"), "the second");
    showing = 0, play(1000);
    for (int i = 0; i < 3; i++) mod_tutorials_ask("rules"), play(3000);
    WANT(opened == 2 && !held, "once in a save");
    mod_tutorials_ask("none"), play(100), mod_tutorials_ask("none"), play(100);
    WANT(strstr(log_, "none asks for its tutorial") && !strstr(strstr(log_, "none asks") + 5, "none asks"), "said once: %s", log_);

    // another save, which has seen nothing; the world goes away while one is up
    loads = 2, nseen = 0, mod_tutorials_ask("rules"), warp_ok = 0, play(3000);
    WANT(opened == 2, "while loading");
    warp_ok = 1, play(2000);
    WANT(opened == 3 && held == 1, "after the load");
    warp_ok = 0, play(32);
    WANT(!held, "held at the title");
    showing = 0, warp_ok = 1;
    // asked, then another save before the field was free: it is that save's no more
    loads = 3, nseen = 0, on[3] = NULL, gen++, play(32), mod_tutorials_ask("rules"), loads = 4, play(4000);
    WANT(opened == 3 && !nseen, "asked in the save before: %d", opened);
    // off while it waits, on again; a mod that is on for the first time in play
    mod_tutorials_ask("rules"), on[1] = "none", gen++, play(4000);
    WANT(opened == 3, "its mod is off");
    on[1] = "rules", on[3] = "starts", gen++, play(4000);
    WANT(opened == 4 && held == 1, "on again: %d", opened);
    showing = 0, play(4000);
    WANT(opened == 5 && held == 1, "turned on in play: %d", opened);
    showing = 0, play(1000);
    // the game itself holds the player; then the save's marks aren't in when the field is free: it waits, and opens once
    loads = 9, nseen = 0, on[3] = NULL, gen++, play(32), game_holds = 1, mod_tutorials_ask("rules"), play(5000);
    WANT(opened == 5 && !held, "over a hold of the game's: %d", opened);
    game_holds = 0, not_ready = 1, play(5000);
    WANT(opened == 5 && !held && mod_tutorials_waiting(), "not ready");
    not_ready = 0, play(3000);
    WANT(opened == 6 && held == 1, "after it wasn't ready: %d", opened);
    showing = 0, play(1000);
    // three that wait at once, one after the other in the order they asked; then no mod on at all
    on[0] = "a1", on[1] = "a2", on[2] = "a3", on[3] = NULL, gen++, loads = 10, nseen = 0, opened = 0, play(32);
    mod_tutorials_ask("a2"), mod_tutorials_ask("a3"), mod_tutorials_ask("a1");
    for (int i = 0; i < 3; i++) {
        play(4000);
        WANT(opened == i + 1 && held == 1, "%d of three: %d", i + 1, opened);
        showing = 0, play(1000);
    }
    WANT(nseen == 3 && !strcmp(seen[0], "mod.a2") && !strcmp(seen[1], "mod.a3") && !strcmp(seen[2], "mod.a1"), "their order: %s %s %s", seen[0], seen[1], seen[2]);
    on[0] = NULL, gen++, loads = 11, nseen = 0, play(6000);
    WANT(opened == 3 && !held && !nseen, "no mod on");
    on[0] = "ours", on[1] = "rules", on[2] = "none", on[3] = "starts", gen++, opened = 5;
    // alone the groups stand still with the player; in a session the player does alone, also when it begins or ends with the window up
    for (int k = 0; k < 4; k++) {   // bit 0: a session when it opens, bit 1: when it closes
        loads = 20 + (uint32_t)k, nseen = 0, opened = 0, session = k & 1, play(32), mod_tutorials_ask("rules"), play(4000);
        WANT(opened == 1 && held == 1 && groups_now == !session, "session %d: player %d, groups %d", session, held, groups_now);
        session = k >> 1, play(500);
        WANT(held == 1 && groups_now == !k, "session %d to %d: player %d, groups %d", k & 1, k >> 1, held, groups_now);
        showing = 0, play(1000);
        WANT(!held && !groups_now, "closed, session %d to %d: player %d, groups %d", k & 1, k >> 1, held, groups_now);
    }
    // a fight takes in the reader: let go, and not held again when it is over
    loads = 30, nseen = 0, opened = 0, session = 1, play(32), mod_tutorials_ask("rules"), play(4000);
    WANT(opened == 1 && held == 1 && !groups_now, "before the fight: player %d, groups %d", held, groups_now);
    fights = 1, play(100);
    WANT(!held && showing, "in a fight: player %d", held);
    fights = 0, play(500), showing = 0, play(1000);
    WANT(!held && !groups_now, "after the fight: player %d, groups %d", held, groups_now);
    // an enemy fights the reader, whose own weapon is not drawn (their own flag stays 0): let go all the same. Not for one that only
    // has them in sight, nor for one that fights somebody else
    loads = 31, nseen = 0, opened = 0, play(32), mod_tutorials_ask("rules"), play(4000);
    WANT(opened == 1 && held == 1, "before the attack: player %d", held);
    enemy[2].target = 5, enemy[0].fights = enemy[1].fights = 1, enemy[0].target = 7, enemy[1].target = 9, play(1000);
    WANT(held == 1, "seen by one, others fight the partner and a companion: player %d", held);
    enemy[2].fights = 1, play(500);
    WANT(!held && showing, "attacked by the third: player %d", held);
    enemy[0].fights = enemy[1].fights = enemy[2].fights = 0, play(1000);
    WANT(!held, "the attack is over: player %d", held);
    showing = 0, play(1000);
    WANT(!held && !groups_now, "closed after an attack: player %d, groups %d", held, groups_now);
    // and none opens on a player who is attacked
    enemy[2].fights = 1, loads = 32, nseen = 0, opened = 0, play(32), mod_tutorials_ask("rules"), play(4000);
    WANT(!opened && !held, "opened on an attacked player");
    enemy[2].fights = 0, play(4000);
    WANT(opened == 1 && held == 1, "after it: %d", opened);
    // the actor they are not in: the parked Skell is not them, the pilot inside is
    enemy[2].fights = 1, enemy[2].target = 6, play(1000);
    WANT(held == 1, "the parked Skell is attacked: player %d", held);
    // for a moment no leader can be read: an enemy without a target attacks nobody
    leader = 0, enemy[2].target = 0, play(1000);
    WANT(held == 1, "no leader, an enemy without a target: player %d", held);
    leader = 5, enemy[2].target = 6, play(1000);
    WANT(held == 1, "the leader is back: player %d", held);
    seated = 1, play(500);
    WANT(!held && showing, "the pilot in the Skell is attacked: player %d", held);
    seated = 0, enemy[2].fights = 0, showing = 0, play(1000);
    // alone the enemies stand still too: one whose fight began just as the window opened lets nobody go
    session = 0, loads = 33, nseen = 0, opened = 0, play(32), mod_tutorials_ask("rules"), play(4000);
    enemy[2].fights = 1, enemy[2].target = 5, play(1000);
    WANT(opened == 1 && held == 1 && groups_now == 1, "alone: player %d, groups %d", held, groups_now);
    showing = 0, enemy[2].fights = 0, enemy[0].target = enemy[1].target = enemy[2].target = 0, play(1000);
    WANT(!held && !groups_now, "alone, closed: player %d, groups %d", held, groups_now);
    session = 0, opened = 5;
    // a mod of ours without code in the game: its tutorial is read and opened as a player's mod's is; that of one with code is not
    on[0] = "ours", on[1] = "ours-rules", on[2] = NULL, gen++, loads = 40, nseen = 0, opened = 0, play(32), mod_tutorials_ask("ours-rules"), play(4000);
    WANT(ours_read == 1 && opened == 1 && nseen == 1 && !strcmp(seen[0], "mod.ours-rules"), "read %d, opened %d", ours_read, opened);
    showing = 0, play(1000);
    on[1] = "rules", on[2] = "none", on[3] = "starts", gen++, opened = 5;
    // the player wants no tip windows
    loads = 12, nseen = 0, only_listed = 1, play(6000);
    WANT(opened == 5 && !held && nseen == 1, "only listed");
    char id[16];
    for (int i = 0; i < TUTORIALS_MAX - 1; i++) {
        snprintf(id, sizeof id, "many%d", i);
        WANT(mod_tutorials_ask(id), "%d", i);
    }
    WANT(!mod_tutorials_ask("one-more"), "no end");
    play(3000);
    if (fails) return printf("%d failed\n", fails), 1;
    puts("ok");
    return 0;
}

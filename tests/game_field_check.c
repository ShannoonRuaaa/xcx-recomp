// runtime/game_field.c on its own, for tests/game_field_test.py: what hides the field's HUD, how long the game's own notice
// counts as up, what enemy.defeated carries, and that Feats hears of a defeat. No game files.
#include <stdio.h>
#include <string.h>
#include "../runtime/game_field.c"

static int fails;
static uint64_t now_ms = 5000;
uint64_t kern_now_ns(void) { return now_ms * 1000000; }
void rt_log(const char *fmt, ...) { (void)fmt; }
static int world, boxes, looked;   // a mod draws, and whether the game's screen state was looked at
int rt_world_loaded(void) { return world; }
int movie_playing(void) { return 0; }
static int there;   // the game is loaded
static uint32_t event;
static uint8_t *state_at, screen[SCREEN_MODE + 4];
const RtLoaded *ldr_module(int i) {
    static uint8_t game[SCREEN_OBJ + 8];   // only what rt_field_update reads of it: the screen's mode and the event state
    static RtLoaded m;
    (void)i, looked++;
    if (!there) return NULL;
    memcpy(game + EVENT_STATE, &event, 4), m.base = (uint64_t)(uintptr_t)game;
    const uint64_t so = (uint64_t)(uintptr_t)screen;
    memcpy(game + SCREEN_OBJ, &so, 8);
    state_at = game + EVENT_STATE;
    return &m;
}
static uint32_t fired_kind, fired[4], family_noted;
static int fired_n, counted_noted, session;
int session_answers_on(void) { return session; }
void mod_event_fire(uint32_t kind, const uint32_t *a, int n) {
    fired_kind = kind, fired_n = n;
    for (int i = 0; i < 4 && i < n; i++) fired[i] = a[i];
}
int feats_on(void) { return 0; }
static uint32_t feats_told;
void feats_defeat(Cpu *c, uint32_t enemy) { (void)c, feats_told = enemy; }
int mod_toast_pending(void) { return 0; }
int mod_draw_boxes(void) { return boxes; }
int mod_tutorials_waiting(void) { return 0; }
uint32_t game_watch_family_take(int *counted) { const uint32_t f = family_noted; *counted = counted_noted; family_noted = 0; return f; }
#define WANT(cond, ...) do { if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

// A frame of the game's at a time: its notice window's state and how many wait, then our present.
static void frame(uint64_t ms, uint16_t state, uint64_t waiting) {
    static uint8_t w[0x400];
    Cpu c = {0};
    now_ms = ms;
    memcpy(w + 0x6a, &state, 2), memcpy(w + 0x58, &waiting, 8);
    c.x[0] = (uint64_t)(uintptr_t)w;
    rt_field_notice(&c);
    rt_field_update();
}

static void held(int frames) {   // 16 ms each
    for (int i = 0; i < frames; i++) now_ms += 16, rt_field_update();
}

int main(void) {
    WANT(field_hud_why(4, 0, 0) && field_hud_why(0, 2, 0) && field_hud_why(0, 4, 0) && field_hud_why(0, 0, 1),
         "shown over the game's screens");
    WANT(!field_hud_why(0, 0, 0) && !field_hud_why(7, 0, 0) && !field_hud_why(32, 0, 0) && !field_hud_why(0, 1, 0), "hidden on the field");

    frame(5000, 0, 0);
    WANT(!field_notice_up(), "a notice nobody showed");
    for (uint64_t t = 6000; t < 7000; t += 16) frame(t, 5, 0);
    WANT(field_notice_up(), "the game's notice");
    frame(7000, 0, 1);
    WANT(field_notice_up(), "between two of its notices");
    now_ms = 9000, rt_field_update(), rt_field_update();   // a hitch: two seconds with no frame of the game's
    WANT(field_notice_up(), "over after a hitch");
    frame(9016, 5, 0);
    for (int i = 1; i <= 18; i++) frame(9016 + 16 * i, 0, 0);   // 288 ms
    WANT(field_notice_up(), "let go early");
    frame(9320, 0, 0);
    WANT(!field_notice_up(), "never let go");

    WANT(!field_spoils_up(), "a spoils window nobody saw");
    for (uint64_t t = 20000; t < 21000; t += 16) now_ms = t, field_spoils_seen(), rt_field_update();
    WANT(field_spoils_up() && !field_notice_up(), "the spoils window");
    for (int i = 0; i < 25; i++) now_ms += 16, rt_field_update();
    WANT(!field_spoils_up(), "it never goes");
    world = 1, rt_field_update();
    WANT(!looked, "looked at the game's screens for nobody");
    boxes = 1, rt_field_update();
    WANT(looked == 1, "a mod draws, and the game's screens are not looked at");
    there = 1, event = EVENT_TALK, rt_field_update();
    WANT(field_busy() && !field_hud_away(), "a talk: its boxes go, its notices stay");
    memset(state_at, 0, 4), rt_field_update();
    WANT(!field_busy() && !field_hud_away(), "after the talk");
    *state_at = EVENT_CUTSCENE, rt_field_update();
    WANT(!field_busy() && field_hud_away(), "a scene");
    *state_at = 0, screen[SCREEN_MODE] = 7, held(25);
    WANT(!field_busy() && !field_hud_away(), "a defeat's moment");
    screen[SCREEN_MODE] = 0, rt_field_update(), screen[SCREEN_MODE] = 7, held(25);
    WANT(!field_busy(), "the next defeat's is counted anew");
    now_ms += 1000, rt_field_update(), screen[SCREEN_MODE] = 0, rt_field_update();
    screen[SCREEN_MODE] = 7, rt_field_update(), now_ms += 1000, rt_field_update();
    WANT(!field_busy(), "a hitch in a defeat's moment");
    held(20);
    WANT(field_busy() && !field_hud_away(), "a shop: its boxes go, its notices stay");
    screen[SCREEN_MODE] = 0, rt_field_update();
    WANT(!field_busy(), "after the shop");
    screen[SCREEN_MODE] = SCREEN_MENU, rt_field_update();
    WANT(!field_busy() && field_hud_away(), "the main menu");
    screen[SCREEN_MODE] = 7, held(50);
    WANT(field_busy() && !field_hud_away(), "a shop, from the menu");
    world = boxes = 0, rt_field_update();
    WANT(!field_busy() && !field_hud_away(), "nobody asks");

    Cpu c = {0};
    c.x[1] = 0xabcd00001234ull;   // w1
    family_noted = 610;   // the game counted it under a family
    rt_field_defeat(&c);
    WANT(fired_kind == MOD_EV_ENEMY_DEFEATED && fired_n == 4 && fired[0] == 0x1234 && fired[1] == 610 && fired[2] == 610,
         "a defeat with a family: %u %u %u", fired[0], fired[1], fired[2]);
    WANT(feats_told == 0x1234, "a defeat not passed on to Feats");
    family_noted = 0;   // under none: the row is its kind
    rt_field_defeat(&c);
    WANT(fired[0] == 0x1234 && fired[1] == 0 && fired[2] == 0x11234, "a defeat without one: %u %u %u", fired[0], fired[1], fired[2]);
    family_noted = 77;   // not a family's statistic
    rt_field_defeat(&c);
    WANT(fired[1] == 0 && fired[2] == 0x11234, "a statistic that is no family");
    // whose it was: alone every defeat is the player's, in a session those the game counted
    for (int i = 0; i < 4; i++) {
        session = i & 1, counted_noted = i >> 1, feats_told = 0;
        rt_field_defeat(&c);
        WANT(fired[3] == (i != 1), "session %d, counted %d: own %u", session, counted_noted, fired[3]);
        WANT((feats_told != 0) == (i != 1), "session %d, counted %d: Feats told of %u", session, counted_noted, feats_told);
    }
    fired_n = 0, rt_field_chest(1988, 0), rt_field_chest(1988, 4);
    WANT(!fired_n, "a chest without a rank was told");
    rt_field_chest(1988, 1);
    WANT(fired_kind == MOD_EV_CHEST_DROPPED && fired_n == 2 && fired[0] == 1988 && fired[1] == 1, "a chest not passed on");
    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}

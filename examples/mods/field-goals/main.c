// Field Goals: a page in the game's menu with what the player has done on the field and the next goal of each kind. An example of a page
// (docs/mod-screens.md): a list with a cursor and bars, a popup, texts in two languages, and numbers that stay with the save.
// The script counts, the page reads: two parts of one file, with a memory each, that meet in the store.
//
//   clang --target=wasm32 -O2 -nostdlib -ffreestanding -I tools/wasm_mod -Wl,--no-entry,-z,stack-size=8192,--max-memory=131072 main.c -o main.wasm
#include "mod_api.h"

enum { GOALS = 4, STEPS = 5, WHITE = 0xf0f4faff, SOFT = 0xa8b4c4ff, CYAN = 0x90e0f0ff, GOLD = 0xf0c85aff };
typedef struct { const char *key, *name, *about; uint32_t step[STEPS]; } Goal;   // the key of its count in the store, its texts, what to reach
static const Goal goals[GOALS] = {
    {"defeats", "{defeats}", "{defeats.about}", {10, 50, 200, 500, 1000}},
    {"zones", "{zones}", "{zones.about}", {5, 15, 30, 60, 100}},
    {"travels", "{travels}", "{travels.about}", {5, 20, 50, 100, 200}},
    {"city", "{city}", "{city.about}", {3, 10, 25, 50, 100}},
};

// ---- The script
static void count(uint32_t goal) { store_set(goals[goal].key, store_get(goals[goal].key, 0) + 1); }   // nothing is kept without a save in play

void MOD_EXPORT(on_enemy_defeated)(void) { count(0); }
void MOD_EXPORT(on_zone_entered)(void) { if (event_get(EVENT_FROM)) count(1); }   // from 0: the zone a save was loaded in
void MOD_EXPORT(on_fast_traveled)(void) { count(2); }
void MOD_EXPORT(on_city_entered)(void) { count(3); }

// ---- The page: a fresh module each time it opens, so what it is to remember goes into the store too
static uint32_t at, popup;

void MOD_EXPORT(screen_open)(void) { at = store_get("page.at", 0) % GOALS; }

void MOD_EXPORT(screen_input)(uint32_t down, uint32_t held) {
    (void)held;
    if (popup) {
        if (down & (PAD_A | PAD_B)) popup = 0;
        return;
    }
    if (down & PAD_A) popup = 1;
    if (down & PAD_DOWN) at = (at + 1) % GOALS;
    if (down & PAD_UP) at = (at + GOALS - 1) % GOALS;
    if (down & PAD_B) store_set("page.at", at), screen_close();
}

// One text at a time, put together from words and numbers: "{of|12|50}" is the folder's text "of" with two parts.
static char buffer[96];
static uint32_t len;
static void word(const char *s) { while (*s && len < sizeof buffer - 1) buffer[len++] = *s++; }
static void number(uint32_t v) {
    char digits[10];
    int k = 0;
    do digits[k++] = (char)('0' + v % 10); while (v /= 10);
    while (k && len < sizeof buffer - 1) buffer[len++] = digits[--k];
}
static const char *made(void) { return buffer[len] = 0, len = 0, buffer; }

static uint32_t reached(const Goal *g, uint32_t n) {
    uint32_t i = 0;
    while (i < STEPS && n >= g->step[i]) i++;
    return i;
}

static void draw_goal(uint32_t i, float y) {
    const Goal *g = &goals[i];
    const uint32_t n = store_get(g->key, 0), done = reached(g, n), next = g->step[done < STEPS ? done : STEPS - 1];
    if (i == at) piece(PIECE_CURSOR, "", 212, y, 856, 92);
    text_fit(g->name, 236, y + 14, 22, 480, WHITE, 0);
    if (done == STEPS) word("{all-done}"); else word("{of|"), number(n), word("|"), number(next), word("}");
    text(made(), 1044, y + 16, 18, 0, done == STEPS ? GOLD : SOFT, RIGHT);
    bar(236, y + 56, 640, 12, done == STEPS ? 1 : (float)n / (float)next, done == STEPS ? GOLD : CYAN);
    for (uint32_t k = 0; k < STEPS; k++) piece(k < done ? PIECE_CHECKED : PIECE_BOX, "", 904 + 28 * (float)k, y + 50, 22, 22);
}

static void draw_popup(const Goal *g) {
    const uint32_t n = store_get(g->key, 0);
    rect(0, 0, 1280, 720, 0x00000090, 0, 0);
    piece(PIECE_POPUP, g->name, 390, 170, 500, 380);
    const float y = 216 + para(g->about, 420, 216, 17, 440, 24, WHITE) + 20;
    for (uint32_t k = 0; k < STEPS; k++) {
        const float row = y + 36 * (float)k;
        const int done = n >= g->step[k];
        word("{step|"), number(k + 1), word("}");
        text(made(), 440, row, 17, 0, done ? WHITE : SOFT, 0);
        number(g->step[k]);
        text(made(), 800, row, 17, 0, done ? GOLD : SOFT, RIGHT);
        if (done) piece(PIECE_TICK, "", 820, row, 20, 20);
    }
}

void MOD_EXPORT(screen_draw)(uint32_t ms) {
    (void)ms;
    crumb("{crumb}");
    piece(PIECE_WINDOW, "{title}", 200, 100, 880, 470);
    for (uint32_t i = 0; i < GOALS; i++) draw_goal(i, 150 + 100 * (float)i);
    if (popup) draw_popup(&goals[at]);
    hint(BUTTON_B, "{back}");
    if (!popup) hint(BUTTON_A, "{steps}");
}

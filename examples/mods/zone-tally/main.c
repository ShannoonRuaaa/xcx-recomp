// How many enemies the party has beaten in the zone it is in, and in all, in a box on the field. The counts stay with the save, one for each zone.
// clang --target=wasm32 -O2 -nostdlib -ffreestanding -I tools/wasm_mod -Wl,--no-entry,-z,stack-size=8192,--max-memory=131072 main.c -o main.wasm
#include "mod_api.h"

typedef struct { uint32_t here, all; } Tally;   // what the script gives draw: the two have a memory each

static uint32_t digits(uint32_t n, char *to) {   // how many
    char s[10];
    uint32_t len = 0;
    do s[len++] = (char)('0' + n % 10); while (n /= 10);
    for (uint32_t i = 0; i < len; i++) to[i] = s[len - 1 - i];
    return len;
}

// ---- The script
static uint32_t zone;
static Tally tally;

static uint32_t zone_key(char key[16]) {   // "zone/1501"
    const char start[] = "zone/";
    for (uint32_t i = 0; i < 5; i++) key[i] = start[i];
    return 5 + digits(zone, key + 5);
}

// Comes at each load and when the mod is turned on in play. What this memory holds is of the save before; which zone it is comes with the next event.
void MOD_EXPORT(on_save_loaded)(void) {
    zone = tally.here = 0;
    tally.all = store_get("all", 0);
    share("tally", &tally, sizeof tally);
}

void MOD_EXPORT(on_zone_entered)(void) {
    char key[16];
    zone = event_get(EVENT_ZONE);
    tally.here = store_get_n(key, zone_key(key), 0);
    share("tally", &tally, sizeof tally);
}

void MOD_EXPORT(on_enemy_defeated)(void) {
    // Counted on from what the store holds, not from this memory: a mod that is stopped and started again begins with an empty one.
    char key[16];
    tally.all = store_get("all", 0) + 1;
    store_set("all", tally.all);
    if (zone) {   // turned on in play it doesn't know the zone before the party enters another
        const uint32_t n = zone_key(key);
        tally.here = store_get_n(key, n, 0) + 1;
        store_set_n(key, n, tally.here);
    }
    share("tally", &tally, sizeof tally);
}

// ---- The box
static void row(const char *what, uint32_t n, float y) {
    char s[10];
    text(what, 14, y, 12, 0, 0x7edbe5ff, MIDDLE);
    text_n(s, digits(n, s), 128, y, 16, 0, 0xe8f6ffff, RIGHT | MIDDLE);
}

uint32_t MOD_EXPORT(draw)(uint32_t ms) {
    Tally t;
    (void)ms;
    if (shared("tally", &t, sizeof t) != sizeof t || !t.all) return 0;   // asked again when the script shares other numbers
    box(UNDER_MINIMAP, 136, 44);
    panel(PANEL_DARK, 0, 0, 136, 44, 8);
    row("Beaten here", t.here, 13);
    row("In all", t.all, 31);
    return 1;
}

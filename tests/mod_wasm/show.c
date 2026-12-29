// Shows the number of enemies its script has heard of, which its draw counts in panels (tests/mod_wasm_test.py). STOPS: the script is stopped at the hundredth.
#include "mod_api.h"
static uint32_t heard;
void MOD_EXPORT(on_enemy_defeated)(void) {
    heard++;
    show(&heard, sizeof heard);
#ifdef STOPS
    if (heard == 100) for (volatile int i = 0;; i++) {}
#endif
}
uint32_t MOD_EXPORT(draw)(uint32_t ms) {
    uint32_t n = 0;
    (void)ms;
    if (state(&n, sizeof n) != sizeof n || !n || heard) return 0;   // the script's own memory is not this one
    box(UNDER_MINIMAP, 100, 20);
    panel(PANEL_DARK, 0, 0, (float)n, 20, 0);
    return 1;
}

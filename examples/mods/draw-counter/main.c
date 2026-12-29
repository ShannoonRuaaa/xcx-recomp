// A box with the number of enemies the party has beaten in this save. The counting is in mod.json.
#include "mod_api.h"
uint32_t MOD_EXPORT(draw)(uint32_t ms) {
    (void)ms;
    uint32_t n = value("defeated");
    if (!n) return 0;
    box(UNDER_MINIMAP, 112, 30);
    panel(PANEL_DARK, 0, 0, 112, 30, 8);
    text("{label}", 14, 8, 12, 0, 0x7edbe5ff, 0);
    char s[11];
    int at = 10;
    s[at] = 0;
    do s[--at] = (char)('0' + n % 10); while (n /= 10);
    text(s + at, 104, 15, 20, 0, 0xe8f6ffff, RIGHT | MIDDLE);
    return 1;
}

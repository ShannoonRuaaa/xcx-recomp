// A box with how many enemies of one family the party has beaten in a row, lit up while the player targets another of that family. The
// counting is in mod.json; a co-op partner's defeats (own 0) leave it as it is.
#include "mod_api.h"
uint32_t MOD_EXPORT(draw)(uint32_t ms) {
    (void)ms;
    const uint32_t n = value("row"), family = value("family");
    if (n < 2) return 0;
    box(UNDER_MINIMAP, 112, 36);
    panel(PANEL_DARK, 0, 0, 112, 36, 9);
    if (family && target() == family) quad(0, 36, 9, 0, 112, 0, 112, 36, 0x46a8e94c, 0x46a8e9ff, 2, 0);
    text("{label}", 16, 4, 12, 0, 0x7edbe5ff, 0);
    char s[11];
    int at = 10;
    s[at] = 0;
    for (uint32_t left = n; at == 10 || left; left /= 10) s[--at] = (char)('0' + left % 10);
    text(s + at, 104, 20, 26, 0, 0xe8f6ffff, RIGHT | MIDDLE | NUMERALS);
    return 1;
}

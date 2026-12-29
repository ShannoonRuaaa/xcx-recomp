// The old xcx.ini settings of our features that are mods now, and what each is called in its mod (mod_carry.h).
#include "mod_carry.h"
#include <string.h>

const ModCarry mod_carry_rows[] = {
    {"target-lines", "XCX_TARGET_LINES", "on_you|enemies|all", "arcs"},
    {"battle-spoils", "XCX_BATTLE_SPOILS", "streamlined", NULL},
    {NULL, NULL, NULL, NULL},
};

int mod_carry_one_of(const char *words, const char *v) {
    const size_t n = strlen(v);
    for (const char *p = words; p && *p;) {
        const size_t k = strcspn(p, "|");
        if (n && k == n && !memcmp(p, v, n)) return 1;
        p += k + (p[k] == '|');
    }
    return 0;
}

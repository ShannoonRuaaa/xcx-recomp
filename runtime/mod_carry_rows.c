// The old xcx.ini settings of our features that are mods now, and what each is called in its mod (mod_carry.h).
#include "mod_carry.h"
#include <stdio.h>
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
int mod_carry_setting(const char *mod, const char *key, const char *value, char *field, size_t field_cap, char *out, size_t cap) {
    for (const ModCarry *r = mod_carry_rows; r->mod; r++) {
        if (strcmp(r->mod, mod)) continue;
        if (strcmp(r->key, key)) continue;
        if (!r->field || !*value || (r->on_words && !mod_carry_one_of(r->on_words, value))) return 0;
        snprintf(field, field_cap, "%s", r->field);
        snprintf(out, cap, "%s", value);
        return 1;
    }
    return -1;
}

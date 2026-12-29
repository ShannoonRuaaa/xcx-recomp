// What a mod's module on the overlay's thread may read by name (wasm_mod.h's WasmModFeed): copies of its rules' values and its settings,
// made here so that all of them are of one moment. For mod_draw.c (a box) and mod_screen.c (a page).
#pragma once
#include "mod_data_pages.h"
#include "mod_rules.h"
#include "wasm_mod.h"
#include <stdio.h>

typedef struct {
    int nvals, nsets;   // nvals: -1 while its rules have none
    ModRulesValues vals;
    char set_name[MOD_FIELD_MAX][65];
    uint32_t set[MOD_FIELD_MAX];
} ModFeed;

static inline void mod_feed_settings(ModFeed *f, const char *folder) {
    static ModView page;   // the overlay's thread only
    f->nsets = 0;
    if (mod_data_page(folder, &page) != 1) return;
    for (int i = 0; i < page.field_count && i < MOD_FIELD_MAX; i++) {
        const ModField *d = &page.fields[i];
        snprintf(f->set_name[f->nsets], sizeof f->set_name[0], "%s", d->id);
        f->set[f->nsets++] = (uint32_t)(d->next_start ? d->start_value : d->value);   // on or off: 1 or 0; a choice: its place in the list, from 0
    }
}
static inline void mod_feed_values(ModFeed *f, const char *id) { f->nvals = mod_rules_values(id, &f->vals); }

static inline WasmModFeed mod_feed(const ModFeed *f) {
    return (WasmModFeed){.nvalues = f->nvals > 0 ? (uint32_t)f->nvals : 0, .nsettings = (uint32_t)f->nsets, .values = f->vals.v, .settings = f->set,
                         .value_names = (const char (*)[48])f->vals.name, .setting_names = (const char (*)[65])f->set_name};
}

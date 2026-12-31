// Saves that need a mod, as the catalog tells it (mod_catalog_saves.h).
#include "mod_catalog_saves.h"

#include <stdio.h>
#include <string.h>

#include "mod_catalog_restart.h"
#include "mod_catalog_source.h"
#include "mod_ids.h"
#include "platform/platform.h"
#include "saves_need.h"
#include "ui_plural.h"
#include "ui_text.h"

// The row of a mod, or the folded row it is a part of; *part: the setting that switches that part, or -1.
static int row_of(const char *id, int *part) {
    *part = cat_part_setting(id);
    return *part >= 0 ? cat_setting(*part)->row : cat_find(id);
}

static int is_marked_row(const char *id, void *ctx) {
    int part;
    const int row = row_of(id, &part);
    return row >= 0 && row < CAT_MODS_MAX && ((const unsigned char *)ctx)[row];
}

// The rows of a set, and mods of the mods folder beside them (a folded row's parts).
typedef struct { unsigned char row[CAT_MODS_MAX]; char (*mod)[CAT_ID]; int mods; } Set;
static int in_set(const char *id, void *ctx) {
    const Set *s = ctx;
    for (int i = 0; i < s->mods; i++)
        if (!strcmp(s->mod[i], id)) return 1;
    return is_marked_row(id, (void *)s->row);
}

static int is_mod(const char *id, void *ctx) { return !strcmp(id, (const char *)ctx); }

int cat_saves_of_rows(const int *rows, int n) {
    unsigned char in[CAT_MODS_MAX] = {0};
    for (int i = 0; i < n; i++)
        if (rows[i] >= 0 && rows[i] < CAT_MODS_MAX) in[rows[i]] = 1;
    return n > 0 ? saves_need_count(is_marked_row, in) : 0;
}

int cat_saves_of_mod(const char *mod_id) { return mod_id && *mod_id ? saves_need_count(is_mod, (void *)mod_id) : 0; }

int cat_saves_mod_row(const char *mod_id, int *on) {
    int part;
    const int row = row_of(mod_id, &part);
    const CatRow *r = cat_row(row);
    if (on) *on = 0;
    if (!r || (r->flags & CAT_F_AVAILABLE)) return -1;   // only in the library
    if (on) *on = part >= 0 ? !strcmp(cat_setting(part)->stored, "b:1") : r->on != 0;
    return row;
}

int cat_saves_mod_set(const char *mod_id, int on) {
    int part;
    if (cat_saves_mod_row(mod_id, NULL) < 0) return -1;
    const int row = row_of(mod_id, &part);
    return part >= 0 ? cat_set_on_part(part, on) : cat_set_on(row, on);
}

int cat_saves_need_state(const char *mod_id) {
    int on;
    const int row = cat_saves_mod_row(mod_id, &on);
    if (row < 0) return CAT_NEED_GONE;
    return !on ? CAT_NEED_OFF : cat_row_waits_for_start(cat_row(row)) ? CAT_NEED_WAITS : CAT_NEED_IDLE;
}

void cat_saves_plan(const ModNeed *needs, int n, CatPlan *plan) {
    int rows[CAT_MODS_MAX], count = 0;
    for (int i = 0; i < n && count < CAT_MODS_MAX; i++) {
        const int row = cat_saves_mod_row(needs[i].id, NULL);
        if (row >= 0) rows[count++] = row;
    }
    cat_plan_on(rows, count, plan);
}

int cat_saves_of(int row) {
    static int last = -1, saves;
    static uint64_t gen, at;
    static uint32_t serial;
    const uint32_t s = mod_state_needs_serial();
    const uint64_t now = plat_now_ms();
    // the half second: a mark the mod sets on the save in play moves no number
    if (row != last || gen != cat_generation() || serial != s || now - at >= 500) {
        last = row, gen = cat_generation(), serial = s, at = now;
        saves = cat_saves_of_rows(&row, 1);
    }
    return saves;
}

void cat_saves_line(int saves, int mods, char *out, size_t cap) {
    const UiTextId id = mods > 1 ? ui_plural_id(menu_lang(), saves, UI_CAT_SN_THESE_ONE, UI_CAT_SN_THESE)
                                 : ui_plural_id(menu_lang(), saves, UI_CAT_SN_THIS_ONE, UI_CAT_SN_THIS);
    snprintf(out, cap, menu_text(id), saves);
}

const char *cat_saves_sentence(const CatRow *r) {
    if (!r || !r->saves_which) return NULL;
    if (r->saves_text[0]) return r->saves_text;
    return menu_text(r->saves_which == MOD_SAVES_EVERY ? UI_CAT_SN_EVERY : r->saves_which == MOD_SAVES_NEW ? UI_CAT_SN_NEW
                                                                                                          : UI_CAT_SN_MARKED);
}

int cat_saves_ask(const int *on, int on_count, const int *off, int off_count, CatSavesAsk *out) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < on_count && out->says_count < CAT_MODS_MAX; i++) {
        const CatRow *r = cat_row(on[i]);
        if (r && !r->on && cat_saves_sentence(r)) out->says[out->says_count++] = on[i];
    }
    out->saves = cat_saves_of_rows(off, off_count);
    for (int i = 0; out->saves && i < off_count; i++) out->mods += cat_saves_of_rows(&off[i], 1) > 0;
    return out->says_count || out->saves;
}

int cat_saves_ask_files(int row, CatSavesAsk *out) {
    const CatRow *r = cat_row(row);
    if (!cat_saves_ask(&row, 1, NULL, 0, out) && r && (r->flags & CAT_F_PARTS) && cat_saves_sentence(r)) out->says[out->says_count++] = row;
    return out->says_count;
}

int cat_saves_ask_diff(const CatDiff *d, CatSavesAsk *out) {
    static int on[CAT_MODS_MAX], off[CAT_MODS_MAX];
    static char part[CAT_MODS_MAX][CAT_ID];
    int non = 0, noff = 0;
    Set s = {{0}, part, 0};
    for (int i = 0; i < d->count; i++) {
        const CatDiffEntry *e = &d->e[i];
        const CatRow *r = cat_row(e->row);
        if (!r) continue;
        if ((e->kind == CATD_TURN_ON || e->kind == CATD_INSTALL) && non < CAT_MODS_MAX) on[non++] = e->row;
        else if (e->kind == CATD_TURN_OFF && noff < CAT_MODS_MAX) off[noff++] = e->row, s.row[e->row] = 1;
        else if (e->kind == CATD_SETTING && (r->flags & CAT_F_PARTS) && !strcmp(e->to, "b:0") && s.mods < CAT_MODS_MAX)
            s.mods += cat_part_id(e->row, e->key, part[s.mods], CAT_ID);
    }
    cat_saves_ask(on, non, off, noff, out);
    if (!s.mods) return out->says_count || out->saves;
    for (int i = 0; i < s.mods; i++) out->mods += cat_saves_of_mod(part[i]) > 0;
    out->saves = saves_need_count(in_set, &s);   // each save once
    return out->says_count || out->saves;
}

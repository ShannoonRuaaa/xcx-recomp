// The catalog's side of downloaded files: see mod_catalog_found.h.
#include "mod_catalog_found.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog_part_names.h"
#include "mod_catalog_withdrawn.h"
#include "mod_found.h"
#include "mod_read.h"
#include "platform/platform.h"
#include "ui_text.h"

static int holds(const char *includes, const char *key) {   // "a,b,c" has key
    const size_t n = strlen(key);
    for (const char *p = includes; n && *p; p += strcspn(p, ","), p += *p == ',')
        if (strcspn(p, ",") == n && !strncmp(p, key, n)) return 1;
    return 0;
}

static const CatSetting *part_here(int row, const char *key) {
    for (int i = 0; i < cat_setting_count(); i++)
        if (cat_setting(i)->row == row && !strcmp(cat_setting(i)->key, key)) return cat_setting(i);
    return NULL;
}

static int fill(int row, const CatRow *r, const ModLibListed *listed, int n, const ModFound *found, CatOwn *o) {
    const char *includes[MODLIB_LISTED];
    for (int i = 0; i < n; i++) {
        const ModLibRow *l = &listed[i].row;
        CatOwnFile *f = &o->file[o->n];
        memset(f, 0, sizeof *f);
        snprintf(f->id, sizeof f->id, "%s", l->id);
        snprintf(f->key, sizeof f->key, "%s", l->part);
        snprintf(f->version, sizeof f->version, "%s", l->version);
        f->size = l->size;
        if (l->part[0]) memcpy(f->desc, l->description, sizeof f->desc);
        memcpy(f->file, listed[i].file, sizeof f->file);
        memcpy(f->page, listed[i].page, sizeof f->page);
        const char *have = NULL;
        if (l->part[0]) {
            o->parts = 1;
            const char *ours = cat_part_name(l->group, l->part);
            const size_t k = strlen(l->group_name);
            const char *own = l->name;   // "Tweaks: Tweaks: Camera": the library puts its name before the part's, which may have it too
            for (int twice = 0; twice < 2 && k && !strncmp(own, l->group_name, k) && (own[k] == ':' || own[k] == ' '); twice++) {
                const char *rest = own + k + strspn(own + k, ": -");
                if (!*rest) break;
                own = rest;
            }
            snprintf(f->name, sizeof f->name, "%s", ours ? ours : own);
            const CatSetting *s = (r->flags & CAT_F_PARTS) ? part_here(row, l->part) : NULL;
            if (s) have = cat_part_version_next(s), f->waits = s->waits, f->on = !strcmp(s->stored, "b:1");
            else if (cat_withdrawn(r->id, l->part)) continue;   // one we no longer offer
        } else {
            snprintf(f->name, sizeof f->name, "%s", r->name);
            if (!(r->flags & CAT_F_AVAILABLE)) have = cat_version_next(r), f->waits = (r->waits & CAT_WAITS_QUEUED) != 0, f->on = r->on;
        }
        const int lies = found ? found->file[i].state : MOD_FOUND_NOT;   // the same list, in the same order
        const int older = have && (r->flags & CAT_F_UPDATE_PAGE) && strcmp(have, l->version);
        f->state = have ? !older ? CAT_OWN_HERE : lies == MOD_FOUND_HERE ? CAT_OWN_NEWER : CAT_OWN_OLD
                        : lies == MOD_FOUND_HERE ? CAT_OWN_FOUND : CAT_OWN_NOT;
        f->in_mods = lies != MOD_FOUND_NOT && found->file[i].in_mods;
        if (lies == MOD_FOUND_OTHER && (f->state == CAT_OWN_NOT || f->state == CAT_OWN_OLD) && !o->other[0])
            mod_read_text(o->other, sizeof o->other, found->file[i].name), o->other_in_mods = f->in_mods;
        if ((f->state == CAT_OWN_FOUND || f->state == CAT_OWN_NEWER) && l->unmet[0]) o->unmet = 1;
        includes[o->n++] = l->includes;
    }
    for (int i = 0; i < o->n; i++) {
        CatOwnFile *f = &o->file[i];
        for (int k = 0; k < o->n && (f->state == CAT_OWN_NOT || f->state == CAT_OWN_FOUND); k++) {
            const int s = o->file[k].state;
            if (k != i && (s == CAT_OWN_HERE || s == CAT_OWN_NEWER || s == CAT_OWN_OLD) && holds(includes[k], f->key)) f->state = CAT_OWN_HELD, f->holder = k;
        }
        o->here += f->state == CAT_OWN_HERE || f->state == CAT_OWN_NEWER || f->state == CAT_OWN_OLD;
        o->found += f->state == CAT_OWN_FOUND || f->state == CAT_OWN_NEWER;
        o->newer += f->state == CAT_OWN_NEWER;
        o->missing += f->state == CAT_OWN_NOT || f->state == CAT_OWN_OLD;
    }
    return o->n;
}

static ModLibListed *listed;   // of the row last asked about
static int nlisted;

static const CatOwn *own(int row) {
    static CatOwn kept;
    static char id[CAT_ID], lang[16];
    static uint64_t rows_gen;
    static unsigned found_gen;
    static int any;
    const CatRow *r = cat_row(row);
    if (!r || !(r->flags & (CAT_F_PARTS | CAT_F_UPDATE_PAGE) || ((r->flags & CAT_F_AVAILABLE) && (r->flags & CAT_F_MANUAL)))) return NULL;
    unsigned gen;
    const ModFound *found = mod_found(r->id, &gen);
    if (rows_gen == cat_generation() && found_gen == gen && !strcmp(id, r->id) && !strcmp(lang, menu_lang())) return any ? &kept : NULL;
    if (rows_gen != cat_generation() || strcmp(id, r->id)) {
        if (!listed) listed = malloc(MODLIB_LISTED * sizeof *listed);
        nlisted = listed ? modlib_listed(r->id, 0, listed, MODLIB_LISTED) : 0;
    }
    rows_gen = cat_generation(), found_gen = gen;
    snprintf(id, sizeof id, "%s", r->id), snprintf(lang, sizeof lang, "%s", menu_lang());
    if (found && found->n != nlisted) found = NULL;   // of an older list
    for (int i = 0; found && i < nlisted; i++)
        if (strcmp(found->file[i].id, listed[i].row.id)) found = NULL;
    memset(&kept, 0, sizeof kept);
    kept.looked = found != NULL;
    any = fill(row, r, listed, nlisted, found, &kept);
    return any ? &kept : NULL;
}

const CatOwn *cat_own(int row) { return own(row); }

const CatOwn *cat_own_show(int row) {
    static uint64_t seen;
    const CatOwn *o = own(row);
    if (!o) return NULL;
    if (seen != cat_generation()) seen = cat_generation(), mod_found_again();
    mod_found_show(cat_row(row)->id);
    return o;
}

int cat_own_plan(int row, CatGetPlan *plan) {
    memset(plan, 0, sizeof *plan);
    const CatOwn *o = own(row);
    for (int i = 0; o && i < o->n && plan->n < CAT_GET_MAX; i++) {
        const CatOwnFile *f = &o->file[i];
        if (f->state != CAT_OWN_FOUND && f->state != CAT_OWN_NEWER) continue;
        CatGetItem *it = &plan->item[plan->n++];
        memcpy(it->id, f->id, sizeof it->id);
        memcpy(it->name, f->name, sizeof it->name);
        memcpy(it->version, f->version, sizeof it->version);
        it->size = f->size, it->act = f->state == CAT_OWN_NEWER ? CAT_GET_UPDATE : CAT_GET_INSTALL;
        plan->bytes += f->size, plan->fetch++;
    }
    return plan->n > 0;
}

ModFile *cat_own_files(int row, const CatGetPlan *plan) {
    const CatRow *r = cat_row(row);
    if (!own(row) || !plan->n) return NULL;
    const ModFound *found = mod_found(r->id, NULL);
    ModFile *files = found ? calloc((size_t)plan->n, sizeof *files) : NULL;
    for (int i = 0; files && i < plan->n; i++) {
        int k = 0;
        while (k < nlisted && k < found->n && (strcmp(listed[k].row.id, plan->item[i].id) || strcmp(found->file[k].id, listed[k].row.id))) k++;
        if (k >= nlisted || k >= found->n || found->file[k].state != MOD_FOUND_HERE) return free(files), NULL;
        snprintf(files[i].path, sizeof files[i].path, "%s", found->file[k].path);
        // its time as the file list gives it (ui/catalog_file.cpp): the queue tells by it that a file is in it already
        if (!plat_file_stat(files[i].path, &files[i].size, &files[i].mtime) || files[i].size != (int64_t)listed[k].row.size) return free(files), NULL;
        memcpy(files[i].sha256, listed[k].sha256, sizeof files[i].sha256);
        files[i].row = listed[k].row;
    }
    return files;
}

void cat_file_why(const ModFileError *e, char *out, size_t cap) {
    UiTextId id = UI_CAT_FILE_WHY_DAMAGED;
    switch (e->archive) {
    case MOD_AR_OK: break;
    case MOD_AR_OPEN: id = UI_CAT_FILE_WHY_OPEN; break;
    case MOD_AR_KIND: id = UI_CAT_FILE_WHY_KIND; break;
    case MOD_AR_LOCKED: id = UI_CAT_FILE_WHY_LOCKED; break;
    case MOD_AR_VOLUME: id = UI_CAT_FILE_WHY_VOLUME; break;
    case MOD_AR_METHOD: id = UI_CAT_FILE_WHY_METHOD; break;
    case MOD_AR_MEMORY: id = UI_CAT_FILE_WHY_MEMORY; break;
    case MOD_AR_BIG_FILE: id = UI_CAT_FILE_WHY_BIG_FILE; break;
    case MOD_AR_UNSAFE: id = UI_CAT_FILE_WHY_UNSAFE; break;
    case MOD_AR_MANY: case MOD_AR_LARGE: id = UI_CAT_FILE_WHY_LARGE; break;
    case MOD_AR_DISK: id = UI_CAT_JOB_WHY_SPACE; break;
    case MOD_AR_WRITE: id = UI_CAT_JOB_WHY_CANT_WRITE; break;
    case MOD_AR_CHANGED: id = UI_CAT_FILE_WHY_CHANGED; break;
    case MOD_AR_NO_START: case MOD_AR_STOPPED: case MOD_AR_SILENT: id = UI_CAT_FILE_WHY_READER; break;
    case MOD_AR_TWICE: id = UI_CAT_FILE_WHY_TWICE; break;
    default: break;   // damaged
    }
    if (!e->archive) switch (e->layout) {
    case MOD_LAYOUT_OK: break;
    case MOD_LAYOUT_INNER: id = UI_CAT_FILE_WHY_INNER; break;
    case MOD_LAYOUT_SEVERAL: id = UI_CAT_FILE_WHY_SEVERAL; break;
    case MOD_LAYOUT_OTHER_GAME: id = UI_CAT_FILE_WHY_OTHER_GAME; break;
    case MOD_LAYOUT_TWICE: case MOD_LAYOUT_CLASH: id = UI_CAT_FILE_WHY_TWICE; break;
    case MOD_LAYOUT_NO_MEMORY: id = UI_CAT_FILE_WHY_READER; break;
    default: id = UI_CAT_FILE_WHY_NO_FILES; break;
    }
    if (!e->archive && !e->layout)
        id = e->other == MOD_FILE_NEEDS_GAME ? UI_CAT_JOB_WHY_NEEDS_GAME : e->other == MOD_FILE_NO_GAME ? UI_CAT_FILE_WHY_NO_GAME
             : e->other == MOD_FILE_SCRIPT ? UI_CAT_FILE_WHY_SCRIPT : e->other == MOD_FILE_LISTED ? UI_CAT_FILE_WHY_LISTED : UI_CAT_FILE_WHY_CHANGED;
    if (id == UI_CAT_FILE_WHY_LISTED) snprintf(out, cap, menu_text(id), e->detail);
    else snprintf(out, cap, "%s", menu_text(id));
}

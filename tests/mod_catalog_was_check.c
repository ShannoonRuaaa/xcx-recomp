// A setup from before a mod renamed its settings, for tests/mod_catalog_was_test.py: the tailwind mod of the catalog's fixture has
// a page whose mod.json names the old ones.
//   <mods> <settings> <file>    reads the file, then prints
//       "diff <key> <from> <to>" and "set <key> <value>" a line, "failed <n>", and "same <1|0>": the setup reads as it did
#include "../runtime/mod_catalog.c"
#include "mod_catalog_fixture.c"
#include "../runtime/mod_catalog_category.c"
#include "../runtime/mod_catalog_query.c"
#include "../runtime/mod_catalog_version.c"
#include "../runtime/mod_catalog_deps.c"
#include "../runtime/mod_catalog_profiles.c"
#include "../runtime/mod_was.h"
int modlib_refusal(void) { return 0; }

static const char *mods;
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}   // plat_exit (platform/win32.c) calls it
const char *menu_lang(void) { return "en"; }
const char *menu_text(UiTextId id) { return (void)id, "?"; }
const char *romfs_mods_dir(void) { return mods; }

static ModView view;
static ModField *field(const char *id, int type, int lo, int hi, int value) {
    ModField *f = &view.fields[view.field_count++];
    snprintf(f->id, sizeof f->id, "%s", id);
    f->type = type, f->minimum = lo, f->maximum = hi, f->value = f->default_value = value;
    return f;
}
static ModField *options(ModField *f, const char *a, const char *b) {
    f->option_count = 2;
    snprintf(f->options[0].id, sizeof f->options[0].id, "%s", a);
    snprintf(f->options[1].id, sizeof f->options[1].id, "%s", b);
    return f;
}
static int page_of(const CatRow *row, ModView *out) {
    if (strcmp(row->id, "tailwind")) return 0;
    *out = view;
    return 1;
}
static int no_rows(CatRow *rows, int *n, CatSetting *s, int *ns) { return (void)rows, (void)n, (void)s, (void)ns, 0; }
static int switched(const CatRow *row, int on) { return g_rows[row - g_rows].on = on, 0; }   // the setup leaves the other mods out
static const CatSource kSource = {.take = no_rows, .set_on = switched, .page = page_of};

int main(int argc, char **argv) {
    if (!rows_room()) return 2;
    if (argc != 4) return 2;
    mods = argv[1];
    mod_settings_directory(argv[2]);
    mod_was_install();
    snprintf(view.id, sizeof view.id, "tailwind");
    view.page_version = 1;
    field("speed", MOD_INTEGER, 0, 10, 5);
    options(field("mode", MOD_ENUM, 0, 1, 0), "calm", "fast");
    options(field("camera", MOD_ENUM, 0, 1, 0), "fixed", "free");
    field("on", MOD_BOOL, 0, 1, 1);

    cat_use_fixture();
    cat_source_use(&kSource);
    const int row = cat_find("tailwind");
    g_rows[row].on = 1;
    int n = 0;   // the page's settings in place of the fixture's
    for (int i = 0; i < g_setting_count; i++)
        if (g_settings[i].row != row) g_settings[n++] = g_settings[i];
    for (int i = 0; i < view.field_count; i++) {
        const ModField *f = &view.fields[i];
        CatSetting *c = &g_settings[n++];
        memset(c, 0, sizeof *c);
        c->row = row;
        cat_text_copy(c->key, sizeof c->key, f->id);
        if (f->type == MOD_ENUM) snprintf(c->def, sizeof c->def, "e:%s", f->options[f->value].id);
        else snprintf(c->def, sizeof c->def, "%c:%d", f->type == MOD_BOOL ? 'b' : 'i', f->value);
        cat_text_copy(c->stored, sizeof c->stored, c->def);
    }
    g_setting_count = n;

    CatProfile p;
    uint64_t size = 0;
    char why[200] = "", *text = (char *)plat_file_read(argv[3], &size);
    if (!text || !cat_profile_parse(text, (size_t)size, &p, why, sizeof why)) return printf("not read: %s\n", why), 1;
    free(text);
    char *before = cat_profile_write(&p);
    CatDiff d;
    if (!cat_profile_diff(&p, &d)) return 1;
    for (int i = 0; i < d.count; i++)
        if (d.e[i].row == row && d.e[i].kind == CATD_SETTING) printf("diff %s %s %s\n", d.e[i].key, d.e[i].from, d.e[i].to);
    cat_diff_free(&d);
    CatApplyResult r;
    if (!cat_profile_apply(&p, &r)) return 1;
    for (int i = 0; i < r.count; i++)
        if (r.s[i].row == row) printf("set %s %s\n", r.s[i].key, r.s[i].value);
    char *after = cat_profile_write(&p);
    printf("failed %d\nsame %d\n", r.failed, !strcmp(before, after));
    free(before), free(after);
    cat_apply_result_free(&r);
    cat_profile_free(&p);
    return 0;
}

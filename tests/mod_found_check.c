// The files of a mod from its own page, looked for in made-up folders (runtime/mod_found.c) and shown on made-up rows
// (runtime/mod_catalog_found.c), for tests/mod_found_test.py: <mods> <list>, then one command a line on stdin.
// list: "<id> <size> <sha256> <file> <version> <includes>" a line, "-" for nothing; an id "kit.a" is a part of kit.
#include "../runtime/mod_found.c"
#include "../runtime/mod_catalog_found.c"

static ModLibListed list[MODLIB_LISTED];
static int nlist, hashed;
static const char *mods;
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}
const char *romfs_mods_dir(void) { return mods; }
const char *menu_text(UiTextId id) { static char t[8][16]; static int k; return snprintf(t[k = (k + 1) % 8], 16, "#%d", id), t[k]; }
const char *menu_lang(void) { return "en"; }
size_t mod_read_text(char *out, size_t cap, const char *s) { return (size_t)snprintf(out, cap, "%s", s); }
int modlib_listed(const char *id, uint64_t size, ModLibListed *out, int cap) {
    int n = 0;
    const size_t k = strlen(id ? id : "");
    for (int i = 0; i < nlist && n < cap; i++)
        if ((!id || (!strncmp(list[i].row.id, id, k) && (!list[i].row.id[k] || list[i].row.id[k] == '.'))) && (!size || list[i].row.size == size)) out[n++] = list[i];
    return n;
}
int mod_file_know(ModFile *f, const char *path, ModArchiveTick tick, void *ctx) {   // as mod_files.c, the hash in the clear
    (void)tick, (void)ctx;
    uint64_t n;
    memset(f, 0, sizeof *f);
    char *data = (char *)plat_file_read(path, &n);
    hashed++;
    for (int i = 0; data && i < nlist; i++)
        if (n == list[i].row.size && n >= 8 && !strncmp(data, list[i].sha256, 8)) strcpy(f->sha256, list[i].sha256), f->row = list[i].row;
    free(data);
    return 1;
}

// ---- the rows
static CatRow the_row;
static CatSetting part[MODLIB_LISTED];
static int nparts;
static uint64_t gen = 1;
uint64_t cat_generation(void) { return gen; }
const CatRow *cat_row(int row) { return row ? NULL : &the_row; }
int cat_setting_count(void) { return nparts; }
const CatSetting *cat_setting(int i) { return i >= 0 && i < nparts ? &part[i] : NULL; }

int main(int argc, char **argv) {
    char line[600], a[100], b[100], inc[200];
    if (argc < 3) return 2;
    mods = argv[1];
    FILE *f = fopen(argv[2], "r");
    while (f && fgets(line, sizeof line, f)) {
        ModLibListed *l = &list[nlist];
        unsigned long long size;
        if (sscanf(line, "%64s %llu %64s %99s %31s %199s", l->row.id, &size, l->sha256, a, l->row.version, inc) != 6) continue;
        l->row.size = size;
        snprintf(l->file, sizeof l->file, "%s", a[0] == '-' ? "" : a);
        snprintf(l->row.includes, sizeof l->row.includes, "%s", inc[0] == '-' ? "" : inc);
        const char *dot = strchr(l->row.id, '.');
        if (dot) {
            snprintf(l->row.group, sizeof l->row.group, "%.*s", (int)(dot - l->row.id), l->row.id), snprintf(l->row.part, sizeof l->row.part, "%s", dot + 1);
            snprintf(l->row.group_name, sizeof l->row.group_name, "The Kit"), snprintf(l->row.name, sizeof l->row.name, "The Kit: The Kit %s", dot + 1);
        }
        snprintf(l->row.description, sizeof l->row.description, "about %s", l->row.id), snprintf(l->page, sizeof l->page, "https://example.org/%s", l->row.id);
        nlist++;
    }
    fclose(f);
    while (fgets(line, sizeof line, stdin)) {
        int ms = 0;
        if (!strncmp(line, "downloads ", 10)) line[strcspn(line, "\r\n")] = 0, mod_found_downloads(line + 10);   // here, not an argument: UTF-8
        else if (sscanf(line, "row %99s %99s", a, b) == 2) {   // row <id> available|here|parts
            memset(&the_row, 0, sizeof the_row), nparts = 0, gen++;
            snprintf(the_row.id, sizeof the_row.id, "%s", a), snprintf(the_row.name, sizeof the_row.name, "Mod");
            the_row.flags = b[0] == 'a' ? CAT_F_AVAILABLE | CAT_F_MANUAL : b[0] == 'p' ? CAT_F_PARTS : 0;
            snprintf(the_row.version, sizeof the_row.version, "1");
        } else if (!strncmp(line, "whys", 4)) {   // which refusals say what: a file twice is no damage, a new download won't help
            char text[5][400], got[400];
            static const UiTextId id[5] = {UI_CAT_FILE_WHY_DAMAGED, UI_CAT_FILE_WHY_TWICE, UI_CAT_FILE_WHY_METHOD, UI_CAT_FILE_WHY_MEMORY, UI_CAT_FILE_WHY_BIG_FILE};
            const ModFileError e[] = {{.archive = MOD_AR_DAMAGED}, {.archive = MOD_AR_TWICE}, {.layout = MOD_LAYOUT_TWICE}, {.layout = MOD_LAYOUT_CLASH},
                                      {.archive = MOD_AR_METHOD}, {.archive = MOD_AR_MEMORY}, {.archive = MOD_AR_BIG_FILE}};
            for (int i = 0; i < 5; i++) snprintf(text[i], sizeof text[i], "%s", menu_text(id[i]));
            for (size_t i = 0; i < sizeof e / sizeof *e; i++) {
                int k = 0;
                for (cat_file_why(&e[i], got, sizeof got); k < 5 && strcmp(got, text[k]); k++) {}
                printf("%d", k);
            }
            puts(""), fflush(stdout);
        } else if (sscanf(line, "part %99s %99s", a, b) == 2) {   // part <key> <version>: installed, on
            CatSetting *s = &part[nparts++];
            memset(s, 0, sizeof *s);
            snprintf(s->key, sizeof s->key, "%s", a), snprintf(s->version, sizeof s->version, "%s", b), strcpy(s->stored, "b:1");
            gen++;
        } else if (sscanf(line, "comes %99s %99s", a, b) == 2) {   // comes <key> <version>: that part's next version, from the next start on
            for (int i = 0; i < nparts; i++)
                if (!strcmp(part[i].key, a)) part[i].waits = 1, snprintf(part[i].wait_version, sizeof part[i].wait_version, "%s", b);
            gen++;
        } else if (!strncmp(line, "newer", 5)) the_row.flags |= CAT_F_UPDATE_PAGE, gen++;
        else if (sscanf(line, "show %d", &ms) == 1) {   // on screen for so long, then what the page says
            const CatOwn *o = NULL;
            for (const uint64_t until = plat_now_ms() + (uint64_t)ms; plat_now_ms() < until; plat_sleep_ms(10)) o = cat_own_show(0);
            if (!o) puts("none");
            else {
                printf("%d %d/%d found %d newer %d missing %d [%s]", o->looked, o->here, o->n, o->found, o->newer, o->missing, o->other);
                for (int i = 0; i < o->n; i++) printf(" %s=%d%s%s", o->file[i].name, o->file[i].state, o->file[i].waits ? "w" : o->file[i].in_mods ? "m" : "", o->file[i].state == CAT_OWN_HELD ? o->file[o->file[i].holder].name : "");
                puts("");
            }
        } else if (!strncmp(line, "tell", 4)) {   // what the page says of each file
            const CatOwn *o = cat_own_show(0);
            for (int i = 0; o && i < o->n; i++) printf("%s|%s|%s|%llu ", o->file[i].desc, o->file[i].file, o->file[i].page, (unsigned long long)o->file[i].size);
            puts("");
        } else if (!strncmp(line, "plan", 4)) {
            static CatGetPlan p;
            const int any = cat_own_plan(0, &p);
            ModFile *files = cat_own_files(0, &p);
            printf("%d", any);
            for (int i = 0; files && i < p.n; i++) printf(" %s:%s:%s", p.item[i].id, p.item[i].act == CAT_GET_UPDATE ? "update" : "install", strrchr(files[i].path, '/') + 1);
            for (int i = 0; files && i < p.n; i++) if (!files[i].mtime) printf(" undated");   // the queue tells by it that a file is in it already
            puts(files ? "" : " no files");
            free(files);
        } else if (!strncmp(line, "hashed", 6)) printf("%d\n", hashed);
        fflush(stdout);
    }
    return 0;
}

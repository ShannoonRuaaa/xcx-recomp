// The archives a player may install from (runtime/mod_file_list.c) in made-up folders, for tests/mod_file_list_test.py: <mods>,
// then one command a line on stdin. A file that starts "PK" and holds "listed" is the library's; one that holds "slow" is read
// until it is dropped, "tables" has data tables that take long to look at, "several" has two versions, "bad" can't be read.
#include "../runtime/mod_file_list.c"

static const char *mods;
static int known, freed, stopped;
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}
const char *romfs_mods_dir(void) { return mods; }
static char down[1000];
int mod_found_folder(char *out, size_t cap) { return snprintf(out, cap, "%s", down) && down[0]; }
const char *mod_file_error_text(const ModFileError *e) { (void)e; return "why"; }

static int holds(const char *path, const char *what) {
    uint64_t n;
    char *data = (char *)plat_file_read(path, &n);
    int yes = 0;
    for (uint64_t i = 0; data && !yes && i + strlen(what) <= n; i++) yes = !memcmp(data + i, what, strlen(what));
    free(data);
    return yes;
}
int mod_file_know(ModFile *f, const char *path, ModArchiveTick tick, void *ctx) {
    (void)tick, (void)ctx;
    memset(f, 0, sizeof *f);
    plat_mutex_lock(&read_lock), known++, plat_mutex_unlock(&read_lock);
    PlatFile *open = plat_file_open_shared(path);
    if (!open) return 0;
    plat_file_close(open);
    snprintf(f->path, sizeof f->path, "%s", path);
    if (holds(path, "listed")) strcpy(f->sha256, "x"), strcpy(f->row.id, "the-mod"), strcpy(f->row.name, "The Mod");
    return 1;
}
int mod_file_read(ModFile *f, const char *top, ModArchiveTick tick, void *ctx, ModFileError *err) {
    memset(err, 0, sizeof *err);
    while (holds(f->path, "slow"))
        if (!tick(0, ctx)) return err->archive = MOD_AR_CANCELED, 0;
        else plat_sleep_ms(5);
    if (holds(f->path, "bad")) return err->archive = MOD_AR_DAMAGED, 0;
    if (holds(f->path, "several") && !top) {
        f->layout.choices = calloc(2, sizeof *f->layout.choices), f->layout.nchoices = 2;
        f->layout.choices[0] = strdup("pack/red"), f->layout.choices[1] = strdup("pack/blue");
        return err->layout = MOD_LAYOUT_SEVERAL, 0;
    }
    snprintf(f->layout.top, sizeof f->layout.top, "%s", top ? top : "");
    f->picked = top != NULL, f->read = 1, f->layout.count[0] = 7;
    return 1;
}
void mod_file_twins(ModFile *f, ModArchiveTick tick, void *ctx) { (void)f, (void)tick, (void)ctx; }
void mod_oldver_file(const ModFile *f, ModOldver *out, int (*tick)(uint64_t done, void *ctx), void *ctx) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < 300 && holds(f->path, "tables"); i++) {
        if (!tick(0, ctx)) { stopped++; return; }
        if (f->layout.count[0] != 7) abort();   // freed under it
        plat_sleep_ms(5);
    }
    out->rows = 7;
}
void mod_file_free(ModFile *f) {
    for (int i = 0; i < f->layout.nchoices; i++) free(f->layout.choices[i]);
    free(f->layout.choices);
    memset(&f->layout, 0, sizeof f->layout);
    f->read = 0, freed++;
}
void mod_file_forget(ModFile *f) { f->read = 0; }

static void says(void) {
    static const char *const names[] = {"none", "reading", "read", "several", "failed"};
    const ModFile *f;
    ModFileError e;
    int s;
    for (int i = 0; (s = mod_file_list_reading(&f, &e)) == MOD_FILE_READING && i < 400; i++) plat_sleep_ms(5);
    printf("%s", names[s]);
    if (s == MOD_FILE_READ) printf(" top %s", f->layout.top);
    if (s == MOD_FILE_READ_SEVERAL) printf(" %s %s", f->layout.choices[0], f->layout.choices[1]);
    if (s == MOD_FILE_READ_FAILED) printf(" %d", e.archive == MOD_AR_OPEN ? 1 : 2);
    puts("");
}

int main(int argc, char **argv) {
    char line[1200];
    if (argc < 2) return 2;
    mods = argv[1];
    const ModFileItem *it;
    while (fgets(line, sizeof line, stdin)) {
        int ms;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "downloads ", 10)) snprintf(down, sizeof down, "%s", line + 10);
        else if (sscanf(line, "show %d", &ms) == 1) {
            int n = -1;
            for (const uint64_t until = plat_now_ms() + (uint64_t)ms; plat_now_ms() < until; plat_sleep_ms(10)) mod_file_list_show(), n = mod_file_list(&it);
            printf("%d", n);
            for (int i = 0; i < n; i++) printf(" [%s%s %d%s%s]", it[i].in_mods ? "mods:" : "", it[i].name, it[i].is, it[i].listed ? " " : "", it[i].row.id);
            puts("");
        } else if (!strcmp(line, "again")) mod_file_list_again();
        else if (!strcmp(line, "failed") || !strcmp(line, "bad")) {   // the first of the list
            const int n = mod_file_list(&it);
            if (line[0] == 'f' && n > 0) mod_file_list_failed(it);
            printf("%d\n", n > 0 && mod_file_list_has_failed(it));
        }
        else if (!strcmp(line, "known")) plat_mutex_lock(&read_lock), printf("%d\n", known), plat_mutex_unlock(&read_lock);
        else if (!strcmp(line, "ends")) {   // the readers that were left: the files freed, the looks stopped
            plat_sleep_ms(300);
            printf("%d freed, %d stopped\n", freed, stopped);
        } else if (!strncmp(line, "tables", 6)) {
            ModOldver o;
            int now = mod_file_list_old_version(&o);
            for (int i = 0; line[6] && !now && i < 800; i++) plat_sleep_ms(5), now = mod_file_list_old_version(&o);
            printf("%s %d\n", now ? "known" : "looking", o.rows);
        } else if (!strncmp(line, "read ", 5)) mod_file_list_read(line + 5, NULL), says();
        else if (!strncmp(line, "begin ", 6)) mod_file_list_read(line + 6, NULL), puts(mod_file_list_reading(NULL, NULL) == MOD_FILE_READING ? "reading" : "?");
        else if (!strncmp(line, "pick ", 5)) {   // the choice is the last reading's own: gone while it is read again
            const ModFile *f;
            mod_file_list_reading(&f, NULL);
            char path[1100];
            snprintf(path, sizeof path, "%s", f->path);
            mod_file_list_read(path, f->layout.choices[atoi(line + 5)]), says();
        } else if (!strcmp(line, "take")) {
            ModFile *f = mod_file_list_take(), *none = mod_file_list_take();
            printf("%s %d %s, then %s\n", f ? "a file" : "none", f ? f->picked : 0, f ? f->layout.top : "", none ? "a file" : "none");
            free(f);
        } else if (!strcmp(line, "drop")) mod_file_list_drop(), says();
        fflush(stdout);
    }
    return 0;
}

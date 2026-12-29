// Drives runtime/bdat_merge_serve.c for tests/bdat_merge_serve_test.py: the merged files and what is kept of them.
//   bdat_merge_serve_check PROFILE GAME KEY [--check] [--times=N] [--numbers] [--id=TABLE:ROW]
//                          [--held] [--beside] NAME=FILE...
// GAME is the game's copy of KEY, held here in a made-up archive (sts.arh, sts.ard) that has no other file; "-": the
// game has no such file. NAME=FILE: a mod's whole copy, or with .json one of its tables; highest priority first. Prints
// "served <path, or - for none>" and "ms <time>" per ask (--times), then the log lines and the status lines.
// --check: bdat_merge_check instead ("check <answer> <why>"). --numbers: the mods' files use numbers that moved.
// --id: the mods' mod.json declares row ROW of table TABLE (hex), and that is the number it was given.
// --held: another thread holds the merge lock, as a merge made ahead does, until the asks are over or 5 seconds have
// passed; "held 1" when it still had it after the last ask. --beside: only the first mod's files are asked for, while
// another thread makes the merge of all of them ahead again and again ("ahead <made> of <asked>"). "gone <path>": what was served is no longer
// there.
#include "../runtime/bdat_merge_serve.c"

static uint8_t *ard, arh_file[32];
static uint64_t ard_n;
static char profile[1024], log_text[1 << 16];
static size_t log_n;
static int numbers;
static uint32_t id_table, id_row;   // --id

unsigned ZSTD_isError(size_t code) { return code != 0; }
size_t ZSTD_decompress(void *d, size_t dn, const void *s, size_t sn) {
    (void)d; (void)dn; (void)s; (void)sn;
    return 1;
}
uint32_t romfs_open(uint64_t *out, const char *path, int mode) {
    (void)mode;
    *out = strstr(path, "sts.arh") ? 1 : 2;
    return 0;
}
uint32_t romfs_size(int64_t *out, uint64_t h) {
    *out = h == 1 ? (int64_t)sizeof arh_file : (int64_t)ard_n;
    return 0;
}
uint32_t romfs_read(uint64_t *out, uint64_t h, int64_t off, void *p, uint64_t n) {
    memcpy(p, (h == 1 ? arh_file : ard) + off, n);
    *out = n;
    return 0;
}
void romfs_close(uint64_t h) { (void)h; }
void rt_mods_shutdown(void) {}
const char *romfs_mods_dir(void) { return NULL; }
const RtConfig *rt_config(void) {
    static RtConfig c;
    c.profile = profile;
    return &c;
}
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (log_n < sizeof log_text - 1) log_n += (size_t)vsnprintf(log_text + log_n, sizeof log_text - log_n, fmt, ap);
    va_end(ap);
    if (log_n < sizeof log_text - 1) log_n += (size_t)snprintf(log_text + log_n, sizeof log_text - log_n, "\n");
}
BdatId *mod_ids_of(const char *mod, int *n) {
    (void)mod;
    *n = id_table != 0;
    BdatId *e = *n ? calloc(1, sizeof *e) : NULL;
    if (e) *e = (BdatId){.kind = BDAT_ID_ROW, .has_local = 1, .name = "mine", .local = id_row, .number = id_row, .table = id_table};
    return e;
}
int mod_ids_id_of(const char *folder, char out[64]) { (void)folder; out[0] = 0; return 0; }
int mod_ids_moved(const char *mod, uint32_t kinds) { (void)mod; (void)kinds; return numbers; }
int mod_ids_rows_waiting(const char *mod, uint32_t *tables, int cap) { (void)mod; (void)tables; (void)cap; return 0; }
int mod_ids_declares_rows(const char *mod, uint32_t table) { (void)mod; (void)table; return 0; }
BdatSetting *mod_state_setting_values(const char *folder, int *n) { (void)folder; *n = 0; return NULL; }

static atomic_int over, holds;
static void hold_lock(void *arg) {
    (void)arg;
    plat_mutex_lock(&lock);
    atomic_store(&holds, 1);
    for (int i = 0; i < 500 && !atomic_load(&over); i++) plat_sleep_ms(10);
    atomic_store(&holds, 0);
    plat_mutex_unlock(&lock);
}

static struct { const char *key; const BdatModFiles *mods; int n, asked, made; } ahead;
static void merge_ahead(void *arg) {
    (void)arg;
    while (!atomic_load(&over)) {
        ahead.made += bdat_merge_prepare("rom", ahead.key, ahead.mods, ahead.n);
        ahead.asked++;
        atomic_store(&holds, 1);
    }
}

int main(int argc, char **argv) {
    if (argc < 5) return 1;
    static BdatModFiles mods[16];
    static const char *json[16][16];
    int n = 0, check = 0, times = 1, held = 0, beside = 0;
    snprintf(profile, sizeof profile, "%s", argv[1]);
    const char *key = argv[3];
    int none = !strcmp(argv[2], "-");
    if (!none && !(ard = plat_file_read(argv[2], &ard_n))) return 1;
    char path[1100];
    int len = snprintf(path, sizeof path, "/%s", none ? "bdat/other.bdat" : key);
    uint64_t h = xxh64((const uint8_t *)path, (size_t)len);
    uint32_t head[3] = {1, 16, 0}, size = (uint32_t)ard_n;
    memcpy(arh_file, "arh2", 4);
    memcpy(arh_file + 4, head, sizeof head);
    memcpy(arh_file + 16, &h, 8);
    memcpy(arh_file + 24, &size, 4);
    for (int a = 4; a < argc; a++) {
        if (!strcmp(argv[a], "--check")) { check = 1; continue; }
        if (!strncmp(argv[a], "--old=", 6)) {   // --old=TABLE:SUM: that table of version 1.0.1
            static BdatOldTable old;
            char *q;
            old = (BdatOldTable){(uint32_t)strtoul(argv[a] + 6, &q, 16), 101, 0};
            old.sum = strtoull(q + 1, NULL, 16);
            bdat_merge_set_old(&old, 1);
            continue;
        }
        if (!strcmp(argv[a], "--numbers")) { numbers = 1; continue; }
        if (!strcmp(argv[a], "--held")) { held = 1; continue; }
        if (!strcmp(argv[a], "--beside")) { beside = 1; continue; }
        if (!strncmp(argv[a], "--id=", 5)) {
            char *q;
            id_table = (uint32_t)strtoul(argv[a] + 5, &q, 16);
            id_row = (uint32_t)strtoul(q + 1, NULL, 10);
            continue;
        }
        if (!strncmp(argv[a], "--times=", 8)) { times = atoi(argv[a] + 8); continue; }
        char *eq = strchr(argv[a], '=');
        if (!eq) return 1;
        *eq = 0;
        int k = 0;
        while (k < n && strcmp(mods[k].id, argv[a])) k++;
        if (k == 16) return 1;
        if (k == n) mods[n++].id = argv[a];
        size_t l = strlen(eq + 1);
        if (l > 5 && !strcmp(eq + 1 + l - 5, ".json")) {
            if (mods[k].njson == 16) return 1;
            json[k][mods[k].njson++] = eq + 1;
            mods[k].json = json[k];
        } else {
            mods[k].full = eq + 1;
        }
    }
    if (check) {
        char why[400];
        int r = bdat_merge_check("rom", key, mods, why, sizeof why);
        printf("check %d %s\n", r, why);
    }
    PlatThread *other = NULL;
    ahead.key = key;
    ahead.mods = mods;
    ahead.n = n;
    if (held || beside) {
        if (!(other = plat_thread_new(held ? hold_lock : merge_ahead, NULL, "other merge"))) return 1;
        while (!atomic_load(&holds)) plat_sleep_ms(1);
    }
    for (int i = 0; !check && i < times; i++) {
        char out[2048] = "";
        uint64_t t = plat_now_ns();
        int ok = bdat_merge_serve("rom", key, mods, beside ? 1 : n, out, sizeof out);
        t = plat_now_ns() - t;
        printf("served %s\nms %.2f\n", ok ? out : "-", (double)t / 1e6);
        if (ok && plat_file_size(out) < 0) printf("gone %s\n", out);
    }
    if (held) printf("held %d\n", atomic_load(&holds));
    atomic_store(&over, 1);
    if (other) plat_thread_join(other);
    if (beside) printf("ahead %d of %d\n", ahead.made, ahead.asked);
    printf("%s", log_text);
    char line[1024];
    int kind;
    for (int i = 0; bdat_merge_status(i, line, sizeof line, &kind); i++) printf("status %d %s\n", kind, line);
    return 0;
}

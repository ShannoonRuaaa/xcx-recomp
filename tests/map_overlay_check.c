// runtime/map_overlay.c on its own, for tests/map_overlay_test.py: the game's archive is two host files (GAME/sts.arh
// and GAME/sts.ard, made by the test), the mods folder is MODS (its romfs-enabled.txt gives the order). Opens the four
// map files the way the game does (rom:/map/...), reads each through in uneven reads that cross the game's end and the
// pieces' edges, and writes what it read to OUT/<file>, then the overlay's state and Mods tab lines to stdout:
//   state <n>
//   line <text>          (line! for a line about something left out)
// The test compares the files with tools/map_pieces.py's combine.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/platform/platform.h"
// SLOW_OPEN: every piece open takes 3 ms more, as on a PC whose file filter has gone cold (1 to 94 ms seen), so
// readers that ask for the same unopened tile at once overlap in its open
static PlatFile *open_slowly(const char *path);
#define plat_file_open_shared open_slowly
// OPEN_MAX: the process's open-file limit as the overlay sees it (Linux outside Steam: often 1024)
static int64_t open_max(void);
#define plat_open_files_max open_max
// the background opens' thread is kept to join it once THREADS' readers are done, instead of detached
static PlatThread *prefetcher;
static void keep_thread(PlatThread *t) { prefetcher = t; }
#define plat_thread_detach keep_thread
#include "../runtime/map_overlay.c"
#undef plat_file_open_shared
#undef plat_open_files_max
#undef plat_thread_detach
static int64_t open_max(void) { return getenv("OPEN_MAX") ? atoll(getenv("OPEN_MAX")) : plat_open_files_max(); }
static PlatFile *open_slowly(const char *path) {
    if (getenv("SLOW_OPEN")) plat_sleep_ms(3);
    return plat_file_open_shared(path);
}

void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "log: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
}
void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("FATAL ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    exit(3);
}
void rt_mods_shutdown(void) {}
void mem_thaw(uint64_t a, uint64_t n) { (void)a; (void)n; }
const char *cfg_get(const char *name) { (void)name; return NULL; }
int cfg_bool(const char *name) { (void)name; return 0; }   // platform/linux.c's CJK font lookup; no fontconfig here
const RtLoaded *ldr_module(int i) { (void)i; return NULL; }
int ldr_count(void) { return 0; }
const char *ldr_describe(uint64_t a, char *buf, int n) { (void)a; (void)n; return buf; }
Cpu *kern_cpu(void) { return NULL; }

// The game's headers in the test archive are stored unpacked; nothing here is zstd.
size_t ZSTD_decompress(void *dst, size_t cap, const void *src, size_t n) { (void)dst; (void)cap; (void)src; (void)n; return (size_t)-1; }
unsigned ZSTD_isError(size_t code) { return code == (size_t)-1; }

// ---- the RomFS: rom:/sts.arh and rom:/sts.ard from GAME
static PlatFile *rom_files[8];
static int64_t rom_sizes[8];
static int rom_opens;   // RomFS handles open now
const char *romfs_mount_name(void) { return "rom"; }
uint32_t romfs_open(uint64_t *out, const char *path, int mode) {
    (void)mode;
    const char *name = strrchr(path, '/');
    char host[2048];
    snprintf(host, sizeof host, "%s/%s", getenv("GAME"), name ? name + 1 : path);
    for (int j = 0; j < 8; j++)
        if (!rom_files[j]) {
            if (!(rom_files[j] = plat_file_open(host))) return FS_R_PATH_NOT_FOUND;
            rom_sizes[j] = plat_file_size(host);
            *out = ROMFS_HANDLE_BASE + 1 + (uint64_t)j;
            rom_opens++;
            return 0;
        }
    return FS_R_INVALID;
}
uint32_t romfs_read(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size) {
    int j = (int)(h - ROMFS_HANDLE_BASE - 1);
    if (offset < 0 || offset > rom_sizes[j]) return FS_R_INVALID;
    if (size > (uint64_t)(rom_sizes[j] - offset)) size = (uint64_t)(rom_sizes[j] - offset);
    int64_t got = size ? plat_file_pread(rom_files[j], buffer, (uint32_t)size, (uint64_t)offset) : 0;
    if (got < 0) return FS_R_INVALID;
    *out = (uint64_t)got;
    return 0;
}
uint32_t romfs_size(int64_t *out, uint64_t h) {
    *out = rom_sizes[h - ROMFS_HANDLE_BASE - 1];
    return 0;
}
void romfs_close(uint64_t h) {
    int j = (int)(h - ROMFS_HANDLE_BASE - 1);
    plat_file_close(rom_files[j]);
    rom_files[j] = NULL;
    rom_opens--;
}

// ---- the mods folder
const char *romfs_mods_dir(void) { return getenv("MODS"); }
int romfs_mods_enabled(char (*ids)[65], int cap) {   // map_overlay.c reads the mods that are loaded
    char path[2048];
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", getenv("MODS"));
    FILE *f = fopen(path, "r");
    int n = 0;
    char line[200];
    while (f && n < cap && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] && line[0] != '#') snprintf(ids[n++], 65, "%s", line);
    }
    if (f) fclose(f);
    return n;
}

// WHOLE: a folder of mods' whole map copies, by file name (romfs_mods.c finds them in the mods' romfs folders).
// UNREADABLE: a copy that isn't there is named all the same, as one that can't be read
int romfs_mod_file(const char *path, char *out, size_t cap) {
    const char *dir = getenv("WHOLE"), *name = strrchr(path, '/');
    if (!dir || !name || (size_t)snprintf(out, cap, "%s%s", dir, name) >= cap) return 0;
    return getenv("UNREADABLE") || plat_file_size(out) >= 0;
}

// THREADS: four threads read the navmesh data file at once before anything else reads it (the game's loader threads at
// a tile's first read): two from the start in the same steps (the same tiles at the same time), two from elsewhere.
typedef struct { uint64_t h, size, start; uint8_t *buf; int fail; } Reader;
static int ready;   // the four start together, so two of them ask for the same unopened tile at once
static void read_all(void *arg) {
    Reader *r = arg;
    __atomic_fetch_add(&ready, 1, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) < 4) {}
    uint64_t at = r->start, step = 2048, done = 0;   // a tile at a time, then uneven
    while (done < r->size) {
        uint64_t got = 0, want = step < r->size - at ? step : r->size - at;
        if (map_overlay_read(&got, r->h, (int64_t)at, r->buf + at, want) || got != want) {
            r->fail = 1;
            return;
        }
        done += got;
        at = (at + got) % r->size;
        step = step % 3001 + 257;
    }
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    prefetch_off = getenv("PREFETCH_OFF") != NULL;
    if (getenv("RETRY_MS")) piece_retry_ms = atoi(getenv("RETRY_MS"));
    const char *names[5] = {"wismhd", "winvhe", "wismda", "winvda", "ma00a_grd"};
    // not a map file: never claimed, and nothing built for it
    int other = map_overlay_claims("map/ma9990.wiefp") || map_overlay_claims("bdat/common.bdat");
    printf("other %d built %d\n", other, map_overlay_state());
    printf("claims %d\n", map_overlay_claims("map/ma9990.wismda"));
    printf("state %d\n", map_overlay_state());
    printf("claims-coli %d %d\n", map_overlay_claims("map/mapcoli/ma00a_grd.wihkar"),
           map_overlay_claims("map/mapcoli/ma02a_grd.wihkar"));
    if (getenv("SPOTS")) {   // "x,z x,z ...": where a save can load
        char spots[512];
        snprintf(spots, sizeof spots, "%s", getenv("SPOTS"));
        printf("can-load");
        for (char *save = NULL, *t = strtok_r(spots, " ", &save); t; t = strtok_r(NULL, " ", &save)) {
            float x = 0, z = 0;
            sscanf(t, "%f,%f", &x, &z);
            printf(" %d", map_overlay_can_load(x, z));
        }
        printf("\n");
    }
    int held = 0;   // navmesh tiles open now (the build opens none of them)
    for (int i = 0; i < nmods; i++)
        for (int p = 0; prefetch_off && p < mods[i].npaths; p++)
            held += !mods[i].paths[p].eager && mods[i].paths[p].state != PIECE_SHUT;
    printf("opened-at-start %d\n", held);
    const char *swap = getenv("SWAP");   // a tile replaced (same size, new bytes) after the start, before its first read
    const char *grown = getenv("GROWN");   // one replaced by a longer file
    if (grown) {
        int64_t n = plat_file_size(grown) + 64;
        uint8_t *z = malloc((size_t)n);
        memset(z, 'G', (size_t)n);
        plat_file_write(grown, z, (size_t)n);
        free(z);
        printf("changed-grown %d\n", map_overlay_changed());
    }
    const char *gone = getenv("GONE");   // one removed
    if (gone) {
        plat_fs_unlink(gone);
        printf("changed-gone %d\n", map_overlay_changed());
    }
    if (swap) {
        int64_t n = plat_file_size(swap);
        uint8_t *z = malloc((size_t)n);
        memset(z, 'Z', (size_t)n);
        plat_file_write(swap, z, (size_t)n);
        free(z);
        printf("changed-swap %d\n", map_overlay_changed());
    }
    if (getenv("THREADS")) {
        uint64_t h;
        int64_t size = 0;
        if (map_overlay_open("rom:/map/ma9990.winvda", &h) && map_overlay_size(&size, h) == 0 && size > 0) {
            Reader r[4];
            PlatThread *t[4];
            for (int i = 0; i < 4; i++) {
                const Served *sv = &served[F_NAV];   // pairs start on a tile: the first, and one in the middle
                uint64_t start = sv->nseg ? sv->seg[i < 2 ? 0 : sv->nseg / 2].off : 0;
                r[i] = (Reader){h, (uint64_t)size, start, calloc(1, (size_t)size), 0};
                t[i] = plat_thread_new(read_all, &r[i], "reader");
            }
            int same = 1, fail = 0;
            for (int i = 0; i < 4; i++) plat_thread_join(t[i]);
            for (int i = 0; i < 4; i++) {
                fail |= r[i].fail;
                same &= !memcmp(r[i].buf, r[0].buf, (size_t)size);
            }
            printf("threads %s, same %d, opened %u\n", fail ? "FAIL" : "ok", same, pieces_opened);
            for (int i = 0; i < 4; i++) free(r[i].buf);
            map_overlay_close(h);
        }
    }
    if (prefetcher) plat_thread_join(prefetcher);   // the background opens, raced by THREADS' readers above
    for (int k = 0; k < 5; k++) {
        char path[64], out[2048];
        if (k < 4) snprintf(path, sizeof path, "rom:/map/ma9990.%s", names[k]);
        else snprintf(path, sizeof path, "rom:/Map/MapColi/MA00A_GRD.wihkar");   // any case, as the game may ask
        uint64_t h;
        if (!map_overlay_open(path, &h)) {
            printf("closed %s\n", names[k]);
            continue;
        }
        int64_t size = 0;
        map_overlay_size(&size, h);
        uint8_t *all = calloc(1, (size_t)size + 1);
        // uneven reads: 1, 2, 3, ... 4093 bytes and again, so reads start and end anywhere
        uint64_t at = 0, step = 1;
        while (at < (uint64_t)size) {
            uint64_t got = 0;
            if (map_overlay_read(&got, h, (int64_t)at, all + at, step)) {
                printf("FAIL read %s at %llu\n", names[k], (unsigned long long)at);
                return 1;
            }
            if (!got) break;
            at += got;
            step = step % 4093 + 1 + (step * 7) % 13;
        }
        uint64_t past = 9;
        uint8_t byte;
        map_overlay_read(&past, h, size, &byte, 1);   // at the end: nothing, no failure
        if (past) printf("FAIL read past the end of %s\n", names[k]);
        // and one read of the whole file must give the same bytes
        uint8_t *once = calloc(1, (size_t)size + 1);
        uint64_t got = 0;
        map_overlay_read(&got, h, 0, once, (uint64_t)size + 100);
        if (got != (uint64_t)size || memcmp(all, once, (size_t)size)) printf("FAIL whole read of %s\n", names[k]);
        map_overlay_close(h);
        if (k < 4) snprintf(out, sizeof out, "%s/ma9990.%s", argv[1], names[k]);
        else snprintf(out, sizeof out, "%s/%s.wihkar", argv[1], names[k]);
        plat_file_write(out, all, (size_t)size);
        printf("size %s %lld\n", names[k], (long long)size);
        free(all);
        free(once);
    }
    char line[400];
    int out = 0;
    for (int i = 0; map_overlay_line(i, line, sizeof line, &out); i++) printf("line%s %s\n", out ? "!" : "", line);
    int still_open = 0;
    for (int j = 0; j < NH; j++) still_open += handles[j].used;
    printf("open %d after the closes\n", still_open);
    printf("changed %d\n", map_overlay_changed());
    const char *touch = getenv("TOUCH");   // a pieces.txt changed while the game runs: applies at the next start
    if (touch) {
        FILE *f = fopen(touch, "a");
        if (f) {
            fputs("# changed while the game runs, and longer now\n", f);
            fclose(f);
        }
        printf("changed-after %d\n", map_overlay_changed());
    }
    const char *put = getenv("PUT");   // a piece that was missing put in while the game runs
    if (put) {
        FILE *f = fopen(put, "wb");
        if (f) {
            fputs("now here", f);
            fclose(f);
        }
        printf("changed-put %d\n", map_overlay_changed());
    }
    printf("opened %u\n", pieces_opened);
    printf("rom-opens %d\n", rom_opens);
    return 0;
}

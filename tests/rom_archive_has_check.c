// runtime/rom_archive.c for rom_archive_has_test.py: the RomFS is the folder argv[1], its files the names in argv[2], one a line.
// Reads "<0|1> <path>" lines from stdin (1: only in the archive) and answers 1 or 0 for each.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/fs.h"

static const char *folder;
static char names[64][200];
static int count, mounted;
const char *romfs_mount_name(void) { return mounted ? "rom" : ""; }
uint64_t romfs_file_count(void) { return (uint64_t)count; }
const char *romfs_entry(uint64_t i, uint64_t *offset, uint64_t *size) {
    (void)offset, (void)size;
    return names[i];
}
uint32_t romfs_open(uint64_t *out, const char *path, int mode) {
    char host[4200];
    (void)mode;
    snprintf(host, sizeof host, "%s/%s", folder, path + 5);   // "rom:/"
    FILE *f = fopen(host, "rb");
    *out = (uint64_t)(uintptr_t)f;
    return !f;
}
uint32_t romfs_size(int64_t *out, uint64_t h) {
    fseek((FILE *)(uintptr_t)h, 0, SEEK_END);
    *out = ftell((FILE *)(uintptr_t)h);
    return 0;
}
uint32_t romfs_read(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size) {
    fseek((FILE *)(uintptr_t)h, (long)offset, SEEK_SET);
    *out = fread(buffer, 1, size, (FILE *)(uintptr_t)h);
    return 0;
}
void romfs_close(uint64_t h) { fclose((FILE *)(uintptr_t)h); }
void rt_mods_shutdown(void) {}   // the platform layer calls it at the exit
size_t ZSTD_decompress(void *dst, size_t cap, const void *src, size_t n) { (void)dst, (void)cap, (void)src, (void)n; return 0; }
unsigned ZSTD_isError(size_t code) { (void)code; return 1; }

int rom_archive_has(const char *key, int archive_only);
int rom_archive_ready(void);

int main(int argc, char **argv) {
    char line[2000];
    if (argc != 3) return 2;
    folder = argv[1];
    FILE *f = fopen(argv[2], "rb");
    while (f && count < 64 && fgets(names[count], sizeof names[0], f)) names[count][strcspn(names[count], "\r\n")] = 0, count++;
    printf("%d", rom_archive_ready());   // before the mount
    mounted = 1;
    printf("%d\n", rom_archive_ready());
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        printf("%d\n", rom_archive_has(line + 2, line[0] == '1'));
    }
    return 0;
}

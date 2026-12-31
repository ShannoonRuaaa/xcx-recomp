// The game's own copy of a file in its archive (sts.arh + sts.ard on the mounted RomFS), read host-side
// (runtime/rom_archive.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

// key: the path as the archive device gets it (lowercase, no mount, no leading '/'). A new buffer with the file
// (unpacked) and its size in *n; NULL when the RomFS isn't mounted, the archive has no such file or it can't be read.
uint8_t *rom_archive_file(const char *key, size_t *n);
// As rom_archive_file; on NULL, *lasting (may be NULL) says whether asking again can't help (1: the archive was read and
// has no such file, or its index is unusable) or may (0: the RomFS isn't mounted yet, or reading the file failed).
uint8_t *rom_archive_find(const char *key, size_t *n, int *lasting);
// Whether the game has the file, without reading it; archive_only: in its archive, not loose on the RomFS. Its own files, never
// those of mods. The first call sorts the names (a few ms); then it is quick enough for every name of a large archive.
int rom_archive_has(const char *key, int archive_only);
// Whether rom_archive_has can answer: 0 before the RomFS is mounted, and when the archive's index is unusable.
int rom_archive_ready(void);

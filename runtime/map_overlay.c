// Map mods shipped as pieces (docs/map-mods.md): the world map's header and data files served as the game's own copy
// plus every enabled mod's pieces, built while the game runs. No map file is written anywhere.
//
// The world map is two header + data pairs in the game's archive: map/ma9990.wismhd (packed) indexes
// map/ma9990.wismda (stored raw, ~960 MB), and the enemy navmesh map/ma9990.winvhe (packed) indexes
// map/ma9990.winvda (raw, ~140 MB). A header is a set of tables (a count and an offset in its first words); the
// entries of some point into the data file with an (offset, size) pair. A map mod changes entries of those tables,
// adds entries, and brings the data the changed entries point at.
//
// A mod's pieces: <mods>/<id>/romfs/map/ma9990.pieces/pieces.txt and the files it names (tools/map_pieces.py writes
// them from an edited map). Lines, '#' starts a comment:
//   xcx-map-pieces 1                                       the first line
//   made-from <hd> <size> <xxh64>                          the game header the pieces were made against: one for each
//                                                          header the mod changes (a mod made against another game
//                                                          version, or without it, is left out)
//   add <hd> <table> <name>                                a new entry, all zero until set (see "Adding")
//   set <hd> <table> <entry> <at> <u8|u16|u32> <value> [<bias>]
//                                                          a field of an entry: <at> bytes into it. value: a number,
//                                                          or @<table>:<entry> for the index of an entry (+ bias)
//   chunk <hd> <table> <entry> <at> <file> <size>          the (offset, size) pair at <at> of the entry points at
//                                                          <file>, served after the game's data; size is written as
//                                                          given (the unpacked size of an xbc1 chunk, a nav tile's
//                                                          length)
//   fix <file> <at> <u16|u32> <table> <entry> <recorded>   inside <file> (its unpacked bytes for an xbc1 zlib chunk),
//                                                          at byte <at>, the index of an entry; recorded: the number
//                                                          the file holds now
//   grow winvhe grid 0 <cols> <rows>                       navmesh grid 0 as big as this (see "Growing the navmesh
//                                                          grid"); the mod's cells0 entries are numbered in it
//   place wismhd group <entry> <prop> <x> <y> <z> <yaw> <scale> origin|base [coli <name>]
//                                                          one of the game's models, a prop of the group's chunk,
//                                                          placed at a spot (docs/map-mods.md, "Game models by
//                                                          reference"; plan_sites, place_sites); with coli, also
//                                                          its collision, copied from the game's collision file
//                                                          map/mapcoli/<name>.wihkar (a made-from line names it;
//                                                          place_coli)
//   ground wismhd group <entry> <material> <file> <x> <y> <z>
//                                                          the mod's own ground, the meshes of ground file <file>
//                                                          (runtime/map_ground.h) at a spot, drawn with a material of
//                                                          the group's chunk (docs/map-mods.md, "Drawn ground")
// <hd> is wismhd or winvhe; <entry> is a number (the game's entries) or +<name> (the mod's added ones). Numbers are
// decimal; files are plain paths inside the pieces folder, found case-insensitively like every mod file.
//
// A mod is used whole or not at all: a bad line, a file that is missing or doesn't match its line, an entry this
// game's header doesn't have, a number too big for its field, or pieces past a size limit leave that mod's pieces out
// (with a line in the log and the Mods tab) and the overlay is made from the others. Its other files still load.
//
// Combining: the mods are taken in priority order (romfs-enabled.txt, the top line first). An entry of the game's
// that two mods change belongs to the higher mod: the lower mod's lines for that entry are left out, and the Mods tab
// and the log say so. Added entries never clash: each table's added entries are numbered after the game's, the top
// mod's first. A mod's file holding such a number (a prop group's texture, stream and model lists name textures and
// vertex data, its placement links name placement entries, a terrain set's groups name terrain vertex data) has a
// fix line for it, and when the number it gets differs from the recorded one, the file is served patched (an xbc1 zlib
// chunk unpacked, patched and stored again as a zlib stream of stored blocks).
//
// Serving: the header from memory; the data file as the game's bytes (read from the archive in place) up to the
// game's end, then each mod file the kept chunk lines name, 4 KB aligned, read from the mod's file (kept open, in a
// way that still lets the mod be updated or removed: plat_file_open_shared) or from memory when patched. The overlay
// is built at the first ask for any map or collision file and kept for the run: the game holds header offsets, so
// pieces that change while it runs apply at the next start (map_overlay_changed).
//
// Adding: a table that grows is copied whole to the end of the header with its new entries and its count and offset
// words repointed (the game's copy stays in place, unused). The three texture tables grow together: an add to
// "texture" adds the same entry to texture2 and texture3.
//
// Growing the navmesh grid: enemies path, and a map jump finishes loading, only where a cell of a navmesh grid names a
// tile. Grid 0 covers 81 x 81 cells of 300 m from (-12 km, -12 km); a mod with land past it grows the grid east and
// south with a grow line. The built grid has the most columns and the most rows any used mod asks for (none fewer than
// the game's, at most 255 x 255, our own cap that keeps a cell's number under 0xffff):
// its cell table goes to the header's end, each of the game's cells at its own column and row and the new ones 0 (no
// navmesh), and the grid entry's size and far corner follow. Grid 0's two long-range tables (header words 6/7 list them
// per grid) hold a u16 per cell too: each is copied whole to the end with that array rebuilt the same way (new cells 0,
// no long-range entry) and its other arrays as they are. A mod's cells0 entry N is (N % cols, N / cols) of the grid
// its grow line names, or of the game's grid without one, so mods that ask for different sizes still name the same
// cells. Grids 1 and 2 (small ones of their own) don't grow. In the game's grid a cell has a long-range entry exactly
// when it has a tile; a mod's tile in a new cell has none, a pairing the game's own data never has (what the long-range
// entries are for is not traced). Grid 0's size, tile, corners and cell table belong to one mod, as an entry does: the
// lower mod's grow line (with its cells0 lines) or its lines setting them are left out (nav_owner).
//
// Collision: a region's collision is map/mapcoli/<name>.wihkar, a '1RAS' archive whose first entry is a Havok
// tagfile (sections SDKV, DATA, TYPE, INDX: the data as a memory image, its items (type, offset, count) and patch
// lists (the data offsets of pointer fields, which hold item numbers)). A mod that adds land adds static bodies, and
// one that reshapes land changes the game's; its pieces name them with
//   made-from mapcoli/<name> <size> <xxh64>                the game's collision file they were made against
//   bodies mapcoli/<name> <file> <size>                    the bodies the mod adds to it or changes in it
// <file> (written by tools/map_pieces.py from the mod's whole collision file): 'XCXB', 2 or 3, then u32s: the body
// array's item, its element size, the added bodies' count, the new items' count, the pointer fields' count, the tail's
// size, the changed game bodies' count (version 3: and the size of their runs); then the added body records, the
// changed game bodies' numbers and their records (version 3: per changed body the runs of bytes it changes, u32 count,
// then u16 offset, u16 length and the bytes padded to 4, written over the player's own record at load, so no game
// record is shipped),
// the new items (type | flags << 24, region 0 or 1, offset, count), the pointer fields (patch type, region, offset,
// item: bit 31 set for one of the file's new items), and the tail (the bodies' shapes, whose pointer fields name game
// items or the file's new items). Region 0 is the added records, 1 the tail, 2 the changed game bodies' records (a
// pointer field there is one the game's patch lists already hold). A changed game body (moved, turned, pointed at a new
// shape, or moved out of the world to take it away) replaces the game's record whole; two mods that change one belong
// to the higher one, like map entries. The file is built in memory with the map, at the first ask for any map or
// collision file: the body array grows by every used mod's bodies, top mod first, and each mod's tail goes to the end
// of the data. Added bodies never clash, so a mod keeps all of them; a collision file no used mod adds bodies to or
// changes bodies in (or places models with collision in: ma00a_grd) isn't claimed (a mod's whole copy of it loads as
// before). The type numbers of a file's items and
// pointer fields are taken as written (tools/map_pieces.py takes them from the mod's file, whose type table must be the
// game's); the checks cover sizes, offsets, item numbers and the game's patch lists.
//
// Known and not known: every chunk pointer of the game's map header (16,101 of them) lies in one of the tables below,
// found by checking each (offset, size) pair against the data file's chunks. What the tables named by their header
// words (t10 ... t49) hold is not known; their entries are changed like any other. The third texture table differs
// from the first two in a few entries; which copy the game reads when is not traced, so a mod changes each it means
// to. The game reaches the four map files only by path, through the archive's declined list (romfs_mods.c,
// romfs_mod_declines), as for any mod file.
#include "map_overlay.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>

#include "file_patch.h"
#include "fs.h"
#include "host.h"
#include "map_ground.h"
#include "map_place.h"
#include "map_place_coli.h"
#include "mod_zip.h"
#include "platform/platform.h"
#include "romfs_mods.h"

#define MAP "ma9990"
#define PIECES_DIR "romfs/map/" MAP ".pieces"
#define NH 65536                    // open served files (romfs.c allows as many)
#define MAX_HEADER (64u << 20)
#define MAX_PIECES_TXT (16u << 20)
#define DATA_ALIGN 4096u
#define MAX_LINES 256               // Mods tab lines; more are counted in a last line
#define MAX_COLI 8                  // collision files served (and named by one mod)
#define MAX_COLI_FILE (256u << 20)  // a collision file, the game's or built
#define COLI_NAME 33                // a collision file's name: 1 to 32 of [a-z0-9_]
#define COLI_HEAD 36                // a bodies file's header
#define MAX_PLACES 4096             // placements, all mods together
#define MAX_SITES 16                // sites and grounds, all mods together: each holds its built chunks in memory
#define MAX_SITE_BYTES (512u << 20) // their built chunks, all together (a game group's chunk is at most ~10 MB)
#define SITE_REACH 3000.0           // placements of one group within this of a site's first one (x and z) share its clone
#define MAX_CHUNK (256u << 20)      // a group chunk read to place models in it (unpacked)
#define MAX_PACKED (MAX_CHUNK + (MAX_CHUNK >> 12))   // ... and packed (stored blocks add 5 bytes in 65535)
#define NAV_GROW_MAX 255            // a grown navmesh grid's columns or rows (255 x 300 m = 76.5 km): our own cap,
                                    // well past what a region needs, that keeps every cell's number under 0xffff

enum { F_MAP, F_NAV, NFILE };
static const char *const hd_name[NFILE] = {"wismhd", "winvhe"};
static const char *const hd_key[NFILE] = {"map/" MAP ".wismhd", "map/" MAP ".winvhe"};
static const char *const da_key[NFILE] = {"map/" MAP ".wismda", "map/" MAP ".winvda"};

// ---- the header tables
// K_WORDS: count at header word a, offset at word b. K_DESC: descriptor a of the list whose offset is header word b
// (16 bytes each: index, tag, count, offset). K_CELLS: the cell table of navmesh grid a (grid entry word 9 offset,
// word 10 count), u16 per cell (1-based tile entry, 0 = no nav).
enum { K_WORDS, K_DESC, K_CELLS };
typedef struct { const char *name; uint8_t file, kind, grows; int8_t link; uint16_t esize, a, b; } Table;
static const Table tables[] = {
    {"terrain", F_MAP, K_WORDS, 1, -1, 76, 6, 7},      // terrain sets; chunk at +52
    {"group", F_MAP, K_WORDS, 1, -1, 64, 8, 9},        // prop model groups; chunk at +52
    {"t10", F_MAP, K_WORDS, 1, -1, 88, 10, 11},
    {"t12", F_MAP, K_WORDS, 1, -1, 60, 12, 13},        // chunk at +52
    {"propvd", F_MAP, K_WORDS, 1, -1, 8, 20, 21},      // prop vertex data (offset, size); shared map-wide
    {"texture", F_MAP, K_WORDS, 1, -1, 20, 22, 23},    // global textures: mid chunk, mid size, full chunk, full size, flags
    {"t25", F_MAP, K_WORDS, 1, -1, 60, 25, 26},        // chunk at +52
    {"placement", F_MAP, K_WORDS, 1, -1, 8, 27, 28},   // prop placement chunks
    {"t29", F_MAP, K_WORDS, 1, -1, 8, 29, 30},
    {"light", F_MAP, K_WORDS, 1, -1, 56, 34, 35},      // lighting areas; chunk at +24
    {"t36", F_MAP, K_WORDS, 1, -1, 8, 36, 37},
    {"t44", F_MAP, K_WORDS, 1, -1, 8, 44, 45},
    {"t46", F_MAP, K_WORDS, 1, -1, 72, 46, 47},        // chunk at +40
    {"t49", F_MAP, K_WORDS, 1, -1, 8, 49, 50},
    {"terrainvd", F_MAP, K_WORDS, 1, -1, 8, 51, 52},   // terrain vertex data
    {"texture2", F_MAP, K_DESC, 0, 5, 20, 0, 56},      // texture table copies 2 and 3 (copy 3 differs in places)
    {"texture3", F_MAP, K_DESC, 0, 5, 20, 1, 56},
    {"tile", F_NAV, K_WORDS, 1, -1, 16, 3, 2},         // nav tiles: 3, data offset, length, second part offset
    {"grid", F_NAV, K_WORDS, 0, -1, 64, 5, 4},
    {"cells0", F_NAV, K_CELLS, 0, -1, 2, 0, 0},
    {"cells1", F_NAV, K_CELLS, 0, -1, 2, 1, 0},
    {"cells2", F_NAV, K_CELLS, 0, -1, 2, 2, 0},
};
#define NTABLE ((int)(sizeof tables / sizeof tables[0]))
#define GRID_TABLE 18
#define CELLS0_TABLE 19

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static int table_named(const char *name, int file) {
    for (int t = 0; t < NTABLE; t++)
        if (tables[t].file == file && !strcmp(tables[t].name, name)) return t;
    return -1;
}

// Where the table's count and offset words are in header h (n bytes); 0 when they are outside it.
static int table_words(const uint8_t *h, uint64_t n, int t, uint64_t *cw, uint64_t *ow) {
    const Table *T = &tables[t];
    if (T->kind == K_WORDS) {
        *cw = 4ull * T->a;
        *ow = 4ull * T->b;
    } else if (T->kind == K_DESC) {
        if (4ull * T->b + 4 > n) return 0;
        uint64_t d = rd32(h + 4ull * T->b) + 16ull * T->a;
        *cw = d + 8;
        *ow = d + 12;
    } else {
        uint64_t gc, go;
        if (!table_words(h, n, GRID_TABLE, &gc, &go) || go + 4 > n || gc + 4 > n) return 0;
        if (T->a >= rd32(h + gc)) return 0;
        uint64_t g = rd32(h + go) + 64ull * T->a;
        *cw = g + 40;
        *ow = g + 36;
    }
    return *cw + 4 <= n && *ow + 4 <= n;
}

// The table's entry count and offset; 0 when it doesn't fit in the header.
static int table_at(const uint8_t *h, uint64_t n, int t, uint32_t *count, uint32_t *off) {
    uint64_t cw, ow;
    if (!table_words(h, n, t, &cw, &ow)) return 0;
    *count = rd32(h + cw);
    *off = rd32(h + ow);
    return (uint64_t)*off + (uint64_t)*count * tables[t].esize <= n;
}

// ---- XXH64, seed 0 (the archive's path hash, and the made-from check), after the xxHash specification
#define P1 0x9E3779B185EBCA87ull
#define P2 0xC2B2AE3D27D4EB4Full
#define P3 0x165667B19E3779F9ull
#define P4 0x85EBCA77C2B2AE63ull
#define P5 0x27D4EB2F165667C5ull
static uint64_t rotl(uint64_t x, int r) { return (x << r) | (x >> (64 - r)); }
static uint64_t round64(uint64_t acc, uint64_t in) { return rotl(acc + in * P2, 31) * P1; }
static uint64_t merge64(uint64_t h, uint64_t v) { return (h ^ round64(0, v)) * P1 + P4; }
static uint64_t xxh64(const uint8_t *d, size_t n) {
    size_t i = 0;
    uint64_t h;
    if (n >= 32) {
        uint64_t v[4] = {P1 + P2, P2, 0, (uint64_t)0 - P1};
        for (; i + 32 <= n; i += 32)
            for (int k = 0; k < 4; k++) v[k] = round64(v[k], rd64(d + i + 8 * k));
        h = rotl(v[0], 1) + rotl(v[1], 7) + rotl(v[2], 12) + rotl(v[3], 18);
        for (int k = 0; k < 4; k++) h = merge64(h, v[k]);
    } else {
        h = P5;
    }
    h += n;
    for (; i + 8 <= n; i += 8) h = rotl(h ^ round64(0, rd64(d + i)), 27) * P1 + P4;
    if (i + 4 <= n) {
        h = rotl(h ^ (uint64_t)rd32(d + i) * P1, 23) * P2 + P3;
        i += 4;
    }
    for (; i < n; i++) h = rotl(h ^ d[i] * P5, 11) * P1;
    h ^= h >> 33;
    h *= P2;
    h ^= h >> 29;
    h *= P3;
    return h ^ (h >> 32);
}

// ---- the game's copy, from its archive: sts.arh holds 'arh2', the entry count, the alignment and a 0, then per entry
// the XXH64 of its path ("/map/ma9990.wismhd"), its stored size and its unpacked size (0: stored as is); the entries'
// data follows each other in sts.ard, each at a multiple of the alignment. A packed entry is an xbc1 chunk of type 3
// (zstd).
static uint64_t ard_h;            // a RomFS handle of sts.ard, kept open for the data reads

static uint32_t rom_handle(const char *name, uint64_t *h) {
    char path[256];
    snprintf(path, sizeof path, "%s:/%s", romfs_mount_name(), name);
    return romfs_open(h, path, FS_OPEN_READ);
}

static uint8_t *rom_read_all(const char *name, uint64_t *n) {
    uint64_t h;
    if (rom_handle(name, &h)) return NULL;
    int64_t size = 0;
    uint8_t *p = NULL;
    uint64_t got = 0;
    if (!romfs_size(&size, h) && size > 0 && size < (1ll << 31) && (p = malloc((size_t)size)) &&
        (romfs_read(&got, h, 0, p, (uint64_t)size) || got != (uint64_t)size)) {
        free(p);
        p = NULL;
    }
    romfs_close(h);
    if (p) *n = (uint64_t)size;
    return p;
}

// Where key's stored bytes are in sts.ard and how many; 0 when the archive has no such entry.
static int arh_find(const uint8_t *arh, uint64_t n, const char *key, uint64_t *at, uint32_t *stored, uint32_t *unpacked) {
    if (n < 16 || memcmp(arh, "arh2", 4)) return 0;
    uint32_t count = rd32(arh + 4), align = rd32(arh + 8);
    if (!align || (align & (align - 1)) || 16 + 16ull * count > n) return 0;
    char path[128];
    int len = snprintf(path, sizeof path, "/%s", key);
    uint64_t want = xxh64((const uint8_t *)path, (size_t)len), off = 0;
    for (uint32_t k = 0; k < count; k++) {
        const uint8_t *e = arh + 16 + 16ull * k;
        uint32_t s = rd32(e + 8);
        if (rd64(e) == want) {
            *at = off;
            *stored = s;
            *unpacked = rd32(e + 12);
            return 1;
        }
        off += (s + (uint64_t)align - 1) & ~(uint64_t)(align - 1);
    }
    return 0;
}

static uint8_t *ard_read(uint64_t at, uint64_t n) {
    uint8_t *p = malloc(n ? n : 1);
    uint64_t got = 0;
    if (p && (romfs_read(&got, ard_h, (int64_t)at, p, n) || got != n)) {
        free(p);
        p = NULL;
    }
    return p;
}

// The archive's entry for key, unpacked when it is an xbc1 chunk; NULL on failure or past max bytes.
static uint8_t *archive_file(const uint8_t *arh, uint64_t an, const char *key, uint64_t max, uint64_t *n) {
    uint64_t at;
    uint32_t stored, un;
    if (!arh_find(arh, an, key, &at, &stored, &un) || stored > max) return NULL;
    uint8_t *p = ard_read(at, stored);
    if (!p || stored < 48 || memcmp(p, "xbc1", 4)) {   // stored as is
        *n = stored;
        return p;
    }
    uint32_t type = rd32(p + 4), size = rd32(p + 8), packed = rd32(p + 12);
    uint8_t *out = type == 3 && packed <= stored - 48 && size <= max ? malloc(size ? size : 1) : NULL;
    size_t r = out ? ZSTD_decompress(out, size, p + 48, packed) : 0;
    free(p);
    if (!out || ZSTD_isError(r) || r != size) {
        free(out);
        return NULL;
    }
    *n = size;
    return out;
}

// ---- pieces
enum { OP_SET, OP_CHUNK, OP_FIX };
enum { PIECE_SHUT, PIECE_OPENING, PIECE_OPEN, PIECE_GONE };   // Piece.state
typedef struct {
    uint8_t op, file, width, ref;     // ref: the value is the index of an entry (vtable, ventry) plus bias
    int16_t table, vtable;
    int64_t entry, ventry;            // >= 0 a game number; < 0: added name -1 - k of the mod
    uint32_t at, line;
    uint64_t value, size;             // set's value (or bias); chunk's size word; fix's recorded number
    int path;                         // chunk, fix: the mod's file
    int kept;
} Op;
typedef struct { int16_t table; char name[48]; uint32_t index; } Added;
// A place line: a prop of a group entry (the game's or an added one of the mod) set down at a spot; coli: 1 + the
// mod's use (Mod.coli) of the collision file its collision is copied from, 0 for none.
typedef struct { int64_t entry; MapPlace p; uint32_t line; int coli; } Place;
// A ground line: ground file path at pos, drawn with a material of a group entry (as Place's).
typedef struct { int64_t entry; uint32_t material, line; int path; float pos[3]; } Ground;
// A file a mod's lines name: where it is, what check_files found, and how it is served.
typedef struct {
    char name[200];                   // as pieces.txt names it
    char host[1400];                  // found (case-insensitively, as romfs_mods.c finds mod files)
    PlatFile *f;                      // open (plat_file_open_shared) while the mod's pieces are used: at start when
                                      // its bytes are looked at then (eager), else after the build (piece_file)
    int state;                        // PIECE_*: f's state, for the loader threads' first reads (piece_file)
    uint8_t eager;                    // a map chunk, a fix target, a bodies or ground file: opened and checked at start
    uint8_t tries;                    // opens that failed (piece_file gives up after PIECE_TRIES)
    uint64_t retry_ns;                // after a failed open: no new try before this time (plat_now_ns)
    uint64_t listed_size;             // its size and date in the folder's listing, for map_overlay_changed
    int64_t listed_time;
    uint64_t len, un;                 // its length; an xbc1 chunk's unpacked size (0: not an xbc1 chunk)
    int64_t time;                     // its last write, for map_overlay_changed
    uint8_t xbc1, zlib, need_fix;     // an xbc1 chunk; of type 1 (zlib); its fix lines change it
    uint32_t ground_chunks;           // a ground file: the vertex data chunks it is built into, and their size at 32
    uint64_t ground_size;             // bytes a vertex (check_files)
    uint8_t missing;                  // not found (host: where it was looked for)
    uint8_t *mem;                     // the file with its fix lines applied (need_fix), served from memory
    uint64_t mem_n;
    uint64_t placed[NFILE];           // offset + 1 in each data file (0: not placed)
} Piece;
// A collision file a mod adds bodies to or changes bodies in (see "Collision"): its lines and its bodies file, read
// whole by check_files.
typedef struct {
    char name[COLI_NAME];             // map/mapcoli/<name>.wihkar
    uint8_t made, has;                // a made-from line; a bodies line (or, for Mod.pcoli, bodies built for it)
    uint8_t placed;                   // a place line copies collision from it
    uint8_t tail_align;               // its tail's alignment in the built file (0: 16; place_coli's: 64)
    uint64_t made_size, made_hash, want;
    int path;                         // the bodies file
    uint32_t line;
    uint8_t *raw;                     // the bodies file
    uint32_t array, esize, count, nitems, nptrs, tail, nover;
    int over_kept;                    // changed game bodies it keeps (coli_build)
    const uint8_t *recs, *over_idx, *over_recs, *items, *ptrs, *tailp;
    const uint8_t *runs;              // version 3: the changed bodies' runs (over_recs is built from them: over_buf)
    uint8_t *over_buf;
} ColiUse;
typedef struct {
    char id[65];
    char dir[1100];                   // its pieces folder
    char txt[1200];                   // its pieces.txt
    ColiUse coli[MAX_COLI];
    int ncoli;
    ColiUse pcoli;                    // the collision of its placed models, built into MAP_COLI_TARGET (place_coli)
    Op *ops;
    int nops, ops_cap;
    Added *adds;
    int nadds, adds_cap;
    Piece *paths;
    int npaths, paths_cap;
    Place *places;
    int nplaces, places_cap;
    Ground *grounds;
    int ngrounds, grounds_cap;
    int64_t pieces_size, pieces_time; // of pieces.txt, for map_overlay_changed
    uint8_t uses[NFILE];              // its lines change header f (and so its data file)
    int kept, lost;                   // entries
    int used;                         // its pieces are in the overlay
    char why[240];                    // left out: why
    uint32_t grow_cols, grow_rows;    // its grow line: navmesh grid 0's size its cells0 entries are numbered in
    uint8_t nav_lost;                 // nav_owner: lines of this mod left out over grid 0's built fields
} Mod;

// A segment of a served data file after the game's bytes.
typedef struct { uint64_t off, len; Piece *x; const uint8_t *mem; } Seg;   // x: read through piece_file
typedef struct {
    uint8_t *hd;
    uint64_t hd_n, game_n, game_at;   // game data size and its place in sts.ard
    Seg *seg;
    int nseg, seg_cap;
    uint64_t da_n;
    uint64_t hd_hash;
} Served;

// A collision file a mod adds bodies to or changes: the game's copy (where its parts are) and the one served.
typedef struct {
    char name[COLI_NAME];
    uint8_t *game;
    uint64_t game_n, game_hash;
    int bad;                          // the game's copy is missing or not a layout this file reads
    uint32_t nent, ent_off[64], ent_size[64];   // the 1RAS archive's entries; entry 0 is the tagfile
    uint32_t top_flags, data_flags, indx_flags, item_flags, ptch_flags;
    uint64_t sdkv_at, sdkv_n, data_at, data_n, type_at, type_n, item_at, item_n, ptch_at, ptch_n;   // in game
    uint64_t *fields;                 // the game's pointer fields, offset << 32 | patch type, in order
    uint64_t nfields;
    uint32_t array, esize;            // the body array (an item) and its element size, as the first mod says
    char first[65];                   // that mod
    uint8_t *out;
    uint64_t out_n, out_hash;
    int bodies, changed, mods;        // added bodies, changed game bodies, mods in it
} Coli;

// The placements of one group around one spot, from every used mod (top first): built into an added group entry of
// their own (dst), whose chunk is the source group's chunk (src, as the header has it after the mods' changes) with
// only these instances (runtime/map_place.c). Places never clash: each mod's are kept. A ground line is a site of its
// own: its group entry's chunk is built from the source group's and the ground file (runtime/map_ground.c), with its
// vertex data in added propvd entries of its own (vdi and the nvd - 1 after it).
typedef struct { MapPlace p; int mod; uint32_t line; int coli; } SitePlace;   // a placement, its mod, line, Place.coli
#define SITE_MODS 4                   // mods a site's log line names (then "and N more")
typedef struct {
    uint32_t src, dst;
    float x, z;                       // the first placement's spot
    SitePlace *p;
    int np, cap;
    int mods[SITE_MODS], nmods_in, last;   // mods placing here (the first few, and how many), for the log; the latest
    uint8_t *mem;                     // the built chunk (xbc1), served from memory
    uint64_t mem_n;
    int ground;                       // 1 + the ground line (mods[last].grounds) this is, 0 for placements
    uint32_t vdi, nvd;                // a ground's vertex data entries
    MapGroundData *vmem;              // and their built chunks (xbc1), nvd of them
} Site;
static Site *sites;
static int nsites, sites_cap;
static uint8_t *site_empty;           // the chunk (xbc1) of the sites that draw nothing, shared (place_sites)
// A placement made whose collision is wanted (place_sites), for place_coli.
typedef struct { int mod; uint32_t line, group; int coli; MapPlace p; MapPlaceSource s; } ColiReq;
static ColiReq *creqs;
static int ncreqs, creqs_cap;

static PlatMutex lock = PLAT_MUTEX_INIT;
static volatile int state;            // 0 not built, 1 on, -1 off
static int map_on;                    // the map files are served (some used mod changes the map)
static int map_changed[NFILE];        // which pairs (header and data) a used mod changes: only those are served
static Served served[NFILE];
static Coli colis[MAX_COLI];
static int ncolis;
static Mod *mods;
static int nmods;
static struct { char *text; uint8_t left_out; } lines[MAX_LINES];
static int nlines, lines_dropped;
static char **held;                   // log lines of a build attempt that may be redone (combine), logged once it isn't
static int nheld, held_cap, holding;
static struct { uint8_t used, which; } handles[NH];   // which: as which_of (0/1 header, 2/3 data, 4+ collision)

static char **grow_ptrs(char **p, int *cap, int n) {
    if (n < *cap) return p;
    int c = *cap ? *cap * 2 : 16;
    char **q = realloc(p, (size_t)c * sizeof *q);
    if (q) *cap = c;
    return q;
}

// A line for the log and the Mods tab (the log line waits while a build attempt may be redone: held); left_out: a change, a mod or a file not used (the tab shows it orange).
static void say(int left_out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(int left_out, const char *fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    char **q = holding ? grow_ptrs(held, &held_cap, nheld) : NULL, *h = q ? strdup(buf) : NULL;
    if (q) held = q;
    if (h) held[nheld++] = h;
    else rt_log("map pieces: %s", buf);
    if (nlines < MAX_LINES - 1 && (lines[nlines].text = strdup(buf))) lines[nlines++].left_out = (uint8_t)left_out;
    else lines_dropped++;
}
static void lines_back_to(int n, int dropped, int nh) {   // forgets the lines of a build attempt that was redone
    while (nlines > n) free(lines[--nlines].text);
    while (nheld > nh) free(held[--nheld]);
    lines_dropped = dropped;
}
static void held_log(void) {   // the final attempt's lines go to the log, in order
    for (int i = 0; i < nheld; i++) {
        rt_log("map pieces: %s", held[i]);
        free(held[i]);
    }
    free(held);
    held = NULL;
    nheld = held_cap = holding = 0;
}

static void *grow(void *p, int *cap, int n, size_t each) {
    if (n < *cap) return p;
    int c = *cap ? *cap * 2 : 16;
    void *q = realloc(p, (size_t)c * each);
    if (q) *cap = c;
    return q;
}

// A decimal number (digits only: no sign, no hex, no octal), as tools/map_pieces.py reads them.
static int number(const char *s, uint64_t *v) {
    if (!*s || strlen(s) > 19) return 0;
    uint64_t x = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return 0;
        x = x * 10 + (uint64_t)(*s - '0');
    }
    *v = x;
    return 1;
}
// A plain decimal number with an optional sign and fraction (no exponent, no inf/nan), at most 1,000,000 in size.
static int real(const char *s, float *v) {
    const char *p = s + (*s == '-' || *s == '+');
    int digits = 0, dot = 0;
    for (; *p; p++) {
        if (*p == '.' && !dot) dot = 1;
        else if (*p >= '0' && *p <= '9') digits++;
        else return 0;
    }
    if (!digits || digits > 16) return 0;
    double d = strtod(s, NULL);
    if (!(d >= -1e6 && d <= 1e6)) return 0;
    *v = (float)d;
    return 1;
}

static int hex64(const char *s, uint64_t *v) {   // exactly 16 hex digits
    if (strlen(s) != 16) return 0;
    uint64_t x = 0;
    for (; *s; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10
              : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (d < 0) return 0;
        x = x << 4 | (uint64_t)d;
    }
    *v = x;
    return 1;
}

// A file name a mod may give: one plain ASCII name, not ".", "..", ending in a dot or a space, holding '~' (a Windows
// short name), or a Windows device name (con, prn, aux, nul, conin$, conout$, com0-9, lpt0-9, with or without an
// extension, spaces before it dropped), so a name means the same file on every system.
static int safe_path(const char *p) {   // one file name (Setup installs the pieces folder's files, no subfolders)
    if (!*p || strchr(p, '/') || strchr(p, '~') || strlen(p) >= 200) return 0;
    for (const char *s = p; *s;) {
        const char *e = strchr(s, '/');
        size_t n = e ? (size_t)(e - s) : strlen(s);
        if (!n || (n <= 2 && s[0] == '.' && s[n - 1] == '.') || s[n - 1] == '.' || s[n - 1] == ' ') return 0;
        for (size_t i = 0; i < n; i++)
            if ((unsigned char)s[i] < 32 || (unsigned char)s[i] > 126 || strchr(":\\*?\"<>|", s[i])) return 0;
        size_t stem = 0;
        while (stem < n && s[stem] != '.') stem++;
        while (stem && s[stem - 1] == ' ') stem--;   // Windows drops spaces before the extension: "con .bin" is con
        char low[8] = "";
        if (stem <= 7) {
            for (size_t i = 0; i < stem; i++) low[i] = (char)tolower((unsigned char)s[i]);
            low[stem] = 0;
            static const char *const dev[] = {"con", "prn", "aux", "nul", "conin$", "conout$"};
            for (int i = 0; i < 6; i++)
                if (!strcmp(low, dev[i])) return 0;
            if (stem == 4 && (!strncmp(low, "com", 3) || !strncmp(low, "lpt", 3)) && low[3] >= '0' && low[3] <= '9')
                return 0;
        }
        if (!e) break;
        s = e + 1;
    }
    return 1;
}
static int safe_name(const char *s) {   // an added entry's name: [A-Za-z0-9_.-], 1 to 47 characters
    size_t n = strlen(s);
    if (!n || n >= 48) return 0;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && !strchr("_.-", *s)) return 0;
    return 1;
}

// base/rel found with each name of rel matched case-insensitively when the exact name isn't there (romfs_mods.c keys
// mod files by lowercase path, so a mod folder named with other case works there; this matches it on Linux too).
typedef struct { const char *want; size_t n; char found[260]; } CiFind;
static int ci_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind;
    (void)size;
    CiFind *c = ctx;
    if (strlen(name) != c->n) return 1;
    for (size_t i = 0; i < c->n; i++)
        if (tolower((unsigned char)name[i]) != tolower((unsigned char)c->want[i])) return 1;
    snprintf(c->found, sizeof c->found, "%s", name);
    return 0;
}
// base/rel found case-insensitively into out; 0 when a part is missing. kind (may be NULL): what the last part is
// (plat_fs_kind), looked at once.
static int find_ci(const char *base, const char *rel, char *out, size_t cap, int *kind) {
    if ((size_t)snprintf(out, cap, "%s", base) >= cap) return 0;
    int k = PLAT_FS_DIR;
    for (const char *s = rel; *s;) {
        const char *e = strchr(s, '/');
        size_t n = e ? (size_t)(e - s) : strlen(s), len = strlen(out);
        if (len + n + 2 > cap || n >= 260) return 0;
        out[len] = '/';
        memcpy(out + len + 1, s, n);
        out[len + 1 + n] = 0;
        if ((k = plat_fs_kind(out)) == PLAT_FS_MISSING) {
            CiFind c = {s, n, ""};
            out[len] = 0;
            plat_fs_list(out, ci_entry, &c);
            if (!c.found[0]) return 0;
            snprintf(out + len, cap - len, "/%s", c.found);
            k = plat_fs_kind(out);
        }
        if (!e) break;
        s = e + 1;
    }
    if (kind) *kind = k;
    return 1;
}

static int path_of(Mod *m, const char *p) {
    for (int i = 0; i < m->npaths; i++)
        if (!strcmp(m->paths[i].name, p)) return i;
    void *q = grow(m->paths, &m->paths_cap, m->npaths, sizeof *m->paths);
    if (!q) return -1;
    m->paths = q;
    memset(&m->paths[m->npaths], 0, sizeof m->paths[0]);
    snprintf(m->paths[m->npaths].name, sizeof m->paths[0].name, "%s", p);
    return m->npaths++;
}

static int add_of(const Mod *m, int table, const char *name) {
    if (tables[table].link >= 0) table = tables[table].link;   // texture2/3 share texture's added names
    for (int i = 0; i < m->nadds; i++)
        if (m->adds[i].table == table && !strcmp(m->adds[i].name, name)) return i;
    return -1;
}

// "<n>" or "+<name>" (an added entry of the mod's); 0 when neither.
static int entry_ref(const Mod *m, int table, const char *s, int64_t *e) {
    uint64_t v;
    if (*s == '+') {
        int k = add_of(m, table, s + 1);
        if (k < 0) return 0;
        *e = -1 - (int64_t)k;
        return 1;
    }
    if (!number(s, &v) || v > 0x7fffffff) return 0;
    *e = (int64_t)v;
    return 1;
}

static int width_of(const char *s) {
    return !strcmp(s, "u8") ? 1 : !strcmp(s, "u16") ? 2 : !strcmp(s, "u32") ? 4 : 0;
}

static int file_of(const char *s) {
    for (int f = 0; f < NFILE; f++)
        if (!strcmp(s, hd_name[f])) return f;
    return -1;
}

// The mod's use of collision file "mapcoli/<name>" (s), made on first sight; NULL for a name that isn't 1 to 32 of
// [a-z0-9_] (as the archive keys its files) or past MAX_COLI files.
static ColiUse *coli_use(Mod *m, const char *s) {
    if (strncmp(s, "mapcoli/", 8)) return NULL;
    s += 8;
    size_t n = strlen(s);
    if (!n || n >= COLI_NAME || strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789_") != n) return NULL;
    for (int c = 0; c < m->ncoli; c++)
        if (!strcmp(m->coli[c].name, s)) return &m->coli[c];
    if (m->ncoli == MAX_COLI) return NULL;
    ColiUse *u = &m->coli[m->ncoli++];
    memset(u, 0, sizeof *u);
    memcpy(u->name, s, n + 1);
    return u;
}

// Splits line at spaces, tabs and carriage returns into at most cap tokens; the count, or cap + 1 when there are more.
static int tokens(char *line, char **tok, int cap) {
    int n = 0;
    for (char *s = line;;) {
        s += strspn(s, " \t\r");
        if (!*s) return n;
        if (n == cap) return cap + 1;
        tok[n++] = s;
        s += strcspn(s, " \t\r");
        if (*s) *s++ = 0;
    }
}

// Parses pieces.txt of m; 0 with m->why set on the first bad line. Every header the mod changes needs its made-from
// line, so pieces made for another game version never land on the wrong entries.
static int parse(Mod *m, char *text, const uint64_t *gn, const uint64_t *gh_hash) {
    int lineno = 0, first = 1, made[NFILE] = {0};
    uint8_t *uses = m->uses;
    for (char *p = text, *next; p && *p; p = next) {
        next = strchr(p, '\n');
        if (next) *next++ = 0;
        lineno++;
        char *hash = strchr(p, '#');
        if (hash) *hash = 0;
        char *tok[14];
        int nt = tokens(p, tok, 14);
        if (!nt) continue;
#define BAD(...)                                                                                          \
    do {                                                                                                  \
        char w_[160];                                                                                     \
        snprintf(w_, sizeof w_, __VA_ARGS__);                                                             \
        snprintf(m->why, sizeof m->why, "pieces.txt line %d: %s", lineno, w_);                            \
        return 0;                                                                                         \
    } while (0)
        if (first) {
            if (nt != 2 || strcmp(tok[0], "xcx-map-pieces")) BAD("not \"xcx-map-pieces 1\"");
            if (strcmp(tok[1], "1")) BAD("map pieces of a newer format (version %.20s); this build reads version 1", tok[1]);
            first = 0;
            continue;
        }
        if (!strcmp(tok[0], "made-from") && nt == 4 && !strncmp(tok[1], "mapcoli/", 8)) {
            uint64_t size, h;
            ColiUse *u = coli_use(m, tok[1]);
            if (!u) BAD("collision file %.48s: a name of [a-z0-9_], and at most %d files", tok[1], MAX_COLI);
            if (!number(tok[2], &size) || !hex64(tok[3], &h)) BAD("made-from mapcoli/<name> <size> <xxh64>");
            if (u->made) BAD("a second made-from line for %.48s", tok[1]);
            u->made = 1;
            u->made_size = size;
            u->made_hash = h;
            continue;
        }
        if (!strcmp(tok[0], "bodies")) {
            ColiUse *u = nt == 4 ? coli_use(m, tok[1]) : NULL;
            uint64_t size;
            if (!u || !safe_path(tok[2]) || !number(tok[3], &size)) BAD("bodies mapcoli/<name> <file> <size>");
            if (u->has) BAD("a second bodies line for %.48s", tok[1]);
            if ((u->path = path_of(m, tok[2])) < 0) BAD("out of memory");
            u->has = 1;
            u->want = size;
            u->line = (uint32_t)lineno;
            continue;
        }
        if (!strcmp(tok[0], "made-from")) {
            int f = nt == 4 ? file_of(tok[1]) : -1;
            uint64_t size, h;
            if (f < 0 || !number(tok[2], &size) || !hex64(tok[3], &h)) BAD("made-from <hd> <size> <xxh64>");
            if (size != gn[f] || h != gh_hash[f])
                BAD("made for another game version (its %s differs from this game's)", hd_name[f]);
            made[f] = 1;
            continue;
        }
        if (!strcmp(tok[0], "grow")) {
            uint64_t c, r;
            if (nt != 6 || strcmp(tok[1], "winvhe") || strcmp(tok[2], "grid") || !number(tok[4], &c) ||
                !number(tok[5], &r))
                BAD("grow winvhe grid 0 <cols> <rows>");
            if (strcmp(tok[3], "0")) BAD("only navmesh grid 0 grows");
            if (!c || !r || c > NAV_GROW_MAX || r > NAV_GROW_MAX) BAD("grid size: 1 to %d columns and rows", NAV_GROW_MAX);
            if (m->grow_cols) BAD("a second grow line");
            m->grow_cols = (uint32_t)c;
            m->grow_rows = (uint32_t)r;
            uses[F_NAV] = 1;
            continue;
        }
        if (!strcmp(tok[0], "add")) {
            int f = nt == 4 ? file_of(tok[1]) : -1, t = f >= 0 ? table_named(tok[2], f) : -1;
            if (t < 0 || !tables[t].grows) BAD("add <hd> <table> <name>: no such table, or one that can't grow");
            if (!safe_name(tok[3]) || add_of(m, t, tok[3]) >= 0) BAD("added name: [A-Za-z0-9_.-], under 48, once");
            void *q = grow(m->adds, &m->adds_cap, m->nadds, sizeof *m->adds);
            if (!q) BAD("out of memory");
            m->adds = q;
            m->adds[m->nadds] = (Added){(int16_t)t, "", 0};
            snprintf(m->adds[m->nadds].name, sizeof m->adds[0].name, "%s", tok[3]);
            m->nadds++;
            uses[f] = 1;
            continue;
        }
        if (!strcmp(tok[0], "place")) {
            // place wismhd group <entry> <prop> <x> <y> <z> <yaw> <scale> <base|origin> [coli <name>]
            Place q = {0};
            uint64_t prop;
            float v[5];
            int ok = (nt == 11 || (nt == 13 && !strcmp(tok[11], "coli"))) && file_of(tok[1]) == F_MAP &&
                     !strcmp(tok[2], "group") && entry_ref(m, table_named("group", F_MAP), tok[3], &q.entry) &&
                     number(tok[4], &prop) && prop <= 0xffff && (!strcmp(tok[10], "base") || !strcmp(tok[10], "origin"));
            for (int k = 0; ok && k < 5; k++) ok = real(tok[5 + k], &v[k]);
            if (!ok)
                BAD("place wismhd group <entry> <prop> <x> <y> <z> <yaw> <scale> <base|origin> [coli <name>] (numbers "
                    "like -5200.5)");
            if (!(v[4] >= 0.01f && v[4] <= 100.0f)) BAD("place: scale %.20s outside 0.01 to 100", tok[9]);
            if (nt == 13) {   // the collision file the prop's collision is in, a game group's (whose instance it is)
                char cn[8 + COLI_NAME + 8];
                snprintf(cn, sizeof cn, "mapcoli/%.40s", tok[12]);
                ColiUse *u = coli_use(m, cn);
                if (!u) BAD("place: coli %.40s: a name of [a-z0-9_], and at most %d files", tok[12], MAX_COLI);
                if (q.entry < 0) BAD("place: coli copies a game group's collision; %.48s is an added group", tok[3]);
                u->placed = 1;
                q.coli = (int)(u - m->coli) + 1;
            }
            q.p = (MapPlace){(uint32_t)prop, {v[0], v[1], v[2]}, v[3], v[4], (uint8_t)(tok[10][0] == 'b')};
            q.line = (uint32_t)lineno;
            void *g = grow(m->places, &m->places_cap, m->nplaces, sizeof *m->places);
            if (!g) BAD("out of memory");
            m->places = g;
            m->places[m->nplaces++] = q;
            uses[F_MAP] = 1;
            continue;
        }
        if (!strcmp(tok[0], "ground")) {
            // ground wismhd group <entry> <material> <file> <x> <y> <z>
            Ground q = {0};
            uint64_t mat;
            int ok = nt == 9 && file_of(tok[1]) == F_MAP && !strcmp(tok[2], "group") &&
                     entry_ref(m, table_named("group", F_MAP), tok[3], &q.entry) && number(tok[4], &mat) &&
                     mat <= 0xffff;
            for (int k = 0; ok && k < 3; k++) ok = real(tok[6 + k], &q.pos[k]);
            if (!ok) BAD("ground wismhd group <entry> <material> <file> <x> <y> <z> (numbers like -5200.5)");
            if (!safe_path(tok[5])) BAD("file %.60s: not a plain path in the pieces folder", tok[5]);
            if (m->ngrounds == MAX_SITES) BAD("more than %d ground lines", MAX_SITES);   // (before any file is read)
            if ((q.path = path_of(m, tok[5])) < 0) BAD("out of memory");
            q.material = (uint32_t)mat;
            q.line = (uint32_t)lineno;
            void *g = grow(m->grounds, &m->grounds_cap, m->ngrounds, sizeof *m->grounds);
            if (!g) BAD("out of memory");
            m->grounds = g;
            m->grounds[m->ngrounds++] = q;
            uses[F_MAP] = 1;
            continue;
        }
        Op o = {0};
        o.line = (uint32_t)lineno;
        uint64_t v;
        if (!strcmp(tok[0], "set") || !strcmp(tok[0], "chunk")) {
            int chunk = tok[0][0] == 'c';
            if (!(nt == 7 || (nt == 8 && !chunk))) BAD("%s: wrong number of fields", tok[0]);
            int f = file_of(tok[1]), t = f >= 0 ? table_named(tok[2], f) : -1;
            if (t < 0) BAD("no table %.40s in %.10s", tok[2], tok[1]);
            o.op = chunk ? OP_CHUNK : OP_SET;
            o.file = (uint8_t)f;
            o.table = (int16_t)t;
            uses[f] = 1;
            if (!entry_ref(m, t, tok[3], &o.entry)) BAD("entry %.48s: not a number or an added name", tok[3]);
            if (!number(tok[4], &v) || v >= tables[t].esize) BAD("field %.20s outside the entry", tok[4]);
            o.at = (uint32_t)v;
            if (chunk) {
                if (o.at + 8 > tables[t].esize) BAD("the pair at %u doesn't fit in the entry", o.at);
                if (!safe_path(tok[5])) BAD("file %.60s: not a plain path in the pieces folder", tok[5]);
                if ((o.path = path_of(m, tok[5])) < 0) BAD("out of memory");
                if (!number(tok[6], &o.size) || o.size > 0xffffffffull) BAD("size %.20s", tok[6]);
            } else {
                o.width = (uint8_t)width_of(tok[5]);
                if (!o.width || o.at + o.width > tables[t].esize) BAD("width %.8s at %u", tok[5], o.at);
                if (tok[6][0] == '@') {
                    char *colon = strchr(tok[6] + 1, ':');
                    if (!colon) BAD("value %.60s: @<table>:<entry>", tok[6]);
                    *colon = 0;
                    int vt = table_named(tok[6] + 1, f);
                    if (vt < 0 || !entry_ref(m, vt, colon + 1, &o.ventry)) BAD("value: no entry %.48s", colon + 1);
                    if (tables[vt].kind == K_CELLS) BAD("value: a navmesh cell's number is not a value a field holds");
                    o.vtable = (int16_t)vt;
                    o.ref = 1;
                    if (nt == 8 && (!number(tok[7], &o.value) || o.value > 0xffff)) BAD("bias %.20s (0 to 65535)", tok[7]);
                } else if (nt != 7 || !number(tok[6], &o.value)) {
                    BAD("value %.20s", tok[6]);
                }
                if (!o.ref && o.value >> (8 * o.width)) BAD("value %.20s too big for %s", tok[6], tok[5]);
            }
        } else if (!strcmp(tok[0], "fix")) {
            int t = -1;
            if (nt == 7)
                for (int f = 0; f < NFILE && t < 0; f++) t = table_named(tok[4], f);
            if (t < 0) BAD("fix <file> <at> <u16|u32> <table> <entry> <recorded>");
            if (tables[t].kind == K_CELLS) BAD("fix: a navmesh cell's number is not a value a file holds");
            o.op = OP_FIX;
            o.file = tables[t].file;
            o.vtable = (int16_t)t;
            o.ref = 1;
            if (!safe_path(tok[1]) || (o.path = path_of(m, tok[1])) < 0) BAD("file %.60s", tok[1]);
            o.width = (uint8_t)width_of(tok[3]);
            if (!number(tok[2], &v) || v > 0xffffffffull || o.width < 2) BAD("at %.20s / width %.8s", tok[2], tok[3]);
            o.at = (uint32_t)v;
            if (!entry_ref(m, t, tok[5], &o.ventry) || !number(tok[6], &o.size) || o.size >> (8 * o.width))
                BAD("entry %.48s / recorded %.20s", tok[5], tok[6]);
        } else {
            BAD("unknown line \"%.20s\"", tok[0]);
        }
        void *q = grow(m->ops, &m->ops_cap, m->nops, sizeof *m->ops);
        if (!q) BAD("out of memory");
        m->ops = q;
        m->ops[m->nops++] = o;
    }
    if (first) {
        snprintf(m->why, sizeof m->why, "pieces.txt is empty");
        return 0;
    }
    for (int f = 0; f < NFILE; f++)
        if (uses[f] && !made[f]) {
            snprintf(m->why, sizeof m->why, "pieces.txt has no made-from line for %s", hd_name[f]);
            return 0;
        }
    for (int c = 0; c < m->ncoli; c++)
        if ((m->coli[c].has || m->coli[c].placed) && !m->coli[c].made) {
            snprintf(m->why, sizeof m->why, "pieces.txt has no made-from line for mapcoli/%s", m->coli[c].name);
            return 0;
        }
#undef BAD
    return 1;
}

static uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }

// The index entry e of mod m names in table t.
static uint32_t index_of(const Mod *m, int64_t e) { return e >= 0 ? (uint32_t)e : m->adds[-1 - e].index; }

// A version 3 bodies file's changed-body runs (per changed body: u32 count, then per run u16 offset, u16 length, the
// bytes, padded to 4): each run inside its record, in order, and the runs filling exactly their size.
static int runs_ok(const uint8_t *p, uint64_t size, uint32_t nover, uint32_t esize) {
    uint64_t at = 0;
    for (uint32_t j = 0; j < nover; j++) {
        if (at + 4 > size) return 0;
        uint32_t n = rd32(p + at), last = 0;
        at += 4;
        for (uint32_t k = 0; k < n; k++) {
            if (at + 4 > size) return 0;
            uint32_t o = p[at] | p[at + 1] << 8, len = p[at + 2] | p[at + 3] << 8;
            at += 4;
            if (!len || o < last || o + len > esize || at + ((len + 3) & ~3u) > size) return 0;
            at += (len + 3) & ~3u;
            last = o + len;
        }
    }
    return at == size;
}

// The changed records of a version 3 bodies file: the player's own record of each changed game body (from the game's
// body array at boff) with the mod's runs written over it. 0 when out of memory.
static int runs_apply(ColiUse *u, const uint8_t *game_data, uint64_t boff) {
    if (!u->runs || u->over_buf) return 1;
    uint8_t *buf = malloc((size_t)u->esize * u->nover + 1);   // + 1: never a 0-byte malloc
    if (!buf) return 0;
    const uint8_t *p = u->runs;
    for (uint32_t j = 0; j < u->nover; j++) {
        uint8_t *rec = buf + (uint64_t)u->esize * j;
        memcpy(rec, game_data + boff + (uint64_t)u->esize * rd32(u->over_idx + 4ull * j), u->esize);
        uint32_t n = rd32(p);
        p += 4;
        for (uint32_t k = 0; k < n; k++) {
            uint32_t o = p[0] | p[1] << 8, len = p[2] | p[3] << 8;
            memcpy(rec + o, p + 4, len);
            p += 4 + ((len + 3) & ~3u);
        }
    }
    u->over_buf = buf;
    u->over_recs = buf;
    return 1;
}

static int coli_bodies_in(Mod *m, ColiUse *u, const char *name, uint64_t len);

// Reads bodies file x of use u whole and checks that its parts are where its header says (see "Collision"); 0 with
// m->why set.
static int coli_bodies(Mod *m, ColiUse *u, const Piece *x) {
    uint64_t got = 0;
    u->raw = x->len <= MAX_COLI_FILE ? malloc(x->len) : NULL;
    while (u->raw && got < x->len) {
        int64_t r = plat_file_pread(x->f, u->raw + got, (uint32_t)(x->len - got), got);
        if (r <= 0) break;
        got += (uint64_t)r;
    }
    if (!u->raw || got != x->len) {
        snprintf(m->why, sizeof m->why, "%s is too big or can't be read", x->name);
        return 0;
    }
    return coli_bodies_in(m, u, x->name, x->len);
}

// The parts of the bodies file in u->raw (len bytes; name for the reason), checked (see "Collision"); 0 with m->why
// set when they aren't where its header says.
static int coli_bodies_in(Mod *m, ColiUse *u, const char *name, uint64_t len) {
    const uint8_t *r = u->raw;
    if (len < COLI_HEAD || memcmp(r, "XCXB", 4)) {
        snprintf(m->why, sizeof m->why, "%s: not a collision bodies file", name);
        return 0;
    }
    uint32_t ver = rd32(r + 4);
    if (ver != 2 && ver != 3) {
        if (ver < 2)
            snprintf(m->why, sizeof m->why,
                     "%s: made by an older tools/map_pieces.py (bodies version %u); make it again", name,
                     rd32(r + 4));
        else
            snprintf(m->why, sizeof m->why, "%s: a newer bodies format (version %u); this build reads versions 2 and 3",
                     name, rd32(r + 4));
        return 0;
    }
    u->array = rd32(r + 8);
    u->esize = rd32(r + 12);
    u->count = rd32(r + 16);
    u->nitems = rd32(r + 20);
    u->nptrs = rd32(r + 24);
    u->tail = rd32(r + 28);
    u->nover = rd32(r + 32);
    uint64_t head = COLI_HEAD + 4ull * (ver == 3);
    if (len < head) {
        snprintf(m->why, sizeof m->why, "%s: not a collision bodies file", name);
        return 0;
    }
    // version 2: each changed game body's whole record; 3: the runs of bytes it changes (their size in the header)
    uint64_t recs = (uint64_t)u->esize * u->count, orecs = (uint64_t)u->esize * u->nover;
    uint64_t csize = ver == 3 ? rd32(r + 36) : orecs;
    if (head + recs + 4ull * u->nover + csize + 16ull * u->nitems + 16ull * u->nptrs + u->tail != len) {
        snprintf(m->why, sizeof m->why, "%s: its counts don't add up to its length", name);
        return 0;
    }
    // a multiple of 16, so the game's data after the body array keeps its alignment when the array grows
    if (!u->esize || !(u->count || u->nover) || u->esize % 16 || u->esize > 4096) {
        snprintf(m->why, sizeof m->why, "%s: its element size or count is out of range", name);
        return 0;
    }
    u->recs = r + head;
    u->over_idx = u->recs + recs;
    u->over_recs = ver == 3 ? NULL : u->over_idx + 4ull * u->nover;
    u->runs = ver == 3 ? u->over_idx + 4ull * u->nover : NULL;
    u->items = u->over_idx + 4ull * u->nover + csize;
    if (u->runs && !runs_ok(u->runs, csize, u->nover, u->esize)) {
        snprintf(m->why, sizeof m->why, "%s: a changed body run outside its record", name);
        return 0;
    }
    u->ptrs = u->items + 16ull * u->nitems;
    u->tailp = u->ptrs + 16ull * u->nptrs;
    int bad = 0;   // (each game body changed once: coli_check, against the game's body count)
    for (uint32_t k = 0; k < u->nitems && !bad; k++) {   // type | flags << 24, region (0 bodies, 1 tail), offset, count
        const uint8_t *e = u->items + 16ull * k;
        bad = rd32(e + 4) > 1 || rd32(e + 8) > (rd32(e + 4) ? u->tail : recs);
    }
    for (uint32_t k = 0; k < u->nptrs && !bad; k++) {    // patch type, region, offset, item (bit 31: one of the file's)
        const uint8_t *e = u->ptrs + 16ull * k;
        uint32_t target = rd32(e + 12);
        uint32_t region = rd32(e + 4);   // 0 the added bodies, 1 the tail, 2 the changed game bodies
        // 8-aligned, so a field in region 2 stays inside its record (esize is a multiple of 16)
        bad = region > 2 || rd32(e + 8) % 8 || rd32(e + 8) + 8ull > (region == 2 ? orecs : region ? u->tail : recs) ||
              (target >> 31 && (target & 0x7fffffffu) >= u->nitems);
    }
    if (bad) {
        snprintf(m->why, sizeof m->why, "%s: an item or pointer outside its bodies", name);
        return 0;
    }
    return 1;
}

// A pieces folder listed once (plat_fs_list_stat), so a mod's pieces are found without a lookup per name and without
// opening them. Sorted by name in any case; a name is found as find_ci finds it, its own case first.
typedef struct { char name[260]; uint64_t size; int64_t time; int kind; } Listed;
typedef struct { Listed *e; int n, cap, bad; } Listing;
static int ci_cmp(const char *a, const char *b) {
    for (;; a++, b++) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
}
static int listed_order(const void *a, const void *b) { return ci_cmp(((const Listed *)a)->name, ((const Listed *)b)->name); }
static int listed_one(const char *name, int kind, uint64_t size, int64_t time, void *ctx) {
    Listing *l = ctx;
    if (strlen(name) >= sizeof l->e[0].name) return 1;   // longer than a piece's name can be (safe_path)
    Listed *q = grow(l->e, &l->cap, l->n, sizeof *q);
    if (!q) {
        l->bad = 1;
        return 0;
    }
    l->e = q;
    snprintf(q[l->n].name, sizeof q[l->n].name, "%s", name);
    q[l->n].size = size;
    q[l->n].time = time;
    q[l->n].kind = kind;
    l->n++;
    return 1;
}
static int list_dir(const char *dir, Listing *l) {   // 0 when the folder can't be listed (l is then empty, bad set
                                                     // when memory ran out)
    memset(l, 0, sizeof *l);
    if (plat_fs_list_stat(dir, listed_one, l) != PLAT_FS_OK || l->bad) {
        int bad = l->bad;
        free(l->e);
        memset(l, 0, sizeof *l);
        l->bad = bad;
        return 0;
    }
    if (l->n) qsort(l->e, (size_t)l->n, sizeof *l->e, listed_order);
    return 1;
}
static const Listed *listed(const Listing *l, const char *name) {
    int lo = 0, hi = l->n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (ci_cmp(l->e[mid].name, name) < 0) lo = mid + 1;
        else hi = mid;
    }
    const Listed *any = NULL;
    for (int i = lo; i < l->n && !ci_cmp(l->e[i].name, name); i++) {
        if (!strcmp(l->e[i].name, name)) return &l->e[i];
        if (!any) any = &l->e[i];
    }
    return any;
}

// Ground file x, read whole, not checked yet (map_ground_check); NULL with why when it can't be.
static uint8_t *ground_read(const Piece *x, char *why, size_t cap) {
    if (x->len > MAP_GROUND_MAX_DATA) {
        snprintf(why, cap, "%s: over %u MB", x->name, (unsigned)(MAP_GROUND_MAX_DATA >> 20));
        return NULL;
    }
    uint8_t *b = malloc((size_t)x->len);
    for (uint64_t got = 0; b && got < x->len;) {
        int64_t r = plat_file_pread(x->f, b + got, (uint32_t)(x->len - got), got);
        if (r <= 0) {
            free(b);
            b = NULL;
        } else {
            got += (uint64_t)r;
        }
    }
    if (!b) snprintf(why, cap, "%s can't be read", x->name);
    return b;
}

// Finds every file the mod's lines name, before anything of the mod is used; 0 with m->why set. Each is found in the
// folder's listing, and its size and last write come from plat_file_stat (the file's own record: a listing's entry can
// lag on Windows). A file whose bytes are looked at now (a map chunk's xbc1 header, a fix target, a bodies or ground file) is
// opened and checked here; a navmesh tile is not opened here but after the build, in the background (piece_file): an
// open can take ~100 ms on a PC whose file filter has gone cold, and a mod can have well over a thousand tiles. Every
// piece of a used mod may be held open for the run, so the mods' pieces together stay within the process's open-file
// limit, with OPEN_FILES_SPARE left for the rest of the game; a mod whose pieces would pass it is left out.
// A chunk line of the map header names an xbc1 chunk whose unpacked size is the line's size; a navmesh tile file is
// at least the line's size long; a fix line names a file a chunk line names, at a place inside its (unpacked) bytes;
// a chunk that gets fixed is a zlib xbc1 chunk (the only kind this file unpacks) or a plain file.
#define OPEN_FILES_SPARE 256
static int check_files(Mod *m) {
    Listing l;
    if (!list_dir(m->dir, &l)) {
        snprintf(m->why, sizeof m->why, l.bad ? "out of memory listing its pieces folder"
                                              : "its pieces folder can't be listed");
        return 0;
    }
    for (int k = 0; k < m->nops; k++)
        if (m->ops[k].op == OP_FIX || (m->ops[k].op == OP_CHUNK && m->ops[k].file == F_MAP))
            m->paths[m->ops[k].path].eager = 1;
    for (int c = 0; c < m->ncoli; c++)
        if (m->coli[c].has) m->paths[m->coli[c].path].eager = 1;
    for (int k = 0; k < m->ngrounds; k++) m->paths[m->grounds[k].path].eager = 1;
    int ok = 1;
    for (int p = 0; p < m->npaths && ok; p++) {
        Piece *x = &m->paths[p];
        const Listed *e = listed(&l, x->name);
        ok = 0;
        if (!e || e->kind != PLAT_FS_FILE) {
            snprintf(x->host, sizeof x->host, "%s/%s", m->dir, x->name);   // map_overlay_changed looks for it
            x->missing = 1;
            snprintf(m->why, sizeof m->why, "%s is missing or not a file", x->name);
            break;
        }
        snprintf(x->host, sizeof x->host, "%s/%s", m->dir, e->name);
        x->listed_size = e->size;
        x->listed_time = e->time;
        int64_t size = 0, time = 0;
        if (!plat_file_stat(x->host, &size, &time) || size <= 0) {
            snprintf(m->why, sizeof m->why, "%s is empty or can't be read", x->name);
            break;
        }
        x->len = (uint64_t)size;
        x->time = time;
        ok = 1;
        if (!x->eager) continue;
        if (!(x->f = plat_file_open_shared(x->host))) {
            snprintf(m->why, sizeof m->why, "%s can't be opened (too many open files?)", x->name);
            ok = 0;
            break;
        }
        x->state = PIECE_OPEN;
        PlatFileId id;
        uint8_t head[48];
        if (!plat_file_id(x->f, &id) || !id.size) {
            snprintf(m->why, sizeof m->why, "%s is empty or can't be read", x->name);
            ok = 0;
            break;
        }
        x->len = id.size;
        if (x->len >= 48 && plat_file_pread(x->f, head, 48, 0) == 48 && !memcmp(head, "xbc1", 4)) {
            if (48ull + rd32(head + 12) > x->len) {
                snprintf(m->why, sizeof m->why, "%s: its xbc1 header says more data than the file has", x->name);
                ok = 0;
                break;
            }
            x->xbc1 = 1;
            x->zlib = rd32(head + 4) == 1;
            x->un = rd32(head + 8);
        }
    }
    free(l.e);
    if (!ok) return 0;
    for (int k = 0; k < m->nops; k++) {
        const Op *o = &m->ops[k];
        Piece *x = o->op == OP_SET ? NULL : &m->paths[o->path];
        const char *bad = NULL;
        if (o->op == OP_CHUNK && o->file == F_MAP && (!x->xbc1 || x->un != o->size))
            bad = "is not an xbc1 chunk of the line's unpacked size";
        else if (o->op == OP_CHUNK && o->file == F_NAV && o->size > x->len)
            bad = "is shorter than the line's size";
        else if (o->op == OP_FIX) {
            int named = 0;
            for (int q = 0; q < m->nops && !named; q++) named = m->ops[q].op == OP_CHUNK && m->ops[q].path == o->path;
            if (!named) bad = "has a fix line but no chunk line";
            else if ((uint64_t)o->at + o->width > (x->xbc1 ? x->un : x->len)) bad = "has a fix line past its end";
            else if (x->xbc1 && !x->zlib) bad = "has a fix line but is not a zlib xbc1 chunk";
        }
        if (bad) {
            snprintf(m->why, sizeof m->why, "pieces.txt line %u: %s %s", o->line, x->name, bad);
            return 0;
        }
    }
    for (int c = 0; c < m->ncoli; c++) {
        ColiUse *u = &m->coli[c];
        if (!u->has) continue;
        const Piece *x = &m->paths[u->path];
        if (x->len != u->want) {
            snprintf(m->why, sizeof m->why, "pieces.txt line %u: %s is not the line's size", u->line, x->name);
            return 0;
        }
        if (!coli_bodies(m, u, x)) return 0;
    }
    for (int k = 0; k < m->ngrounds; k++) {
        Piece *x = &m->paths[m->grounds[k].path];
        if (x->ground_chunks) continue;   // an earlier line's file too
        char why[160];
        uint8_t *b = ground_read(x, m->why, sizeof m->why);
        if (!b) return 0;
        if (map_ground_check(b, (size_t)x->len, why, sizeof why))
            x->ground_chunks = map_ground_chunks(b), x->ground_size = map_ground_size(b);
        else
            snprintf(m->why, sizeof m->why, "%s: %s", x->name, why);
        free(b);
        if (!x->ground_chunks) return 0;
    }
    return 1;
}

// The first used mod (top first) whose pieces, with those of the used mods above it, don't fit the process's open-file
// limit less OPEN_FILES_SPARE (each piece may stay open for the run), with its reason; -1 when they all fit. Every
// piece counts, also those the build closes again (bodies files, patched chunks, pieces lost to a higher mod).
static int open_files_check(void) {
    int64_t cap = plat_open_files_max(), held = 0;
    for (int i = 0; cap > 0 && i < nmods; i++) {
        Mod *m = &mods[i];
        if (!m->used) continue;
        if (m->npaths && held + m->npaths > cap - OPEN_FILES_SPARE) {
            int64_t at = cap - OPEN_FILES_SPARE - held;
            const Piece *x = &m->paths[at < 0 ? 0 : at >= m->npaths ? m->npaths - 1 : at];
            snprintf(m->why, sizeof m->why, "%s can't be opened (too many open files?)", x->name);
            return i;
        }
        held += m->npaths;
    }
    return -1;
}

static void mod_release(Mod *m) {   // closes the mod's files and drops its patched copies and bodies
    for (int p = 0; p < m->npaths; p++) {
        if (m->paths[p].f) plat_file_close(m->paths[p].f);
        free(m->paths[p].mem);
        m->paths[p].f = NULL;
        m->paths[p].state = PIECE_SHUT;
        m->paths[p].mem = NULL;
    }
    for (int c = 0; c < m->ncoli; c++) {
        free(m->coli[c].raw);
        free(m->coli[c].over_buf);
        m->coli[c].raw = NULL;
        m->coli[c].over_buf = NULL;
    }
    free(m->pcoli.raw);
    memset(&m->pcoli, 0, sizeof m->pcoli);
}

// zlib stream of stored blocks (RFC 1950/1951) of src: what the game's zlib reads like any other.
static uint8_t *zlib_stored(const uint8_t *src, size_t n, size_t *out_n) {
    size_t blocks = n / 65535 + 1, cap = 2 + n + 5 * blocks + 4;
    uint8_t *z = malloc(cap), *w = z;
    if (!z) return NULL;
    *w++ = 0x78;
    *w++ = 0x01;
    size_t at = 0;
    do {
        size_t k = n - at > 65535 ? 65535 : n - at;
        *w++ = at + k == n;
        *w++ = (uint8_t)k;
        *w++ = (uint8_t)(k >> 8);
        *w++ = (uint8_t)~k;
        *w++ = (uint8_t)(~k >> 8);
        memcpy(w, src + at, k);
        w += k;
        at += k;
    } while (at < n);
    uint32_t a = 1, b = 0;   // Adler-32, reduced every 5552 bytes (the most before b can pass 2^32)
    for (size_t i = 0; i < n;) {
        size_t end = n - i > 5552 ? i + 5552 : n;
        for (; i < end; i++) {
            a += src[i];
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    uint32_t ad = (b << 16) | a;
    *w++ = (uint8_t)(ad >> 24);
    *w++ = (uint8_t)(ad >> 16);
    *w++ = (uint8_t)(ad >> 8);
    *w++ = (uint8_t)ad;
    *out_n = (size_t)(w - z);
    return z;
}

// File p of mod m with its fix lines applied, into x->mem; 0 with m->why set. An xbc1 chunk keeps its 48-byte header
// but for the type and packed size (the 4-byte hash at +16 is kept as it was: the game doesn't check it, which the
// in-game runs with patched chunks show).
static int patch(Mod *m, int p) {
    Piece *x = &m->paths[p];
    uint8_t *raw = x->len < (1u << 30) ? malloc(x->len) : NULL;
    uint64_t got = 0;
    while (raw && got < x->len) {
        uint32_t c = x->len - got > (1u << 30) ? 1u << 30 : (uint32_t)(x->len - got);
        int64_t r = plat_file_pread(x->f, raw + got, c, got);
        if (r <= 0) break;
        got += (uint64_t)r;
    }
    uint8_t *body = raw;
    if (raw && got == x->len && x->xbc1) {
        uint32_t packed = rd32(raw + 12);   // checked again: the file may have been rewritten since check_files
        body = x->un <= (1u << 30) && packed >= 6 && 48ull + packed <= got && !memcmp(raw, "xbc1", 4) &&
                       rd32(raw + 4) == 1 &&
                       rd32(raw + 8) == x->un
                   ? malloc(x->un ? x->un : 1)
                   : NULL;
        if (body && !mod_inflate(raw + 50, packed - 6, body, x->un)) {   // the zlib stream: 2-byte head, Adler-32 tail
            free(body);
            body = NULL;
        }
    }
    if (!raw || got != x->len || !body) {
        if (body != raw) free(body);
        free(raw);
        snprintf(m->why, sizeof m->why, "%s can't be read or unpacked", x->name);
        return 0;
    }
    for (int i = 0; i < m->nops; i++) {
        const Op *o = &m->ops[i];
        if (o->op != OP_FIX || o->path != p) continue;
        uint32_t v = index_of(m, o->ventry);
        if (o->width == 2) memcpy(body + o->at, &(uint16_t){(uint16_t)v}, 2);
        else memcpy(body + o->at, &v, 4);
    }
    if (!x->xbc1) {
        x->mem = raw;
        x->mem_n = x->len;
        return 1;
    }
    size_t zn = 0;
    uint8_t *z = zlib_stored(body, (size_t)x->un, &zn);
    free(body);
    uint64_t n = align_up(48 + zn, 16);
    uint8_t *out = z ? calloc(1, n) : NULL;
    if (out) {
        memcpy(out, raw, 48);
        wr32(out + 4, 1);
        wr32(out + 12, (uint32_t)zn);
        memcpy(out + 48, z, zn);
        x->mem = out;
        x->mem_n = n;
    }
    free(z);
    free(raw);
    if (!out) snprintf(m->why, sizeof m->why, "out of memory patching %s", x->name);
    return out != NULL;
}

// An op on an entry: the ownership pass sorts these (plan).
typedef struct { int16_t table; int64_t entry; int mod, op; } Key;
static int key_order(const void *pa, const void *pb) {
    const Key *a = pa, *b = pb;
    if (a->table != b->table) return a->table - b->table;
    if (a->entry != b->entry) return a->entry < b->entry ? -1 : 1;
    if (a->mod != b->mod) return a->mod - b->mod;
    return a->op - b->op;
}

// Navmesh grid 0 grown (see "Growing the navmesh grid"): the game's size (gc, gr) and the built one (c, r), its grid
// entry, and its two long-range tables (where the game's are, and their sizes).
typedef struct {
    int read, on;                     // the game's header was read for it; some used mod grows the grid
    uint32_t gc, gr, c, r;
    uint64_t grid, list, src[2], size[2];
    float tile;
} NavGrow;

// Tables as the game's headers have them, and with the used mods' added entries.
typedef struct {
    uint32_t count[NTABLE], off[NTABLE], extra[NTABLE];
    uint64_t hd_n[NFILE], da_n[NFILE];
    NavGrow nav;
} Plan;

// ---- growing the navmesh grid
// The game's grid 0 (81 x 81 cells of 300 m from -12 km) and the two long-range tables of it that header words 6/7
// list (24 bytes per grid: the two tables' offsets, then zeros). A long-range table starts with the grid's columns,
// rows, and the offset (from the table's start) and count of a u16 per cell; its other arrays are kept as they are
// (their offsets are from the table's start). Where a table ends is the next place the header names after it.
// 0 with why when the game's header isn't laid out this way.
static int nav_read(const uint8_t *h, uint64_t n, NavGrow *nv, char *why, size_t cap) {
    uint32_t gcount, goff, lcount, loff;
    if (!table_at(h, n, GRID_TABLE, &gcount, &goff) || !gcount || n < 32) {
        snprintf(why, cap, "grows navmesh grid 0, but this game's navmesh header has no grid 0");
        return 0;
    }
    nv->grid = goff;
    nv->gc = rd32(h + goff);
    nv->gr = rd32(h + goff + 4);
    memcpy(&nv->tile, h + goff + 8, 4);
    uint64_t cells = rd32(h + goff + 36), ncells = rd32(h + goff + 40);
    lcount = rd32(h + 28);
    loff = rd32(h + 24);
    nv->list = loff;
    int ok = nv->gc && nv->gr && ncells == (uint64_t)nv->gc * nv->gr && cells + 2 * ncells <= n && lcount &&
             (uint64_t)loff + 24ull * lcount <= n && nv->tile > 0 && nv->tile < 1e6f;
    for (int k = 0; ok && k < 2; k++) {
        uint64_t src = rd32(h + loff + 4 * k), end = n;
        // the next place the header names: tables of the long-range list, each grid's cell table and word 12 table,
        // the tile entries, the grid table and the list itself
        for (uint32_t w = 0; w < 6 * lcount; w++) {
            uint64_t v = rd32(h + loff + 4ull * w);
            if (v > src && v < end) end = v;
        }
        for (uint32_t g = 0; g < gcount; g++)
            for (int w = 36; w <= 48; w += 12) {
                uint64_t v = rd32(h + goff + 64ull * g + w);
                if (v > src && v < end) end = v;
            }
        for (int w = 2; w <= 6; w += 2) {
            uint64_t v = rd32(h + 4 * w);
            if (v > src && v < end) end = v;
        }
        ok = src >= 32 && src + 16 <= end && rd32(h + src) == nv->gc && rd32(h + src + 4) == nv->gr &&
             rd32(h + src + 12) == ncells && rd32(h + src + 8) >= 16 && src + rd32(h + src + 8) + 2 * ncells <= end;
        nv->src[k] = src;
        nv->size[k] = end - src;
    }
    if (!ok) snprintf(why, cap, "grows navmesh grid 0, but this game's navmesh header isn't laid out as the grow expects");
    return ok;
}

// Mod m's grow line taken into the plan: the built grid is as big as the biggest any used mod asks for. 0 with m->why.
static int nav_plan(const uint8_t *h, uint64_t n, Plan *pl, Mod *m) {
    NavGrow *nv = &pl->nav;
    if (!nv->read) {
        if (!nav_read(h, n, nv, m->why, sizeof m->why)) return 0;
        nv->read = 1;
        nv->c = nv->gc;
        nv->r = nv->gr;
    }
    if (m->grow_cols < nv->gc || m->grow_rows < nv->gr) {
        snprintf(m->why, sizeof m->why, "its grow line makes navmesh grid 0 smaller than this game's (%u x %u)", nv->gc,
                 nv->gr);
        return 0;
    }
    if (m->grow_cols > nv->c) nv->c = m->grow_cols;
    if (m->grow_rows > nv->r) nv->r = m->grow_rows;
    nv->on = nv->c != nv->gc || nv->r != nv->gr;
    return 1;
}

// The header's end after the grown grid's tables are put after end (as nav_build puts them).
static uint64_t nav_end(const NavGrow *nv, uint64_t end) {
    if (!nv->on) return end;
    uint64_t cells = 2ull * nv->c * nv->r;
    end = align_up(end, 16) + cells;
    for (int k = 0; k < 2; k++) end = align_up(align_up(end, 16) + nv->size[k], 16) + cells;
    return end;
}

// A cells0 entry of mod m, numbered in the grid its grow line names (the game's without one), as the built grid's
// entry; UINT32_MAX for a cell outside the mod's grid.
static uint64_t nav_cell(const Plan *pl, const Mod *m, uint64_t e) {
    const NavGrow *nv = &pl->nav;
    if (!nv->on) return e;
    uint64_t w = m->grow_cols ? m->grow_cols : nv->gc, hgt = m->grow_cols ? m->grow_rows : nv->gr;
    if (e >= w * hgt) return UINT32_MAX;
    return e / w * nv->c + e % w;
}

// Grid 0 grown in header h (built up to end): its cell table and its two long-range tables copied after end, each
// cell (col, row) of the game's kept at the same col, row, the new cells 0 (no navmesh, no long-range entry); the grid
// entry's size, far corner and cell table, and the long-range list, pointed at them. The new end (nav_end's).
static uint64_t nav_build(uint8_t *h, const uint8_t *game, uint64_t end, Plan *pl) {
    const NavGrow *nv = &pl->nav;
    if (!nv->on) return end;
    uint32_t c = nv->c, r = nv->r, cells = c * r;
    uint64_t at = align_up(end, 16);
    const uint8_t *old = game + rd32(game + nv->grid + 36);
    for (uint32_t y = 0; y < nv->gr; y++) memcpy(h + at + 2ull * y * c, old + 2ull * y * nv->gc, 2ull * nv->gc);
    pl->off[CELLS0_TABLE] = (uint32_t)at;   // (its count is c * r since plan)
    end = at + 2ull * cells;
    uint8_t *g = h + nv->grid;
    float mx, mz;
    memcpy(&mx, g + 12, 4);
    memcpy(&mz, g + 20, 4);
    mx = (float)((double)mx + (double)(c - nv->gc) * nv->tile);
    mz = (float)((double)mz + (double)(r - nv->gr) * nv->tile);
    wr32(g, c);
    wr32(g + 4, r);
    memcpy(g + 12, &mx, 4);
    memcpy(g + 20, &mz, 4);
    wr32(g + 36, (uint32_t)at);
    wr32(g + 40, cells);
    for (int k = 0; k < 2; k++) {
        uint64_t dst = align_up(end, 16), arr = align_up(dst + nv->size[k], 16);
        memcpy(h + dst, game + nv->src[k], nv->size[k]);
        const uint8_t *oc = game + nv->src[k] + rd32(game + nv->src[k] + 8);
        for (uint32_t y = 0; y < nv->gr; y++) memcpy(h + arr + 2ull * y * c, oc + 2ull * y * nv->gc, 2ull * nv->gc);
        wr32(h + dst, c);
        wr32(h + dst + 4, r);
        wr32(h + dst + 8, (uint32_t)(arr - dst));
        wr32(h + dst + 12, cells);
        wr32(h + nv->list + 4 * k, (uint32_t)dst);
        end = arr + 2ull * cells;
    }
    return end;
}

// The entry op o of mod m changes, as numbered in the built header (a cells0 entry in the grown grid); < 0 for an
// added entry (index_of gives its number).
static int64_t entry_of(const Plan *pl, const Mod *m, const Op *o) {
    if (o->entry >= 0 && o->table == CELLS0_TABLE) return (int64_t)nav_cell(pl, m, (uint64_t)o->entry);
    return o->entry;
}

// Op o writes a field of grid 0 the grow builds: its size and tile (+0, +4, +8), far corner x and z (+12, +20), near
// corner x and z (+24, +32) or cell table (+36, +40).
static int nav_field(const Op *o) {
    static const uint8_t lo[] = {0, 20, 32}, hi[] = {16, 28, 44};
    if (o->op == OP_FIX || o->table != GRID_TABLE || o->entry != 0) return 0;
    uint32_t end = o->at + (o->op == OP_CHUNK ? 8 : o->width);
    for (int k = 0; k < 3; k++)
        if (o->at < hi[k] && end > lo[k]) return 1;
    return 0;
}

enum { PLAN_OK = -1, PLAN_NOMEM = -2 };

static void creqs_to(int n) {   // keeps the first n collision requests
    for (int k = n; k < ncreqs; k++) free(creqs[k].s.others);
    ncreqs = n;
}
static void sites_free(void) {
    for (int k = 0; k < nsites; k++) {
        free(sites[k].p);
        free(sites[k].mem);
        for (uint32_t c = 0; sites[k].vmem && c < sites[k].nvd; c++) free(sites[k].vmem[c].d);
        free(sites[k].vmem);
    }
    free(sites);
    free(site_empty);
    sites = NULL;
    site_empty = NULL;
    nsites = sites_cap = 0;
    creqs_to(0);
    free(creqs);
    creqs = NULL;
    creqs_cap = 0;
}

// A new site, with the next added group entry. NULL: out of memory, or with *full 1, over MAX_SITES (mod's why set;
// left alone otherwise: it may hold coli_check's reason).
static Site *site_new(Plan *pl, int mod, uint32_t src, int *full) {
    Mod *m = &mods[mod];
    const int TG = table_named("group", F_MAP);
    *full = nsites == MAX_SITES;
    if (*full) {
        snprintf(m->why, sizeof m->why, "its placements and grounds would make more than %d sites with the mods above it",
                 MAX_SITES);
        return NULL;
    }
    void *g = grow(sites, &sites_cap, nsites, sizeof *sites);
    if (!g) return NULL;
    sites = g;
    Site *t = &sites[nsites++];
    memset(t, 0, sizeof *t);
    t->src = src;
    t->dst = pl->count[TG] + pl->extra[TG]++;
    t->last = -1;
    return t;
}

// The used mods' placements, top mod first, gathered into sites (see Site): a placement joins the first site of its
// source group whose first spot is within SITE_REACH in x and z, else starts one, which gets the next added group
// entry (after every mod's own added entries). After a mod's placements, each of its ground lines is a site of its
// own, which gets the next added propvd entries too. PLAN_OK, PLAN_NOMEM, or the index of a mod to leave out (why set).
static int plan_sites(const uint64_t *gn, Plan *pl) {
    sites_free();
    const int TG = table_named("group", F_MAP), TV = table_named("propvd", F_MAP);
    int total = 0, full;
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        if (!m->used) continue;
        for (int k = 0; k < m->nplaces; k++) {
            const Place *q = &m->places[k];
            if (pl->count[TG] == UINT32_MAX || (q->entry >= 0 && (uint64_t)q->entry >= pl->count[TG])) {
                snprintf(m->why, sizeof m->why, "pieces.txt line %u: no such entry in this game's group", q->line);
                return i;
            }
            if (++total > MAX_PLACES) {
                snprintf(m->why, sizeof m->why, "its placements would pass %d with the mods above it", MAX_PLACES);
                return i;
            }
            uint32_t src = index_of(m, q->entry);
            Site *t = NULL;
            for (int j = 0; j < nsites && !t; j++)
                if (!sites[j].ground && sites[j].src == src && fabs((double)sites[j].x - q->p.pos[0]) <= SITE_REACH &&
                    fabs((double)sites[j].z - q->p.pos[2]) <= SITE_REACH)   // in double, as map_pieces.py
                    t = &sites[j];
            if (!t) {
                if (!(t = site_new(pl, i, src, &full))) return full ? i : PLAN_NOMEM;
                t->x = q->p.pos[0];
                t->z = q->p.pos[2];
            }
            void *g = grow(t->p, &t->cap, t->np, sizeof *t->p);
            if (!g) return PLAN_NOMEM;
            t->p = g;
            t->p[t->np++] = (SitePlace){q->p, i, q->line, q->coli};
            if (t->last != i) {   // mods come in order, so a mod's placements here follow each other
                if (t->nmods_in < SITE_MODS) t->mods[t->nmods_in] = i;
                t->nmods_in++;
                t->last = i;
            }
        }
        for (int k = 0; k < m->ngrounds; k++) {
            const Ground *q = &m->grounds[k];
            if (pl->count[TG] == UINT32_MAX || (q->entry >= 0 && (uint64_t)q->entry >= pl->count[TG])) {
                snprintf(m->why, sizeof m->why, "pieces.txt line %u: no such entry in this game's group", q->line);
                return i;
            }
            if (pl->count[TV] == UINT32_MAX) {
                snprintf(m->why, sizeof m->why, "pieces.txt line %u: this game's header has no propvd table", q->line);
                return i;
            }
            Site *t = site_new(pl, i, index_of(m, q->entry), &full);
            if (!t) return full ? i : PLAN_NOMEM;
            t->x = q->pos[0];
            t->z = q->pos[2];
            t->mods[0] = t->last = i;
            t->nmods_in = 1;
            t->ground = k + 1;
            t->vdi = pl->count[TV] + pl->extra[TV];
            t->nvd = m->paths[q->path].ground_chunks;
            pl->extra[TV] += t->nvd;
        }
    }
    if (nsites) {   // the map header grows by the sites' entries too
        uint64_t n = gn[F_MAP];
        for (int t = 0; t < NTABLE; t++) {
            uint32_t extra = tables[t].link >= 0 ? pl->extra[tables[t].link] : pl->extra[t];
            if (tables[t].file == F_MAP && extra) n = align_up(n, 16) + (uint64_t)(pl->count[t] + extra) * tables[t].esize;
        }
        if (n > MAX_HEADER) {
            int i = sites[nsites - 1].mods[0];
            snprintf(mods[i].why, sizeof mods[i].why, "its placements and grounds would make the wismhd header too big");
            return i;
        }
        pl->hd_n[F_MAP] = n;
    }
    return PLAN_OK;
}

// Grid 0's size, tile, corners and cell table are one thing, had by one mod as an entry is: the top used mod that
// grows the grid or sets them. Under a grower, the other mods' lines setting them are left out; under a setter, the
// other mods' grow lines are, with their cells0 lines (numbered for a grid that isn't built). Line by line, with a line
// saying so: the rest of each mod stays. Sets each mod's nav_lost (1: its lines setting them, 2: its grow and cells0
// lines). A header the grow can't read decides nothing here: nav_plan leaves the grower out.
static void nav_owner(const uint8_t *h, uint64_t n, Plan *pl) {
    NavGrow *nv = &pl->nav;
    int top = -1, top_grows = 0;
    char why[sizeof mods[0].why];
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        m->nav_lost = 0;
        if (!m->used) continue;
        if (m->grow_cols && !nv->read && nav_read(h, n, nv, why, sizeof why)) {
            nv->read = 1;
            nv->c = nv->gc;
            nv->r = nv->gr;
        }
        int grows = nv->read && (m->grow_cols > nv->gc || m->grow_rows > nv->gr), sets = 0;
        for (int k = 0; k < m->nops && !sets; k++) sets = nav_field(&m->ops[k]);
        if (top < 0) {
            if (!grows && !sets) continue;
            top = i;
            top_grows = grows;
            if (grows && sets) {
                m->nav_lost = 1;
                say(1, "%s: navmesh grid 0's size, tile, corners and cell table are built by its own grow line; its "
                    "change to them is left out", m->id);
            }
        } else if (top_grows && sets) {
            m->nav_lost = 1;
            say(1, "%s: navmesh grid 0's size, tile, corners and cell table are built by %s's grow line (a higher "
                "mod); %s's change to them is left out", m->id, mods[top].id, m->id);
        } else if (!top_grows && grows) {
            m->nav_lost = 2;
            say(1, "%s: navmesh grid 0's size, tile, corners and cell table are %s's (a higher mod); %s's grow line "
                "and navmesh cell changes are left out", m->id, mods[top].id, m->id);
        }
    }
}

// Op o of mod m is left out by nav_owner.
static int nav_lost(const Mod *m, const Op *o) {
    return (m->nav_lost & 1 && nav_field(o)) || (m->nav_lost & 2 && o->table == CELLS0_TABLE);
}
// One attempt at the overlay from the used mods: numbers the added entries, decides each entry's owner, checks that
// every number fits where it goes, and places and patches the pieces. PLAN_OK, PLAN_NOMEM, or the index of a mod to
// leave out (its why set) before trying again: one mod that can't be used never takes the others with it.
static int plan(uint8_t *const *gh, const uint64_t *gn, const uint64_t *game_da, Plan *pl) {
    memset(pl, 0, sizeof *pl);
    for (int t = 0; t < NTABLE; t++)
        if (!table_at(gh[tables[t].file], gn[tables[t].file], t, &pl->count[t], &pl->off[t]))
            pl->count[t] = pl->off[t] = UINT32_MAX;   // not in this header: nothing may use it
    nav_owner(gh[F_NAV], gn[F_NAV], pl);
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        m->kept = 0;
        m->lost = m->nav_lost != 0;   // one for the mod's lines nav_owner leaves out, as one per entry below
        for (int k = 0; k < m->nops; k++) m->ops[k].kept = 0;
        for (int p = 0; p < m->npaths; p++) {
            free(m->paths[p].mem);
            m->paths[p].mem = NULL;
            memset(m->paths[p].placed, 0, sizeof m->paths[p].placed);
            m->paths[p].need_fix = 0;
        }
        if (!m->used) continue;
        for (int k = 0; k < m->nadds; k++) {
            int t = m->adds[k].table;
            int bad = pl->count[t] == UINT32_MAX;
            for (int u = 0; u < NTABLE; u++)   // texture2/3 grow with texture: their counts must be the same
                bad |= tables[u].link == t && pl->count[u] != pl->count[t];
            if (bad) {
                snprintf(m->why, sizeof m->why, "adds to %s, which this game's header can't grow", tables[t].name);
                return i;
            }
            m->adds[k].index = pl->count[t] + pl->extra[t]++;
        }
        if (m->grow_cols && !(m->nav_lost & 2) && !nav_plan(gh[F_NAV], gn[F_NAV], pl, m)) return i;
        for (int f = 0; f < NFILE; f++) {   // the headers stay under MAX_HEADER, mod by mod
            uint64_t n = gn[f];
            for (int t = 0; t < NTABLE; t++) {
                uint32_t extra = tables[t].link >= 0 ? pl->extra[tables[t].link] : pl->extra[t];
                if (tables[t].file == f && extra) n = align_up(n, 16) + (uint64_t)(pl->count[t] + extra) * tables[t].esize;
            }
            if (f == F_NAV) n = nav_end(&pl->nav, n);
            if (n > MAX_HEADER) {
                snprintf(m->why, sizeof m->why, "its added entries would make the %s header too big", hd_name[f]);
                return i;
            }
            pl->hd_n[f] = n;
        }
    }
    int bad = plan_sites(gn, pl);
    if (bad != PLAN_OK) return bad;
    for (int t = 0; t < NTABLE; t++)
        if (tables[t].link >= 0) pl->extra[t] = pl->extra[tables[t].link];
    if (pl->nav.on) pl->count[CELLS0_TABLE] = pl->nav.c * pl->nav.r;
    // entries: each of the game's belongs to the top mod that changes it. One sorted pass over (table, entry, mod, op):
    // the first mod of each game entry's run owns it; a mod's added entries are its own (their run is per mod)
    Key *keys = NULL;
    int nkeys = 0, keys_cap = 0;
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        if (!m->used) continue;
        for (int k = 0; k < m->nops; k++) {
            Op *o = &m->ops[k];
            if (o->op == OP_FIX || nav_lost(m, o)) continue;
            int64_t entry = entry_of(pl, m, o);
            if ((entry >= 0 && (uint64_t)entry >= pl->count[o->table]) || pl->count[o->table] == UINT32_MAX ||
                (o->ref && o->ventry >= 0 && (uint64_t)o->ventry >= pl->count[o->vtable])) {
                snprintf(m->why, sizeof m->why, "pieces.txt line %u: no such entry in this game's %s", o->line,
                         tables[o->ref && o->ventry >= 0 ? o->vtable : o->table].name);
                free(keys);
                return i;
            }
            void *q = grow(keys, &keys_cap, nkeys, sizeof *keys);
            if (!q) {
                free(keys);
                return PLAN_NOMEM;
            }
            keys = q;
            keys[nkeys++] = (Key){o->table, entry, i, k};
        }
    }
    if (nkeys) qsort(keys, (size_t)nkeys, sizeof *keys, key_order);
    for (int a = 0, b; a < nkeys; a = b) {
        int owner = keys[a].mod;
        for (b = a; b < nkeys && keys[b].table == keys[a].table && keys[b].entry == keys[a].entry &&
                    (keys[a].entry >= 0 || keys[b].mod == owner);
             b++) {
            Mod *m = &mods[keys[b].mod];
            if (keys[b].mod == owner) {
                m->ops[keys[b].op].kept = 1;
                if (b == a) m->kept++;
            } else if (keys[b - 1].mod != keys[b].mod) {   // one line per mod and entry
                m->lost++;
                say(1, "%s: %s %lld is %s's (a higher mod); %s's change to it is left out", m->id,
                    tables[keys[b].table].name, (long long)m->ops[keys[b].op].entry, mods[owner].id, m->id);
            }
        }
    }
    free(keys);
    // every number that names an entry fits its field (0xffff, 0xff: "none" in the game's u16 and u8 lists), and the
    // pieces are placed after the game's data, each data file under 4 GB
    for (int f = 0; f < NFILE; f++) pl->da_n[f] = game_da[f];
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        if (!m->used) continue;
        for (int k = 0; k < m->nops; k++) {
            const Op *o = &m->ops[k];
            if (!o->ref || (o->op == OP_SET && !o->kept)) continue;
            if (o->ventry >= 0 && (uint64_t)o->ventry >= pl->count[o->vtable]) {
                snprintf(m->why, sizeof m->why, "pieces.txt line %u: no such entry in this game's %s", o->line,
                         tables[o->vtable].name);
                return i;
            }
            uint64_t v = (uint64_t)index_of(m, o->ventry) + (o->op == OP_SET ? o->value : 0);
            if (v >= (o->width == 4 ? 0xffffffffull : (1ull << (8 * o->width)) - 1)) {
                snprintf(m->why, sizeof m->why, "pieces.txt line %u: entry number %llu doesn't fit in %u bytes", o->line,
                         (unsigned long long)v, o->width);
                return i;
            }
        }
        for (int k = 0; k < m->nops; k++) {
            const Op *o = &m->ops[k];
            if (o->op != OP_FIX || index_of(m, o->ventry) == (uint32_t)o->size) continue;
            m->paths[o->path].need_fix = 1;
        }
        for (int k = 0; k < m->nops; k++) {
            const Op *o = &m->ops[k];
            Piece *x = &m->paths[o->path];
            if (o->op != OP_CHUNK || !o->kept || x->placed[o->file]) continue;
            if (x->need_fix && !x->mem && !patch(m, o->path)) return i;
            uint64_t at = align_up(pl->da_n[o->file], DATA_ALIGN), len = x->mem ? x->mem_n : x->len;
            if (at + len > 0xffffffffull) {
                snprintf(m->why, sizeof m->why, "its pieces would take the %s data past 4 GB", hd_name[o->file]);
                return i;
            }
            x->placed[o->file] = at + 1;
            pl->da_n[o->file] = at + len;
        }
    }
    return PLAN_OK;
}

static int seg_order(const void *a, const void *b) {   // places never overlap, so no two are equal
    uint64_t x = ((const Seg *)a)->off, y = ((const Seg *)b)->off;
    return x < y ? -1 : x > y;
}

static void sites_free(void);
static void served_free(void) {
    for (int f = 0; f < NFILE; f++) {
        free(served[f].hd);
        free(served[f].seg);
        memset(&served[f], 0, sizeof served[f]);
    }
    sites_free();   // their chunks are served segments
}

static PlatFile *piece_file(Piece *x);

// n bytes of the served map data at pos, all inside the game's bytes or inside one piece (a chunk is); 0 if not.
static int data_read(const Served *s, uint64_t pos, uint8_t *b, uint64_t n) {
    if (pos + n <= s->game_n) {
        uint64_t got = 0;
        return !romfs_read(&got, ard_h, (int64_t)(s->game_at + pos), b, n) && got == n;
    }
    for (int k = 0; k < s->nseg; k++) {
        const Seg *g = &s->seg[k];
        if (pos < g->off || pos + n > g->off + g->len) continue;
        if (g->mem) {
            memcpy(b, g->mem + (pos - g->off), (size_t)n);
            return 1;
        }
        PlatFile *pf = piece_file(g->x);
        if (!pf) return 0;
        for (uint64_t r = 0; r < n;) {
            int64_t got = plat_file_pread(pf, b + r, n - r > (1u << 30) ? 1u << 30 : (uint32_t)(n - r), pos - g->off + r);
            if (got <= 0) return 0;
            r += (uint64_t)got;
        }
        return 1;
    }
    return 0;
}

// The unpacked chunk that entry e of a map table (by name) of the served header points at, its (offset, size) pair at
// byte `pair` of the entry; NULL (why set) if it can't be read.
static uint8_t *entry_chunk(const char *table, uint32_t pair, uint32_t e, uint64_t *n, char *why, size_t cap) {
    const Served *s = &served[F_MAP];
    uint32_t count, off;
    const int t = table_named(table, F_MAP);
    if (!table_at(s->hd, s->hd_n, t, &count, &off) || e >= count) {
        snprintf(why, cap, "%s %u is not in the header", table, e);
        return NULL;
    }
    uint64_t at = rd32(s->hd + off + (uint64_t)tables[t].esize * e + pair);
    uint8_t head[48];
    if (!data_read(s, at, head, 48) || memcmp(head, "xbc1", 4) || rd32(head + 4) != 1 || rd32(head + 8) > MAX_CHUNK ||
        rd32(head + 12) < 6 || rd32(head + 12) > MAX_PACKED) {
        snprintf(why, cap, "%s %u's chunk is not a zlib xbc1 chunk", table, e);
        return NULL;
    }
    uint32_t un = rd32(head + 8), packed = rd32(head + 12);
    uint8_t *raw = malloc(packed), *body = malloc(un ? un : 1);
    if (!raw || !body || !data_read(s, at + 48, raw, packed) || !mod_inflate(raw + 2, packed - 6, body, un)) {
        snprintf(why, cap, "%s %u's chunk can't be read or unpacked", table, e);
        free(raw);
        free(body);
        return NULL;
    }
    free(raw);
    *n = un;
    return body;
}
static uint8_t *group_chunk(uint32_t e, uint64_t *n, char *why, size_t cap) {
    return entry_chunk("group", 52, e, n, why, cap);
}

// A site's built chunk (xbc1 with stored zlib blocks, which the game unpacks as any chunk) in memory; NULL when out
// of memory. *len: its size, padded to 16.
static uint8_t *site_chunk(const uint8_t *out, size_t out_n, uint64_t *len) {
    size_t zn = 0;
    uint8_t *z = zlib_stored(out, out_n, &zn);
    *len = align_up(48 + zn, 16);
    uint8_t *mem = z ? calloc(1, *len) : NULL;
    if (mem) {
        memcpy(mem, "xbc1", 4);
        wr32(mem + 4, 1);
        wr32(mem + 8, (uint32_t)out_n);
        wr32(mem + 12, (uint32_t)zn);
        memcpy(mem + 20, "placed", 6);
        memcpy(mem + 48, z, zn);
    }
    free(z);
    return mem;
}

// Serves mem (len bytes) after the map data; its offset, or -1 when the data would pass 4 GB, -2 out of memory.
static int64_t serve_site(Served *s, uint8_t *mem, uint64_t len) {
    uint64_t at = align_up(s->da_n, DATA_ALIGN);
    if (at + len > 0xffffffffull) return -1;
    Seg *q = grow(s->seg, &s->seg_cap, s->nseg, sizeof *q);
    if (!q) return -2;
    s->seg = q;
    s->seg[s->nseg++] = (Seg){at, len, NULL, mem};
    s->da_n = at + len;
    return (int64_t)at;
}

// An added group entry's bytes: the source's entry with the box lo to hi, its chunk pointer at (at, n), and the distance
// from its box the game loads the group at (f32 +48) raised to reach: most of the game's groups load 500 to 1500 m away,
// whatever their chunk asks for. reach 0: as the source.
static void site_entry(uint8_t *e, const uint8_t *from, const float lo[3], const float hi[3], float reach, uint32_t at,
                       uint32_t n) {
    float c[3];
    for (int i = 0; i < 3; i++) c[i] = (lo[i] + hi[i]) / 2;
    memcpy(e, from, 64);
    memcpy(e, hi, 12);
    memcpy(e + 12, lo, 12);
    memcpy(e + 24, c, 12);
    float from_reach;
    memcpy(&from_reach, e + 48, 4);
    if (reach > from_reach) memcpy(e + 48, &reach, 4);
    wr32(e + 52, at);
    wr32(e + 56, n);
}

// Builds ground site t (runtime/map_ground.c) from its source group's chunk src (n bytes) and its ground file: its
// group chunk and its vertex data chunks, served from memory after the data, and their entries. bytes: the sites' built
// bytes so far. 1 made, 0 not (why set; nothing of it is served), -1 out of memory.
static int ground_site(Served *s, Site *t, const uint8_t *src, uint64_t n, uint64_t *bytes, char *why, size_t cap) {
    const Mod *m = &mods[t->last];
    const Ground *q = &m->grounds[t->ground - 1];
    const Piece *x = &m->paths[q->path];
    uint32_t svd, count, off, voff;
    uint64_t svd_n = 0;
    float lo[3], hi[3];
    size_t out_n = 0;
    if (!table_at(s->hd, s->hd_n, table_named("group", F_MAP), &count, &off) ||
        !table_at(s->hd, s->hd_n, table_named("propvd", F_MAP), &count, &voff) ||   // (plan checked both)
        !map_ground_template(src, (size_t)n, q->material, &svd, why, cap))
        return 0;
    if (*bytes + x->ground_size > MAX_SITE_BYTES) {   // (said before the file is read and built)
        snprintf(why, cap, "the sites would hold more than %u MB", MAX_SITE_BYTES >> 20);
        return 0;
    }
    uint8_t *sv = entry_chunk("propvd", 0, svd, &svd_n, why, cap), *g = sv ? ground_read(x, why, cap) : NULL, *out = NULL;
    MapGroundData *vd = calloc(t->nvd, sizeof *vd);
    t->vmem = calloc(t->nvd, sizeof *t->vmem);
    int ret = !vd || !t->vmem ? -1 : 0;
    if (ret || !g) goto done;
    ret = map_ground_group(src, (size_t)n, sv, (size_t)svd_n, g, (size_t)x->len, q->material, q->pos, t->vdi, t->nvd, &out,
                           &out_n, vd, lo, hi, why, cap);
    if (ret != 1) goto done;
    ret = -1;
    if (!(t->mem = site_chunk(out, out_n, &t->mem_n))) goto done;
    uint64_t total = t->mem_n, end = align_up(s->da_n, DATA_ALIGN) + t->mem_n;
    for (uint32_t c = 0; c < t->nvd; c++) {
        uint64_t len = 0;
        if (!(t->vmem[c].d = site_chunk(vd[c].d, vd[c].n, &len))) goto done;
        t->vmem[c].n = (size_t)len;
        free(vd[c].d);
        vd[c].d = NULL;
        total += len;
        end = align_up(end, DATA_ALIGN) + len;
    }
    ret = 0;
    if (*bytes + total > MAX_SITE_BYTES) {
        snprintf(why, cap, "the sites would hold more than %u MB", MAX_SITE_BYTES >> 20);
        goto done;
    }
    if (end > 0xffffffffull) {
        snprintf(why, cap, "the map data would pass 4 GB");
        goto done;
    }
    int64_t at = serve_site(s, t->mem, t->mem_n);   // (fits: only memory can run out)
    if (at < 0) ret = -1;
    float reach;   // the ground file's draw distance
    memcpy(&reach, g + 12, 4);
    if (!ret)
        site_entry(s->hd + off + 64ull * t->dst, s->hd + off + 64ull * t->src, lo, hi, reach, (uint32_t)at,
                   (uint32_t)out_n);
    for (uint32_t c = 0; !ret && c < t->nvd; c++) {
        if ((at = serve_site(s, t->vmem[c].d, t->vmem[c].n)) < 0) ret = -1;
        uint8_t *e = s->hd + voff + 8ull * (t->vdi + c);
        wr32(e, (uint32_t)at);
        wr32(e + 4, (uint32_t)vd[c].n);
    }
    if (ret) goto done;
    *bytes += total;
    say(0, "%s: ground %s (%u tiles) drawn at (%.0f, %.0f) with material %u of group %u as group %u", m->id, x->name,
        rd32(g + 8), t->x, t->z, q->material, t->src, t->dst);
    rt_log("map pieces: group %u built (%llu bytes, xxh64 %016llx), with vertex data %u to %u (%llu bytes)", t->dst,
           (unsigned long long)out_n, (unsigned long long)xxh64(t->mem, (size_t)t->mem_n), t->vdi, t->vdi + t->nvd - 1,
           (unsigned long long)(total - t->mem_n));
    ret = 1;
done:
    free(sv);
    free(g);
    free(out);
    for (uint32_t c = 0; vd && c < t->nvd; c++) free(vd[c].d);
    free(vd);
    if (!ret) {   // nothing of it is served
        free(t->mem);
        for (uint32_t c = 0; c < t->nvd; c++) free(t->vmem[c].d);
        free(t->vmem);
        t->mem = NULL;
        t->vmem = NULL;
    }
    return ret;
}

// The group every site left out points at: a group with no instances (site_empty), built once from the first source
// that reads and shared: its offset in the data (-1: not built yet), its unpacked size and the group it was made from.
typedef struct { int64_t at; uint32_t n, from; } EmptyGroup;

// Makes t's entry one that draws nothing. src: its source's chunk (n bytes), NULL when that can't be read. 1 done, 0
// out of memory, -1 when no source reads (the line said).
static int site_nothing(Served *s, const Site *t, const int *order, const uint8_t *src, uint64_t n, EmptyGroup *eg) {
    uint32_t count, off, voff;
    table_at(s->hd, s->hd_n, table_named("group", F_MAP), &count, &off);   // (plan checked it)
    for (int c = -1; eg->at < 0 && c < nsites; c++) {   // site_empty: from this source, else the others in turn
        uint32_t g = c < 0 ? t->src : sites[order[c]].src;
        if (c < 0 ? !src : g == t->src || (c > 0 && g == sites[order[c - 1]].src)) continue;
        uint64_t gn = n, len = 0;
        char gwhy[200];
        const uint8_t *gc = c < 0 ? src : group_chunk(g, &gn, gwhy, sizeof gwhy);
        uint8_t *eo = NULL;
        size_t eo_n = 0;
        float elo[3], ehi[3];
        int r2 = gc ? map_place_group(gc, (size_t)gn, NULL, 0, NULL, &eo, &eo_n, elo, ehi, gwhy, sizeof gwhy) : 0;
        if (gc != src) free((void *)gc);
        if (r2 < 0) return 0;
        if (r2 != 1) continue;
        site_empty = site_chunk(eo, eo_n, &len);
        free(eo);
        if (!site_empty) return 0;
        eg->at = serve_site(s, site_empty, len);
        if (eg->at == -2) return 0;
        if (eg->at == -1) break;
        eg->n = (uint32_t)eo_n;
        eg->from = g;
        rt_log("map pieces: the empty group built from group %u (%llu bytes)", g, (unsigned long long)eo_n);
    }
    if (eg->at < 0) {
        say(1, "group %u can't be made one that draws nothing; map pieces off", t->dst);
        return -1;
    }
    uint8_t *e = s->hd + off + 64ull * t->dst;
    memcpy(e, s->hd + off + 64ull * eg->from, 64);
    memset(e, 0, 36);   // its box: a point at the origin
    wr32(e + 52, (uint32_t)eg->at);
    wr32(e + 56, eg->n);
    // a ground's vertex data entries: nothing names them, and each is a copy of the first, which the game can load
    if (t->ground && t->vdi && table_at(s->hd, s->hd_n, table_named("propvd", F_MAP), &count, &voff))
        for (uint32_t c = 0; c < t->nvd; c++) memcpy(s->hd + voff + 8ull * (t->vdi + c), s->hd + voff, 8);
    return 1;
}

// Builds each site's chunk (runtime/map_place.c, from the source group's chunk as served) and its added group entry:
// the source's entry with the box over the placements and the chunk pointer at the built chunk, served from memory
// after the data. Sites are built in source group order, so a source chunk is unpacked once however many sites
// use it (their entries keep their numbers). A placement that can't be made is left out with a line naming its mod
// and line. A site none of whose placements can be made, whose source chunk can't be read, or whose chunk would take
// the sites past MAX_SITE_BYTES or the data past 4 GB is left out with a line, and its entry draws nothing: it points
// at a group with no instances (site_nothing). A ground line's site is made by ground_site. 1 when built; 0 out of
// memory; -1 when no source reads to build the empty group from (the line said).
static int place_sites(void) {
    Served *s = &served[F_MAP];
    const int TG = table_named("group", F_MAP);
    uint32_t count, off;
    if (!table_at(s->hd, s->hd_n, TG, &count, &off)) return 1;   // (plan checked it)
    int *order = malloc(sizeof *order * (size_t)nsites), ret = 0;
    uint8_t *src = NULL;   // the source chunk, kept while the next site has the same source group
    uint64_t n = 0, bytes = 0;
    EmptyGroup eg = {-1, 0, 0};
    char src_why[200] = "";
    if (!order) return 0;
    for (int k = 0; k < nsites; k++) {   // by source group, the plan's order among equals
        int j = k;
        for (; j > 0 && sites[order[j - 1]].src > sites[k].src; j--) order[j] = order[j - 1];
        order[j] = k;
    }
    for (int oi = 0; oi < nsites; oi++) {
        Site *t = &sites[order[oi]];
        char why[200] = "", who[300] = "";
        for (int j = 0; j < t->nmods_in && j < SITE_MODS; j++)
            snprintf(who + strlen(who), sizeof who - strlen(who), "%s%s", j ? ", " : "", mods[t->mods[j]].id);
        if (t->nmods_in > SITE_MODS)
            snprintf(who + strlen(who), sizeof who - strlen(who), " and %d more", t->nmods_in - SITE_MODS);
        if (!oi || t->src != sites[order[oi - 1]].src) {
            free(src);
            src = group_chunk(t->src, &n, src_why, sizeof src_why);
        }
        if (t->ground) {
            int made = src ? ground_site(s, t, src, n, &bytes, why, sizeof why) : 0;
            if (made < 0) goto done;
            if (made) continue;
            say(1, "%s: pieces.txt line %u left out: %s; group %u draws nothing", who,
                mods[t->last].grounds[t->ground - 1].line, src ? why : src_why, t->dst);
            if ((ret = site_nothing(s, t, order, src, n, &eg)) < 1) goto done;
            ret = 0;
            continue;
        }
        MapPlace *mp = malloc(sizeof *mp * (size_t)t->np);
        uint8_t *left = calloc((size_t)t->np, 1), *out = NULL;
        size_t out_n = 0;
        float lo[3], hi[3];
        if (!mp || !left) {
            free(mp);
            free(left);
            goto done;
        }
        for (int j = 0; j < t->np; j++) mp[j] = t->p[j].p;
        int r = src ? map_place_group(src, (size_t)n, mp, t->np, left, &out, &out_n, lo, hi, why, sizeof why) : 0;
        if (!src) snprintf(why, sizeof why, "%s", src_why);
        int made = 0;
        for (int j = 0; r == 1 && j < t->np; j++) {
            if (!left[j]) {
                made++;
                continue;
            }
            char what[120];
            snprintf(what, sizeof what, map_place_left_why(left[j]), t->p[j].p.prop);
            say(1, "%s: pieces.txt line %u left out: %s (group %u)", mods[t->p[j].mod].id, t->p[j].line, what, t->src);
        }
        // the placements made whose collision is wanted: where each copy stands and what it copies (place_coli); kept
        // once the site is served
        int mark = ncreqs;
        for (int j = 0; r == 1 && j < t->np; j++) {
            if (left[j] || !t->p[j].coli) continue;
            ColiReq *g = grow(creqs, &creqs_cap, ncreqs, sizeof *creqs);
            if (!g) {
                free(mp);
                free(left);
                free(out);
                goto done;
            }
            creqs = g;
            ColiReq *q = &creqs[ncreqs];
            memset(q, 0, sizeof *q);
            q->mod = t->p[j].mod;
            q->line = t->p[j].line;
            q->group = t->src;
            q->coli = t->p[j].coli;
            q->p = mp[j];
            int s = map_place_source(src, (size_t)n, &mp[j], &q->s);
            if (s < 0) {
                free(mp);
                free(left);
                free(out);
                goto done;
            }
            ncreqs += s == 1;
        }
        free(mp);
        free(left);
        free(t->p);   // built: the placements aren't needed again
        t->p = NULL;
        if (r < 0) goto done;
        if (r == 1 && !made) snprintf(why, sizeof why, "none of them can be made");
        if (r == 1 && made) {
            uint64_t len = 0;
            t->mem = site_chunk(out, out_n, &len);
            free(out);
            if (!t->mem) goto done;
            int64_t at = bytes + len > MAX_SITE_BYTES ? -3 : serve_site(s, t->mem, len);
            if (at == -2) goto done;
            if (at >= 0) {
                t->mem_n = len;
                bytes += len;
                site_entry(s->hd + off + 64ull * t->dst, s->hd + off + 64ull * t->src, lo, hi, 0, (uint32_t)at,
                           (uint32_t)out_n);
                say(0, "%s: %d model%s placed from group %u at (%.0f, %.0f) as group %u", who, made, made == 1 ? "" : "s",
                    t->src, t->x, t->z, t->dst);
                rt_log("map pieces: group %u built (%llu bytes, xxh64 %016llx)", t->dst, (unsigned long long)out_n,
                       (unsigned long long)xxh64(t->mem, (size_t)len));
                continue;
            }
            free(t->mem);
            t->mem = NULL;
            snprintf(why, sizeof why, at == -1 ? "the map data would pass 4 GB" : "the sites would hold more than %u MB",
                     MAX_SITE_BYTES >> 20);
        } else {
            free(out);
        }
        creqs_to(mark);   // a site that draws nothing has no collision either
        say(1, "%s: %d placement%s from group %u left out: %s; group %u draws nothing", who, t->np,
            t->np == 1 ? "" : "s", t->src, why, t->dst);
        if ((ret = site_nothing(s, t, order, src, n, &eg)) < 1) goto done;
        ret = 0;
    }
    ret = 1;
done:
    free(src);
    free(order);
    if (s->nseg > 1) qsort(s->seg, (size_t)s->nseg, sizeof(Seg), seg_order);
    return ret;
}

static int coli_check(const uint8_t *arh, uint64_t an);

// Builds the served headers and data layouts from the game's headers gh and the parsed mods (top first). Each attempt
// checks the mods' collision bodies (coli_check) and plans the map; each names the first mod it refuses, given the mods
// above it, and the higher of the two is left out (plan's reason when both name it) before the next attempt, so a mod
// left out never decides anything for the mods below it. 0 on a failure that leaves the overlay off (out of memory),
// with a line saying so.
static int combine(uint8_t *const *gh, const uint64_t *gn, const uint64_t *game_da, const uint8_t *arh, uint64_t an) {
    Plan pl;
    int base = nlines, base_dropped = lines_dropped, r;
    holding = 1;
    for (;;) {
        int c = open_files_check();   // first, so another reason for the same mod is the one said
        int a = coli_check(arh, an), b = a == PLAN_NOMEM ? PLAN_NOMEM : plan(gh, gn, game_da, &pl);
        if (b == PLAN_NOMEM || (a < 0 && b < 0 && c < 0)) {
            r = b;
            break;
        }
        r = a < 0 ? b : b < 0 ? a : a < b ? a : b;
        if (c >= 0 && (r < 0 || c < r)) r = c;
        lines_back_to(base, base_dropped, 0);   // the attempt's lines go; the mod left out is said, and the next
        mods[r].used = 0;                       // attempt speaks
        mod_release(&mods[r]);
        holding = 0;
        say(1, "%s: map pieces left out: %s", mods[r].id, mods[r].why);
        holding = 1;
        base = nlines;
        base_dropped = lines_dropped;
    }
    held_log();
    if (r == PLAN_NOMEM) {
        say(1, "out of memory putting the map together; map pieces off");
        return 0;
    }
    int used = 0;
    for (int i = 0; i < nmods; i++) used += mods[i].used;
    if (!used) return 0;   // every mod was left out, each with its line
    for (int f = 0; f < NFILE; f++) {
        uint8_t *h = calloc(1, pl.hd_n[f] ? pl.hd_n[f] : gn[f]);
        if (!h) {
            served_free();
            say(1, "out of memory putting the map together; map pieces off");
            return 0;
        }
        memcpy(h, gh[f], gn[f]);
        uint64_t end = gn[f];
        for (int t = 0; t < NTABLE; t++) {   // each table that grows copied to the end with its new entries
            if (tables[t].file != f || !pl.extra[t]) continue;
            uint64_t cw, ow, at = align_up(end, 16);
            table_words(h, gn[f], t, &cw, &ow);   // plan checked that the table is there
            memcpy(h + at, gh[f] + pl.off[t], (size_t)pl.count[t] * tables[t].esize);
            wr32(h + cw, pl.count[t] + pl.extra[t]);
            wr32(h + ow, (uint32_t)at);
            pl.off[t] = (uint32_t)at;
            end = at + (uint64_t)(pl.count[t] + pl.extra[t]) * tables[t].esize;
        }
        if (f == F_NAV) {   // plan sized the header with nav_end, so this never fires; it keeps a slip from writing
                            // past h (map_pieces.py's bytearray grows instead, so it has no twin)
            if (nav_end(&pl.nav, end) > (pl.hd_n[f] ? pl.hd_n[f] : gn[f])) {
                free(h);
                served_free();
                say(1, "the %s header came out bigger than planned; map pieces off", hd_name[f]);
                return 0;
            }
            end = nav_build(h, gh[f], end, &pl);
        }
        served[f] = (Served){.hd = h, .hd_n = end, .game_n = game_da[f], .da_n = game_da[f]};
    }
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        if (!m->used) continue;
        for (int k = 0; k < m->nops; k++) {
            Op *o = &m->ops[k];
            if (!o->kept) continue;
            int64_t en = entry_of(&pl, m, o);
            uint8_t *e = served[o->file].hd + pl.off[o->table] +
                         (en >= 0 ? (uint64_t)en : index_of(m, o->entry)) * tables[o->table].esize;
            if (o->op == OP_SET) {
                uint64_t v = o->ref ? index_of(m, o->ventry) + o->value : o->value;
                if (o->width == 1) e[o->at] = (uint8_t)v;
                else if (o->width == 2) memcpy(e + o->at, &(uint16_t){(uint16_t)v}, 2);
                else wr32(e + o->at, (uint32_t)v);
                continue;
            }
            const Piece *x = &m->paths[o->path];
            wr32(e + o->at, (uint32_t)(x->placed[o->file] - 1));
            wr32(e + o->at + 4, (uint32_t)o->size);
        }
        for (int p = 0; p < m->npaths; p++)
            for (int f = 0; f < NFILE; f++) {
                Piece *x = &m->paths[p];
                if (!x->placed[f]) continue;
                Served *s = &served[f];
                Seg *q = grow(s->seg, &s->seg_cap, s->nseg, sizeof *q);
                if (!q) {
                    served_free();
                    say(1, "out of memory putting the map together; map pieces off");
                    return 0;
                }
                s->seg = q;
                uint64_t len = x->mem ? x->mem_n : x->len;
                s->seg[s->nseg++] = (Seg){x->placed[f] - 1, len, x->mem ? NULL : x, x->mem};
                if (x->placed[f] - 1 + len > s->da_n) s->da_n = x->placed[f] - 1 + len;
                if (x->mem)
                    rt_log("map pieces: %s: %s served with its numbers fixed (%llu bytes, xxh64 %016llx)", m->id,
                           x->name, (unsigned long long)len, (unsigned long long)xxh64(x->mem, (size_t)len));
            }
    }
    for (int f = 0; f < NFILE; f++)   // pieces in place order, for the reads' binary search
        if (served[f].nseg > 1) qsort(served[f].seg, (size_t)served[f].nseg, sizeof(Seg), seg_order);
    return 1;
}

// ---- collision (see "Collision" at the top)
static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// A tagfile section at o of b (n bytes): its tag, whole size (header included) and flags; 0 when it doesn't fit.
static int section(const uint8_t *b, uint64_t n, uint64_t o, const char *tag, uint64_t *size, uint32_t *flags) {
    if (o + 8 > n || memcmp(b + o + 4, tag, 4)) return 0;
    uint32_t w = be32(b + o);
    *size = w & 0x3fffffffu;
    *flags = w >> 30;
    return *size >= 8 && o + *size <= n;
}

// Where the parts of the game's collision file c->game are: a '1RAS' archive (its size at +4, entry count at +12,
// 64-byte entries at 160: offset, size, ...) whose first entry is a Havok tagfile of exactly SDKV, DATA, TYPE and
// INDX (ITEM, PTCH). 0 for any other layout.
static int coli_view(Coli *c) {
    const uint8_t *b = c->game;
    uint64_t n = c->game_n, s;
    uint32_t fl;
    if (n < 160 || memcmp(b, "1RAS", 4)) return 0;
    c->nent = rd32(b + 12);
    if (!c->nent || c->nent > 64 || 160 + 64ull * c->nent > n) return 0;
    for (uint32_t i = 0; i < c->nent; i++) {
        c->ent_off[i] = rd32(b + 160 + 64ull * i);
        c->ent_size[i] = rd32(b + 164 + 64ull * i);
        if ((uint64_t)c->ent_off[i] + c->ent_size[i] > n || c->ent_off[i] < 160 + 64ull * c->nent) return 0;
    }
    uint64_t t = c->ent_off[0], tn, o;
    if (!section(b, t + c->ent_size[0], t, "TAG0", &tn, &c->top_flags)) return 0;
    uint64_t end = t + tn;
    o = t + 8;
    if (!section(b, end, o, "SDKV", &c->sdkv_n, &fl)) return 0;
    c->sdkv_at = o;
    o += c->sdkv_n;
    if (!section(b, end, o, "DATA", &s, &c->data_flags)) return 0;
    c->data_at = o + 8;
    c->data_n = s - 8;
    o += s;
    if (!section(b, end, o, "TYPE", &c->type_n, &fl)) return 0;
    c->type_at = o;
    o += c->type_n;
    uint64_t in;
    if (!section(b, end, o, "INDX", &in, &c->indx_flags) || o + in != end) return 0;
    uint64_t io = o + 8;
    if (!section(b, o + in, io, "ITEM", &s, &c->item_flags) || (s - 8) % 12) return 0;
    c->item_at = io + 8;
    c->item_n = s - 8;
    io += s;
    if (!section(b, o + in, io, "PTCH", &s, &c->ptch_flags) || io + s != o + in) return 0;
    c->ptch_at = io + 8;
    c->ptch_n = s - 8;
    for (uint64_t p = 0; p + 8 <= c->ptch_n;) {   // every patch list inside PTCH
        uint64_t cnt = rd32(b + c->ptch_at + p + 4);
        if (p + 8 + 4 * cnt > c->ptch_n) return 0;
        p += 8 + 4 * cnt;
    }
    return c->item_n >= 12;
}

static Coli *coli_named(const char *name) {
    for (int c = 0; c < ncolis; c++)
        if (!strcmp(colis[c].name, name)) return &colis[c];
    return NULL;
}

static int u64_order(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

// The index of the first of c's pointer fields (offset << 32 | patch type, in order) at or after key.
static uint64_t field_at(const Coli *c, uint64_t key) {
    uint64_t lo = 0, hi = c->nfields;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        if (c->fields[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

// The game's copy of collision file c (its name set), its parts and its pointer fields in order; c->bad when the game
// has none this file reads (read from the game's archive header arh, an bytes). 0 when out of memory.
static int coli_load(Coli *c, const uint8_t *arh, uint64_t an) {
    char key[80];
    snprintf(key, sizeof key, "map/mapcoli/%s.wihkar", c->name);
    c->game = archive_file(arh, an, key, MAX_COLI_FILE, &c->game_n);
    c->bad = !c->game || !coli_view(c);
    if (c->bad) return 1;
    c->game_hash = xxh64(c->game, (size_t)c->game_n);
    const uint8_t *pt = c->game + c->ptch_at;
    for (uint64_t p = 0; p + 8 <= c->ptch_n; p += 8 + 4ull * rd32(pt + p + 4)) c->nfields += rd32(pt + p + 4);
    if (!(c->fields = malloc(8 * (c->nfields ? c->nfields : 1)))) return 0;
    uint64_t n = 0;
    for (uint64_t p = 0; p + 8 <= c->ptch_n; p += 8 + 4ull * rd32(pt + p + 4))
        for (uint32_t j = 0; j < rd32(pt + p + 4); j++)
            c->fields[n++] = (uint64_t)rd32(pt + p + 8 + 4ull * j) << 32 | rd32(pt + p);
    qsort(c->fields, n, 8, u64_order);
    return 1;
}

// Whether a used mod up to lim (in priority order) adds bodies to or changes bodies in collision file name (its
// placed models' bodies included).
static int coli_named_by(int lim, const char *name) {
    for (int i = 0; i <= lim; i++) {
        for (int k = 0; mods[i].used && k < mods[i].ncoli; k++)
            if (mods[i].coli[k].has && !strcmp(mods[i].coli[k].name, name)) return 1;
        if (mods[i].used && mods[i].pcoli.has && !strcmp(mods[i].pcoli.name, name)) return 1;
    }
    return 0;
}

// A slot for collision file name, for mod i: a new one, or one no used mod up to i names; NULL when each of the
// MAX_COLI slots is a file a used mod up to i names.
static Coli *coli_slot(int i, const char *name) {
    Coli *c = ncolis < MAX_COLI ? &colis[ncolis++] : NULL;
    for (int s = 0; !c && s < ncolis; s++)
        if (!coli_named_by(i, colis[s].name)) c = &colis[s];
    if (!c) return NULL;
    free(c->game);
    free(c->fields);
    memset(c, 0, sizeof *c);
    snprintf(c->name, sizeof c->name, "%s", name);
    return c;
}

static int coli_build(Coli *c, int lim, uint64_t *size);
static int coli_quiet;   // coli_build says nothing (a file built again, whose lines were said the first time)

// Each used mod's collision bodies checked against the game's copy of every file it names, in priority order, given
// the used mods above it: PLAN_OK, PLAN_NOMEM, or the index of the first mod to leave out (its why set). combine
// calls it at each attempt, so the body array, the file count and the size limit are judged by used mods only.
static int coli_check(const uint8_t *arh, uint64_t an) {
#define WHY(...)                                      \
    do {                                              \
        snprintf(m->why, sizeof m->why, __VA_ARGS__); \
        return i;                                     \
    } while (0)
    for (int c = 0; c < ncolis; c++) colis[c].first[0] = 0;
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        if (!m->used) continue;
        for (int k = 0; k < m->ncoli; k++) {
            if (!m->coli[k].has || coli_named(m->coli[k].name)) continue;
            Coli *c = coli_slot(i, m->coli[k].name);
            if (!c) WHY("more than %d collision files in all", MAX_COLI);
            if (!coli_load(c, arh, an)) return PLAN_NOMEM;
        }
        for (int k = 0; k < m->ncoli; k++) {
            ColiUse *u = &m->coli[k];
            if (!u->has) continue;
            Coli *c = coli_named(u->name);
            const char *file = m->paths[u->path].name;
            if (c->bad) WHY("this game has no map/mapcoli/%s.wihkar it can read", u->name);
            if (u->made_size != c->game_n || u->made_hash != c->game_hash)
                WHY("made for another game version (its mapcoli/%s differs from this game's)", u->name);
            uint32_t ng = (uint32_t)(c->item_n / 12);
            int fits = u->array && u->array < ng;
            const uint8_t *it = fits ? c->game + c->item_at + 12ull * u->array : NULL;
            uint64_t boff = fits ? rd32(it + 4) : 0, bcnt = fits ? rd32(it + 8) : 0;
            // an array of the game's bodies: at least one (an empty one would sit where the added records go, and
            // the items after it couldn't be told apart from it)
            fits = fits && bcnt && boff + (uint64_t)u->esize * bcnt <= c->data_n;
            for (uint32_t p = 0; p < u->nptrs && fits; p++) {
                uint32_t target = rd32(u->ptrs + 16ull * p + 12);
                fits = target >> 31 || target < ng;
            }
            // no more changed bodies than the game has (each is changed once, checked below), which also bounds the
            // changed records runs_apply makes: a version 3 change costs the file only a few bytes
            fits = fits && u->nover <= bcnt;
            for (uint32_t j = 0; j < u->nover && fits; j++) fits = rd32(u->over_idx + 4ull * j) < bcnt;
            if (!fits) WHY("%s: its bodies don't fit this game's mapcoli/%s", file, u->name);
            if (!runs_apply(u, c->game + c->data_at, boff)) return PLAN_NOMEM;
            if (u->nover) {
                // each game body changed once, and a changed body's pointer fields are the game's: a region 2 field
                // is in the game's patch list of its type at its place, and the others hold a game item's number
                uint8_t *seen = calloc(bcnt, 1);
                uint64_t *mine = malloc(8ull * (u->nptrs ? u->nptrs : 1)), nm = 0;
                if (!seen || !mine) {
                    free(seen);
                    free(mine);
                    return PLAN_NOMEM;
                }
                int twice = 0, wrong = 0;
                for (uint32_t j = 0; j < u->nover && !twice; j++) {
                    uint32_t b = rd32(u->over_idx + 4ull * j);
                    twice = seen[b];
                    seen[b] = 1;
                }
                for (uint32_t p = 0; p < u->nptrs && !wrong; p++) {
                    const uint8_t *e = u->ptrs + 16ull * p;
                    if (rd32(e + 4) != 2) continue;
                    uint32_t off = rd32(e + 8), b = rd32(u->over_idx + 4ull * (off / u->esize));
                    uint64_t key = (boff + (uint64_t)u->esize * b + off % u->esize) << 32 | rd32(e);
                    uint64_t f = field_at(c, key);
                    wrong = f == c->nfields || c->fields[f] != key;
                    mine[nm++] = off;
                }
                qsort(mine, nm, 8, u64_order);
                for (uint32_t j = 0; j < u->nover && !wrong && !twice; j++) {
                    uint64_t lo = boff + (uint64_t)u->esize * rd32(u->over_idx + 4ull * j);
                    for (uint64_t f = field_at(c, lo << 32); f < c->nfields && (c->fields[f] >> 32) < lo + u->esize &&
                                                             !wrong; f++) {
                        uint64_t off = (uint64_t)u->esize * j + ((c->fields[f] >> 32) - lo);
                        if (!bsearch(&off, mine, nm, 8, u64_order)) wrong = rd64(u->over_recs + off) >= ng;
                    }
                }
                free(seen);
                free(mine);
                if (twice) WHY("%s: it changes a game body of mapcoli/%s twice", file, u->name);
                if (wrong) WHY("%s: a pointer field of a changed mapcoli/%s body isn't the game's", file, u->name);
            }
            if (c->first[0] && (u->array != c->array || u->esize != c->esize))
                WHY("%s: its bodies are for another body array than %s's", file, c->first);
        }
        for (int k = 0; k < m->ncoli; k++) {
            if (!m->coli[k].has) continue;
            Coli *c = coli_named(m->coli[k].name);
            if (!c->first[0]) {
                snprintf(c->first, sizeof c->first, "%s", m->id);
                c->array = m->coli[k].array;
                c->esize = m->coli[k].esize;
            }
        }
        for (int k = 0; k < m->ncoli; k++) {   // the file as built with this mod's bodies and those of the mods above
            uint64_t size;
            if (!m->coli[k].has) continue;
            if (!coli_build(coli_named(m->coli[k].name), i, &size)) return PLAN_NOMEM;
            if (size > MAX_COLI_FILE) WHY("its collision bodies would make mapcoli/%s too big", m->coli[k].name);
        }
    }
    return PLAN_OK;
#undef WHY
}

typedef struct { uint32_t ti, n, cap; uint32_t *off; } PList;
static int u32_order(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}
static uint8_t *put_section(uint8_t *w, const char *tag, uint32_t flags, uint64_t size) {
    uint32_t v = (uint32_t)size | flags << 30;
    w[0] = (uint8_t)(v >> 24);
    w[1] = (uint8_t)(v >> 16);
    w[2] = (uint8_t)(v >> 8);
    w[3] = (uint8_t)v;
    memcpy(w + 4, tag, 4);
    return w + 8;
}

// Collision file c built from the game's copy and the used mods' bodies, top mod first (a mod's bodies line, then its
// placed models' bodies): the body array grows in place by every mod's bodies, the game's data after it moves along
// (its items and pointer fields follow), each mod's tail goes to the end of the data (16-aligned; the placed models'
// 64, so their copied meshes keep the alignment they had in their file), its items after the game's, and its pointer
// fields are set to the item numbers they now have and added to the tagfile's patch lists. The other archive entries
// are kept as they are. Only the used mods up to lim (in priority order) are in. With size set, nothing is built:
// *size is the file's size (for coli_check's and place_coli's limit). 0 when out of memory.
static int coli_build(Coli *c, int lim, uint64_t *size) {
    const uint8_t *g = c->game;
    uint32_t ng = (uint32_t)(c->item_n / 12);
    const uint8_t *gi = g + c->item_at;
    uint64_t boff = rd32(gi + 12ull * c->array + 4), ins = boff + (uint64_t)c->esize * rd32(gi + 12ull * c->array + 8);
    // the used mods up to lim that name this file, in priority order (a mod names a file at most once: coli_use)
    int nu = 0, ui[2 * ROMFS_MODS_MAX];
    ColiUse *uu[2 * ROMFS_MODS_MAX];
    for (int i = 0; i <= lim; i++) {
        for (int k = 0; mods[i].used && k < mods[i].ncoli; k++)
            if (mods[i].coli[k].has && !strcmp(mods[i].coli[k].name, c->name)) {
                ui[nu] = i;
                uu[nu++] = &mods[i].coli[k];
            }
        if (mods[i].used && mods[i].pcoli.has && !strcmp(mods[i].pcoli.name, c->name)) {
            ui[nu] = i;
            uu[nu++] = &mods[i].pcoli;
        }
    }
    uint64_t delta = 0, nitems = ng, added = 0;
    uint64_t dn = c->data_n;   // the data: the game's with the bodies inside, then each mod's tail
    for (int j = 0; j < nu; j++) {
        delta += (uint64_t)uu[j]->esize * uu[j]->count;
        added += uu[j]->count;
        nitems += uu[j]->nitems;
    }
    dn += delta;
    for (int j = 0; j < nu; j++) dn = align_up(dn, uu[j]->tail_align ? uu[j]->tail_align : 16) + uu[j]->tail;
    dn = align_up(dn, 16);
    // the patch lists: the game's in their order, then new types as the mods' pointers bring them
    int nl = 0, lcap = 0;
    PList *pl = NULL;
    int ok = 1;
    for (uint64_t p = 0; ok && p + 8 <= c->ptch_n;) {
        uint32_t ti = rd32(g + c->ptch_at + p), cnt = rd32(g + c->ptch_at + p + 4);
        PList *q = grow(pl, &lcap, nl, sizeof *pl);
        if (!(ok = q != NULL)) break;
        pl = q;
        pl[nl] = (PList){ti, 0, cnt, NULL};
        nl++;
        p += 8 + 4ull * cnt;
    }
    for (int j = 0; ok && j < nu; j++) {   // room for each list's new offsets
        const ColiUse *u = uu[j];
        for (uint32_t p = 0; ok && p < u->nptrs; p++) {
            if (rd32(u->ptrs + 16ull * p + 4) == 2) continue;   // in a game body: listed already
            uint32_t ti = rd32(u->ptrs + 16ull * p);
            int l = 0;
            while (l < nl && pl[l].ti != ti) l++;
            if (l == nl) {
                PList *q = grow(pl, &lcap, nl, sizeof *pl);
                if (!(ok = q != NULL)) break;
                pl = q;
                pl[nl++] = (PList){ti, 0, 0, NULL};
            }
            pl[l].cap++;
        }
    }
    uint64_t ptch = 0;
    for (int l = 0; l < nl; l++) ptch += 8 + 4ull * pl[l].cap;
    uint64_t tag = 8 + c->sdkv_n + 8 + dn + c->type_n + 8 + 8 + 12 * nitems + 8 + ptch;
    uint64_t total = c->ent_off[0] + align_up(tag, 128);
    for (uint32_t e = 1; e < c->nent; e++) total += align_up(c->ent_size[e], 128);
    total = align_up(total, 2048);
    if (!size && ok && total <= MAX_COLI_FILE)   // the lists themselves only for a build
        for (int l = 0; ok && l < nl; l++) ok = (pl[l].off = malloc(4ull * (pl[l].cap ? pl[l].cap : 1))) != NULL;
    if (size || !ok || total > MAX_COLI_FILE) {   // measured only (coli_check has judged the size before a build)
        for (int l = 0; l < nl; l++) free(pl[l].off);
        free(pl);
        if (size) *size = total;
        return ok && size;
    }
    uint8_t *out = calloc(1, total);
    uint32_t bcnt = rd32(gi + 12ull * c->array + 8);
    int16_t *own = out ? calloc(bcnt ? bcnt : 1, sizeof *own) : NULL;   // a changed game body's mod + 1
    if (!out || !own) {
        for (int l = 0; l < nl; l++) free(pl[l].off);
        free(pl);
        free(out);
        free(own);
        return 0;
    }
    // the data and the items, written where they go in the file (zero where nothing is written)
    uint8_t *data = out + c->ent_off[0] + 8 + c->sdkv_n + 8, *items = data + dn + c->type_n + 8 + 8;
    memcpy(data, g + c->data_at, ins);
    uint64_t w = ins;
    uint64_t rec_at[2 * ROMFS_MODS_MAX], tail_at[2 * ROMFS_MODS_MAX], first_new[2 * ROMFS_MODS_MAX];   // per use j
    for (int j = 0; j < nu; j++) {
        rec_at[j] = w;
        memcpy(data + w, uu[j]->recs, (size_t)uu[j]->esize * uu[j]->count);
        w += (uint64_t)uu[j]->esize * uu[j]->count;
    }
    memcpy(data + w, g + c->data_at + ins, c->data_n - ins);
    w += c->data_n - ins;
    for (int j = 0; j < nu; j++) {
        w = align_up(w, uu[j]->tail_align ? uu[j]->tail_align : 16);
        tail_at[j] = w;
        memcpy(data + w, uu[j]->tailp, uu[j]->tail);
        w += uu[j]->tail;
    }
    // the items: the game's, moved past the insertion; the body array longer; then each mod's
    memcpy(items, gi, 12ull * ng);
    for (uint32_t k = 1; k < ng; k++)
        if (rd32(items + 12ull * k + 4) >= ins)
            wr32(items + 12ull * k + 4, (uint32_t)(rd32(items + 12ull * k + 4) + delta));
    wr32(items + 12ull * c->array + 8, (uint32_t)(rd32(items + 12ull * c->array + 8) + added));
    uint64_t ni = ng;
    for (int j = 0; j < nu; j++) {
        const ColiUse *u = uu[j];
        first_new[j] = ni;
        for (uint32_t t = 0; t < u->nitems; t++, ni++) {
            const uint8_t *e = u->items + 16ull * t;
            wr32(items + 12 * ni, rd32(e));
            wr32(items + 12 * ni + 4, (uint32_t)((rd32(e + 4) ? tail_at[j] : rec_at[j]) + rd32(e + 8)));
            wr32(items + 12 * ni + 8, rd32(e + 12));
        }
    }
    // the changed game bodies: each the top mod's; a lower mod's change to one is left out, and a line says so
    for (int j = 0; j < nu; j++) {
        ColiUse *u = uu[j];
        int i = ui[j];
        u->over_kept = 0;
        for (uint32_t t = 0; t < u->nover; t++) {
            uint32_t b = rd32(u->over_idx + 4ull * t);
            if (own[b]) {
                if (!coli_quiet)
                    say(1, "%s: mapcoli/%s body %u is %s's (a higher mod); %s's change to it is left out", mods[i].id,
                    c->name, b, mods[own[b] - 1].id, mods[i].id);
                continue;
            }
            own[b] = (int16_t)(i + 1);
            u->over_kept++;
            memcpy(data + boff + (uint64_t)c->esize * b, u->over_recs + (uint64_t)c->esize * t, c->esize);
        }
    }
    // the pointer fields: the game's moved, the mods' set and listed
    uint64_t p = 0;
    for (int l = 0; p + 8 <= c->ptch_n; l++) {   // the game's lists are pl's first, in their order
        uint32_t cnt = rd32(g + c->ptch_at + p + 4);
        for (uint32_t j = 0; j < cnt; j++) {
            uint32_t o = rd32(g + c->ptch_at + p + 8 + 4ull * j);
            pl[l].off[pl[l].n++] = (uint32_t)(o >= ins ? o + delta : o);
        }
        p += 8 + 4ull * cnt;
    }
    for (int j = 0; j < nu; j++) {
        const ColiUse *u = uu[j];
        int i = ui[j];
        for (uint32_t p = 0; p < u->nptrs; p++) {
            const uint8_t *e = u->ptrs + 16ull * p;
            uint32_t target = rd32(e + 12);
            uint64_t v = target >> 31 ? first_new[j] + (target & 0x7fffffffu) : target;
            if (rd32(e + 4) == 2) {   // in a changed game body: set when that change is this mod's
                uint32_t t = rd32(e + 8) / c->esize, b = rd32(u->over_idx + 4ull * t);
                if (own[b] == i + 1) memcpy(data + boff + (uint64_t)c->esize * b + rd32(e + 8) % c->esize, &v, 8);
                continue;
            }
            uint64_t at = (rd32(e + 4) ? tail_at[j] : rec_at[j]) + rd32(e + 8);
            memcpy(data + at, &v, 8);
            int l = 0;
            while (pl[l].ti != rd32(e)) l++;
            pl[l].off[pl[l].n++] = (uint32_t)at;
        }
    }
    // the file: the archive's header, the tagfile, the other entries; each entry 128-aligned, the file 2048
    memcpy(out, g, c->ent_off[0]);
    uint8_t *q = out + c->ent_off[0];
    q = put_section(q, "TAG0", c->top_flags, tag);
    memcpy(q, g + c->sdkv_at, c->sdkv_n);
    q += c->sdkv_n;
    q = put_section(q, "DATA", c->data_flags, 8 + dn);
    q += dn;   // (data, written above)
    memcpy(q, g + c->type_at, c->type_n);
    q += c->type_n;
    q = put_section(q, "INDX", c->indx_flags, 8 + 8 + 12 * nitems + 8 + ptch);
    q = put_section(q, "ITEM", c->item_flags, 8 + 12 * nitems);
    q += 12 * nitems;   // (items, written above)
    q = put_section(q, "PTCH", c->ptch_flags, 8 + ptch);
    for (int l = 0; l < nl; l++) {
        qsort(pl[l].off, pl[l].n, 4, u32_order);
        wr32(q, pl[l].ti);
        wr32(q + 4, pl[l].n);
        memcpy(q + 8, pl[l].off, 4ull * pl[l].n);
        q += 8 + 4ull * pl[l].n;
        free(pl[l].off);
    }
    free(pl);
    uint64_t pos = c->ent_off[0];
    wr32(out + 160, (uint32_t)pos);
    wr32(out + 164, (uint32_t)align_up(tag, 128));
    pos += align_up(tag, 128);
    for (uint32_t e = 1; e < c->nent; e++) {
        memcpy(out + pos, g + c->ent_off[e], c->ent_size[e]);
        wr32(out + 160 + 64ull * e, (uint32_t)pos);
        wr32(out + 164 + 64ull * e, (uint32_t)align_up(c->ent_size[e], 128));
        pos += align_up(c->ent_size[e], 128);
    }
    wr32(out + 4, (uint32_t)total);
    c->out = out;
    c->out_n = total;
    c->out_hash = xxh64(out, (size_t)total);
    c->bodies = (int)added;
    c->changed = 0;
    for (uint32_t b = 0; b < bcnt; b++) c->changed += own[b] != 0;
    free(own);
    c->mods = 0;
    for (int j = 0; j < nu; j++) c->mods += !j || ui[j] != ui[j - 1];   // (a mod may bring two uses)
    return 1;
}

static void coli_free(void) {
    for (int c = 0; c < ncolis; c++) {
        free(colis[c].game);
        free(colis[c].fields);
        free(colis[c].out);
    }
    memset(colis, 0, sizeof colis);
    ncolis = 0;
}

// A collision file's tagfile as runtime/map_place_coli.c reads it.
static MapColiFile coli_file(const Coli *c) {
    return (MapColiFile){c->game + c->data_at, c->data_n, c->game + c->item_at, (uint32_t)(c->item_n / 12),
                         c->fields, c->nfields, c->game + c->type_at, c->type_n};
}

// Each used mod's placed models' collision (map_place_coli.h, from the requests place_sites made), built into
// MAP_COLI_TARGET as bodies of the mod's own (Mod.pcoli), top mod first; then that file is built again with them. A
// mod whose placed models' collision can't be made (a source file this game lacks or has in another version, a layout
// or limit map_place_coli refuses, the target file past its size limit) keeps the models without collision, with a
// line saying why, as does a placement whose prop has no collision of its own in the file its line names. 1 done; 0
// out of memory.
static int place_coli(const uint8_t *arh, uint64_t an) {
    if (!ncreqs) return 1;
    int ret = 0, nsrc = 0, rebuild = 0;
    // the source files loaded here (those the build has no copy of), each once for every mod that names it: at most
    // one per request
    Coli *src = calloc((size_t)ncreqs, sizeof *src);
    MapColiPlace *pl = malloc(sizeof *pl * (size_t)ncreqs);
    const ColiReq **pq = malloc(sizeof *pq * (size_t)ncreqs);
    uint16_t *bodies = malloc(sizeof *bodies * (size_t)ncreqs);
    if (!src || !pl || !pq || !bodies) goto done;
    Coli *c = coli_named(MAP_COLI_TARGET);
    if (!c) {
        c = coli_slot(nmods - 1, MAP_COLI_TARGET);   // a new slot, or one only left-out mods named
        if (!c) {
            say(1, "the placed models' collision is left out: more than %d collision files in all", MAX_COLI);
            ret = 1;
            goto done;
        }
        if (!coli_load(c, arh, an)) goto done;
    }
    if (c->bad) {
        say(1, "the placed models' collision is left out: this game has no map/mapcoli/%s.wihkar it can read",
            MAP_COLI_TARGET);
        ret = 1;
        goto done;
    }
    MapColiFile dst = coli_file(c);
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        if (!m->used) continue;
        int np = 0, nf = 0, fi[MAX_COLI];   // fi: a use's place among the files handed over (-1 not yet, -2 bad)
        MapColiFile files[MAX_COLI];
        for (int k = 0; k < MAX_COLI; k++) fi[k] = -1;
        for (int j = 0; j < ncreqs; j++) {
            const ColiReq *q = &creqs[j];
            int k = q->coli - 1;
            if (q->mod != i) continue;
            if (fi[k] == -1) {
                ColiUse *u = &m->coli[k];
                Coli *s = coli_named(u->name);   // the build's own copy (a file mods add bodies to), else one of ours
                if (!s || !s->game) {
                    s = NULL;
                    for (int x = 0; x < nsrc && !s; x++)
                        if (!strcmp(src[x].name, u->name)) s = &src[x];
                }
                if (!s) {
                    s = &src[nsrc++];
                    snprintf(s->name, sizeof s->name, "%s", u->name);
                    if (!coli_load(s, arh, an)) goto done;
                }
                if (s->bad)
                    say(1, "%s: its placed models' collision from mapcoli/%s is left out: this game has no "
                           "map/mapcoli/%s.wihkar it can read", m->id, u->name, u->name);
                else if (u->made_size != s->game_n || u->made_hash != s->game_hash)
                    say(1, "%s: its placed models' collision from mapcoli/%s is left out: made for another game "
                           "version (its mapcoli/%s differs from this game's)", m->id, u->name, u->name);
                else
                    files[nf] = coli_file(s), fi[k] = nf++;
                if (fi[k] < 0) fi[k] = -2;
            }
            if (fi[k] < 0) continue;
            pl[np] = (MapColiPlace){fi[k], q->group, q->p.prop, {q->s.at[0], q->s.at[1], q->s.at[2]}, q->p.yaw,
                                    q->p.scale, {q->s.from[0], q->s.from[1], q->s.from[2]},
                                    {q->s.sphere[0], q->s.sphere[1], q->s.sphere[2], q->s.sphere[3]}, q->s.others,
                                    q->s.nothers};
            pq[np++] = q;
        }
        uint8_t *out = NULL;
        size_t out_n = 0;
        int meshes = 0, compounds = 0, r = np ? 1 : 0;
        char why[200] = "";
        if (np) r = map_place_coli(files, nf, &dst, pl, np, bodies, &meshes, &compounds, &out, &out_n, why, sizeof why);
        if (r < 0) goto done;
        if (!np) continue;
        if (!r) {
            say(1, "%s: its placed models' collision is left out: %s", m->id, why);
            continue;
        }
        int with = 0;
        for (int k = 0; k < np; k++) {
            with += bodies[k] > 0;
            if (!bodies[k])
                say(1, "%s: pieces.txt line %u: prop %u has no collision of its own in mapcoli/%s; it is placed without",
                    m->id, pq[k]->line, pq[k]->p.prop, m->coli[pq[k]->coli - 1].name);
        }
        if (!out) continue;
        ColiUse *u = &m->pcoli;
        memset(u, 0, sizeof *u);
        snprintf(u->name, sizeof u->name, "%s", MAP_COLI_TARGET);
        u->raw = out;
        u->tail_align = 64;
        const char *drop = NULL;
        char dwhy[200];
        if (!coli_bodies_in(m, u, "the placed models' collision", out_n)) {
            snprintf(dwhy, sizeof dwhy, "%s", m->why);
            drop = dwhy;
        } else if (c->first[0] && (u->array != c->array || u->esize != c->esize)) {
            snprintf(dwhy, sizeof dwhy, "its bodies are for another body array than %s's", c->first);
            drop = dwhy;
        }
        uint64_t size = 0;
        u->has = !drop;
        if (!drop) {
            if (!coli_build(c, nmods - 1, &size)) goto done;   // every used mod's bodies: lower mods' too
            if (size > MAX_COLI_FILE) {
                snprintf(dwhy, sizeof dwhy, "it would make mapcoli/%s too big", MAP_COLI_TARGET);
                drop = dwhy;
            }
        }
        if (drop) {
            say(1, "%s: its placed models' collision is left out: %s", m->id, drop);
            free(u->raw);
            memset(u, 0, sizeof *u);
            continue;
        }
        if (!c->first[0]) {
            snprintf(c->first, sizeof c->first, "%s", m->id);
            c->array = u->array;
            c->esize = u->esize;
        }
        rebuild = 1;
        say(0, "%s: collision for %d placed model%s: %u bod%s (%d compound%s, %d mesh%s copied, %llu KB) in mapcoli/%s",
            m->id, with, with == 1 ? "" : "s", u->count, u->count == 1 ? "y" : "ies", compounds,
            compounds == 1 ? "" : "s", meshes, meshes == 1 ? "" : "es", (unsigned long long)(u->tail + 1023) / 1024,
            MAP_COLI_TARGET);
    }
    if (rebuild) {   // the file built again, with the placed models' bodies
        free(c->out);
        c->out = NULL;
        coli_quiet = 1;
        int built = coli_build(c, nmods - 1, NULL);
        coli_quiet = 0;
        if (!built) goto done;
    }
    ret = 1;
done:
    for (int k = 0; src && k < nsrc; k++) {
        free(src[k].game);
        free(src[k].fields);
    }
    free(src);
    free(pl);
    free(pq);
    free(bodies);
    creqs_to(0);
    free(creqs);
    creqs = NULL;
    creqs_cap = 0;
    return ret;
}

// Whether piece x is read from its file by a served data file: placed in a data file a used mod changes, and not
// patched into memory.
static int served_from_file(const Piece *x) {
    int read = 0;
    for (int f = 0; f < NFILE; f++) read |= map_changed[f] && x->placed[f];
    return read && !x->mem;
}

static int build(void) {   // 1 when the overlay is on
    const char *root = romfs_mods_dir();
    char ids[ROMFS_MODS_MAX][65];
    int n = root ? romfs_mods_enabled(ids, ROMFS_MODS_MAX) : 0;   // without mods whose requirements are unmet
    if (n <= 0) return 0;   // no mods on: nothing allocated, nothing more read
    mods = calloc((size_t)n, sizeof *mods);
    if (!mods) return 0;
    char base[1100];
    for (int i = 0; i < n; i++) {
        Mod *m = &mods[nmods];
        memset(m, 0, sizeof *m);
        snprintf(m->id, sizeof m->id, "%s", ids[i]);
        int kind;
        if ((size_t)snprintf(base, sizeof base, "%s/%s", root, ids[i]) >= sizeof base ||
            !find_ci(base, PIECES_DIR, m->dir, sizeof m->dir, NULL) ||
            !find_ci(m->dir, "pieces.txt", m->txt, sizeof m->txt, &kind) || kind != PLAT_FS_FILE)
            continue;
        if (!plat_file_stat(m->txt, &m->pieces_size, &m->pieces_time)) continue;
        nmods++;
    }
    if (!nmods) {   // enabled mods, none with map pieces: nothing kept
        free(mods);
        mods = NULL;
        return 0;
    }
    uint64_t an = 0;
    uint8_t *arh = rom_read_all("sts.arh", &an);
    uint8_t *gh[NFILE] = {0};
    uint64_t gn[NFILE] = {0}, da[NFILE] = {0}, da_at[NFILE] = {0};
    int ok = arh && !rom_handle("sts.ard", &ard_h);
    for (int f = 0; ok && f < NFILE; f++) {
        uint32_t stored = 0, un = 0;
        ok = (gh[f] = archive_file(arh, an, hd_key[f], MAX_HEADER, &gn[f])) && arh_find(arh, an, da_key[f], &da_at[f], &stored, &un) && !un;
        da[f] = stored;
    }
    if (!ok) {
        free(arh);
        say(1, "the game's map files can't be read from its archive; %d mod%s' map pieces left out", nmods,
            nmods == 1 ? "" : "s");
        for (int f = 0; f < NFILE; f++) free(gh[f]);
        if (ard_h) romfs_close(ard_h);
        ard_h = 0;
        return 0;
    }
    uint64_t gh_hash[NFILE];   // for the made-from lines
    for (int f = 0; f < NFILE; f++) gh_hash[f] = xxh64(gh[f], (size_t)gn[f]);
    int used = 0;
    for (int i = 0; i < nmods; i++) {
        Mod *m = &mods[i];
        uint64_t size = 0;
        uint8_t *text = m->pieces_size <= MAX_PIECES_TXT ? plat_file_read(m->txt, &size) : NULL;
        char *t = text && size <= MAX_PIECES_TXT && !memchr(text, 0, (size_t)size) ? malloc(size + 1) : NULL;
        if (t) {
            memcpy(t, text, size);
            t[size] = 0;
        }
        if (!t)
            snprintf(m->why, sizeof m->why, "pieces.txt can't be read, is over %u MB or has a NUL byte",
                     MAX_PIECES_TXT >> 20);
        free(text);
        m->used = t && parse(m, t, gn, gh_hash) && check_files(m);
        free(t);
        if (!m->used) {
            mod_release(m);
            say(1, "%s: map pieces left out: %s", m->id, m->why);
        }
        used += m->used;
    }
    int on = used && combine(gh, gn, da, arh, an);   // coli_check and place_coli read the game's collision files
    for (int c = 0; on && c < ncolis; c++) {   // each collision file a used mod adds bodies to or changes
        if (!coli_named_by(nmods - 1, colis[c].name)) continue;
        if (!coli_build(&colis[c], nmods - 1, NULL)) {   // (its size was checked): out of memory, so all off, as when
            served_free();                                // the map can't be put together; no mod is half in
            say(1, "out of memory putting mapcoli/%s together; map pieces off", colis[c].name);
            on = 0;
        }
    }
    if (on) {
        map_on = 0;   // a header and its data are served only when a used mod changes them
        for (int f = 0; f < NFILE; f++) {
            map_changed[f] = 0;
            for (int i = 0; i < nmods; i++) map_changed[f] |= mods[i].used && mods[i].uses[f];
            map_on |= map_changed[f];
            if (!map_changed[f]) {   // the game's (or a mod's whole copy), read as usual
                free(served[f].hd);
                free(served[f].seg);
                memset(&served[f], 0, sizeof served[f]);
            }
        }
        if (!map_on) {   // collision only: the map stays the game's, read as usual
            served_free();
            if (ard_h) romfs_close(ard_h);
            ard_h = 0;
        }
        int served_any = map_on;
        for (int c = 0; c < ncolis; c++) served_any |= colis[c].out != NULL;
        on = served_any;
    }
    if (on) {
        for (int f = 0; f < NFILE; f++)
            if (map_changed[f]) served[f].game_at = da_at[f];
        int placed = nsites && map_changed[F_MAP] ? place_sites() : 1;
        if (placed == 1 && !place_coli(arh, an)) placed = 0;
        if (placed < 1) {   // all off, as when the map can't be put together: no mod is half in
            for (int i = 0; i < nmods; i++) mod_release(&mods[i]);
            served_free();
            coli_free();
            if (!placed) say(1, "out of memory placing models; map pieces off");
            on = 0;
        }
    }
    free(arh);
    if (on) {
        for (int f = 0; f < NFILE; f++) {
            if (!map_changed[f]) continue;
            served[f].hd_hash = xxh64(served[f].hd, (size_t)served[f].hd_n);
        }
        for (int i = 0; i < nmods; i++) {
            const Mod *m = &mods[i];
            if (!m->used) continue;
            int bodies = 0, changed = 0;
            for (int k = 0; k < m->ncoli; k++)
                if (m->coli[k].has) {
                    bodies += (int)m->coli[k].count;
                    changed += m->coli[k].over_kept;
                }
            if (m->pcoli.has) bodies += (int)m->pcoli.count;
            char more[96] = "";
            if (bodies) snprintf(more, sizeof more, "; %d collision bod%s", bodies, bodies == 1 ? "y" : "ies");
            if (changed)
                snprintf(more + strlen(more), sizeof more - strlen(more), "%s%d game collision bod%s changed",
                         bodies ? ", " : "; ", changed, changed == 1 ? "y" : "ies");
            say(0, "%s: %d map entr%s (%d added), %d lost to higher mods%s", m->id, m->kept,
                m->kept == 1 ? "y" : "ies", m->nadds, m->lost, more);
        }
        for (int f = 0; f < NFILE; f++)
            if (map_changed[f])
                rt_log("map pieces: %s %llu bytes (xxh64 %016llx); data %llu + %llu bytes in %d piece%s", hd_name[f],
                       (unsigned long long)served[f].hd_n, (unsigned long long)served[f].hd_hash,
                       (unsigned long long)served[f].game_n, (unsigned long long)(served[f].da_n - served[f].game_n),
                       served[f].nseg, served[f].nseg == 1 ? "" : "s");
        for (int c = 0; c < ncolis; c++)
            if (colis[c].out)
                rt_log("map pieces: mapcoli/%s %llu bytes (xxh64 %016llx); %d bod%s added, %d changed, from %d mod%s",
                       colis[c].name, (unsigned long long)colis[c].out_n, (unsigned long long)colis[c].out_hash,
                       colis[c].bodies, colis[c].bodies == 1 ? "y" : "ies", colis[c].changed, colis[c].mods,
                       colis[c].mods == 1 ? "" : "s");
        // a mod's whole copy or file patch (<key>.xpatch, runtime/file_patch.c) of a file served from pieces is not used
        // beside them: a patch is made against the game's bytes, and the served file is built from those and every mod's
        // pieces
        for (int i = 0; i < n; i++) {
            char path[1300];
            int kind;
            if ((size_t)snprintf(base, sizeof base, "%s/%s", root, ids[i]) >= sizeof base ||
                !find_ci(base, "romfs/map", path, sizeof path, &kind) || kind == PLAT_FS_FILE)
                continue;   // no map files of its own
            for (int f = 0; f < 2 * NFILE + ncolis; f++) {
                char key[80], rel[96];
                if (f < 2 * NFILE && !map_changed[f % NFILE]) continue;
                if (f >= 2 * NFILE && !colis[f - 2 * NFILE].out) continue;
                if (f < 2 * NFILE) snprintf(key, sizeof key, "%s", f < NFILE ? hd_key[f] : da_key[f - NFILE]);
                else snprintf(key, sizeof key, "map/mapcoli/%s.wihkar", colis[f - 2 * NFILE].name);
                int own = 0;   // the mod's own pieces of that file are used: its copies are for builds without pieces
                for (int j = 0; j < nmods && !own; j++) {
                    const Mod *m = &mods[j];
                    if (!m->used || strcmp(m->id, ids[i])) continue;
                    if (f < 2 * NFILE) own = m->uses[f % NFILE];
                    for (int k = 0; f >= 2 * NFILE && k < m->ncoli; k++)
                        own |= m->coli[k].has && !strcmp(m->coli[k].name, colis[f - 2 * NFILE].name);
                    if (f >= 2 * NFILE) own |= m->pcoli.has && !strcmp(m->pcoli.name, colis[f - 2 * NFILE].name);
                }
                for (int patch = 0; patch < 2; patch++) {
                    const char *what = patch ? "patch" : "whole", *ext = patch ? FILE_PATCH_EXT : "";
                    snprintf(rel, sizeof rel, "romfs/%s%s", key, ext);
                    if (!find_ci(base, rel, path, sizeof path, &kind) || kind != PLAT_FS_FILE) continue;
                    if (own)
                        say(0, "%s: its %s %s%s is for builds without map pieces; its pieces are used", ids[i], what,
                            key, ext);
                    else
                        say(1, "%s: its %s %s%s is left out (map pieces are on); make it pieces with tools/map_pieces.py",
                            ids[i], what, key, ext);
                }
            }
        }
        for (int c = 0; c < ncolis; c++) {   // the game's copies are not needed any more
            free(colis[c].game);
            free(colis[c].fields);
            colis[c].game = NULL;
            colis[c].fields = NULL;
        }
        for (int i = 0; i < nmods; i++) {   // the bodies are in the built files
            for (int k = 0; k < mods[i].ncoli; k++) {
                free(mods[i].coli[k].raw);
                free(mods[i].coli[k].over_buf);
                mods[i].coli[k].raw = NULL;
                mods[i].coli[k].over_buf = NULL;
            }
            free(mods[i].pcoli.raw);   // (its counts stay for the lines)
            mods[i].pcoli.raw = NULL;
            for (int p = 0; p < mods[i].npaths; p++) {   // a file no served read uses is closed (its path stays)
                Piece *x = &mods[i].paths[p];
                if (x->f && !served_from_file(x)) {
                    plat_file_close(x->f);
                    x->f = NULL;
                    x->state = PIECE_SHUT;
                }
            }
        }
    } else {
        for (int i = 0; i < nmods; i++) mod_release(&mods[i]);
        served_free();
        coli_free();
        if (ard_h) romfs_close(ard_h);
        ard_h = 0;
    }
    for (int f = 0; f < NFILE; f++) free(gh[f]);
    for (int i = 0; i < nmods; i++) {   // the lines are in the built headers; map_overlay_changed needs only the files
        free(mods[i].ops);
        free(mods[i].adds);
        free(mods[i].places);
        free(mods[i].grounds);
        mods[i].ops = NULL;
        mods[i].adds = NULL;
        mods[i].places = NULL;
        mods[i].grounds = NULL;
        mods[i].ops_cap = mods[i].adds_cap = mods[i].places_cap = mods[i].grounds_cap = 0;
    }
    return on;
}

// The build runs once per run, on the first thread that asks for a map or collision file (at the title), and holds
// lock throughout: it reads the game's archive and puts each file together. Its time grows with the pieces' line
// count, the collision files built and the place lines' sites: 4 to 9 ms measured for a test area's map pieces alone,
// about 30 ms with collision files, 35 ms with one 30-model site (its source chunk, 10 MB, unpacked and copied), 6 ms
// more for that site's collision (its source collision file, 7.5 MB, read once and scanned per prop and body kind), about
// 8 ms to check and convert a ground of 196 tiles (a 13 MB file; its reads and packing come on top), up
// to 315 ms while four games started at once. The limits bound the worst: at most 16 sites, each source chunk at most
// 256 MB unpacked, the sites' chunks at most 512 MB together, and at most 16 ground files of 192 MB a mod, each read at
// the check and, for the grounds that fit the 512 MB, at the build. Only threads asking for a map or
// collision file wait for it, and they need the result; no served file has a handle yet (handles are made after state
// is 1), so no read waits, and every other file's open passes without the lock.
// After the build, one thread opens the navmesh tiles the build left shut, so a cold PC's slow opens (up to ~100 ms
// each) are paid in the background at the title rather than by a loader thread the frame may wait on (a map jump onto
// a mod's tiles). It opens through piece_file, as a first read would: a loader thread asking for a tile it is opening
// waits for that open, and one it has opened is read at once. It runs to its end (or to the game's exit) and is never
// joined: it touches only each piece's file, state and tries, and nothing frees mods[] or their pieces after the build.
static PlatFile *piece_file(Piece *x);
static int prefetch_off;           // the tests: no background opens, to race their own readers on unopened tiles
static int prefetch_wanted(const Piece *x) {
    return served_from_file(x) && !x->eager && __atomic_load_n(&x->state, __ATOMIC_ACQUIRE) == PIECE_SHUT;
}
static void prefetch(void *arg) {
    (void)arg;
    uint64_t t0 = plat_now_ns();
    int n = 0, failed = 0;
    for (int i = 0; i < nmods; i++)
        for (int p = 0; mods[i].used && p < mods[i].npaths; p++) {
            Piece *x = &mods[i].paths[p];
            if (!prefetch_wanted(x)) continue;
            failed += !piece_file(x);
            n++;
        }
    if (n) rt_log("map pieces: %d navmesh tile%s opened in the background in %.1f s%s", n, n == 1 ? "" : "s",
                  (double)(plat_now_ns() - t0) / 1e9, failed ? " (some can't be opened: see above)" : "");
}

static void build_once(void) {
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE)) return;
    plat_mutex_lock(&lock);
    if (!state) {
        uint64_t t0 = plat_now_ns();
        int on = build();
        if (lines_dropped) {
            char more[80];
            snprintf(more, sizeof more, "%d more line%s in the log", lines_dropped, lines_dropped == 1 ? "" : "s");
            lines[nlines].text = strdup(more);
            lines[nlines].left_out = 0;
            if (lines[nlines].text) nlines++;
        }
        __atomic_store_n(&state, on ? 1 : -1, __ATOMIC_RELEASE);   // every line and file is in place before
        if (!on) {
            if (nmods) rt_log("map pieces: off (no map pieces could be used)");
            else rt_log("map pieces: off (no enabled mod has map pieces)");
        } else {
            rt_log("map pieces: on, built in %.1f ms", (double)(plat_now_ns() - t0) / 1e6);
            int tiles = 0;
            for (int i = 0; i < nmods && !prefetch_off && !tiles; i++)
                for (int p = 0; mods[i].used && p < mods[i].npaths && !tiles; p++) tiles = prefetch_wanted(&mods[i].paths[p]);
            PlatThread *t = tiles ? plat_thread_new(prefetch, NULL, "map pieces") : NULL;
            if (t) plat_thread_detach(t);
        }
    }
    plat_mutex_unlock(&lock);
}

// ---- serving
// The served file a key names: 0/1 a header, 2/3 a data file, 2 * NFILE + c collision file c; -1 for none. Before
// the build, a key that may be served gives -2.
static int which_of(const char *key) {
    if (!strncmp(key, "map/" MAP ".", sizeof "map/" MAP "." - 1)) {
        for (int f = 0; f < NFILE; f++) {
            if (!strcmp(key, hd_key[f])) return f;
            if (!strcmp(key, da_key[f])) return NFILE + f;
        }
        return -1;
    }
    size_t n = strlen(key);
    if (strncmp(key, "map/mapcoli/", 12) || n < 12 + 7 + 1 || strcmp(key + n - 7, ".wihkar")) return -1;
    if (!__atomic_load_n(&state, __ATOMIC_ACQUIRE)) return -2;
    for (int c = 0; c < ncolis; c++)
        if (colis[c].out && strlen(colis[c].name) == n - 19 && !strncmp(key + 12, colis[c].name, n - 19))
            return 2 * NFILE + c;
    return -1;
}

// The served file key is (which_of), building the overlay first when key may be served; -1 when it isn't served.
static int claimed(const char *key) {
    int w = key && !strncmp(key, "map/", 4) ? which_of(key) : -1;
    if (w == -1) return -1;
    build_once();
    if (w == -2) w = which_of(key);   // a collision file: known once the build has run
    return state == 1 && w >= 0 && (w >= 2 * NFILE || map_changed[w % NFILE]) ? w : -1;
}

int map_overlay_claims(const char *key) { return claimed(key) >= 0; }

// Which served file a RomFS path ("rom:/map/ma9990.wismhd") is, when the overlay serves it; else -1.
static int served_path(const char *path) {
    if (!path) return -1;
    const char *colon = strchr(path, ':');
    const char *p = colon ? colon + 1 : path;
    while (*p == '/' || *p == '\\') p++;
    // every RomFS open and entry check passes here: only a map path gets the copy below
    static const char prefix[] = "map/";
    for (size_t i = 0; i < sizeof prefix - 1; i++)
        if (tolower((unsigned char)p[i]) != prefix[i] && !(prefix[i] == '/' && p[i] == '\\')) return -1;
    char key[64];
    size_t n = strlen(p);
    if (n >= sizeof key) return -1;
    for (size_t i = 0; i <= n; i++) key[i] = p[i] == '\\' ? '/' : (char)tolower((unsigned char)p[i]);
    return claimed(key);
}

int map_overlay_serves(const char *path) { return served_path(path) >= 0; }

int map_overlay_open(const char *path, uint64_t *out) {
    int w = out ? served_path(path) : -1;
    if (w < 0) return 0;
    plat_mutex_lock(&lock);
    for (int j = 0; j < NH; j++)
        if (!handles[j].used) {
            handles[j].used = 1;
            handles[j].which = (uint8_t)w;
            plat_mutex_unlock(&lock);
            *out = MAP_OVERLAY_HANDLE_BASE + (uint64_t)j;
            return 1;
        }
    plat_mutex_unlock(&lock);
    rt_fatal("map pieces: file handle table full (%d open)", NH);
}

int map_overlay_handle(uint64_t h) { return h >= MAP_OVERLAY_HANDLE_BASE && h < MAP_OVERLAY_HANDLE_BASE + NH; }

static int slot(uint64_t h) {
    if (!map_overlay_handle(h)) return -1;
    int j = (int)(h - MAP_OVERLAY_HANDLE_BASE);
    plat_mutex_lock_shared(&lock);
    int w = handles[j].used ? handles[j].which : -1;
    plat_mutex_unlock_shared(&lock);
    return w;
}

uint32_t map_overlay_size(int64_t *out, uint64_t h) {
    int w = slot(h);
    if (!out || w < 0) return FS_R_INVALID;
    *out = (int64_t)(w < NFILE ? served[w].hd_n : w < 2 * NFILE ? served[w - NFILE].da_n : colis[w - 2 * NFILE].out_n);
    return 0;
}

// The open file of piece x for a served read; NULL: this read gets zeros. A navmesh tile is opened after the build (in
// the background) or at its first read, whichever comes first; the game's loader threads read at once, so one thread
// opens it and any other asking meanwhile waits for that (an open takes well under a millisecond, up to ~100 ms on a
// cold PC). The header was built for the size check_files found, so a file of that size is read as it is now, even
// when its date changed since the start (a mod reinstalled, or the tile made again; a different tile of the same size
// may not match the header it was placed by), with one log line. One of another size reads as zeros until the next
// start; one that can't be opened (gone, or held by another program) reads as zeros and is tried again at a read a
// second or more later, PIECE_TRIES times in all, then reads as zeros until the next start; one log line each. A failed or short read would end the
// game. Zeros are a tile with no navmesh: a map jump to a spot only that tile covers may not finish loading.
#define PIECE_TRIES 3
static int piece_retry_ms = 1000;   // between tries: one game load reads a tile in several calls (the tests: less)
static uint32_t pieces_opened;   // opens tried after the build (the tests count them)
static PlatFile *piece_file(Piece *x) {
    int st = __atomic_load_n(&x->state, __ATOMIC_ACQUIRE);
    uint64_t retry = __atomic_load_n(&x->retry_ns, __ATOMIC_RELAXED);
    if (st == PIECE_SHUT && retry && plat_now_ns() < retry)
        return NULL;   // a failed open not long ago: this read gets zeros, without trying again yet
    if (st == PIECE_SHUT &&
        __atomic_compare_exchange_n(&x->state, &st, PIECE_OPENING, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        retry = __atomic_load_n(&x->retry_ns, __ATOMIC_RELAXED);   // another thread's open may have failed between
        if (retry && plat_now_ns() < retry) {                       // the check above and this one's turn
            __atomic_store_n(&x->state, PIECE_SHUT, __ATOMIC_RELEASE);
            return NULL;
        }
        PlatFile *f = plat_file_open_shared(x->host);
        PlatFileId id;
        int64_t size = 0, time = 0;
        int got = f && plat_file_id(f, &id), same = got && id.size == x->len;
        __atomic_fetch_add(&pieces_opened, 1, __ATOMIC_RELAXED);
        if (same) {
            if (plat_file_stat(x->host, &size, &time) && time != x->time)
                rt_log("map pieces: %s changed since the game started, at the same size: it is read as it is now",
                       x->host);
            x->f = f;
            __atomic_store_n(&x->state, PIECE_OPEN, __ATOMIC_RELEASE);
            return f;
        }
        if (f) plat_file_close(f);
        int last = got || ++x->tries >= PIECE_TRIES;   // another size: for good; not opened: tried again
        if (got)
            rt_log("map pieces: %s changed size since the game started; it reads as zeros (no tile there) until the "
                   "next start", x->host);
        else if (last)
            rt_log("map pieces: %s can't be opened (gone, or held by another program); it reads as zeros (no tile "
                   "there) until the next start", x->host);
        else
            rt_log("map pieces: %s can't be opened (gone, or held by another program); tried again at a read %.1f s "
                   "or more from now", x->host, piece_retry_ms / 1000.0);
        __atomic_store_n(&x->retry_ns, plat_now_ns() + (uint64_t)piece_retry_ms * 1000000, __ATOMIC_RELAXED);
        __atomic_store_n(&x->state, last ? PIECE_GONE : PIECE_SHUT, __ATOMIC_RELEASE);
        return NULL;
    }
    for (int spins = 0; st == PIECE_OPENING; spins++) {   // the open in hand takes up to ~100 ms: don't hold a core
        // (a sleep of 1 ms can last a scheduler tick, ~16 ms on Windows: a waiter may wait that much past the open)
        if (spins < 64) plat_yield();
        else plat_sleep_ms(1);
        st = __atomic_load_n(&x->state, __ATOMIC_ACQUIRE);
    }
    return st == PIECE_OPEN ? x->f : NULL;
}

uint32_t map_overlay_read(uint64_t *out, uint64_t h, int64_t offset, void *buffer, uint64_t size) {
    int w = slot(h);
    if (!out || w < 0 || offset < 0 || (!buffer && size)) return FS_R_INVALID;
    if (w >= 2 * NFILE) {   // a collision file, from memory
        const Coli *c = &colis[w - 2 * NFILE];
        if ((uint64_t)offset > c->out_n) return FS_R_INVALID;
        uint64_t n = size < c->out_n - (uint64_t)offset ? size : c->out_n - (uint64_t)offset;
        memcpy(buffer, c->out + offset, (size_t)n);
        *out = n;
        return 0;
    }
    const Served *s = &served[w % NFILE];
    uint64_t total = w < NFILE ? s->hd_n : s->da_n, pos = (uint64_t)offset;
    if (pos > total) return FS_R_INVALID;
    uint64_t n = size < total - pos ? size : total - pos;
    uint8_t *b = buffer;   // memcpy into a frozen page faults and thaws it; only the kernel's write (pread) needs mem_thaw
    if (w < NFILE) {
        memcpy(b, s->hd + pos, (size_t)n);
        *out = n;
        return 0;
    }
    uint64_t done = 0;
    if (pos < s->game_n) {   // the game's bytes, read in place from the archive
        uint64_t k = n < s->game_n - pos ? n : s->game_n - pos, got = 0;
        if (romfs_read(&got, ard_h, (int64_t)(s->game_at + pos), b, k) || got != k)
            rt_fatal("map pieces: read of the game's %s failed at %llu", da_key[w - NFILE], (unsigned long long)pos);
        done = k;
    }
    while (done < n) {
        uint64_t at = pos + done;
        int lo = 0, hi = s->nseg;   // the first segment ending after at
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (s->seg[mid].off + s->seg[mid].len <= at) lo = mid + 1;
            else hi = mid;
        }
        uint64_t left = n - done;
        if (lo == s->nseg || s->seg[lo].off > at) {   // padding before the next piece
            uint64_t k = lo == s->nseg ? left : s->seg[lo].off - at;
            if (k > left) k = left;
            memset(b + done, 0, (size_t)k);
            done += k;
            continue;
        }
        const Seg *g = &s->seg[lo];
        uint64_t in = at - g->off, k = g->len - in < left ? g->len - in : left;
        PlatFile *pf = g->mem ? NULL : piece_file(g->x);
        if (g->mem) {
            memcpy(b + done, g->mem + in, (size_t)k);
        } else if (!pf) {
            memset(b + done, 0, (size_t)k);
        } else {
            mem_thaw((uint64_t)(uintptr_t)(b + done), k);
            for (uint64_t r = 0; r < k;) {
                uint32_t c = k - r > 0x40000000 ? 0x40000000 : (uint32_t)(k - r);
                int64_t got = plat_file_pread(pf, b + done + r, c, in + r);
                if (got <= 0)
                    rt_fatal("map pieces: a mod's map piece came back short (was it rewritten while the game runs?)");
                r += (uint64_t)got;
            }
        }
        done += k;
    }
    *out = n;
    return 0;
}

void map_overlay_close(uint64_t h) {
    int ok = map_overlay_handle(h);
    plat_mutex_lock(&lock);
    if (ok) {
        ok = handles[h - MAP_OVERLAY_HANDLE_BASE].used;
        handles[h - MAP_OVERLAY_HANDLE_BASE].used = 0;
    }
    plat_mutex_unlock(&lock);
    if (!ok) rt_fatal("map pieces: close of invalid file handle %#llx", (unsigned long long)h);
}

// ---- the Mods tab
int map_overlay_state(void) { return __atomic_load_n(&state, __ATOMIC_ACQUIRE); }

int map_overlay_line(int i, char *out, size_t cap, int *left_out) {
    if (!map_overlay_state() || i < 0 || i >= nlines) return 0;
    snprintf(out, cap, "%s", lines[i].text);
    if (left_out) *left_out = lines[i].left_out;
    return 1;
}

int map_overlay_changed(void) {
    int st = map_overlay_state();
    if (!st) return 0;   // not built yet: it will be built from the mods as they are
    const char *root = romfs_mods_dir();
    char ids[ROMFS_MODS_MAX][65];
    int n = root ? romfs_mods_enabled(ids, ROMFS_MODS_MAX) : 0, k = 0;
    for (int i = 0; i < n; i++) {
        char base[1100], dir[1100], path[1200];
        int64_t size, time;
        int kind;
        if ((size_t)snprintf(base, sizeof base, "%s/%s", root, ids[i]) >= sizeof base ||
            !find_ci(base, PIECES_DIR, dir, sizeof dir, NULL) ||
            !find_ci(dir, "pieces.txt", path, sizeof path, &kind) || kind != PLAT_FS_FILE)
            continue;
        if (!plat_file_stat(path, &size, &time)) continue;
        if (k >= nmods || strcmp(mods[k].id, ids[i]) || mods[k].pieces_size != size || mods[k].pieces_time != time) return 1;
        // its pieces, replaced (or one missing put in) with pieces.txt left as it was: one listing, found as
        // check_files finds them, compared with that start's listing (an edit made through another hard link of a
        // piece, which the listing doesn't show on Windows, applies at the next start without this asking for it)
        Listing l;
        list_dir(mods[k].dir, &l);
        int moved = 0;
        for (int p = 0; p < mods[k].npaths && !moved; p++) {
            const Piece *x = &mods[k].paths[p];
            const Listed *e = listed(&l, x->name);
            int file = e && e->kind == PLAT_FS_FILE;
            if (x->missing) moved = file;
            else if (x->host[0] && x->listed_size) moved = !file || e->size != x->listed_size || e->time != x->listed_time;
        }
        free(l.e);
        if (moved) return 1;
        k++;
    }
    return k != nmods;
}

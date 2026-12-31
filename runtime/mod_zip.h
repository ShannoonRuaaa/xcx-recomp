// Unpacks a mod zip (runtime/mod_library.c), by the rules of installer/mod_layout.py (from_romfs, take_root): the
// files below the last "romfs" folder of each path, without a leading "mod/" (the XCXDE mod loader's layout), go to
// <folder>/romfs/<path>; the MOD_ROOT entries of the mod's folder, the one folder that holds the romfs folder (in any
// case; a zip with several holds none), go to <folder>/<entry>. A name Setup would not write (installer/archive.py,
// safe_name: "..", absolute, a drive letter, a device name, a part ending in a dot or space, not UTF-8), a symbolic
// link, a path of more than 128 parts or a folder above romfs named with another game's title id refuses the whole
// zip, as do two files whose paths differ only in (ASCII) case. A zip without a romfs folder is a mod too when it holds
// one mod.json and nothing but that folder's MOD_ROOT entries, and texts and pictures beside or above them: a mod of
// settings, rules or collections (from_data). Its caller sees that the mod.json names no script. A zip whose mod runs a
// script, a drawing or a page beside its game files is refused, since that would be left out: a main.lua beside a
// mod.ini, or a .lua or .wasm beside a mod.json that names one, in a folder with a romfs folder or one above it
// (refuse_script_mod).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define MOD_ZIP_LIMIT ((uint64_t)16 << 30)   // bytes a mod may unpack to

// What the game reads from a mod's own folder, mods/<id>/, beside romfs/: a file, or a folder (ending in '/') with
// everything below it. A '*' stands for a language code (mod_root_lang). Matched in any case, installed in this
// spelling. installer/mod_layout.py MOD_ROOT is the same
// list (tests/mods_manager_test.py compares them). mod_zip_unpack_romfs takes these from beside a zip's romfs folder,
// and runtime/mod_library.c (lift_root_files) from beside a hand-unpacked mod's.
static const char *const MOD_ROOT[] = {"mod.json",    // its names for data tables (mod_state.c, mod_manifest_read)
                                       "cheats/",     // its Atmosphere cheat files (cheats.c, load_mod)
                                       "minimap/",    // its minimap tiles (minimap_tiles.c)
                                       "mapscreen/",  // its map screen tiles (minimap_tiles.c)
                                       "collectopedia/",   // collectible pictures, region banners (collect_sheets.c)
                                       "variants/",    // file sets its settings page picks (romfs_mods.c, mod_state.c)
                                       "card/",       // its card's pictures (mod_catalog_card.c)
                                       "collections/",   // its collections of mods (mod_catalog_collections.c)
                                       // its page, also per language (mod_catalog_docs.h), and the page's pictures
                                       "README.md", "README.*.md", "CHANGELOG.md", "CHANGELOG.*.md", "pictures/",
                                       // docs/tutorials.md, docs/mod-folders.md: a mod's or a feature's texts (folder_text.c), tutorial pictures
                                       // (tutorials_mod.c) and artwork
                                       "text/", "tutorial/", "art/"};

// What a library entry of way 3 takes from its zip beside romfs/: folders of files alone. The rest of such a mod is in the library, where
// it was read, so nothing else of the zip is used. Fixed, whatever MOD_ROOT gets: an entry installs the same with every version.
// installer/mod_layout.py, ZIP_BESIDE, is the same.
static const char *const MOD_ZIP_BESIDE[] = {"minimap/", "mapscreen/", "collectopedia/", "variants/", "art/"};

static inline char mod_root_low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static inline int mod_root_same(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (mod_root_low(a[i]) != mod_root_low(b[i])) return 0;
    return 1;
}

// A language code of n bytes as the menu spells it (ui_text.c, menu_lang), into out: two or three letters, then maybe
// '-' and a region of two letters or a script of four ("RU" -> "ru", "ZH-hans" -> "zh-Hans", "pt-br" -> "pt-BR").
// 0 when it is not one, so README.example.md is not a page.
static inline int mod_root_lang(const char *s, size_t n, char out[9]) {
    size_t dash = 0;
    while (dash < n && s[dash] != '-') dash++;
    size_t rest = dash < n ? n - dash - 1 : 0;
    if (dash < 2 || dash > 3 || (dash < n && rest != 2 && rest != 4)) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = mod_root_low(s[i]);
        if (i != dash && (c < 'a' || c > 'z')) return 0;
        out[i] = i > dash && (rest == 2 || i == dash + 1) ? (char)(c - 32) : c;
    }
    out[n] = 0;
    return 1;
}

// Whether name (one part of a path) is the MOD_ROOT entry, in any case; its spelling in the mod's folder, without a
// folder's '/', into out (MOD_ROOT_NAME bytes).
#define MOD_ROOT_NAME 32
static inline int mod_root_name(const char *entry, const char *name, char *out) {
    const char *star = strchr(entry, '*');
    size_t len = strlen(entry), n = strlen(name);
    if (!star) {
        if (entry[len - 1] == '/') len--;
        if (n != len || !mod_root_same(name, entry, n)) return 0;
        memcpy(out, entry, n);
        out[n] = 0;
        return 1;
    }
    size_t head = (size_t)(star - entry), tail = len - head - 1;
    char lang[9];
    if (n <= head + tail || n - head - tail > 8 || !mod_root_same(name, entry, head) ||
        !mod_root_same(name + n - tail, star + 1, tail) || !mod_root_lang(name + head, n - head - tail, lang))
        return 0;
    memcpy(out, entry, head);
    memcpy(out + head, lang, n - head - tail);
    memcpy(out + n - tail, star + 1, tail + 1);
    return 1;
}

// zip: the whole archive in memory. folder: an existing, empty directory. NULL on success, else an English reason
// (the folder may then hold part of the files; the caller deletes it).
const char *mod_zip_unpack_romfs(const uint8_t *zip, size_t size, const char *folder);
// The same for the zip of a mod whose own files are in the library: romfs/, which it must have, and MOD_ZIP_BESIDE. What else the mod's
// folder holds is left out, a script too.
const char *mod_zip_unpack_game_files(const uint8_t *zip, size_t size, const char *folder);

// Every file of a zip into folder (created as needed), by the same name rules; strip_top: every entry must be in one
// top folder, which is left out (make_release.py's zips hold XCX-Setup/...). tick (may be NULL) is called before each
// entry with the entries done and the total, and once at the end; returning 0 stops the unpack with MOD_ZIP_STOPPED.
// NULL on success, MOD_ZIP_WRITE_FAILED when a file could not be written, else an English reason (the folder may then
// hold part of the files; the caller deletes it). Nothing is written unless every entry passes the checks first.
#define MOD_ZIP_STOPPED "the unpack was stopped"
#define MOD_ZIP_NOT_WRITTEN "a file could not be written to the mods folder"   // mod_zip_unpack_romfs's
#define MOD_ZIP_NO_MEMORY "out of memory"
#define MOD_ZIP_SCRIPT "the zip has a script beside its game files, which can't be installed from a zip"
#define MOD_ZIP_WRITE_FAILED "a file could not be written (is the disk full?)"
const char *mod_zip_unpack_all(const uint8_t *zip, size_t size, const char *folder, int strip_top,
                               int (*tick)(uint32_t done, uint32_t total, void *ctx), void *ctx);

// The reasons the archive reader (mod_archive_read.c) tells apart; any other means a damaged zip.
#define MOD_ZIP_NOT_ZIP "the download is not a zip"
#define MOD_ZIP_64 "the zip is a Zip64 archive, which is not supported in game"
#define MOD_ZIP_LOCKED "the zip is encrypted"
#define MOD_ZIP_METHOD "the zip uses a compression the game cannot unpack"
#define MOD_ZIP_UNSAFE "the zip has an unsafe entry"
#define MOD_ZIP_LONG "the zip has a path that is too long"
#define MOD_ZIP_VOLUME "the zip is one piece of several"

// The name rules above for one entry name from an archive of any kind: its parts joined with '/' into out (at least
// 1024 bytes). 1: a file; 0: a folder; -1: a name nothing may write; -2: more than 128 parts.
int mod_zip_name(const char *name, char *out, size_t cap);

// Every entry of a zip the player brought, in its order, for the archive reader. Beside the checks above it refuses
// devices and pipes, and takes a name that is neither marked as UTF-8 nor valid UTF-8 as code page 437, as Setup does (a
// zip of an older Windows with a Cyrillic folder in it). each: 1 = unpack this file and hand it to put, 0 = go on, -1 =
// stop. put (never called for an empty file): 0 stops. NULL when every entry was seen or a callback stopped it, else an
// English reason.
typedef struct { uint32_t index; const char *name; uint64_t size; int dir; } ModZipItem;
const char *mod_zip_walk(const uint8_t *zip, size_t size, int (*each)(const ModZipItem *item, void *ctx),
                         int (*put)(const uint8_t *data, size_t n, void *ctx), void *ctx);

// Raw deflate (RFC 1951) of src into dst, which holds exactly the expected size; 1 when the stream filled dst exactly.
int mod_inflate(const uint8_t *src, size_t n, uint8_t *dst, size_t want);
// Called between a stream's blocks and at each MB of a long one, NULL for nothing: the archive reader's process, which
// does nothing else, shows with it that it still works on a large file. Never set in the game's own process.
extern void (*mod_inflate_alive)(void);
// While this is set and not 0, what this thread unpacks breaks off with an error, within a MB.
extern _Thread_local const volatile int *mod_zip_stop;
// Raw deflate of src into dst, which holds cap bytes: one block with the fixed Huffman codes. The compressed size, or
// 0 when it would not fit in cap (the caller stores the data instead). For the bug report (runtime/bug_report.c).
size_t mod_deflate(const uint8_t *src, size_t n, uint8_t *dst, size_t cap);
uint32_t mod_crc32(const uint8_t *p, size_t n);

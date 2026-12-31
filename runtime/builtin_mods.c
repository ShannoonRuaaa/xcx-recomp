// Our own mods. The list of them is our_mods below; XCX Setup installs the folders of those marked moved
// (docs/mod-folders.md), and nothing here writes or deletes in one.
//
// No mod is shipped inside xcx.exe any more, so what follows has an empty list to install; it still turns off and deletes a
// part an earlier build installed that is no mod of ours now.
//
// Built-in mods (docs/builtin-mods.md) shipped inside xcx.exe are put in the mods folder at every start, before
// any game-file mod is read (Lua mods are read earlier, and a built-in is never one). Each is a game-file mod like any
// other (mod.json, library.ini, romfs/), managed in the F1 Mods tab and XCX Setup, with three differences:
// - it is built in because this build ships it (builtin_mods_ships), not because of a line in a file: Remove is grayed
//   (it can't be downloaded again); it can only be turned off. A copy under another id is an ordinary mod;
// - library.ini default = on|off: whether it is on after its first install (the Classic group's parts are off); from
//   then on, on or off is the player's choice and no later build changes it;
// - its files are the ones in this build: every start deletes files under its romfs/ the build doesn't have, then
//   compares each built-in file with the bytes in mods/<id>/ and writes back any that differ or are missing. The
//   runtime code a built-in part switches on (its mod.json features) assumes exactly these rows and patches, so a
//   hand-edited copy never runs; an author who wants a changed one copies it under another id.
//
// Sources: tools/data/builtin-mods/<id>/ holds mod.json, library.ini and files/, which is installed as romfs/.
// tools/gen_builtin_mods.py writes runtime/builtin_mods_files.inc (the list and one #embed per file);
// tests/builtin_mods_test.py checks that it is current.
//
// mods/builtin-mods.txt lists the parts installed before. A first install is a part neither listed there nor in the
// mods folder, so a lost or unwritable record never turns a part on again that the player turned off. A listed part
// this build no longer ships is turned off and its folder deleted (it can't be removed by hand), but only when its own
// library.ini still says builtin = 1, as every built-in's does.
//
// Links are never followed: a mods folder, a part folder or a part's romfs/ that is a link to another place (test
// instances share Game\mods) is left as it is, and a link inside romfs/ is removed, never entered.
// XCX_BUILTIN_MODS=0: none of this (installed parts stay, and stay built in).
#include "builtin_mods.h"
#include "cfg.h"
#include "host.h"
#include "mod_id_rule.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *mod;    // the part's id: its folder under mods/
    const char *path;   // below the folder: mod.json, library.ini, romfs/...
    const unsigned char *data;
    size_t size;
} BuiltinFile;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"   // the runtime builds as C17; clang has #embed in every mode
#ifndef BUILTIN_MODS_FILES   // tests/builtin_mods_check.c gives a list of its own
#define BUILTIN_MODS_FILES "builtin_mods_files.inc"
#endif
// builtin_files[BUILTIN_COUNT], then a {0} entry, so the array is valid when the build ships none.
#include BUILTIN_MODS_FILES
#pragma clang diagnostic pop

// Every mod of ours with a folder, and whether that folder is the mod yet (builtin_mods.h). moved goes to 1 in the change that
// makes the feature's code read its switch and choices from the folder (mod_switch.h). core: in the catalog's collection of what we
// call the core experience (mod_catalog_collections.c); ours to say, so not a line of the folder.
typedef struct {
    const char *id;
    int moved, core;
} OurMod;
#ifndef OUR_MODS   // tests/builtin_mods_check.c gives a list of its own
#define OUR_MODS \
    {"battle-spoils", 1, 1}, \
    {"target-lines", 1, 1}, \
    {"stack-size", 1, 1}, \
    {"classic.enemy-index", 1, 1}, \
    {"feats", 1, 1}, \
    {"positioning", 1, 1}, \
    {"kill-chain", 1, 1}, \
    {"creator.hairstyles", 1, 1}, \
    {"creator.facial-hair", 1, 1},
#endif
static const OurMod our_mods[] = {OUR_MODS {0, 0, 0}};

#define RECORD "builtin-mods.txt"
#define PATH_CAP 4200   // as romfs_mods.c

// A path into out[PATH_CAP]; 0 when it doesn't fit (then nothing is done with it).
static int pathf(char *out, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out, PATH_CAP, fmt, ap);
    va_end(ap);
    return n >= 0 && n < PATH_CAP;
}

// File names below a part's folder: on Windows "A.json" is the file "a.json".
static int same_name(const char *a, const char *b) {
#ifdef _WIN32
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
#else
    return !strcmp(a, b);
#endif
}

// The built-in file at path below the part mod (any of the part's files when path is NULL), or NULL.
static const BuiltinFile *shipped(const char *mod, const char *path) {
    for (size_t i = 0; i < BUILTIN_COUNT; i++)
        if (!strcmp(builtin_files[i].mod, mod) && (!path || same_name(builtin_files[i].path, path)))
            return &builtin_files[i];
    return NULL;
}

static const OurMod *our_mod(const char *id) {
    for (const OurMod *m = our_mods; id && m->id; m++)
        if (!strcmp(m->id, id)) return m;
    return NULL;
}

int builtin_mods_moved(const char *id) {
    const OurMod *m = our_mod(id);
    return m && m->moved;
}

const char *builtin_mods_moved_at(int i) {
    for (const OurMod *m = our_mods; m->id; m++)
        if (builtin_mods_moved(m->id) && !i--) return m->id;
    return NULL;
}

int builtin_mods_core(const char *id) {
    const OurMod *m = our_mod(id);
    return m && m->core;
}

int builtin_mods_waiting(const char *id) { return our_mod(id) && !builtin_mods_moved(id) && !shipped(id, NULL); }

int builtin_mods_ships(const char *id) { return id && (shipped(id, NULL) || builtin_mods_moved(id)); }

int builtin_mods_missing(void) {
    const char *dir = romfs_mods_dir();
    int n = 0;
    for (const OurMod *m = our_mods; m->id; m++) {
        char path[PATH_CAP];
        n += builtin_mods_moved(m->id) && dir && pathf(path, "%s/%s/mod.json", dir, m->id) && plat_fs_kind(path) != PLAT_FS_FILE;
    }
    return n;
}

static int any_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind, (void)size;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 1;
    *(int *)ctx = 1;
    return 0;
}

int builtin_mods_game_files(const char *id) {
    if (builtin_mods_moved(id)) {   // an empty romfs/, as this exe once made for every part, is none
        const char *dir = romfs_mods_dir();
        char path[PATH_CAP];
        int any = 0;
        if (dir && pathf(path, "%s/%s/romfs", dir, id)) plat_fs_list(path, any_entry, &any);
        return any;
    }
    for (size_t i = 0; id && i < BUILTIN_COUNT; i++)
        if (!strcmp(builtin_files[i].mod, id) && !strncmp(builtin_files[i].path, "romfs/", 6)) return 1;
    return 0;
}

int builtin_mods_file(const char *id, const char *path, const unsigned char **data, size_t *size) {
    const BuiltinFile *f = id && path ? shipped(id, path) : NULL;
    if (!f) return 0;
    *data = f->data;
    *size = f->size;
    return 1;
}

// Whether a library.ini has the line `key = value` (spaces around the = and the line's ends ignored).
static int ini_is(const char *text, size_t n, const char *key, const char *value) {
    size_t kl = strlen(key), vl = strlen(value);
    for (const char *p = text, *end = text + n; p < end;) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *e = nl ? nl : end;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        while (e > p && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
        if ((size_t)(e - p) > kl && !strncmp(p, key, kl)) {
            const char *v = p + kl;
            while (v < e && (*v == ' ' || *v == '\t')) v++;
            if (v < e && *v == '=') {
                for (v++; v < e && (*v == ' ' || *v == '\t'); v++) {}
                if ((size_t)(e - v) == vl && !strncmp(v, value, vl)) return 1;
            }
        }
        p = nl ? nl + 1 : end;
    }
    return 0;
}

int builtin_mods_ours(const char *id) {
    if (!id || shipped(id, NULL)) return id != NULL;
    const char *dir = builtin_mods_moved(id) ? romfs_mods_dir() : NULL;
    char path[PATH_CAP];
    if (!dir || !pathf(path, "%s/%s/library.ini", dir, id)) return 0;
    uint64_t n = 0;
    char *ini = (char *)plat_file_read(path, &n);
    const int ours = ini && ini_is(ini, (size_t)n, "builtin", "1");
    free(ini);
    return ours;
}

// ---- the record: the ids it lists, read once (one per line; blank lines, # comments and invalid ids left out)

typedef struct {
    char (*ids)[65];
    size_t n;
} Record;

static void record_read(const char *path, Record *r) {
    uint64_t size = 0;
    char *text = (char *)plat_file_read(path, &size);
    memset(r, 0, sizeof *r);
    if (!text) return;   // none yet, or empty
    size_t lines = 1;
    for (uint64_t i = 0; i < size; i++) lines += text[i] == '\n';
    r->ids = calloc(lines, sizeof *r->ids);
    for (const char *p = text, *end = text + size; r->ids && p < end;) {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        const char *e = nl ? nl : end;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        while (e > p && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
        size_t len = (size_t)(e - p);
        if (len && *p != '#' && mod_id_valid(p, len)) {
            memcpy(r->ids[r->n], p, len);
            r->ids[r->n++][len] = 0;
        }
        p = nl ? nl + 1 : end;
    }
    free(text);
}

static int record_has(const Record *r, const char *id) {
    for (size_t i = 0; i < r->n; i++)
        if (!strcmp(r->ids[i], id)) return 1;
    return 0;
}

// ---- deleting what the build doesn't ship

typedef struct {
    const char *root, *mod;
    char rel[PATH_CAP];   // below mods/<mod>/, the folder being listed ("" for the part's folder itself)
    int keep;             // 1: built-in files stay; 0: everything goes (a part no longer shipped)
    int deleted, failed;
} Sweep;

static void sweep_dir(Sweep *s);

static int sweep_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Sweep *s = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 1;
    Sweep sub = {s->root, s->mod, "", s->keep, 0, 0};
    char path[PATH_CAP];
    if (!(s->rel[0] ? pathf(sub.rel, "%s/%s", s->rel, name) : pathf(sub.rel, "%s", name)) ||
        !pathf(path, "%s/%s/%s", s->root, s->mod, sub.rel)) {
        s->failed++;   // too long to name: left as it is
        return 1;
    }
    if (kind == PLAT_FS_DIR) {
        sweep_dir(&sub);
        s->deleted += sub.deleted;
        s->failed += sub.failed;
        plat_fs_rmdir(path);   // only when it is empty now; a folder in place of a built-in file goes this way too
    } else if (kind == PLAT_FS_LINK || !s->keep || !shipped(s->mod, sub.rel)) {
        // A link (even under a built-in file's name: the file is written in its place), or a file this build doesn't
        // ship. A link to a folder (a Windows junction) is removed as a folder, never entered.
        if (plat_fs_unlink(path) == PLAT_FS_OK || (kind == PLAT_FS_LINK && plat_fs_rmdir(path) == PLAT_FS_OK))
            s->deleted++;
        else
            s->failed++;
    }
    return 1;
}

static void sweep_dir(Sweep *s) {
    char path[PATH_CAP];
    if (pathf(path, s->rel[0] ? "%s/%s/%s" : "%s/%s%s", s->root, s->mod, s->rel)) plat_fs_list(path, sweep_entry, s);
}

// ---- installing

// Writes the file when it is missing or differs from the built-in bytes; 1 when written, -1 when it could not be.
static int put_file(const char *root, const BuiltinFile *f) {
    char path[PATH_CAP], dir[PATH_CAP];
    if (!pathf(path, "%s/%s/%s", root, f->mod, f->path)) return -1;
    uint64_t n = 0;
    uint8_t *have = plat_file_read(path, &n);
    // An empty file reads as NULL: it is the same when one is there.
    int same = have ? n == f->size && !memcmp(have, f->data, f->size) : !f->size && plat_fs_kind(path) == PLAT_FS_FILE;
    free(have);
    if (same) return 0;
    memcpy(dir, path, sizeof dir);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        plat_file_mkdir_p(dir);
    }
    return plat_file_write_atomic(path, f->data, f->size) ? 1 : -1;
}

static const char *kind_word(int kind) { return kind == PLAT_FS_LINK ? "a link to another place" : "not a folder"; }

// Installs one part; 1 when it changed what the game reads.
static int install_part(const char *root, const char *mod, const Record *rec) {
    char part[PATH_CAP], romfs[PATH_CAP];
    if (!pathf(part, "%s/%s", root, mod) || !pathf(romfs, "%s/romfs", part)) {
        rt_log("built-in mods: %s: the mods folder's path is too long; not installed", mod);
        return 0;
    }
    int pk = plat_fs_kind(part), rk = plat_fs_kind(romfs);
    if (pk == PLAT_FS_LINK || pk == PLAT_FS_FILE || rk == PLAT_FS_LINK || rk == PLAT_FS_FILE) {
        rt_log("built-in mods: %s%s is %s; left as it is", mod, pk == PLAT_FS_LINK || pk == PLAT_FS_FILE ? "" : "/romfs",
               kind_word(pk == PLAT_FS_LINK || pk == PLAT_FS_FILE ? pk : rk));
        return 0;
    }
    int first = pk == PLAT_FS_MISSING && !record_has(rec, mod);
    Sweep s = {root, mod, "romfs", 1, 0, 0};
    if (rk == PLAT_FS_DIR) sweep_dir(&s);   // first: anything it deletes that the build has is written again below
    plat_file_mkdir_p(romfs);               // a game-file mod is known by its romfs folder, even an empty one
    int wrote = 0, failed = s.failed;
    for (size_t k = 0; k < BUILTIN_COUNT; k++) {
        if (strcmp(builtin_files[k].mod, mod)) continue;
        int r = put_file(root, &builtin_files[k]);
        wrote += r > 0;
        failed += r < 0;
    }
    if (first) {
        const BuiltinFile *ini = shipped(mod, "library.ini");
        int on = ini && ini_is((const char *)ini->data, ini->size, "default", "on");
        // Reads, changes and writes romfs-enabled.txt, as XCX Setup's Mods window does: a switch made there in the same
        // instant can be lost (only ever at a default-on part's first install).
        if (on) romfs_mods_set(mod, 1);
        rt_log("built-in mods: %s installed%s%s", mod, on ? " and on" : " (off until turned on)",
               failed ? "; a file could NOT be written" : "");
        return 1;
    }
    if (wrote || failed || s.deleted)
        rt_log("built-in mods: %s: %d file(s) put back as built, %d not built in deleted%s", mod, wrote, s.deleted,
               failed ? "; a file could NOT be written or deleted" : "");
    return wrote || s.deleted;
}

// A part an earlier build installed that this one doesn't ship: off, and its folder gone.
static void remove_part(const char *root, const char *id) {
    char part[PATH_CAP], ini_path[PATH_CAP];
    if (!pathf(part, "%s/%s", root, id) || !pathf(ini_path, "%s/library.ini", part)) return;
    int pk = plat_fs_kind(part);
    if (pk == PLAT_FS_MISSING) return;   // deleted by hand already
    if (pk != PLAT_FS_DIR) {
        rt_log("built-in mods: %s is no longer built in, but its folder is %s; left as it is", id, kind_word(pk));
        return;
    }
    uint64_t n = 0;
    char *ini = (char *)plat_file_read(ini_path, &n);
    int ours = ini && ini_is(ini, (size_t)n, "builtin", "1");
    free(ini);
    if (!ours) {   // another mod under that id now (put there by hand): not ours to delete
        rt_log("built-in mods: %s is no longer built in; its folder isn't the built-in one, so it stays", id);
        return;
    }
    romfs_mods_set(id, 0);
    Sweep s = {root, id, "", 0, 0, 0};
    sweep_dir(&s);
    plat_fs_rmdir(part);
    rt_log("built-in mods: %s is no longer built in; turned off and its folder deleted%s", id,
           plat_fs_kind(part) == PLAT_FS_MISSING ? "" : " (some of it could NOT be deleted)");
}

// The record's text as it is now: a growing heap buffer, so no id is ever cut off.
typedef struct {
    char *p;
    size_t n, cap;
    int bad;
} Text;

static void text_add(Text *t, const char *s) {
    size_t len = strlen(s);
    if (t->bad) return;
    if (t->n + len + 1 > t->cap) {
        size_t cap = (t->n + len + 1) * 2;
        char *p = realloc(t->p, cap);
        if (!p) {
            t->bad = 1;
            return;
        }
        t->p = p;
        t->cap = cap;
    }
    memcpy(t->p + t->n, s, len + 1);
    t->n += len;
}

void builtin_mods_install(void) {
    const char *e = cfg_get("XCX_BUILTIN_MODS");
    if (e && !strcmp(e, "0")) return;
    const char *dir = romfs_mods_dir();
    char root[PATH_CAP];
    if (!dir || !pathf(root, "%s", dir)) return;
    for (size_t n = strlen(root); n > 1 && (root[n - 1] == '/' || root[n - 1] == '\\') && root[n - 2] != ':'; n--)
        root[n - 1] = 0;   // "mods/" is "mods": the link check below looks at the folder itself
    int kind = plat_fs_kind(root);
    if (kind == PLAT_FS_LINK || kind == PLAT_FS_FILE) {
        rt_log("built-in mods: the mods folder is %s; not installed from here", kind_word(kind));
        return;
    }
    plat_file_mkdir_p(root);
    char rec_path[PATH_CAP];
    if (!pathf(rec_path, "%s/%s", root, RECORD)) return;
    Record rec;
    record_read(rec_path, &rec);
    Text out = {0};
    text_add(&out, "# Mods that come with XCX Recomp, installed before (runtime/builtin_mods.c). Each one's files are "
                   "put back at every start; it can be turned off, not removed.\n");
    int reload = 0;
    for (size_t i = 0; i < BUILTIN_COUNT; i++) {
        const char *mod = builtin_files[i].mod;
        if (shipped(mod, NULL) != &builtin_files[i]) continue;   // a part's first file stands for the part
        reload |= install_part(root, mod, &rec);
        text_add(&out, mod);
        text_add(&out, "\n");
    }
    for (size_t i = 0; i < rec.n; i++)
        if (!builtin_mods_ships(rec.ids[i])) remove_part(root, rec.ids[i]);
    // Written when it says something new (the quiet start writes nothing); never a cut-off list.
    uint64_t have_n = 0;
    char *have = (char *)plat_file_read(rec_path, &have_n);
    int same = have ? have_n == out.n && !memcmp(have, out.p, out.n) : 0;
    free(have);
    if (out.bad)
        rt_log("built-in mods: no memory for %s; not written", RECORD);
    else if (!same && !plat_file_write_atomic(rec_path, out.p, out.n))
        rt_log("built-in mods: %s could NOT be written; the parts in it are told by their folders until it is", RECORD);
    free(out.p);
    free(rec.ids);
    if (reload) romfs_mods_reload();
}

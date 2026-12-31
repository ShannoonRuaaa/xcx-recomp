// A setup of the mods kept in one file: the four lists of the mods folder and the settings files of the mods that were on,
// byte for byte (the safe start's now.txt, good.txt and undo.txt, runtime/mod_safestart.c). One file, written whole or not at
// all, so there is never half a setup; a cut or foreign one reads as none.
//   xcx mod setup 1 <stamp>
//   file <bytes, -1: there was no such file> <name>
//   <the bytes>
//   end <files>
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char name[96];
    char *text;   // NUL-terminated; NULL: there was no such file
    size_t n;
} KeepFile;
typedef struct {
    uint64_t stamp;   // which start it is from: mod-start.txt names the one it goes with
    int n;
    KeepFile *f;
} Keep;

// Adds a file; text NULL for one that isn't there. The bytes are copied. 0 when it doesn't fit.
int keep_add(Keep *k, const char *name, const char *text, size_t n);
const KeepFile *keep_get(const Keep *k, const char *name);   // NULL: the setup says nothing about it
int keep_set(Keep *k, const char *name, const char *text, size_t n);   // the file's text is another one; 0: no such file, or as keep_add
void keep_drop(Keep *k, const char *name);
int keep_write(const char *path, const Keep *k);             // 1 when it is on the disk
int keep_read(const char *path, Keep *k);                    // 0 and an empty setup when there is none or it is damaged
void keep_free(Keep *k);

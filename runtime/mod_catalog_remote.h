// Pictures the mod library's list gives for a mod: its "cover" and "gallery" (mod_library.h ModLibPicture), fetched the first
// time a card shows them, on the catalog's picture thread (ui/catalog_covers.cpp), into catalog-cache/ beside xcx.exe, and read
// from there afterwards. Only a file of the size and SHA-256 the list gives is kept or shown. Never on the game's threads, and
// only while the catalog draws the card. An installed mod whose own folder has no page shows them (mod_catalog_source.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "mod_library.h"

#ifdef __cplusplus
extern "C" {
#endif

// The names such a row gives its pictures (cat_card_path_ok accepts them): REMOTE_COVER, and
// "remote-1.jpg" .. for the gallery.
#define CAT_REMOTE_COVER "remote-cover.jpg"
#define CAT_FETCH_PREFIX "fetch:"

// The source, for each row it builds with the index's pictures (https, checked by mod_library.c).
void cat_remote_set(const char *id, const ModLibPicture *cover, const ModLibPicture *gallery, int gallery_count);

// cat_picture_path's half for such a row: "fetch:<cache file>|<size>|<SHA-256>|<url>" for rel (CAT_REMOTE_COVER or
// "remote-<n>.jpg"), 1 when the entry has that picture. The cache file is named after a hash of the URL.
int cat_remote_path(const char *id, const char *rel, char *out, size_t cap);

// The picture thread: from a "fetch:" path, the cache file (in buf) and the picture. 1 when path is one.
int cat_remote_split(const char *path, char *buf, size_t cap, ModLibPicture *pic);
// The picture thread: file is the picture afterwards (NULL), or the English reason it isn't. A file already there is
// used only when it has the picture's size and SHA-256; else the picture is downloaded beside it, checked the same way and
// renamed into place, so nothing half-written or other than the library lists is ever left as file. max: the most bytes
// the catalog shows. After a download the folder is held to cat_remote_cache_max: the pictures fetched longest ago go
// (they come back when a card shows them), and never a file that isn't one the cache names.
extern uint64_t cat_remote_cache_max;   // 256 MB; a test sets its own
// stop (may be NULL): nonzero ends the download, read between two reads.
const char *cat_remote_fetch(const char *file, const ModLibPicture *pic, uint64_t max, const volatile int *stop);

#ifdef __cplusplus
}
#endif

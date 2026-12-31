// The mod catalog's picture rules (docs/mod-catalog-cards.md, "Pictures"):
// what a mod's cover and gallery pictures may be, and what the catalog does with one past a limit. Plain C, no
// platform calls, so tests build it alone; ui/catalog_covers.cpp (the loader) and ui/catalog_page.cpp (the gallery)
// ask it.
//
// A mod gives one cover (the card, and the first picture of its page) and up to CAT_SHOTS gallery pictures, all files
// in its own folder, PNG or JPEG. No video: there is no decoder we can ship, so a mod may give a video link instead,
// which the page shows as text.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// CAT_PIC_COVER: a mod's cover, on its card; CAT_PIC_GALLERY: any other picture of it; CAT_PIC_SHELF: a collection's cover,
// shown at a card's size and held to the limits of any other picture.
enum { CAT_PIC_COVER = 0, CAT_PIC_GALLERY = 1, CAT_PIC_SHELF = 2, CAT_PIC_KINDS };

// The limits an author is told. Past the pixel limits a picture is still shown, scaled down, with a note; past the
// byte limits, or past the hard limits any decoder pass refuses, it is skipped (the drawn pattern or no thumbnail).
// The byte limits are the community library's, for now, so that one set of numbers holds everywhere: the library is a
// git repository, which keeps every version of a picture forever. Its checker has them in tools/mod_page.py
// (COVER_LIMIT, PICTURE_LIMIT, PICTURES_LIMIT; xcx-recomp-mods). To change them, change them there, here and in the
// table in docs/mod-catalog-cards.md, "Pictures"; a picture the checker takes must never be skipped here.
#define CAT_MEDIA_COVER_W 1280
#define CAT_MEDIA_COVER_H 720
#define CAT_MEDIA_COVER_BYTES (300u << 10)      // 300 KB
#define CAT_MEDIA_GALLERY_W 1920
#define CAT_MEDIA_GALLERY_H 1080
#define CAT_MEDIA_GALLERY_BYTES (500u << 10)    // 500 KB: every picture but a mod's cover
#define CAT_MEDIA_MOD_BYTES (4u << 20)          // 4 MB: all pictures of a mod's page together
#define CAT_MEDIA_HARD_DIM 4096                 // stb_image is built with this cap (ui/catalog_covers.cpp)

enum { CAT_MEDIA_OK = 0, CAT_MEDIA_SCALED = 1, CAT_MEDIA_SKIP = 2 };

// The most bytes a picture of kind may have.
uint64_t cat_media_max_bytes(int kind);

// A size in words, in out: "301 KB" below a megabyte, "1.2 MB" from there. Rounded up, so a size past a limit never
// reads like the limit.
const char *cat_media_size(uint64_t bytes, char *out, size_t cap);

// One picture of kind (CAT_PIC_*), bytes long, w x h texels (0 x 0: the header could not be read): CAT_MEDIA_OK,
// CAT_MEDIA_SCALED (bigger than the kind's size: shown scaled down; a cover that is not 16:9 is cut and counts here
// too) or CAT_MEDIA_SKIP (too many bytes, too big for the decoder, not a picture). why gets one English line for the
// log and the author's view of the page ("" when OK).
int cat_media_judge(int kind, uint64_t bytes, int w, int h, char *why, size_t cap);

// A mod's pictures in page order (the cover first, then the gallery), each bytes[i] long (< 0: missing): the first
// index past the mod's CAT_MEDIA_MOD_BYTES, n when they all fit. Missing files and files skipped for their own size
// (past the kind's byte limit) do not count, since they are never loaded; give a file named twice as missing the
// second time. kinds[i] is CAT_PIC_*.
int cat_media_budget_cut(const int64_t *bytes, const int *kinds, int n);

#ifdef __cplusplus
}
#endif

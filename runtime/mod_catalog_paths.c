// Where a row's pictures are on disk (mod_catalog.h, cat_picture_path), and the rule for the picture paths a card gives
// (mod_catalog_card.h, cat_card_path_ok): inside the mod's own folder, forward slashes, lower case [a-z0-9_./-], no "..", no
// leading '/', no file or folder Windows would take for a device, ending in .png or .jpg (there is no WebP decoder). Plain C:
// the rows' source looks for the file itself (mod_catalog_source.c), so a test builds this alone.
#include "mod_catalog_remote.h"
#include "mod_catalog_source.h"

#include <string.h>

static int ends(const char *s, const char *tail) {
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && !strcmp(s + a - b, tail);
}

// Does the part of a path at s have a name Windows keeps for a device, whatever follows its first dot: con, nul.png, com1?
static int device(const char *s) {
    static const char *const names[] = {"con", "prn", "aux", "nul"};
    const size_t n = strcspn(s, "./");
    for (int i = 0; n == 3 && i < 4; i++)
        if (!memcmp(s, names[i], 3)) return 1;
    return n == 4 && (!memcmp(s, "com", 3) || !memcmp(s, "lpt", 3)) && s[3] >= '0' && s[3] <= '9';
}

int cat_card_path_ok(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (!n || n >= CAT_PATH || s[0] == '/' || strstr(s, "..") || strstr(s, "//")) return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || strchr("_./-", s[i]))) return 0;
    for (const char *p = s; p; p = strchr(p, '/')) {
        p += *p == '/';
        if (device(p)) return 0;
    }
    return ends(s, ".png") || ends(s, ".jpg");
}

int cat_picture_path(int row, const char *rel, char *out, size_t cap) {
    if (out && cap) out[0] = 0;
    if (!out || !cap || !cat_card_path_ok(rel)) return 0;
    const CatRow *r = cat_row(row);
    if (r && (r->flags & CAT_F_AVAILABLE)) return cat_remote_path(r->id, rel, out, cap);   // the library's URLs
    if (cat_source_file(row, rel, out, cap)) return 1;
    // an installed mod without a page of its own shows the library's (mod_catalog_source.c, installed_library_page)
    return r && !(r->flags & CAT_F_BUILTIN) && cat_remote_path(r->id, rel, out, cap);
}

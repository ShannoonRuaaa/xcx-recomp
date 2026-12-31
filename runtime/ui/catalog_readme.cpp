// A mod's README.md and CHANGELOG.md on its page (catalog_readme.h): the files read (mod_catalog_docs.h), laid out in the game's
// look and drawn.
#include "ui/catalog_readme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "imgui.h"
#include "imgui_internal.h"   // PushItemFlag

#include "ui/catalog_covers.h"
#include "ui/catalog_page.h"
#include "ui/catalog_page_parts.h"
#include "ui/catalog_mods_off.h"
#include "ui/menu_look.h"

extern "C" {
#include "platform/platform.h"
#include "mod_catalog_docs.h"
#include "mod_catalog_media.h"
#include "mod_catalog_saves.h"
#include "mod_catalog_source.h"
#include "mod_catalog_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // host.h, which is C only
}

using namespace catpage;

// ---- the mod's own documents (mod_catalog_docs.h): read when the page shows another mod, its files change (files_no) or
// the menu's language does; laid out once per width and font size; drawn each frame, only what is in view

static CatMdDoc g_readme, g_changelog;   // large (a quarter MB of text each): kept, not on the stack

struct Docs {
    char id[CAT_ID];
    uint64_t gen;
    char lang[16];
    int serial;                              // changes with every reading (the layouts key on it)
    bool readme, changelog;                  // the files were there
    uint32_t changelog_hash;
    int installed_head;                      // the changelog's heading of the installed version, -1 none
    char pic[CAT_DOC_PICTURES][1024];        // the README's pictures by their order, resolved in the mod's folder
    char changelog_pic[CAT_DOC_PICTURES][1024];
    struct { char rel[CAT_PATH], note[160]; } skipped[2 * CAT_DOC_PICTURES];   // the ones left out for their size, and why
    int skipped_count;
};
static Docs g_docs;
static UiTextId g_pill = UI_CAT_P_ACTIVE_PILL;   // on the changelog's heading of the version that is here

// mod-catalog-changelog-seen.txt beside xcx.exe: "<id> <hash>" per line, the changelog as the player last read it
struct Seen { char id[CAT_ID]; uint32_t hash; };
static std::vector<Seen> g_seen;
static bool g_seen_read;

static bool seen_path(char *out, size_t cap) {
    if (!plat_exe_path(out, cap)) return false;
    char *s = strrchr(out, '/'), *b = strrchr(out, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) return false;
    *s = 0;
    const size_t n = strlen(out);
    return snprintf(out + n, cap - n, "/mod-catalog-changelog-seen.txt") < (int)(cap - n);
}

static Seen *seen_of(const char *id) {
    if (!g_seen_read) {
        g_seen_read = true;
        char path[1024];
        uint64_t n = 0;
        char *t = seen_path(path, sizeof path) ? (char *)plat_file_read(path, &n) : NULL;
        for (char *line = t; line && *line;) {
            char *end = strchr(line, '\n');
            if (end) *end = 0;
            Seen s = {};
            char *sp = strchr(line, ' ');
            if (sp && sp - line < CAT_ID) {
                memcpy(s.id, line, (size_t)(sp - line));
                s.hash = (uint32_t)strtoul(sp + 1, NULL, 16);
                g_seen.push_back(s);
            }
            line = end ? end + 1 : NULL;
        }
        free(t);
    }
    for (Seen &s : g_seen)
        if (!strcmp(s.id, id)) return &s;
    return NULL;
}

static void seen_set(const char *id, uint32_t hash) {
    Seen *s = seen_of(id);
    if (s && s->hash == hash) return;
    if (!s) {
        g_seen.push_back(Seen{});
        s = &g_seen.back();
        snprintf(s->id, sizeof s->id, "%s", id);
    }
    s->hash = hash;
    std::vector<char> out;
    for (const Seen &e : g_seen) {
        char line[CAT_ID + 16];
        const int k = snprintf(line, sizeof line, "%s %08x\n", e.id, (unsigned)e.hash);
        out.insert(out.end(), line, line + k);
    }
    char path[1024];
    if (seen_path(path, sizeof path) && !plat_file_write_atomic(path, out.data(), out.size()))
        rt_log("catalog: could not write %s", path);
}

// The changelog's dot: there is one, and it is not the one the player last read. A mod seen for the first time takes
// its changelog as read (a new mod is not news about its changes).
bool catalog_readme_dot(void) {
    if (!g_docs.changelog) return false;
    const Seen *s = seen_of(g_docs.id);
    if (!s) {
        seen_set(g_docs.id, g_docs.changelog_hash);
        return false;
    }
    return s->hash != g_docs.changelog_hash;
}

// One of the mod's files in the menu language first (README.zh-Hans.md), then as named (README.md); parsed into *d.
// rels: the pictures' names as written. hash: what the file under its plain name holds, whichever language is read, so a
// change of the menu language is no news.
static bool read_doc(int row, const char *base, CatMdDoc *d, char (*pics)[1024], char (*rels)[CAT_PATH], uint32_t *hash) {
    char name[64], path[1024];
    const char *lang = menu_lang();
    size_t n = 0;
    uint64_t size = 0;
    // only the part the reader keeps (CAT_DOC_READ): a huge file costs no more than that
    const auto load = [&](void) -> char * {
        if (!cat_source_file(row, name, path, sizeof path)) return NULL;
        PlatFile *pf = plat_file_open(path);
        PlatFileId id = {};
        if (!pf || !plat_file_id(pf, &id)) {
            if (pf) plat_file_close(pf);
            return NULL;
        }
        char *t = cat_doc_load(pf, [](void *f, void *buf, uint32_t k, uint64_t off) { return plat_file_pread((PlatFile *)f, buf, k, off); },
                               id.size, &n);
        plat_file_close(pf);
        size = id.size;
        return t;
    };
    char *t = NULL;
    if (lang && strcmp(lang, "en")) {
        snprintf(name, sizeof name, "%s.%s.md", base, lang);
        t = load();
    }
    const bool translated = t != NULL;
    if (!t) {
        snprintf(name, sizeof name, "%s.md", base);
        t = load();
    }
    cat_md_parse(d, NULL, 0);
    if (!t) return false;
    cat_md_parse(d, t, n);
    if (hash) *hash = cat_doc_hash_sized(t, n, size);
    free(t);
    int k = 0;
    for (int i = 0; i < d->block_count && k < CAT_DOC_PICTURES; i++) {
        if (d->blocks[i].type != CAT_MD_PICTURE) continue;
        char rel[CAT_PATH];
        cat_md_path(d, &d->blocks[i], rel, sizeof rel);
        pics[k][0] = 0;
        // a picture file in the mod's own folder: never the library's (cat_picture_path), a document has nothing fetched
        if (cat_card_path_ok(rel) && !cat_source_file(row, rel, pics[k], sizeof pics[k])) pics[k][0] = 0;
        snprintf(rels[k++], CAT_PATH, "%s", rel);
    }
    if (d->pictures_dropped)
        rt_log("catalog: %s: %s: %d picture(s) left out (only .png / .jpg in the mod's folder, %d at most)", g_id, name,
               d->pictures_dropped, CAT_DOC_PICTURES);
    if (d->cut) rt_log("catalog: %s: %s is longer than the page reads (%d KB, %d blocks)", g_id, name, CAT_DOC_BYTES >> 10, CAT_DOC_BLOCKS);
    if (hash && translated) {
        snprintf(name, sizeof name, "%s.md", base);
        t = load();
        if (t) *hash = cat_doc_hash_sized(t, n, size);
        free(t);
    }
    return true;
}

// The README's and the changelog's pictures are held to the gallery's limits and to what the cover and the gallery left
// of the mod's CAT_MEDIA_MOD_BYTES. One past them is taken out of its document, with a line for the mod's author; a file
// named twice counts, and is said, where it is named first. rels: their names, the changelog's from CAT_DOC_PICTURES on.
static void doc_pictures(int row, const CatRow *r, const char (*rels)[CAT_PATH]) {
    enum { CARD = 1 + CAT_SHOTS, ALL = CARD + 2 * CAT_DOC_PICTURES };
    const Media &m = media_of(row, r);
    auto doc_path = [](int i) { return i < CARD + CAT_DOC_PICTURES ? g_docs.pic[i - CARD] : g_docs.changelog_pic[i - CARD - CAT_DOC_PICTURES]; };
    const char *path[ALL];
    int64_t bytes[ALL];
    int kinds[ALL], first[ALL];
    for (int i = 0; i < ALL; i++) {
        path[i] = i >= CARD ? doc_path(i) : i <= r->shot_count ? m.path[i] : "";
        kinds[i] = i ? CAT_PIC_GALLERY : CAT_PIC_COVER;
        first[i] = 0;
        while (first[i] < i && strcmp(path[first[i]], path[i])) first[i]++;
        bytes[i] = path[i][0] && first[i] == i ? plat_file_size(path[i]) : -1;
    }
    const int cut = cat_media_budget_cut(bytes, kinds, ALL);
    bool out[ALL] = {};
    for (int i = 0; i < ALL; i++) {
        char note[160] = "";
        if (!path[i][0]) continue;
        if (first[i] != i) {
            out[i] = out[first[i]];
            continue;
        }
        if (bytes[i] > (int64_t)cat_media_max_bytes(kinds[i])) cat_media_judge(kinds[i], (uint64_t)bytes[i], 0, 0, note, sizeof note);
        else if (i >= cut) past_the_total(note, sizeof note);
        out[i] = note[0] != 0;
        if (!out[i] || i < CARD) continue;   // the gallery says its own
        auto &s = g_docs.skipped[g_docs.skipped_count++];
        snprintf(s.rel, sizeof s.rel, "%s", rels[i - CARD]), snprintf(s.note, sizeof s.note, "%s", note);
        rt_log("catalog: %s: %s's picture %s: %s", r->id, i < CARD + CAT_DOC_PICTURES ? "README" : "CHANGELOG", s.rel, note);
    }
    for (int i = CARD; i < ALL; i++)
        if (out[i]) doc_path(i)[0] = 0;
}

void catalog_readme_load(int row, const CatRow *r) {
    const char *lang = menu_lang() ? menu_lang() : "en";
    const uint64_t no = files_no(row, r);
    g_pill = version_pill(r);
    if (g_docs.gen == no && !strcmp(g_docs.id, r->id) && !strcmp(g_docs.lang, lang)) return;
    g_docs.gen = no;
    snprintf(g_docs.id, sizeof g_docs.id, "%s", r->id);
    snprintf(g_docs.lang, sizeof g_docs.lang, "%s", lang);
    g_docs.serial++;
    static char rels[2 * CAT_DOC_PICTURES][CAT_PATH];
    memset(g_docs.pic, 0, sizeof g_docs.pic), memset(g_docs.changelog_pic, 0, sizeof g_docs.changelog_pic);
    g_docs.skipped_count = 0;
    const bool folder = !(r->flags & CAT_F_AVAILABLE);
    g_docs.readme = folder && read_doc(row, "README", &g_readme, g_docs.pic, rels, NULL);
    g_docs.changelog = folder && read_doc(row, "CHANGELOG", &g_changelog, g_docs.changelog_pic, rels + CAT_DOC_PICTURES, &g_docs.changelog_hash);
    doc_pictures(row, r, rels);
    if (g_docs.changelog) cat_md_changelog(&g_changelog);
    g_docs.installed_head = g_docs.changelog ? cat_md_version_heading(&g_changelog, r->version) : -1;
}

// ---- laying a document out

// DECO_LABEL: a callout's label (pic: its UiTextId); DECO_KICKER: a small spaced label (pic: its UiTextId);
// DECO_TITLE: a ## title as a B header (b_header; pic: its block); DECO_FADE: a line fading out
// toward b; DECO_SLANT: a stat strip's slanted divider from a to b; DECO_MONO: a why card's monogram circle at a (b.x:
// its diameter, pic: the block that holds the signer); DECO_PARTNER: a works-with card's hue bar, tile, name and state
// chip, from a to b (pic: its paragraph; the partner's state is read as it draws, the layout keeps none of it);
// DECO_TEXT: a menu text (pic) at a, size b.y - a.y, wrapped at b.x; DECO_SAVES: the same with the line about pic saves
// (cat_saves_line)
enum { DECO_RECT, DECO_LINE, DECO_DOT, DECO_PICTURE, DECO_PILL, DECO_LABEL, DECO_KICKER, DECO_TITLE, DECO_FADE,
       DECO_SLANT, DECO_MONO, DECO_PARTNER, DECO_TEXT, DECO_SAVES };
struct Piece { float x, y, w, size; ImU32 col; uint32_t at, len; uint8_t style; };
struct Deco { uint8_t kind; ImVec2 a, b; ImU32 col; int pic; uint8_t fx = 50, fy = 50; };   // fx, fy: a picture's focus
struct Layout {
    const CatMdDoc *doc = NULL;
    int serial = -1, mark = -1, hue = -2, applies = -2, from = 0, to = 0, saves = 0;
    int sections = 0;                 // # and ## headings
    int pill = 0;                     // the word on mark's heading (g_pill)
    float width = 0, size = 0, view = 0;
    std::vector<Piece> pieces;
    std::vector<Deco> decos;
    std::vector<Head> heads;          // every heading's top, for the section jumps
    bool jumps = false;               // a long document with 3+ # / ## sections: the footer names the section jumps
    float height = 0;
    float top = 0;                    // where the document starts in its scrolling body
};
static Layout g_lay_readme, g_lay_changelog;
static unsigned utf8_at(const char *s, const char *e, int *len) {
    const unsigned char c = (unsigned char)*s;
    if (c < 0x80 || s + 1 >= e) return *len = 1, c;
    if ((c & 0xE0) == 0xC0) return *len = 2, ((c & 0x1Fu) << 6) | (s[1] & 0x3Fu);
    if ((c & 0xF0) == 0xE0 && s + 2 < e) return *len = 3, ((c & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
    if (s + 3 < e) return *len = 4, ((c & 0x07u) << 18) | ((s[1] & 0x3Fu) << 12) | ((s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu);
    return *len = 1, c;
}
static bool cjk(unsigned c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x3000 && c <= 0x303F);
}

struct Lay {
    Layout &L;
    const CatMdDoc *d;
    float scale;
};

static float text_w(float size, const char *s, const char *e, uint8_t style) {
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, s, e).x + ((style & CAT_MD_BOLD) ? 1.0f : 0.0f);
}

static ImU32 run_col(uint8_t style, ImU32 base) {
    if (style & CAT_MD_LINK) return IM_COL32(126, 200, 240, 255);
    if (style & CAT_MD_CODE_SPAN) return IM_COL32(214, 226, 236, 255);
    if (style & CAT_MD_BOLD) return look::kText;
    return base;
}

// Chinese line breaking: closing punctuation never starts a line and an opening bracket never ends one (U+3001, U+3002,
// the full-width comma, colon, semicolon, ! ? and ), the closing quotes and title marks, the ellipsis; the full-width (,
// the opening title mark and corner brackets, and the opening curly quote open).
static bool cjk_closing(unsigned cp) {
    return cp == 0x3001 || cp == 0x3002 || cp == 0xFF0C || cp == 0xFF1A || cp == 0xFF1B || cp == 0xFF01 || cp == 0xFF1F ||
           cp == 0xFF09 || cp == 0x300B || cp == 0x300D || cp == 0x300F || cp == 0x2026 || cp == 0x201D || cp == 0x2019;
}
static bool cjk_opening(unsigned cp) { return cp == 0xFF08 || cp == 0x300A || cp == 0x300C || cp == 0x300E || cp == 0x201C; }

// The runs of block bi (only cell when cell >= 0) wrapped into [x0, x0 + w) from y; returns the y under the last line.
static float lay_runs(Lay &l, int bi, int cell, float x0, float w, float y, float size, ImU32 col, float leading = 1.32f) {
    const CatMdBlock &b = l.d->blocks[bi];
    float x = x0;
    const float lh = roundf(size * leading);
    bool any = false;
    for (uint32_t k = 0; k < b.runs; k++) {
        const CatMdRun &run = l.d->runs[b.run + k];
        if (cell >= 0 && run.cell != cell) continue;
        const char *s = l.d->text + run.at, *e = s + run.len;
        const ImU32 c = run_col(run.style, col);
        while (s < e) {
            // a token: a space, one Chinese character, or a word up to the next of either
            int cl = 0;
            const unsigned cp = utf8_at(s, e, &cl);
            const char *t = s + cl;
            if (cp != ' ' && !cjk(cp))
                while (t < e && *t != ' ') {
                    int l2 = 0;
                    if (cjk(utf8_at(t, e, &l2))) break;
                    t += l2;
                }
            if (cp != ' ') {   // keep Chinese punctuation with its character (cjk_closing, cjk_opening)
                if (cjk_opening(cp) && t < e) {
                    int l2 = 0;
                    const unsigned nx = utf8_at(t, e, &l2);
                    if (nx != ' ') t += l2;
                }
                for (int guard = 0; t < e && guard < 4; guard++) {
                    int l2 = 0;
                    if (!cjk_closing(utf8_at(t, e, &l2))) break;
                    t += l2;
                }
            }
            const bool space = cp == ' ';
            float tw = text_w(size, s, t, run.style);
            if (space && x == x0) {   // no space at a line's start
                s = t;
                continue;
            }
            if (!space && x > x0 && x + tw > x0 + w) x = x0, y += lh;   // to the next line
            while (!space && tw > w) {   // a word wider than the column: as much as fits, then the rest (its width by subtraction: a word may be the whole file)
                const char *cut = s;
                while (cut < t) {
                    int l3 = 0;
                    utf8_at(cut, t, &l3);
                    if (text_w(size, s, cut + l3, run.style) > w - (x - x0) && cut > s) break;
                    cut += l3;
                }
                if (cut == t) break;   // one character wider than the column
                const float cw = text_w(size, s, cut, run.style);
                l.L.pieces.push_back(Piece{x, y, cw, size, c, (uint32_t)(s - l.d->text), (uint32_t)(cut - s), run.style});
                s = cut, x = x0, y += lh, tw -= cw - ((run.style & CAT_MD_BOLD) ? 1.0f : 0.0f);
                if (tw < w * 4) tw = text_w(size, s, t, run.style);   // near its end: exact, without what the subtractions rounded
            }
            Piece *last = any ? &l.L.pieces.back() : NULL;   // of this cell: the one beside it may end where this starts
            if (last && last->y == y && last->style == run.style && last->col == c && last->size == size &&
                last->at + last->len == (uint32_t)(s - l.d->text) && fabsf(last->x + last->w - x) < 1.5f) {
                last->len += (uint32_t)(t - s), last->w += tw - ((run.style & CAT_MD_BOLD) ? 1.0f : 0.0f);   // the same run goes on: one piece (its bold pixel once)
                x = last->x + last->w;   // its end, so the next word joins it too (a bold run's words never drift apart)
            } else {
                l.L.pieces.push_back(Piece{x, y, tw, size, c, (uint32_t)(s - l.d->text), (uint32_t)(t - s), run.style});
                x += tw;
            }
            any = true;
            s = t;
        }
    }
    return any ? y + lh : y;
}

// A table: the head and the rows after it from block first on; returns the block after it and the y under it.
static int lay_table(Lay &l, int first, float x0, float w, float *y, float size) {
    int last = first;
    while (last < l.d->block_count && (l.d->blocks[last].type == CAT_MD_TABLE_HEAD || l.d->blocks[last].type == CAT_MD_TABLE_ROW) &&
           l.d->blocks[last].kind == l.d->blocks[first].kind && (last == first || l.d->blocks[last].type == CAT_MD_TABLE_ROW)) last++;
    int cols = 1;
    float nat[CAT_DOC_CELLS] = {0};
    const float pad = px(10, l.scale);
    for (int i = first; i < last; i++) {
        const CatMdBlock &b = l.d->blocks[i];
        if (b.cells > cols) cols = b.cells;
        float cw[CAT_DOC_CELLS] = {0};
        for (uint32_t k = 0; k < b.runs; k++) {
            const CatMdRun &r = l.d->runs[b.run + k];
            cw[r.cell] += text_w(size, l.d->text + r.at, l.d->text + r.at + r.len, r.style);
        }
        for (int c = 0; c < CAT_DOC_CELLS; c++) nat[c] = fmaxf(nat[c], cw[c] + pad * 2);
    }
    float total = 0;
    for (int c = 0; c < cols; c++) total += nat[c] = fmaxf(ceilf(nat[c]) + 1, px(80, l.scale));   // whole pixels: a fraction less would break its last letter
    // as wide as its words want, at least three quarters of the column of the pane, at most all of it
    const float want = fminf(w, fmaxf(total, w * 0.75f));
    float colw[CAT_DOC_CELLS];
    if (total <= w)
        for (int c = 0; c < cols; c++) colw[c] = floorf(nat[c] * want / total);
    else {   // too wide: the columns under an equal share keep their width, the others share what is left
        float left = w;
        int open = cols;
        bool set[CAT_DOC_CELLS] = {false};
        for (bool more = true; more && open;) {
            more = false;
            for (int c = 0; c < cols; c++)
                if (!set[c] && nat[c] <= left / open) colw[c] = floorf(nat[c]), left -= colw[c], open--, set[c] = more = true;
        }
        for (int c = 0; c < cols; c++)
            if (!set[c]) colw[c] = floorf(left / open);
    }
    for (int i = first; i < last; i++) {
        const CatMdBlock &b = l.d->blocks[i];
        const bool head = b.type == CAT_MD_TABLE_HEAD;
        float x = x0, bottom = *y;
        for (int c = 0; c < cols; c++) {
            const float yy = lay_runs(l, i, c, x + pad, colw[c] - pad * 2, *y + px(6, l.scale), head ? size * 0.95f : size,
                                      head ? kHead2 : kBodyText);
            bottom = fmaxf(bottom, yy);
            x += colw[c];
        }
        bottom = fmaxf(bottom + px(6, l.scale), *y + size * 1.32f + px(12, l.scale));
        l.L.decos.push_back(Deco{DECO_LINE, ImVec2(x0, bottom), ImVec2(x0 + want, bottom), IM_COL32(31, 43, 54, 255), 0});
        *y = bottom;
    }
    return last;
}

// The Overview's own blocks (mod_catalog_docs.h)
static const ImU32 kPlate2 = IM_COL32(21, 30, 41, 255);      // a band, a glance cell, a column
static const ImU32 kColBad = IM_COL32(240, 110, 100, 255);   // a "bad" column's title
static const ImU32 kAnswer = IM_COL32(190, 200, 210, 255);
static const ImU32 kQaRule = IM_COL32(52, 66, 80, 255);
static const ImU32 kFlourish = IM_COL32(90, 122, 140, 255);    // a B header's lines at their solid end
static const ImU32 kStatLabel = IM_COL32(127, 208, 220, 255);  // a stat's label
static const ImU32 kStatRule = IM_COL32(42, 58, 70, 255);      // the slanted divider between stats
static const ImU32 kWhyCard = IM_COL32(18, 26, 36, 255);

// The pieces from from on drawn bold (a question, a column title, a heading beside a picture).
static void embolden(Layout &L, size_t from) {
    for (size_t k = from; k < L.pieces.size(); k++)
        if (!(L.pieces[k].style & CAT_MD_BOLD)) L.pieces[k].style |= CAT_MD_BOLD, L.pieces[k].w += 1.0f;
}

static bool has_cell(const CatMdDoc *d, int bi, int cell) {
    const CatMdBlock &b = d->blocks[bi];
    for (uint32_t k = 0; k < b.runs; k++)
        if (d->runs[b.run + k].cell == cell) return true;
    return false;
}

// "At a glance": the head's labels (small, upper case, dim) over each row's values, three cells a line.
static int lay_glance(Lay &l, int first, float w, float *y, float F) {
    const CatMdDoc *d = l.d;
    int last = first + 1;
    while (last < d->block_count && d->blocks[last].type == CAT_MD_TABLE_ROW && d->blocks[last].kind == CAT_MD_K_GLANCE) last++;
    const float gap = px(8, l.scale), pad = px(12, l.scale), ls = roundf(F * 0.72f), vs = roundf(F * 0.88f);
    int cells = d->blocks[first].cells;
    for (int r = first + 1; r < last; r++) cells = cells > d->blocks[r].cells ? cells : d->blocks[r].cells;
    if (cells < 1) cells = 1;
    const int per = cells < 3 ? cells : 3;
    const float cw = floorf((w - gap * (per - 1)) / per);
    for (int r = last > first + 1 ? first + 1 : first; r < last || r == first; r++) {   // a head alone: its labels
        for (int c0 = 0; c0 < cells; c0 += per) {
            float bottom = *y;
            for (int c = c0; c < cells && c < c0 + per; c++) {
                const float x = (c - c0) * (cw + gap);
                float yy = lay_runs(l, first, c, x + pad, cw - pad * 2, *y + pad, ls, kSub, 1.3f);
                if (r != first) yy = lay_runs(l, r, c, x + pad, cw - pad * 2, yy + px(2, l.scale), vs, kBodyText);
                bottom = fmaxf(bottom, yy);
            }
            bottom += pad;
            for (int c = c0; c < cells && c < c0 + per; c++) {
                const float x = (c - c0) * (cw + gap);
                l.L.decos.push_back(Deco{DECO_RECT, ImVec2(x, *y), ImVec2(x + cw, bottom), kPlate2, 0});
            }
            *y = bottom + gap;
        }
        if (r == first) break;
    }
    *y -= gap;
    return last;
}

// Two columns: the head's two titles (good green, bad red), each row an item in a column (an empty cell: none). Side
// by side, one under the other in a narrow pane.
static int lay_columns(Lay &l, int first, float w, float *y, float F) {
    const CatMdDoc *d = l.d;
    int last = first + 1;
    while (last < d->block_count && d->blocks[last].type == CAT_MD_TABLE_ROW && d->blocks[last].kind == CAT_MD_K_COLUMNS) last++;
    const float gap = px(16, l.scale), pad = px(14, l.scale), body = roundf(F * 0.92f), ind = px(18, l.scale);
    const bool two = w >= px(440, l.scale);
    const float cw = two ? floorf((w - gap) * 0.5f) : w;
    const CatMdBlock &head = d->blocks[first];
    float tops[2], bots[2], bottom = *y;
    for (int c = 0; c < 2; c++) {
        const float cx = two ? c * (cw + gap) : 0, cy = two || !c ? *y : bots[0] + gap;
        const ImU32 col = head.tone[c] == CAT_MD_TONE_GOOD ? kit::kHealthOk : head.tone[c] == CAT_MD_TONE_BAD ? kColBad : kHead2;
        const size_t from = l.L.pieces.size();
        float yy = lay_runs(l, first, c, cx + pad, cw - pad * 2, cy + pad, roundf(F * 0.95f), col);
        embolden(l.L, from);
        for (int r = first + 1; r < last; r++) {
            if (!has_cell(d, r, c)) continue;
            yy += px(4, l.scale);
            l.L.decos.push_back(Deco{DECO_DOT, ImVec2(cx + pad + px(5, l.scale), yy + body * 0.62f), ImVec2(px(3, l.scale), 0), kBodyText, 0});
            yy = lay_runs(l, r, c, cx + pad + ind, cw - pad * 2 - ind, yy, body, kBodyText);
        }
        tops[c] = cy, bots[c] = yy + pad;
        bottom = fmaxf(bottom, bots[c]);
    }
    for (int c = 0; c < 2; c++) {
        const float cx = two ? c * (cw + gap) : 0;
        l.L.decos.push_back(Deco{DECO_RECT, ImVec2(cx, tops[c]), ImVec2(cx + cw, two ? bottom : bots[c]), kPlate2, 0});
    }
    *y = bottom;
    return last;
}

// The stat strip: each cell a big white value over its small cyan label (upper case already: mod_catalog_docs.c),
// slanted dividers between the cells. The head is first, its one row of values after it.
static int lay_stats(Lay &l, int first, float w, float *y, float F) {
    const CatMdDoc *d = l.d;
    const int row = first + 1;
    int cells = d->blocks[first].cells > d->blocks[row].cells ? d->blocks[first].cells : d->blocks[row].cells;
    if (cells < 1) cells = 1;
    const float cw = floorf(w / cells), pad = px(14, l.scale), vs = roundf(F * 0.92f * 1.6f), ls = roundf(F * 0.7f);
    const float y0 = *y + px(4, l.scale);
    float bottom = y0;
    for (int c = 0; c < cells; c++) {
        const float x = c * cw + (c ? pad + px(6, l.scale) : pad);
        const size_t from = l.L.pieces.size();
        float yy = lay_runs(l, row, c, x, cw - pad * 2, y0, vs, look::kText, 1.15f);
        embolden(l.L, from);
        yy = lay_runs(l, first, c, x, cw - pad * 2, yy + px(2, l.scale), ls, kStatLabel, 1.3f);
        bottom = fmaxf(bottom, yy);
    }
    bottom += px(6, l.scale);
    const float lean = roundf((bottom - y0) * 0.21f * 0.5f);   // about 12 degrees
    for (int c = 1; c < cells; c++) {
        const float x = c * cw;
        l.L.decos.push_back(Deco{DECO_SLANT, ImVec2(x + lean, y0), ImVec2(x - lean, bottom), kStatRule, 0});
    }
    *y = bottom;
    return row + 1;
}

// A why card: the signer's monogram, a small "WHY I MADE IT" over their name, then the quote's paragraphs (block first
// and the CAT_MD_K_WHY blocks after it) in body text; a bar in the mod's hue down its left. Returns the block after.
static int lay_why(Lay &l, int first, float w, float *y, float F, int hue) {
    const CatMdDoc *d = l.d;
    const float s = l.scale, pad = px(18, s), x0 = pad + px(4, s), body = roundf(F * 0.92f), y0 = *y;
    const float md = roundf(F * 1.9f), ks = roundf(F * 0.62f), ns = roundf(F * 0.86f);
    const float hy = y0 + pad, tx = x0 + md + px(12, s);
    const CatMdBlock &b = d->blocks[first];
    float yy = hy + md + px(8, s);
    int i = first;
    for (; i < d->block_count && d->blocks[i].type == CAT_MD_QUOTE && d->blocks[i].kind == CAT_MD_K_WHY && (i == first || d->blocks[i].level); i++)
        yy = lay_runs(l, i, -1, x0, w - x0 - pad, yy + (i > first ? px(6, s) : 0), body, kBodyText, 1.5f);
    yy += pad - px(4, s);
    l.L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(w, yy), kWhyCard, 0});
    l.L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(px(4, s), yy), hue_col(hue), 0});
    l.L.decos.push_back(Deco{DECO_MONO, ImVec2(x0 + md * 0.5f, hy + md * 0.5f), ImVec2(md, 0), 0, first});
    const float ky = roundf(hy + (md - ks * 1.25f - ns * 1.25f) * 0.5f);
    l.L.decos.push_back(Deco{DECO_KICKER, ImVec2(tx, ky), ImVec2(w - pad, ky + ks), kHead2, (int)UI_CAT_P_WHY_KICKER});
    if (b.sign_len) {
        const char *n = d->text + b.sign_at;
        l.L.pieces.push_back(Piece{tx, roundf(ky + ks * 1.25f), text_w(ns, n, n + b.sign_len, 0), ns, look::kText, b.sign_at, b.sign_len, 0});
    }
    *y = yy;
    return i;
}

// A works-with card (a paragraph after "<!-- works-with: id -->"): the partner mod's tile and name with its state (On,
// Off, Not installed) on the first line, the author's sentence under it, then a dim line that it is optional. The
// partner is never needed: no warning color, whatever its state. Sizes shared by the layout and DECO_PARTNER.
struct WorksGeo { float pad, tile, x0, tx, ns; };
static WorksGeo works_geo(float F, float s) {
    const float pad = px(14, s), tile = roundf(F * 1.9f), x0 = pad + px(4, s);
    return WorksGeo{pad, tile, x0, x0 + tile + px(12, s), roundf(F * 0.98f)};
}

static int lay_works(Lay &l, int i, float w, float *y, float F) {
    const float s = l.scale, body = roundf(F * 0.92f), y0 = *y, ds = roundf(F * 0.76f);
    const WorksGeo g = works_geo(F, s);
    const size_t at = l.L.decos.size();
    float yy = lay_runs(l, i, -1, g.tx, w - g.tx - g.pad, y0 + g.pad + roundf(g.ns * 1.4f), body, kBodyText, 1.5f);
    const char *opt = menu_text(UI_CAT_P_WORKS_OPTIONAL);
    const float wrap = w - g.tx - g.pad, oy = yy + px(4, s);
    const float oh = ImGui::GetFont()->CalcTextSizeA(ds, FLT_MAX, wrap, opt).y;
    yy = fmaxf(oy + oh, y0 + g.pad + g.tile) + g.pad;
    // the card first: decos draw in order
    l.L.decos.insert(l.L.decos.begin() + (long)at, Deco{DECO_RECT, ImVec2(0, y0), ImVec2(w, yy), kWhyCard, 0});
    l.L.decos.push_back(Deco{DECO_PARTNER, ImVec2(0, y0), ImVec2(w, yy), 0, i});
    l.L.decos.push_back(Deco{DECO_TEXT, ImVec2(g.tx, oy), ImVec2(g.tx + wrap, oy + ds), kit::kDim, (int)UI_CAT_P_WORKS_OPTIONAL});
    *y = yy;
    return i + 1;
}

// What turning the mod off means for the saves (a paragraph after "<!-- turn-off -->"): a green bar beside the sentence.
// With saves that need the mod, that count and what it means for them takes the sentence's place, beside an amber bar:
// the author's general words would say the opposite of what this player will see.
static void lay_turn_off(Lay &l, int i, float w, float *y, float F, int saves) {
    const float s = l.scale, pad = px(14, s), y0 = *y;
    const size_t at = l.L.decos.size();
    if (saves) {
        const float size = roundf(F * 0.92f), x = pad + px(4, s), wrap = w - pad * 2 - px(4, s), ty = y0 + px(10, s);
        char t[600];
        cat_saves_line(saves, 1, t, sizeof t);
        l.L.decos.push_back(Deco{DECO_SAVES, ImVec2(x, ty), ImVec2(x + wrap, ty + size), look::kText, saves});
        *y = ty + look::draw_wrapped(NULL, ImVec2(0, 0), wrap, size, 0, t) + px(10, s);
    } else *y = lay_runs(l, i, -1, pad + px(4, s), w - pad * 2 - px(4, s), y0 + px(10, s), roundf(F * 0.92f), kBodyText) + px(10, s);
    const Deco box[] = {Deco{DECO_RECT, ImVec2(0, y0), ImVec2(w, *y), kPlate2, 0},
                        Deco{DECO_RECT, ImVec2(0, y0), ImVec2(px(4, s), *y), saves ? kit::kHealthNote : kit::kHealthOk, 0}};
    l.L.decos.insert(l.L.decos.begin() + (long)at, box, box + 2);
}

// The line that closes it, under its columns: when turning the mod off takes effect (applies: CAT_APPLIES_*).
static void lay_applies(Lay &l, int applies, float w, float *y, float F) {
    const float ds = roundf(F * 0.76f), y0 = *y + px(8, l.scale);
    const UiTextId id = kAppliesText[applies];
    *y = y0 + ImGui::GetFont()->CalcTextSizeA(ds, FLT_MAX, w, menu_text(id)).y;
    l.L.decos.push_back(Deco{DECO_TEXT, ImVec2(0, y0), ImVec2(w, y0 + ds), kit::kDim, (int)id});
}

// A works-with partner as it is now: its row (NULL: not installed), the name to show and its state's word.
static const CatRow *works_partner(const CatMdDoc *d, const CatMdBlock &b, char *name, size_t cap, UiTextId *state) {
    char id[CAT_ID];
    snprintf(id, sizeof id, "%.*s", (int)b.sign_len, d->text + b.sign_at);
    const CatRow *o = cat_row(cat_find(id));
    snprintf(name, cap, "%s", o && o->name[0] ? o->name : id);
    *state = !o ? UI_CAT_P_WORKS_MISSING : o->on ? catalog_mods_off_on() : UI_MENU_OFF;
    return o;
}

// hue: the mod's (CatRow.hue): ## headings draw as B headers (a spaced title between lines that end in diamonds in the
// hue; A, a left title with a cyan tab and a fading rule, when the lines would be short); -1 plain headings (the
// Changelog). applies: the mod's CAT_APPLIES_*, for the line under a turn-off block; -1 none.
// from, to: the blocks laid out. saves: how many saves need the mod.
static void lay_doc(Layout &L, const CatMdDoc *d, int serial, float width, float view, int mark, float scale, int hue, int applies, int from, int to, int saves) {
    const float F = ImGui::GetFontSize();
    if (L.doc == d && L.serial == serial && L.width == width && L.size == F && L.view == view && L.mark == mark && L.hue == hue && L.applies == applies && L.from == from && L.to == to && L.saves == saves && L.pill == (int)g_pill) return;
    L.doc = d, L.serial = serial, L.width = width, L.size = F, L.view = view, L.mark = mark, L.hue = hue, L.applies = applies, L.from = from, L.to = to, L.saves = saves, L.pill = g_pill;
    L.pieces.clear(), L.decos.clear(), L.heads.clear();
    Lay l{L, d, scale};
    const float body = roundf(F * 0.92f), full = width;
    // A changelog's lines sit indented under their version's heading: a block is laid out in the width left, then moved.
    float inset = 0;
    bool under = false;   // a version's or a ## heading was above
    size_t p0 = 0, d0 = 0;
    const auto indent = [&](void) {
        for (; p0 < L.pieces.size(); p0++) L.pieces[p0].x += inset;
        for (; d0 < L.decos.size(); d0++) {
            Deco &e = L.decos[d0];
            e.a.x += inset;
            if (e.kind != DECO_DOT && e.kind != DECO_MONO) e.b.x += inset;   // theirs is a size
        }
    };
    {
        float y = 0;
        int prev = -1;
        for (int i = from; i < to;) {
            const CatMdBlock &b = d->blocks[i];
            const int t = b.type;
            if (d->changelog) {
                indent();
                const bool top = t == CAT_MD_H1 || t == CAT_MD_H2 || b.kind == CAT_MD_K_VERSION;
                if (top) under = t != CAT_MD_H1 || b.kind == CAT_MD_K_VERSION;
                inset = under && !top ? px(22, scale) : 0;
                width = full - inset;
            }
            if (prev >= 0) {   // the space before a block, by what it is and what came before
                const bool list = (t == CAT_MD_ITEM || t == CAT_MD_NUMBERED) && (prev == CAT_MD_ITEM || prev == CAT_MD_NUMBERED);
                y += t == CAT_MD_H1 ? px(18, scale) : t == CAT_MD_H2 ? px(16, scale) : t == CAT_MD_H3 ? px(10, scale)
                   : list ? px(4, scale) : t == CAT_MD_CODE && prev == CAT_MD_CODE ? 0 : px(10, scale);
            }
            if (t == CAT_MD_H1 || t == CAT_MD_H2 || t == CAT_MD_H3) {
                L.heads.push_back(Head{y, i, t});
            }
            if (t == CAT_MD_H2 && hue >= 0) {   // a section header: B, else A for a title too long for B's lines
                char title[256];
                cat_md_plain(d, i, title, sizeof title);
                const float h = b_header(NULL, ImVec2(0, 0), width, title, hue, scale);
                if (h > 0) {
                    L.decos.push_back(Deco{DECO_TITLE, ImVec2(0, y), ImVec2(width, y + h), hue_col(hue), i});
                    y += h;
                } else {   // A: the title on the left (as written, wrapping), a short cyan tab, a rule fading out
                    const float th = fmaxf(1.0f, px(2, scale));
                    const float as = roundf(F * 1.15f), x0 = px(14, scale), y0 = y + px(4, scale), lh = roundf(as * 1.25f);
                    const size_t from = L.pieces.size();
                    y = lay_runs(l, i, -1, x0, width - x0, y0, as, look::kText, 1.25f);
                    embolden(L, from);
                    L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0 + px(3, scale)), ImVec2(px(4, scale), y0 + lh - px(3, scale)), kTabLine, 0});
                    float end = x0, last_y = y0;
                    for (size_t k = from; k < L.pieces.size(); k++) last_y = fmaxf(last_y, L.pieces[k].y);
                    for (size_t k = from; k < L.pieces.size(); k++)
                        if (L.pieces[k].y == last_y) end = fmaxf(end, L.pieces[k].x + L.pieces[k].w);
                    if (end + px(16, scale) + px(60, scale) <= width) {
                        const float ly = roundf(last_y + lh * 0.5f) - floorf(th * 0.5f);
                        L.decos.push_back(Deco{DECO_FADE, ImVec2(end + px(16, scale), ly), ImVec2(width, ly + th), kFlourish, 0});
                    }
                    y += px(4, scale);
                }
            } else if (t == CAT_MD_H3 && b.kind == CAT_MD_K_QUESTION) {   // the question bold, its answer dimmer, a rule
                const float x0 = px(16, scale), y0 = y;
                const size_t from = L.pieces.size();
                y = lay_runs(l, i, -1, x0, width - x0, y, body, look::kText);
                embolden(L, from);
                if (i + 1 < d->block_count && d->blocks[i + 1].kind == CAT_MD_K_ANSWER) {
                    y = lay_runs(l, i + 1, -1, x0, width - x0, y + px(2, scale), roundf(F * 0.88f), kAnswer);
                    i++;
                }
                L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(px(2, scale), y), kQaRule, 0});
                prev = CAT_MD_PARA;
                i++;
                continue;
            } else if (t == CAT_MD_H1 || t == CAT_MD_H2 || t == CAT_MD_H3) {
                const float size = t == CAT_MD_H1 ? roundf(F * 1.36f) : t == CAT_MD_H2 ? roundf(F * 1.08f) : roundf(F * 0.98f);
                const float y0 = y;
                y = lay_runs(l, i, -1, 0, width, y, size, t == CAT_MD_H1 ? look::kText : kHead2, 1.25f);
                if (i == mark) {   // the changelog's version that is here: a pill after its heading
                    const char *pill = menu_text(g_pill);
                    float x = 0;
                    for (size_t k = L.pieces.size(); k-- > 0 && L.pieces[k].y == L.pieces.back().y;) x = fmaxf(x, L.pieces[k].x + L.pieces[k].w);
                    const float pw = text_w(F * 0.7f, pill, NULL, 0) + px(14, scale);
                    const float py = (L.pieces.empty() ? y0 : L.pieces.back().y) + (size - F * 0.7f) * 0.5f - px(2, scale);
                    L.decos.push_back(Deco{DECO_PILL, ImVec2(x + px(12, scale), py), ImVec2(x + px(12, scale) + pw, py + F * 0.7f + px(6, scale)), pill_plate(g_pill), 0});
                    L.pieces.push_back(Piece{x + px(19, scale), py + px(3, scale), pw, roundf(F * 0.7f), look::kText,
                                             0, 0, 0});   // drawn from the deco (len 0: text from the texts)
                }
            } else if (t == CAT_MD_PARA && b.kind == CAT_MD_K_WORKS) {   // a mod this one does more with
                const int next = lay_works(l, i, width, &y, F);
                prev = t;
                i = next;
                continue;
            } else if (t == CAT_MD_PARA && b.kind == CAT_MD_K_TURN_OFF) {   // what turning it off does to the saves
                lay_turn_off(l, i, width, &y, F, saves);
                const bool columns = i + 1 < d->block_count && d->blocks[i + 1].kind == CAT_MD_K_COLUMNS;
                if (!columns && applies >= 0) lay_applies(l, applies, width, &y, F);
            } else if (t == CAT_MD_PARA) {
                y = lay_runs(l, i, -1, 0, width, y, body, kBodyText);
            } else if (t == CAT_MD_ITEM || t == CAT_MD_NUMBERED) {
                const float ind = px(22, scale) * (b.level + 1);
                if (t == CAT_MD_ITEM) L.decos.push_back(Deco{DECO_DOT, ImVec2(ind - px(13, scale), y + body * 0.62f), ImVec2(px(3, scale), 0), kBodyText, 0});
                else {
                    char num[16];
                    snprintf(num, sizeof num, "%u.", (unsigned)b.number);
                    const float nw = text_w(body, num, NULL, 0);
                    // the number: drawn by its deco (pic holds it), right-aligned before the item's text
                    L.decos.push_back(Deco{DECO_PILL, ImVec2(ind - px(6, scale) - nw, y), ImVec2(ind - px(6, scale), y + body), 0, (int)b.number});
                }
                y = lay_runs(l, i, -1, ind, width - ind, y, body, kBodyText);
            } else if (t == CAT_MD_QUOTE && b.kind == CAT_MD_K_WHY) {   // the author's why card (its paragraphs with it)
                const int next = lay_why(l, i, width, &y, F, hue >= 0 ? hue : 190);
                prev = t;
                i = next;
                continue;
            } else if (t == CAT_MD_QUOTE && b.kind >= CAT_MD_K_TIP && b.kind <= CAT_MD_K_WARNING) {   // a callout
                const ImU32 bar = b.kind == CAT_MD_K_TIP ? kTabLine : b.kind == CAT_MD_K_NOTE ? kit::kHealthNote : kit::kHealthBlocked;
                const ImU32 lab = b.kind == CAT_MD_K_TIP ? look::kLabel : b.kind == CAT_MD_K_NOTE ? kit::kHealthNote : kBadText;
                const UiTextId id = b.kind == CAT_MD_K_TIP ? UI_CAT_P_CALLOUT_TIP : b.kind == CAT_MD_K_NOTE ? UI_CAT_P_CALLOUT_NOTE : UI_CAT_P_CALLOUT_WARNING;
                const float pad = px(14, scale), y0 = y, ls = roundf(F * 0.72f), x0 = pad + px(3, scale);
                y = y0 + px(9, scale) + roundf(ls * 1.4f);
                y = lay_runs(l, i, -1, x0, width - pad * 2, y, body * 0.97f, kBodyText) + px(9, scale);
                L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(width, y), IM_COL32(18, 26, 36, 255), 0});
                L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(px(3, scale), y), bar, 0});
                // the label after the box: decos draw in order, so the box would cover it
                L.decos.push_back(Deco{DECO_LABEL, ImVec2(x0, y0 + px(9, scale)), ImVec2(width, y0 + px(9, scale) + ls), lab, (int)id});
            } else if (t == CAT_MD_QUOTE) {
                const float pad = px(14, scale), y0 = y;
                y = lay_runs(l, i, -1, pad + px(3, scale), width - pad * 2, y + px(8, scale), body * 0.97f, kBodyText) + px(8, scale);
                L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(width, y), IM_COL32(18, 26, 36, 255), 0});
                L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(px(3, scale), y), kTabLine, 0});
            } else if (t == CAT_MD_CODE) {
                const float y0 = y;
                y = lay_runs(l, i, -1, px(12, scale), width - px(24, scale), y + px(2, scale), body * 0.9f, IM_COL32(200, 214, 226, 255), 1.3f) + px(2, scale);
                L.decos.push_back(Deco{DECO_RECT, ImVec2(0, y0), ImVec2(width, y), IM_COL32(24, 35, 46, 255), 0});
            } else if (t == CAT_MD_TABLE_HEAD || t == CAT_MD_TABLE_ROW) {
                const int next = b.kind == CAT_MD_K_GLANCE ? lay_glance(l, i, width, &y, F)
                               : b.kind == CAT_MD_K_COLUMNS ? lay_columns(l, i, width, &y, F)
                               : b.kind == CAT_MD_K_STATS && t == CAT_MD_TABLE_HEAD && i + 1 < d->block_count ? lay_stats(l, i, width, &y, F)
                                                             : lay_table(l, i, 0, width, &y, roundf(F * 0.84f));
                if (b.kind == CAT_MD_K_COLUMNS && i > 0 && d->blocks[i - 1].kind == CAT_MD_K_TURN_OFF && applies >= 0) lay_applies(l, applies, width, &y, F);
                prev = t;
                i = next;
                continue;
            } else if (t == CAT_MD_PICTURE) {
                int k = 0;   // its order among the pictures (the docs' resolved paths go by it)
                for (int j = 0; j < i; j++) k += d->blocks[j].type == CAT_MD_PICTURE;
                const float sw = roundf(width * 0.4f);
                if (b.side && b.beside && sw >= px(260, scale)) {   // beside it: its #### heading and paragraphs
                    const float ph = roundf(sw * 9.0f / 16.0f), y0 = y, tx = sw + px(18, scale), tw = width - tx;
                    L.decos.push_back(Deco{DECO_PICTURE, ImVec2(0, y0), ImVec2(sw, y0 + ph), 0, k, b.focus_x, b.focus_y});
                    float py = y0 + ph, ty = y0;
                    if (b.runs) py = lay_runs(l, i, -1, 0, sw, py + px(4, scale), roundf(F * 0.78f), kSub);
                    for (int j = 1; j <= b.beside && i + j < d->block_count; j++) {
                        if (d->blocks[i + j].type == CAT_MD_H3) {
                            L.heads.push_back(Head{ty, i + j, CAT_MD_H3});
                            const size_t from = L.pieces.size();
                            ty = lay_runs(l, i + j, -1, tx, tw, ty + (j > 1 ? px(8, scale) : px(2, scale)), roundf(F * 0.98f), look::kText, 1.25f);
                            embolden(L, from);
                        } else {
                            ty = lay_runs(l, i + j, -1, tx, tw, ty + (j > 1 ? px(6, scale) : 0), body, kBodyText);
                        }
                    }
                    y = fmaxf(py, ty);
                    prev = t;
                    i += 1 + b.beside;
                    continue;
                }
                const float pw = fminf(width, px(720, scale)), ph = roundf(pw * 9.0f / 16.0f);
                L.decos.push_back(Deco{DECO_PICTURE, ImVec2(0, y), ImVec2(pw, y + ph), 0, k, b.focus_x, b.focus_y});
                y += ph + px(4, scale);
                y = lay_runs(l, i, -1, 0, pw, y, roundf(F * 0.78f), kSub);
            } else if (t == CAT_MD_RULE) {
                y += px(4, scale);
                L.decos.push_back(Deco{DECO_LINE, ImVec2(0, y), ImVec2(width, y), kRuleDim, 0});
                y += px(4, scale);
            }
            prev = t;
            i++;
        }
        indent();
        L.height = y + px(24, scale);
        int sections = 0;
        for (const Head &h : L.heads) sections += h.level <= CAT_MD_H2;
        L.sections = sections;
        L.jumps = sections >= 3 && L.height > view;
    }
}

// Draws a part of the text with its style: bold twice a pixel apart, italic slanted, a link underlined, code on a plate.
static void draw_piece(ImDrawList *dl, ImFont *f, const char *text, const Piece &p, ImVec2 o) {
    const ImVec2 at(roundf(o.x + p.x), roundf(o.y + p.y));
    if (p.style & CAT_MD_CODE_SPAN)
        dl->AddRectFilled(ImVec2(at.x - 2, at.y - 1), ImVec2(at.x + p.w + 2, at.y + p.size + 2), IM_COL32(28, 42, 54, 255), 3.0f);
    const int v0 = dl->VtxBuffer.Size;
    dl->AddText(f, p.size, at, p.col, text + p.at, text + p.at + p.len);
    if (p.style & CAT_MD_BOLD) dl->AddText(f, p.size, ImVec2(at.x + 1, at.y), p.col, text + p.at, text + p.at + p.len);
    if (p.style & CAT_MD_ITALIC)   // slant what was just drawn about its baseline
        for (int v = v0; v < dl->VtxBuffer.Size; v++) dl->VtxBuffer[v].pos.x += (at.y + p.size * 0.8f - dl->VtxBuffer[v].pos.y) * 0.2f;
    if (p.style & CAT_MD_LINK) dl->AddLine(ImVec2(at.x, at.y + p.size + 1), ImVec2(at.x + p.w, at.y + p.size + 1), p.col, 1.0f);
}

// The document laid out in L, drawn at o (its top left on screen), only the part between top and bottom.
static void draw_doc(const Layout &L, const char (*pics)[1024], ImVec2 o, float top, float bottom, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const CatMdDoc *d = L.doc;
    for (const Deco &e : L.decos) {
        // a dot or monogram is a point and a size (b.x): its bottom is under the point
        const bool point = e.kind == DECO_DOT || e.kind == DECO_MONO;
        if (o.y + (point ? e.a.y + e.b.x : e.b.y) < top - 4 && e.kind != DECO_LINE) continue;
        if (o.y + e.a.y > bottom) continue;
        const ImVec2 a(o.x + e.a.x, o.y + e.a.y), b(o.x + e.b.x, o.y + e.b.y);
        switch (e.kind) {
        case DECO_RECT: dl->AddRectFilled(a, b, e.col); break;
        case DECO_LINE: if (e.col) dl->AddLine(a, b, e.col, 1.0f); break;
        case DECO_DOT: dl->AddCircleFilled(a, e.b.x, e.col, 12); break;
        case DECO_PILL:
            if (e.col) {   // the installed version's pill
                dl->AddRectFilled(a, b, e.col, 3.0f);
            } else {       // a numbered item's number
                char num[16];
                snprintf(num, sizeof num, "%d.", e.pic);
                dl->AddText(f, roundf(ImGui::GetFontSize() * 0.92f), a, kBodyText, num);
            }
            break;
        case DECO_PICTURE: {
            const CatCover c = pics && e.pic < CAT_DOC_PICTURES && pics[e.pic][0] ? catalog_picture(pics[e.pic], CAT_PIC_GALLERY) : CatCover{};
            if (c.tex) {   // the 16:9 cut moved to the focus point (the loader cuts around the middle of the whole texture)
                const float sw = c.uv1.x - c.uv0.x, sh = c.uv1.y - c.uv0.y;
                const ImVec2 u0((1 - sw) * e.fx / 100.0f, (1 - sh) * e.fy / 100.0f);
                dl->AddImage(c.tex, a, b, u0, ImVec2(u0.x + sw, u0.y + sh));
            } else {
                dl->AddRectFilled(a, b, IM_COL32(22, 27, 39, 255));
            }
            break;
        }
        case DECO_KICKER: {   // spaced capitals (a CJK text as written)
            char t[96];
            snprintf(t, sizeof t, "%s", menu_text((UiTextId)e.pic));
            const float fs = e.b.y - e.a.y;
            spaced_text(dl, fs, a, e.col, t, spaced_caps(t, fs, 0.24f), false);
            break;
        }
        case DECO_TITLE: {
            char t[256];
            cat_md_plain(d, e.pic, t, sizeof t);
            b_header(dl, a, b.x - a.x, t, L.hue, scale);
            break;
        }
        case DECO_FADE: fade(dl, a, b, e.col, false); break;
        case DECO_SLANT: dl->AddLine(ImVec2(roundf(a.x), a.y), ImVec2(roundf(b.x), b.y), e.col, fmaxf(1.0f, px(2, scale))); break;
        case DECO_MONO: {
            const CatMdBlock &sb = d->blocks[e.pic];
            char name[80];
            snprintf(name, sizeof name, "%.*s", (int)sb.sign_len, d->text + sb.sign_at);
            monogram(dl, a, e.b.x, name, scale);
            break;
        }
        case DECO_PARTNER: {
            char name[CAT_NAME + 8];
            UiTextId st;
            const CatRow *o = works_partner(d, d->blocks[e.pic], name, sizeof name, &st);
            const bool on = o && o->on;
            const float F = ImGui::GetFontSize();
            const WorksGeo g = works_geo(F, scale);
            const ImU32 bar = on ? (o->hue >= 0 ? hue_col(o->hue) : kTabLine) : IM_COL32(74, 90, 106, 255);
            dl->AddRectFilled(a, ImVec2(a.x + px(4, scale), b.y), bar);
            const ImVec2 t0(a.x + g.x0, a.y + g.pad), t1(t0.x + g.tile, t0.y + g.tile);   // the tile: its initials
            dl->AddRectFilled(t0, t1, on ? IM_COL32(30, 38, 48, 255) : IM_COL32(22, 29, 38, 255), px(5, scale));
            dl->AddRect(t0, t1, bar, px(5, scale), 0, fmaxf(1.0f, px(1.5f, scale)));
            char mono[16];
            cat_author_initials(name, mono, sizeof mono);
            if (mono[0] && font_has(mono)) {
                const float ms = roundf(g.tile * 0.4f);
                const ImVec2 mz = f->CalcTextSizeA(ms, FLT_MAX, 0, mono);
                dl->AddText(f, ms, ImVec2(roundf((t0.x + t1.x - mz.x) * 0.5f), roundf((t0.y + t1.y - mz.y) * 0.5f)), on ? look::kText : kit::kDim, mono);
            }
            const ImVec2 np(roundf(a.x + g.tx), roundf(a.y + g.pad));   // the name, bold, then the state chip
            const ImU32 nc = on ? look::kText : kit::kDim;
            dl->AddText(f, g.ns, np, nc, name);
            dl->AddText(f, g.ns, ImVec2(np.x + 1, np.y), nc, name);
            const char *w = menu_text(st);
            const float cs = roundf(F * 0.72f), cw = f->CalcTextSizeA(cs, FLT_MAX, 0, w).x;
            const float cx = np.x + f->CalcTextSizeA(g.ns, FLT_MAX, 0, name).x + 1 + px(10, scale), cy = roundf(np.y + (g.ns - cs) * 0.5f);
            const ImU32 plate = on ? IM_COL32(20, 50, 34, 255) : o ? IM_COL32(34, 42, 51, 255) : IM_COL32(42, 31, 20, 255);
            const ImU32 word = on ? IM_COL32(111, 220, 155, 255) : o ? IM_COL32(154, 166, 178, 255) : IM_COL32(224, 168, 96, 255);
            dl->AddRectFilled(ImVec2(cx, cy - px(2, scale)), ImVec2(cx + cw + px(14, scale), cy + cs + px(3, scale)), plate, px(3, scale));
            dl->AddText(f, cs, ImVec2(cx + px(7, scale), cy), word, w);
            break;
        }
        case DECO_SAVES: {
            char t[600];
            cat_saves_line(e.pic, 1, t, sizeof t);
            look::draw_wrapped(dl, ImVec2(roundf(a.x), roundf(a.y)), e.b.x - e.a.x, e.b.y - e.a.y, e.col, t);
            break;
        }
        case DECO_TEXT: dl->AddText(f, e.b.y - e.a.y, ImVec2(roundf(a.x), roundf(a.y)), e.col, menu_text((UiTextId)e.pic), NULL, e.b.x - e.a.x); break;
        case DECO_LABEL: {   // upper case, bold
            char t[64];
            snprintf(t, sizeof t, "%s", menu_text((UiTextId)e.pic));
            cat_md_upper(t, strlen(t));
            const float fs = e.b.y - e.a.y;
            dl->AddText(f, fs, ImVec2(roundf(a.x), roundf(a.y)), e.col, t);
            dl->AddText(f, fs, ImVec2(roundf(a.x) + 1, roundf(a.y)), e.col, t);
            break;
        }
        }
    }
    for (const Piece &p : L.pieces) {
        if (o.y + p.y + p.size < top || o.y + p.y > bottom) continue;
        if (!p.len) {   // the installed pill's word
            dl->AddText(f, p.size, ImVec2(roundf(o.x + p.x), roundf(o.y + p.y)), p.col, menu_text((UiTextId)L.pill));
            continue;
        }
        draw_piece(dl, f, d->text, p, o);
    }
    if (d->cut && L.to == d->block_count) {   // under its last part
        const float y = o.y + L.height - px(22, scale);
        if (y < bottom) dl->AddText(f, roundf(ImGui::GetFontSize() * 0.8f), ImVec2(o.x, y), kSub, menu_text(UI_CAT_P_DOC_CUT));
    }
}

// A README whose only section is the turn-off one (after a why card, say): the block of its heading, else -1.
static int turn_off_only(const CatMdDoc *d) {
    int at = -1;
    for (int i = 0; i < d->block_count; i++) {
        if (d->blocks[i].type != CAT_MD_H1 && d->blocks[i].type != CAT_MD_H2) continue;
        if (at >= 0 || i + 1 >= d->block_count || d->blocks[i + 1].kind != CAT_MD_K_TURN_OFF) return -1;
        at = i;
    }
    return at;
}

// A document tab's body: the document (its blocks from .. to; to -1: the end) laid out to the column's width, drawn in
// view. keys: false when a part above it already took UP / DOWN this frame.
static void doc_body(Layout &L, const CatMdDoc *d, const char (*pics)[1024], int mark, float scale, int hue = -1, int applies = -1, int from = 0,
                     int to = -1, bool keys = true, int saves = 0) {
    const float w = ImGui::GetContentRegionAvail().x - px(14, scale), view = ImGui::GetWindowHeight();
    L.top = ImGui::GetCursorPosY();   // where the document starts in the scrolling body
    lay_doc(L, d, g_docs.serial, w, view, mark, scale, hue, applies, from, to < 0 ? d->block_count : to, saves);
    const auto opens = [&](const Deco &e) {   // a works-with card whose mod the catalog has: its page opens from it
        char name[CAT_NAME + 8];
        UiTextId st;
        return e.kind == DECO_PARTNER ? works_partner(d, d->blocks[e.pic], name, sizeof name, &st) : NULL;
    };
    if (keys) {
        for (const Deco &e : L.decos)
            if (opens(e)) g_stops.push_back(Stop{L.top + e.a.y, e.b.y - e.a.y, e.pic});
        section_keys(view, L.heads.data(), (int)L.heads.size(), L.top);
    }
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float top = ImGui::GetWindowPos().y, bottom = top + view;
    draw_doc(L, pics, o, top, bottom, scale);
    int hit = -1;
    for (const Deco &e : L.decos) {
        const CatRow *p = opens(e);
        if (!p) continue;
        const ImVec2 a(o.x + e.a.x, o.y + e.a.y), b(o.x + e.b.x, o.y + e.b.y);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(e.pic);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ImGui::InvisibleButton("##works", ImVec2(b.x - a.x, b.y - a.y))) hit = cat_find(p->id);
        ImGui::PopItemFlag();
        ImGui::PopID();
        const bool here = keys && g_stop == e.pic && g_at == AT_BODY && !g_right, hov = ImGui::IsItemHovered();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        if (here || hov) dl->AddRect(a, b, here ? look::kRim : kTabLine, 0, 0, (here ? 2.0f : 1.0f) * scale);
        const float cx = b.x - px(20, scale), cy = a.y + px(26, scale), s = px(6, scale);   // it leads somewhere: a chevron
        const ImVec2 arrow[] = {ImVec2(cx - s * 0.5f, cy - s), ImVec2(cx + s * 0.5f, cy), ImVec2(cx - s * 0.5f, cy + s)};
        dl->AddPolyline(arrow, 3, here || hov ? look::kText : kit::kDim, 0, 2.0f * scale);
    }
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(w, L.height));
    if (hit >= 0) catalog_page_open(hit);
}

bool catalog_readme_turn_off(void) {
    for (int i = 0; g_docs.readme && i < g_readme.block_count; i++)
        if (g_readme.blocks[i].kind == CAT_MD_K_TURN_OFF) return true;
    return false;
}

bool catalog_readme_overview(const CatRow *r, float scale) {
    if (!g_docs.readme) return false;
    // A README with no sections of its own (only a why card, say) keeps the card's points and tiles under it, and
    // its turn-off section comes last.
    const int applies = r->applies >= 0 && r->applies <= CAT_APPLIES_RESTART ? r->applies : 0, off = turn_off_only(&g_readme);
    const int saves = cat_saves_of(cat_find(r->id));
    doc_body(g_lay_readme, &g_readme, g_docs.pic, -1, scale, r->hue, applies, 0, off, true, saves);
    bool sections = false;
    for (const Head &h : g_lay_readme.heads) sections |= h.level <= CAT_MD_H2;
    if (!sections) ImGui::Dummy(ImVec2(0, px(10, scale))), overview_card(r, scale, false);
    if (off >= 0) {
        static Layout last;
        ImGui::Dummy(ImVec2(0, px(16, scale)));
        doc_body(last, &g_readme, g_docs.pic, -1, scale, r->hue, applies, off, -1, false, saves);
    }
    return true;
}

bool catalog_readme_changelog(float scale) {
    if (!g_docs.changelog) return false;
    seen_set(g_docs.id, g_docs.changelog_hash);   // read: the dot goes
    doc_body(g_lay_changelog, &g_changelog, g_docs.changelog_pic, g_docs.installed_head, scale);
    return true;
}

int catalog_readme_version_head(void) { return g_docs.installed_head; }

int catalog_readme_partner(int stop, bool changelog) {
    const CatMdDoc &d = changelog ? g_changelog : g_readme;
    if (!(changelog ? g_docs.changelog : g_docs.readme) || stop < 0 || stop >= d.block_count || d.blocks[stop].kind != CAT_MD_K_WORKS) return -1;
    char name[CAT_NAME + 8];
    UiTextId st;
    const CatRow *o = works_partner(&d, d.blocks[stop], name, sizeof name, &st);
    return o ? cat_find(o->id) : -1;
}

bool catalog_readme_jumps(void) { return g_docs.readme && g_lay_readme.jumps; }

void catalog_readme_skipped(void) {
    for (int i = 0; i < g_docs.skipped_count; i++) {
        char t[CAT_PATH + 200];
        snprintf(t, sizeof t, menu_text(UI_CAT_MEDIA_AUTHOR), g_docs.skipped[i].rel, g_docs.skipped[i].note);
        wrapped(t, kit::kHealthNote);
    }
}

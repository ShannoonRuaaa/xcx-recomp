// A mod's own documents on its catalog page (ui/catalog_page.cpp): its README.md (the Overview tab) and CHANGELOG.md
// (the Versions tab), read as a safe subset of Markdown. docs/mod-page.md is the author's side.
//
// Safe: the text is only ever drawn. Headings (#, ##, ###), paragraphs, **bold**, *italic*, `code`, lists (-, *, +,
// "1."; two levels), tables (| a | b |), quotes (>), fenced code, rules (---) and pictures on a line of their own
// (![caption](pictures/a.png)). A picture is a file in the mod's own folder under the card's path rules (lower case,
// .png or .jpg, no ".."), at most CAT_DOC_PICTURES of them; a link shows its text and nothing more; HTML tags are
// dropped, and so are bytes that are no UTF-8 and characters that turn the writing direction around (text_clean.h).
// Nothing is fetched, loaded from the web or run. Plain C, menu thread or tests.
//
// The Overview's own blocks, each plain Markdown that GitHub shows as an ordinary table, quote or heading:
//   - "<!-- glance -->" on the line before a table: "At a glance" cells (the head row the labels, a row the values).
//   - "<!-- stats -->" before a table of a head row (the labels) and one row (the values), up to 3 columns: big
//     values over small labels. Another shape stays an ordinary table.
//   - "<!-- why -->" before a quote whose last line is "— Name" (an em dash, or "-- " / "- "): the author's "Why I
//     made it" card, signed Name (that line is not shown; each paragraph of the quote is a block). A quote without
//     that line stays a plain quote.
//   - "<!-- works-with: feats -->" before a paragraph: a mod this one does more with when it is on too, never one it
//     needs (the id of that mod's card, lower case); the paragraph says what. The page shows the partner's name and
//     whether it is on, and lists it in Compatibility as a link to its page. Without a paragraph after it: ignored.
//   - "<!-- turn-off -->" before a paragraph: what turning the mod off means for the player's saves, one sentence, drawn
//     with a green bar. A "columns" table right after it says what stops and what stays; under them the page adds when
//     turning the mod off takes effect (the card's applies). Without a paragraph after it: ignored.
//   - "<!-- columns -->" or "<!-- columns: good bad -->" before a 2-column table: two columns, one item per row (an
//     empty cell: none); the words color the column titles (good green, bad red, any other word the default).
//   - "<!-- side -->" after a picture line: the #### heading after it and that heading's paragraphs sit right of it.
//   - "<!-- focus: right -->" after a picture line: the part the 16:9 crop keeps (left, right, top, bottom, center;
//     "right 80%": the focus point 80 % from the left edge; with top or bottom, 80 % from the top edge).
//   - "> [!TIP]", "> [!NOTE]", "> [!WARNING]" (also [!IMPORTANT] as a note, [!CAUTION] as a warning): callouts.
//   - A ### heading ending in "?" with one paragraph after it: a question and its answer.
// Only these comments are read (any case, extra spaces fine); every other comment and HTML is dropped. A marker with
// nothing it applies to is ignored.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mod_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_DOC_BYTES (256 * 1024)   // a README or CHANGELOG is read up to this; the rest is cut, with a closing line
#define CAT_DOC_BLOCKS 1024
#define CAT_DOC_RUNS 6144
#define CAT_DOC_PICTURES 8           // pictures a document may show (more are left out)
#define CAT_DOC_CELLS 6              // table columns shown

enum {
    CAT_MD_H1, CAT_MD_H2, CAT_MD_H3,
    CAT_MD_PARA,
    CAT_MD_ITEM,        // a bullet; level 0 or 1
    CAT_MD_NUMBERED,    // "3." before it (number)
    CAT_MD_QUOTE,
    CAT_MD_CODE,        // one line of a fenced block
    CAT_MD_TABLE_HEAD,  // a table's first row, when a |---| line follows it
    CAT_MD_TABLE_ROW,
    CAT_MD_PICTURE,     // path: the picture inside the mod's folder; runs: its caption
    CAT_MD_RULE,
};
enum { CAT_MD_BOLD = 1, CAT_MD_ITALIC = 2, CAT_MD_CODE_SPAN = 4, CAT_MD_LINK = 8 };
// What a block draws as beyond its type (CatMdBlock.kind)
enum {
    CAT_MD_K_PLAIN,
    CAT_MD_K_TIP, CAT_MD_K_NOTE, CAT_MD_K_WARNING,   // a quote that is a callout (its [!TIP] line taken out)
    CAT_MD_K_GLANCE, CAT_MD_K_COLUMNS,               // a table's head and rows
    CAT_MD_K_QUESTION, CAT_MD_K_ANSWER,              // a ### heading ending in "?" and the paragraph after it
    CAT_MD_K_STATS,                                  // a table's head (labels) and its one row (values)
    CAT_MD_K_WHY,                                    // a paragraph of a signed quote; level 1: not its first
    CAT_MD_K_WORKS,                                  // a paragraph after "<!-- works-with: id -->"
    CAT_MD_K_TURN_OFF,                               // a paragraph after "<!-- turn-off -->"
    CAT_MD_K_VERSION,                                // a changelog's heading that names a version (cat_md_changelog)
};
enum { CAT_MD_TONE_PLAIN, CAT_MD_TONE_GOOD, CAT_MD_TONE_BAD };   // a column title's color

typedef struct {
    uint32_t at, len;   // in CatMdDoc.text
    uint8_t style;      // CAT_MD_BOLD | ...
    uint8_t cell;       // a table row's column
} CatMdRun;

typedef struct {
    uint8_t type, level;   // CAT_MD_*; a list item's level (0, 1); a CAT_MD_H3's: 0 ###, 1 ####, 2 ##### ...
    uint8_t cells;         // a table row's columns
    uint8_t kind;          // CAT_MD_K_*
    uint16_t number;       // a numbered item's number
    uint32_t run, runs;    // its runs in CatMdDoc.runs
    uint32_t path_at;      // a picture's path in text, path_len bytes
    uint16_t path_len;
    uint8_t side;          // a picture with "<!-- side -->"
    uint8_t focus_x, focus_y;   // a picture's focus point, 0-100 % from the left / top edge (50 50: the middle)
    uint8_t tone[2];       // a columns table's titles: CAT_MD_TONE_*
    uint16_t beside;       // a side picture: the blocks after it drawn on its right (0: none, a wide picture)
    uint16_t sign_len;     // a why card's first block: its signer's name, sign_len bytes at sign_at in text; a
                           // works-with paragraph: the partner's id there
    uint32_t sign_at;
} CatMdBlock;

typedef struct {
    char text[CAT_DOC_BYTES + 4096];   // the runs' text: the document's words with the marks taken out
    uint32_t text_len;
    CatMdBlock blocks[CAT_DOC_BLOCKS];
    int block_count;
    CatMdRun runs[CAT_DOC_RUNS];
    int run_count;
    int pictures;          // CAT_MD_PICTURE blocks
    int pictures_dropped;  // past CAT_DOC_PICTURES, or a path the rules refuse
    int cut;               // the document was longer than CAT_DOC_BYTES, or than the blocks or runs hold
    int changelog;         // cat_md_changelog read it
} CatMdDoc;

// Reads n bytes of Markdown into *d (a UTF-8 byte order mark and CR LF are fine). Returns the block count.
int cat_md_parse(CatMdDoc *d, const char *md, size_t n);
// A picture block's path, copied into out (cap bytes); "" when b is not a picture.
void cat_md_path(const CatMdDoc *d, const CatMdBlock *b, char *out, size_t cap);
// A block's plain text (its runs one after another, a space between table cells), for headings in the contents list.
size_t cat_md_plain(const CatMdDoc *d, int block, char *out, size_t cap);
// Reads a parsed document as a changelog: a heading that starts with a version ("## 1.0.0", "## v1.0", "## 1",
// "## [1.2.0] - 2026-12-01") gets CAT_MD_K_VERSION and is written one way, "v1.2.0 - 2026-12-01". A date, a year or a sentence
// that starts with a number ("## 3 new areas") is no version and stays as written.
void cat_md_changelog(CatMdDoc *d);
// The heading of a changelog that starts with version ("1.2.0", "v1.2.0", "[1.2.0] - 2026-12-01"; "1", "1.0" and "1.0.0" are one), else
// the first that names it as a word ("Version 1.2.0") and starts with no other, or -1.
int cat_md_version_heading(const CatMdDoc *d, const char *version);
// FNV-1a over n bytes: a changelog's mark for "changed since the player last read it".
uint32_t cat_doc_hash(const char *s, size_t n);
// A README or CHANGELOG is read only this far: CAT_DOC_BYTES and a little more, so cat_md_parse finds the last line
// break before its limit and marks the document cut. A huge file costs no more than this.
#define CAT_DOC_READ (CAT_DOC_BYTES + 4096)
// Reads the first min(size, CAT_DOC_READ) bytes of a file of size bytes through rd (a positional read: bytes read at
// off, <= 0 at the end or on an error). Returns them NUL-terminated (malloc; free it) with their count in *len, NULL
// when nothing could be read.
char *cat_doc_load(void *f, int64_t (*rd)(void *f, void *buf, uint32_t n, uint64_t off), uint64_t size, size_t *len);
// The change hash of a document read with cat_doc_load: its bytes and the file's whole size, so an edit past the part
// read still counts as a change.
uint32_t cat_doc_hash_sized(const char *s, size_t n, uint64_t size);

#ifdef __cplusplus
}
#endif

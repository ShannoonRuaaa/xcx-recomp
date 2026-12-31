// Mod zips: the central directory (PKWARE APPNOTE 4.3.12 and 4.3.7), stored and deflated entries, CRC-32 checks, and
// an inflater written from RFC 1951; a small deflater (fixed codes) for the bug report's zip. Zip64 archives are refused; a mod that large is not something to fetch in game.
#include "mod_zip.h"
#include "mod_json.h"
#include "mod_limits.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "platform/platform.h"

// ---- CRC-32 (the zip polynomial, 0xedb88320 reflected)

static uint32_t crc_more(uint32_t c, const uint8_t *p, size_t n) {   // c: 0xffffffff at first
    static uint32_t table[256];
    static int ready;
    if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
    }
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xff] ^ (c >> 8);
    return c;
}
uint32_t mod_crc32(const uint8_t *p, size_t n) { return crc_more(0xffffffffu, p, n) ^ 0xffffffffu; }

// ---- inflate

typedef struct {
    const uint8_t *src; size_t n, pos;   // input, and the byte the bit buffer reads next
    uint64_t bits; int nbits;
    uint8_t *dst; size_t want, out;
} Inflate;

typedef struct { uint16_t count[16]; uint16_t symbol[320]; } Huffman;

static int need(Inflate *s, int k) {
    while (s->nbits < k) {
        if (s->pos >= s->n) return 0;
        s->bits |= (uint64_t)s->src[s->pos++] << s->nbits;
        s->nbits += 8;
    }
    return 1;
}

static int getbits(Inflate *s, int k, unsigned *v) {
    if (!need(s, k)) return 0;
    *v = (unsigned)(s->bits & ((1ull << k) - 1));
    s->bits >>= k;
    s->nbits -= k;
    return 1;
}

// Canonical Huffman table from code lengths; 0 when the lengths over-subscribe the code.
static int build(Huffman *h, const uint8_t *lengths, int n) {
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[lengths[i]]++;
    h->count[0] = 0;
    int left = 1;
    for (int len = 1; len < 16; len++) {
        left = left * 2 - h->count[len];
        if (left < 0) return 0;
    }
    uint16_t offs[16] = {0};
    for (int len = 1; len < 15; len++) offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    for (int i = 0; i < n; i++)
        if (lengths[i]) h->symbol[offs[lengths[i]]++] = (uint16_t)i;
    return 1;
}

// One symbol, read a bit at a time (the codes are stored most significant bit first); -1 on a bad or short stream.
static int decode(Inflate *s, const Huffman *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        unsigned b;
        if (!getbits(s, 1, &b)) return -1;
        code |= (int)b;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static const uint16_t LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83,
                                   99, 115, 131, 163, 195, 227, 258};
static const uint8_t LEXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                   1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t DEXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12,
                                   12, 13, 13};

void (*mod_inflate_alive)(void);
_Thread_local const volatile int *mod_zip_stop;
static int stopped(void) { return mod_zip_stop && *mod_zip_stop; }

static int codes(Inflate *s, const Huffman *lit, const Huffman *dist) {
    size_t look = s->out;   // one block can hold a whole file, however large (zlib-ng's level 1 writes that)
    for (;;) {
        if (s->out >= look) {
            look = s->out + (1u << 20);
            if (mod_inflate_alive) mod_inflate_alive();
            if (stopped()) return 0;
        }
        int sym = decode(s, lit);
        if (sym < 0) return 0;
        if (sym < 256) {
            if (s->out >= s->want) return 0;
            s->dst[s->out++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29) return 0;
            unsigned e;
            if (!getbits(s, LEXTRA[sym], &e)) return 0;
            size_t len = LBASE[sym] + e;
            int d = decode(s, dist);
            if (d < 0 || d >= 30 || !getbits(s, DEXTRA[d], &e)) return 0;
            size_t back = DBASE[d] + e;
            if (back > s->out || len > s->want - s->out) return 0;
            for (size_t i = 0; i < len; i++, s->out++) s->dst[s->out] = s->dst[s->out - back];
        }
    }
}

static int fixed_block(Inflate *s) {
    static Huffman lit, dist;
    static int ready;
    if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) {
        uint8_t l[288];
        for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        build(&lit, l, 288);
        for (int i = 0; i < 30; i++) l[i] = 5;
        build(&dist, l, 30);
        __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
    }
    return codes(s, &lit, &dist);
}

static int dynamic_block(Inflate *s) {
    static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    unsigned hlit, hdist, hclen;
    if (!getbits(s, 5, &hlit) || !getbits(s, 5, &hdist) || !getbits(s, 4, &hclen)) return 0;
    hlit += 257; hdist += 1; hclen += 4;
    if (hlit > 286 || hdist > 30) return 0;
    uint8_t lengths[320] = {0};
    for (unsigned i = 0; i < hclen; i++) {
        unsigned v;
        if (!getbits(s, 3, &v)) return 0;
        lengths[ORDER[i]] = (uint8_t)v;
    }
    Huffman lencode, lit, dist;
    if (!build(&lencode, lengths, 19)) return 0;
    memset(lengths, 0, sizeof lengths);
    for (unsigned i = 0; i < hlit + hdist;) {
        int sym = decode(s, &lencode);
        if (sym < 0) return 0;
        if (sym < 16) {
            lengths[i++] = (uint8_t)sym;
            continue;
        }
        unsigned rep, len = 0;
        if (sym == 16) {
            if (!i || !getbits(s, 2, &rep)) return 0;
            len = lengths[i - 1];
            rep += 3;
        } else if (sym == 17) {
            if (!getbits(s, 3, &rep)) return 0;
            rep += 3;
        } else {
            if (!getbits(s, 7, &rep)) return 0;
            rep += 11;
        }
        if (i + rep > hlit + hdist) return 0;
        while (rep--) lengths[i++] = (uint8_t)len;
    }
    if (!lengths[256]) return 0;   // a block needs its end code
    if (!build(&lit, lengths, (int)hlit) || !build(&dist, lengths + hlit, (int)hdist)) return 0;
    return codes(s, &lit, &dist);
}

// ---- deflate: greedy LZ77 over a 32 KiB window with hash chains, one block with the fixed Huffman codes (RFC 1951
// 3.2.6). Logs, the bulk of a bug report, shrink to about a fifth; no dynamic codes, as speed matters more here.

typedef struct { uint8_t *dst; size_t cap, at; uint64_t bits; int nbits; int full; } Deflate;

static void put_bits(Deflate *d, uint32_t v, int k) {
    d->bits |= (uint64_t)v << d->nbits;
    d->nbits += k;
    while (d->nbits >= 8) {
        if (d->at >= d->cap) { d->full = 1; d->nbits = 0; return; }
        d->dst[d->at++] = (uint8_t)d->bits;
        d->bits >>= 8;
        d->nbits -= 8;
    }
}

// A Huffman code goes out most significant bit first, so reversed into the bit buffer.
static void put_code(Deflate *d, uint32_t code, int len) {
    uint32_t r = 0;
    for (int i = 0; i < len; i++) r |= ((code >> i) & 1) << (len - 1 - i);
    put_bits(d, r, len);
}

static void put_lit(Deflate *d, unsigned v) {
    if (v < 144) put_code(d, 0x30 + v, 8);
    else if (v < 256) put_code(d, 0x190 + v - 144, 9);
    else if (v < 280) put_code(d, v - 256, 7);
    else put_code(d, 0xc0 + v - 280, 8);
}

static const uint16_t len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83,
                                      99, 115, 131, 163, 195, 227, 258};
static const uint8_t len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                       1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                       12, 12, 13, 13};

static void put_match(Deflate *d, unsigned len, unsigned dist) {
    int l = 28;
    while (len_base[l] > len) l--;
    put_lit(d, 257 + (unsigned)l);
    if (len_extra[l]) put_bits(d, len - len_base[l], len_extra[l]);
    int k = 29;
    while (dist_base[k] > dist) k--;
    put_code(d, (uint32_t)k, 5);
    if (dist_extra[k]) put_bits(d, dist - dist_base[k], dist_extra[k]);
}

size_t mod_deflate(const uint8_t *src, size_t n, uint8_t *dst, size_t cap) {
    enum { WIN = 32768, HASH = 1 << 15, CHAIN = 24, MAX_LEN = 258 };
    int32_t *head = malloc(HASH * sizeof *head), *prev = malloc(WIN * sizeof *prev);
    if (!head || !prev) { free(head); free(prev); return 0; }
    for (int i = 0; i < HASH; i++) head[i] = -1;
    Deflate d = {dst, cap, 0, 0, 0, 0};
    put_bits(&d, 1, 1);   // BFINAL
    put_bits(&d, 1, 2);   // BTYPE 01: fixed codes
    size_t i = 0;
    while (i < n && !d.full) {
        unsigned best = 0, best_dist = 0;
        if (i + 3 <= n) {
            uint32_t h = ((uint32_t)src[i] << 16 | (uint32_t)src[i + 1] << 8 | src[i + 2]) * 2654435761u >> 17;
            size_t max = n - i < MAX_LEN ? n - i : MAX_LEN;
            int32_t cand = head[h];
            for (int c = 0; c < CHAIN && cand >= 0 && i - (size_t)cand <= WIN - 1; c++) {
                const uint8_t *a = src + cand, *b = src + i;
                if (a[best] == b[best]) {
                    unsigned k = 0;
                    while (k < max && a[k] == b[k]) k++;
                    if (k > best) { best = k; best_dist = (unsigned)(i - (size_t)cand); if (k == max) break; }
                }
                int32_t next = prev[cand & (WIN - 1)];
                if (next >= cand) break;
                cand = next;
            }
            prev[i & (WIN - 1)] = head[h];
            head[h] = (int32_t)i;
        }
        if (best >= 3) {
            put_match(&d, best, best_dist);
            for (size_t e = i + best, j = i + 1; j < e && j + 3 <= n; j++) {   // the match's other positions
                uint32_t h = ((uint32_t)src[j] << 16 | (uint32_t)src[j + 1] << 8 | src[j + 2]) * 2654435761u >> 17;
                prev[j & (WIN - 1)] = head[h];
                head[h] = (int32_t)j;
            }
            i += best;
        } else {
            put_lit(&d, src[i++]);
        }
    }
    put_lit(&d, 256);
    if (d.nbits) put_bits(&d, 0, 8 - d.nbits);
    free(head);
    free(prev);
    return d.full ? 0 : d.at;
}

int mod_inflate(const uint8_t *src, size_t n, uint8_t *dst, size_t want) {
    Inflate s = {src, n, 0, 0, 0, dst, want, 0};
    unsigned last, type;
    do {
        if (mod_inflate_alive) mod_inflate_alive();
        if (stopped()) return 0;
        if (!getbits(&s, 1, &last) || !getbits(&s, 2, &type)) return 0;
        if (type == 0) {   // stored: to a byte boundary, then LEN and its complement
            s.bits = 0;
            s.nbits = 0;
            if (s.pos + 4 > n) return 0;
            unsigned len = src[s.pos] | src[s.pos + 1] << 8, nlen = src[s.pos + 2] | src[s.pos + 3] << 8;
            s.pos += 4;
            if ((len ^ 0xffff) != nlen || s.pos + len > n || len > want - s.out) return 0;
            memcpy(dst + s.out, src + s.pos, len);
            s.pos += len;
            s.out += len;
        } else if (type == 1) {
            if (!fixed_block(&s)) return 0;
        } else if (type == 2) {
            if (!dynamic_block(&s)) return 0;
        } else {
            return 0;
        }
    } while (!last);
    return s.out == want;
}

// ---- the zip

static uint32_t rd16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | rd16(p + 2) << 16; }

// Whether s is valid UTF-8 (no overlong forms, surrogates or values past U+10FFFF). The same as installer/unpack.c,
// utf8_ok: on Windows a byte that is not UTF-8 would become U+FFFD, so two names could become one.
static int utf8_ok(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned c = *p, n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 9;
        if (n == 9 || (n == 1 && c < 0xC2)) return 0;
        unsigned v = n ? c & (0x3Fu >> n) : c;
        for (unsigned i = 1; i <= n; i++) {
            if ((p[i] & 0xC0) != 0x80) return 0;
            v = v << 6 | (p[i] & 0x3F);
        }
        if ((n == 2 && (v < 0x800 || (v >= 0xD800 && v < 0xE000))) || (n == 3 && (v < 0x10000 || v > 0x10FFFF)))
            return 0;
        p += n + 1;
    }
    return 1;
}

// Whether a path part is a Windows device name, which no file may have, with any extension ("aux.bdat" too): CON,
// PRN, AUX, NUL, COM0-9, LPT0-9 and COM/LPT with a superscript 1-3 (2 bytes each in UTF-8), compared without case.
// The same as installer/unpack.c, device_name.
static int device_name(const char *part) {
    size_t stem = 0;
    while (part[stem] && part[stem] != '.') stem++;
    while (stem && part[stem - 1] == ' ') stem--;   // "CON .txt" is CON as well
    char up[6] = {0};
    if (stem < 3 || stem > 5) return 0;
    for (size_t i = 0; i < stem; i++) up[i] = (char)toupper((unsigned char)part[i]);
    if (stem == 3) return !strcmp(up, "CON") || !strcmp(up, "PRN") || !strcmp(up, "AUX") || !strcmp(up, "NUL");
    if (strncmp(up, "COM", 3) && strncmp(up, "LPT", 3)) return 0;
    if (stem == 4) return up[3] >= '0' && up[3] <= '9';
    unsigned char a = (unsigned char)part[3], b = (unsigned char)part[4];
    return a == 0xC2 && (b == 0xB9 || b == 0xB2 || b == 0xB3);
}

#define TITLE_ID "0100453019aa8000"   // Xenoblade Chronicles X: Definitive Edition (installer/mod_layout.py TITLE_ID)

// Whether a path part is a Switch title id: 16 hex digits.
static int title_id(const char *part) {
    if (strlen(part) != 16) return 0;
    for (int i = 0; i < 16; i++)
        if (!isxdigit((unsigned char)part[i])) return 0;
    return 1;
}

// An entry name split into its parts ('\' read as '/'), and its last "romfs" part.
typedef struct { char buf[1024]; char *part[128]; int n, romfs; } Parts;

// 1: a file; 0: a directory (skip); -1: a name the managers may not write, which refuses the zip; -2: more than 128
// parts (no mod's file is that deep; 1023 bytes allow 512). The rule of Setup
// (installer/archive.py and installer/unpack.c, safe_name): valid UTF-8, not empty or absolute, no control character
// or one of : < > " | ? * (so no drive letter), no empty, "." or ".." part, no part ending in a dot or space (Windows
// drops that end, so two names could become one) and no device name (CON, aux.bdat).
static int split_name(const char *name, Parts *s) {
    size_t n = strlen(name);
    if (!n || n >= sizeof s->buf || !utf8_ok(name)) return -1;
    for (size_t i = 0; i <= n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (i < n && (c < 0x20 || strchr(":<>\"|?*", c))) return -1;
        s->buf[i] = c == '\\' ? '/' : (char)c;
    }
    int dir = 0;
    while (n && s->buf[n - 1] == '/') s->buf[--n] = 0, dir = 1;   // a folder may end in '/'
    if (!n || s->buf[0] == '/') return -1;
    s->n = 0;
    s->romfs = -1;
    for (char *p = s->buf, *e; p; p = e ? e + 1 : NULL) {
        e = strchr(p, '/');
        if (e) *e = 0;
        size_t len = strlen(p);
        if (!len || p[len - 1] == '.' || p[len - 1] == ' ' || device_name(p)) return -1;
        if (s->n == 128) return -2;
        if (!strcasecmp(p, "romfs")) s->romfs = s->n;
        s->part[s->n++] = p;
    }
    return !dir;
}

// The parts [from, to) joined with '/', into out; 0 when they do not fit.
static int join_parts(const Parts *s, int from, int to, char *out, size_t cap) {
    size_t len = 0;
    out[0] = 0;
    for (int i = from; i < to; i++) {
        size_t pl = strlen(s->part[i]);
        if (len + pl + 2 > cap) return 0;
        if (len) out[len++] = '/';
        memcpy(out + len, s->part[i], pl);
        len += pl;
        out[len] = 0;
    }
    return 1;
}

// The game path of a file, into out: the parts below its last "romfs" part, without a leading "mod/" (the XCXDE mod
// loader's layout). 0: not a game file; -1: too long.
static int game_path(const Parts *s, char *out, size_t cap) {
    int start = s->romfs + 1;
    if (s->romfs < 0 || start >= s->n) return 0;
    if (!strcasecmp(s->part[start], "mod") && start + 1 < s->n) start++;
    return join_parts(s, start, s->n, out, cap) ? 1 : -1;
}

// Case is compared in ASCII (strcasecmp) here and in the duplicate check, where Setup folds all of Unicode: folders
// "Ä/romfs" and "ä/romfs" are one mod folder to Setup and two to this, which then keeps no root files, and files
// "Ä.bdat" and "ä.bdat" that Setup refuses as the same file twice are both written (one over the other on Windows).
// The game's paths and mod folders are named in ASCII.
//
// The path in the mod's own folder of a file whose first root_n parts are the zip's mod folder, into out, when the
// game reads it there (list: MOD_ROOT; installer/mod_layout.py, mod_root_path), in the game's spelling: "Cheats/a.txt" ->
// "cheats/a.txt". 0 when it is not one.
static int root_path(const Parts *s, int root_n, const char *const *list, size_t nlist, char *out, size_t cap) {
    if (s->n <= root_n) return 0;
    for (size_t i = 0; i < nlist; i++) {
        size_t len = strlen(list[i]);
        int dir = list[i][len - 1] == '/';   // a folder, with everything below it
        char name[MOD_ROOT_NAME];
        if ((dir ? s->n < root_n + 2 : s->n != root_n + 1) || !mod_root_name(list[i], s->part[root_n], name)) continue;
        snprintf(out, cap, dir ? "%s/" : "%s", name);
        return !dir || join_parts(s, root_n + 1, s->n, out + len, cap - len);
    }
    return 0;
}

// Whether a file of a zip without a romfs folder may be left out of the mod: a text or a picture in the mod's folder
// itself (its first root_n parts) or in a folder above it. Anything else means that the zip is not only a mod.json and
// its files: the game's own files outside a romfs folder, a script, a program. installer/mod_layout.py, beside_data, is
// the same.
static int beside_data(const Parts *s, const char *root, int root_n) {
    static const char *const ends[] = {".txt", ".md", ".pdf", ".rtf", ".html", ".htm", ".url", ".png", ".jpg", ".jpeg", ".webp"};
    char at[1024];
    if (s->n - 1 > root_n || !join_parts(s, 0, s->n - 1, at, sizeof at)) return 0;
    size_t len = strlen(at);
    if (strncasecmp(at, root, len) || (len && root[len] && root[len] != '/')) return 0;
    const char *name = s->part[s->n - 1], *dot = strrchr(name, '.');
    if (!strcasecmp(name, "LICENSE")) return 1;
    for (size_t i = 0; dot && dot > name && i < sizeof ends / sizeof *ends; i++)
        if (!strcasecmp(dot, ends[i])) return 1;
    return 0;
}

static int by_lower(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

// 1 when paths holds the same path twice in any case (one would be written over the other on Windows); sorts paths.
static int has_twice(char **paths, int n) {
    qsort(paths, (size_t)n, sizeof *paths, by_lower);
    for (int i = 1; i < n; i++)
        if (!strcasecmp(paths[i - 1], paths[i])) return 1;
    return 0;
}

// ---- reading a zip (both unpackers below)

typedef struct {
    uint32_t flags, method, crc, csize, usize, attr, loff;
    char name[1024];
} ZipEntry;

// Finds the end record of the zip: the entry count and where the central directory starts. NULL, else an English reason.
static const char *zip_open(const uint8_t *zip, size_t size, size_t *eocd, uint32_t *entries, size_t *cd_off) {
    if (size < 22) return MOD_ZIP_NOT_ZIP;
    int found = 0;
    for (size_t back = 22; back <= size && back <= 22 + 65535; back++)
        if (rd32(zip + size - back) == 0x06054b50) {
            *eocd = size - back;
            found = 1;
            break;
        }
    if (!found) return MOD_ZIP_NOT_ZIP;
    uint32_t cd_size = rd32(zip + *eocd + 12), off = rd32(zip + *eocd + 16);
    *entries = rd16(zip + *eocd + 10);
    if (*entries == 0xffff || off == 0xffffffffu) return MOD_ZIP_64;
    if ((uint64_t)off + cd_size > *eocd) return "the zip is damaged";
    *cd_off = off;
    return NULL;
}

// The central directory entry at *p, which moves past it, into e; the length of its name into *name_len. NULL, else an English
// reason: a damaged header or a name too long.
static const char *zip_header(const uint8_t *zip, size_t eocd, size_t *p, ZipEntry *e, uint32_t *name_len) {
    const uint8_t *h = zip + *p;
    if (*p + 46 > eocd || rd32(h) != 0x02014b50) return "the zip is damaged";
    uint32_t nlen = rd16(h + 28), xlen = rd16(h + 30), clen = rd16(h + 32);
    e->flags = rd16(h + 8), e->method = rd16(h + 10), e->crc = rd32(h + 16), e->csize = rd32(h + 20);
    e->usize = rd32(h + 24), e->attr = rd32(h + 38), e->loff = rd32(h + 42);
    if (*p + 46 + nlen > eocd) return "the zip is damaged";
    if (nlen >= sizeof e->name) return MOD_ZIP_LONG;
    memcpy(e->name, h + 46, nlen);
    e->name[nlen] = 0;
    *name_len = nlen;
    *p += 46 + nlen + xlen + clen;
    return NULL;
}

// The same, with the name split into s and *kind as split_name returns it (0: a folder entry). NULL, else an English
// reason: a damaged header, a path too long, or an unsafe entry (a ".." or absolute path, a symbolic link, a NUL in the
// name).
static const char *zip_entry(const uint8_t *zip, size_t eocd, size_t *p, ZipEntry *e, Parts *s, int *kind) {
    uint32_t nlen;
    const char *err = zip_header(zip, eocd, p, e, &nlen);
    if (err) return err;
    *kind = split_name(e->name, s);
    if (*kind == -2) return MOD_ZIP_LONG;
    if (*kind < 0 || ((e->attr >> 16) & 0170000) == 0120000 || memchr(e->name, 0, nlen))
        return MOD_ZIP_UNSAFE;
    return NULL;
}

// Whether the game can unpack the entry; its size is added to *total, which may not pass MOD_ZIP_LIMIT. NULL, else an
// English reason.
static const char *zip_entry_usable(const ZipEntry *e, uint64_t *total) {
    if (e->csize == 0xffffffffu || e->usize == 0xffffffffu) return MOD_ZIP_64;
    if (e->flags & 1) return MOD_ZIP_LOCKED;
    if (e->method != 0 && e->method != 8) return MOD_ZIP_METHOD;
    *total += e->usize;
    if (*total > MOD_ZIP_LIMIT) return "the zip unpacks to more than 16 GB";
    return NULL;
}

// The entry's data, its CRC checked: a view into the zip when it is stored, else *made, which the caller frees. NULL,
// else an English reason.
static const char *zip_data(const uint8_t *zip, size_t eocd, const ZipEntry *e, const uint8_t **data, uint8_t **made) {
    *made = NULL;
    if ((uint64_t)e->loff + 30 > eocd || rd32(zip + e->loff) != 0x04034b50) return "the zip is damaged";
    uint64_t at = (uint64_t)e->loff + 30 + rd16(zip + e->loff + 26) + rd16(zip + e->loff + 28);
    if (at + e->csize > eocd) return "the zip is damaged";
    int ok;
    if (e->method == 0) {
        *data = zip + at;
        ok = e->csize == e->usize;
    } else {
        *data = *made = malloc(e->usize ? e->usize : 1);
        if (!*made) return MOD_ZIP_NO_MEMORY;
        ok = mod_inflate(zip + at, e->csize, *made, e->usize);
    }
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0, n; ok && i < e->usize; i += n) {   // a large file on a slow disk: read here for the first time when it is stored
        n = e->usize - i < 1u << 20 ? e->usize - i : 1u << 20;
        if (mod_inflate_alive) mod_inflate_alive();
        ok = !stopped();
        crc = crc_more(crc, *data + i, n);
    }
    if (ok && (crc ^ 0xffffffffu) == e->crc) return NULL;
    free(*made);
    *made = NULL;
    return "the zip is damaged (a file does not unpack to what it should)";
}

// Unpacks the entry's data, checks its CRC and writes it to host, making its folders. NULL, else an English reason;
// write_err when the file could not be written.
static const char *zip_extract(const uint8_t *zip, size_t eocd, const ZipEntry *e, char *host, const char *write_err) {
    const uint8_t *data;
    uint8_t *made;
    const char *err = zip_data(zip, eocd, e, &data, &made);
    if (err) return err;
    char *slash = strrchr(host, '/');
    *slash = 0;
    plat_file_mkdir_p(host);
    *slash = '/';
    if (!plat_file_write(host, data, e->usize)) err = write_err;
    free(made);
    return err;
}

#define NO_GAME_FILES "the zip has no romfs folder, so it holds no game files"

// Whether the zip's mod runs a script, a drawing or a page (refuse_script_mod in installer/mod_layout.py): in a folder that holds a romfs
// folder, or one above it (any folder, in a zip without a romfs folder), a main.lua beside a mod.ini, or a .lua or .wasm beside a mod.json that names one. The folders are kept as
// texts, "" or ending in '/', with '1' (mod.ini, main.lua) or '2' (mod.json, any script) before those of the first two lists; sorted, since
// a hostile zip can have 65,000 of each.
enum { L_CARD, L_CODE, L_HOLDER, LISTS };
typedef struct { char **at[LISTS]; int n[LISTS], room[LISTS], cards_read; } Scripts;
#define CARDS_READ 256   // mod.json files unpacked to look; any more count as naming a script

static int scripts_add(Scripts *k, int list, char mark, const Parts *s, int depth) {   // 0: no memory
    char folder[1024];
    if (!join_parts(s, 0, depth, folder, sizeof folder)) return 1;   // too long to be installed either
    char text[1030];
    snprintf(text, sizeof text, "%.*s%s%s", mark != 0, &mark, folder, folder[0] ? "/" : "");
    if (k->n[list] && !strcmp(k->at[list][k->n[list] - 1], text)) return 1;   // the files of a folder mostly follow each other
    if (k->n[list] == k->room[list]) {
        const int room = k->room[list] ? 2 * k->room[list] : 64;
        char **more = realloc(k->at[list], (size_t)room * sizeof *more);
        if (!more) return 0;
        k->at[list] = more, k->room[list] = room;
    }
    char *copy = strdup(text);
    if (copy) k->at[list][k->n[list]++] = copy;
    return copy != NULL;
}
static int names_program(Scripts *k, const uint8_t *zip, size_t eocd, const ZipEntry *e) {
    const uint8_t *data;
    uint8_t *made = NULL;
    if (++k->cards_read > CARDS_READ) return 1;
    if (e->usize > MOD_LIMIT_JSON_BYTES) return 0;   // no mod.json for Setup or the game either
    // yes when it can't be read: nothing is installed unlooked at. A script is only read from one of at most 64 KiB (mod_boot.c).
    const int yes = zip_data(zip, eocd, e, &data, &made) || (!memchr(data, 0, e->usize) &&
                    ((e->usize <= 65536 && json_names_script((const char *)data, e->usize)) || json_names_module((const char *)data, e->usize)));
    free(made);
    return yes;
}
// What the file e, whose parts are s, says of the folder it is in; 0: no memory.
static int scripts_see(Scripts *k, const uint8_t *zip, size_t eocd, const ZipEntry *e, const Parts *s) {
    const char *name = s->part[s->n - 1], *dot = strrchr(name, '.');
    const int in = s->n - 1;
    if (s->romfs >= 0 && !scripts_add(k, L_HOLDER, 0, s, s->romfs)) return 0;
    if (!strcasecmp(name, "mod.ini")) return scripts_add(k, L_CARD, '1', s, in);
    if (!strcasecmp(name, "mod.json")) return !names_program(k, zip, eocd, e) || scripts_add(k, L_CARD, '2', s, in);
    if (!dot || (strcasecmp(dot, ".lua") && strcasecmp(dot, ".wasm"))) return 1;
    return scripts_add(k, L_CODE, '2', s, in) && (strcasecmp(name, "main.lua") || scripts_add(k, L_CODE, '1', s, in));
}
// Whether the sorted list has text, or (below) one that starts with it.
static int scripts_has(const Scripts *k, int list, const char *text, int below) {
    int lo = 0, hi = k->n[list];
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (strcasecmp(k->at[list][mid], text) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo < k->n[list] && !(below ? strncasecmp(k->at[list][lo], text, strlen(text)) : strcasecmp(k->at[list][lo], text));
}
static int scripts_run(Scripts *k) {
    for (int l = 0; l < LISTS; l++)
        if (k->n[l]) qsort(k->at[l], (size_t)k->n[l], sizeof *k->at[l], by_lower);
    for (int i = 0; i < k->n[L_CARD]; i++)
        if (scripts_has(k, L_CODE, k->at[L_CARD][i], 0) &&
            (!k->n[L_HOLDER] || scripts_has(k, L_HOLDER, k->at[L_CARD][i] + 1, 1))) return 1;
    return 0;
}
static void scripts_free(Scripts *k) {
    for (int l = 0; l < LISTS; l++) {
        for (int i = 0; i < k->n[l]; i++) free(k->at[l][i]);
        free(k->at[l]);
    }
}

static int ascii(const char *s) {
    while (*s && !(*s & 0x80)) s++;
    return !*s;
}

// game_only: mod_zip_unpack_game_files
static const char *unpack(const uint8_t *zip, size_t size, const char *folder, int game_only) {
    const char *const *list = game_only ? MOD_ZIP_BESIDE : MOD_ROOT;
    const size_t nlist = game_only ? sizeof MOD_ZIP_BESIDE / sizeof *MOD_ZIP_BESIDE : sizeof MOD_ROOT / sizeof *MOD_ROOT;
    size_t eocd = 0, cd_off = 0;
    uint32_t entries = 0;
    const char *err = zip_open(zip, size, &eocd, &entries, &cd_off);
    if (err) return err;
    // Of a zip in the library's list only a plain one, so that every reader sees the same files in it and a review does too: the
    // directory ends at the end record, which ends the zip, and has as many entries as that says; names beyond ASCII are marked as UTF-8
    // (installer/mods.py, plain_zip, is the same)
    if (game_only && (cd_off + rd32(zip + eocd + 12) != eocd || eocd + 22 + rd16(zip + eocd + 20) != size)) return "the zip is damaged";
    // pass 0: find the mod's folder, the parent of the romfs folder (installer/mod_layout.py, from_romfs: one folder
    // in any case; with several, two versions in one zip, there is none); pass 1: check every entry and collect the
    // game paths and the mod-folder paths; pass 2: write
    char **paths = calloc(entries ? entries : 1, sizeof *paths), **roots = calloc(entries ? entries : 1, sizeof *roots);
    char root[1024] = "";
    int root_n = -1, several = 0;   // root's parts; -1: no romfs folder seen yet
    char data[1024] = "";           // the folder of the zip's mod.json, for a zip without a romfs folder
    int data_n = 0, manifests = 0, only_data = 0;
    int ngame = 0, nroot = 0;
    Scripts scripts = {0};
    uint64_t total = 0;
    if (!paths || !roots) { free(paths); free(roots); return MOD_ZIP_NO_MEMORY; }
    Parts *s = malloc(sizeof *s);
    ZipEntry *e = malloc(sizeof *e);
    if (!s || !e) { free(paths); free(roots); free(s); free(e); return MOD_ZIP_NO_MEMORY; }
    for (int pass = 0; pass < 3 && !err; pass++) {
        size_t p = cd_off;
        if (pass == 1 && root_n < 0 && manifests == 1 && !game_only) {
            only_data = 1, root_n = data_n;
            memcpy(root, data, sizeof root);
        }
        if (pass == 1 && several) root_n = -1;
        for (uint32_t i = 0; i < entries && !err; i++) {
            int kind = 0;
            if ((err = zip_entry(zip, eocd, &p, e, s, &kind))) break;
            if (game_only && !pass && !(e->flags & 0x800) && !ascii(e->name)) { err = MOD_ZIP_UNSAFE; break; }
            if (!kind) continue;
            if (pass == 0) {
                if (!game_only && !scripts_see(&scripts, zip, eocd, e, s)) { err = MOD_ZIP_NO_MEMORY; break; }
                if (s->romfs < 0) {
                    if (!strcasecmp(s->part[s->n - 1], "mod.json") && !manifests++) {
                        data_n = s->n - 1;
                        if (!join_parts(s, 0, data_n, data, sizeof data)) err = MOD_ZIP_LONG;
                    }
                    continue;
                }
                // a folder above the romfs folder named with another game's title id: as installer/mod_layout.py,
                // from_romfs, refuses (Atmosphere's layout is atmosphere/contents/<title id>/romfs)
                for (int k = 0; k < s->romfs && !err; k++)
                    if (title_id(s->part[k]) && strcasecmp(s->part[k], TITLE_ID))
                        err = "the zip is a mod for another game";
                if (err) break;
                char here[1024];
                if (!join_parts(s, 0, s->romfs, here, sizeof here)) {
                    err = MOD_ZIP_LONG;
                    break;
                }
                if (root_n < 0) {
                    snprintf(root, sizeof root, "%s", here);
                    root_n = s->romfs;
                } else if (root_n != s->romfs || strcasecmp(root, here)) {
                    several = 1;
                }
                continue;
            }
            // a file of the mod's folder that the game reads there, else a game file, else not installed
            char gp[1024], at[1024];
            int in_root = 0;
            if (root_n >= 0 && s->n > root_n && join_parts(s, 0, root_n, at, sizeof at) && !strcasecmp(at, root))
                in_root = root_path(s, root_n, list, nlist, gp, sizeof gp);
            if (!in_root) {
                int g = game_path(s, gp, sizeof gp);
                if (g < 0) { err = MOD_ZIP_LONG; break; }
                if (!g && only_data && !beside_data(s, root, root_n)) { err = NO_GAME_FILES; break; }
                if (!g) continue;
            }
            if (pass == 1) {
                if ((err = zip_entry_usable(e, &total))) break;
                char *copy = strdup(gp);
                if (!copy) { err = MOD_ZIP_NO_MEMORY; break; }
                if (in_root) roots[nroot++] = copy;
                else paths[ngame++] = copy;
                continue;
            }
            char host[4200];
            snprintf(host, sizeof host, in_root ? "%s/%s" : "%s/romfs/%s", folder, gp);
            err = zip_extract(zip, eocd, e, host, MOD_ZIP_NOT_WRITTEN);
        }
        if (!err && !pass && game_only && p != eocd) err = "the zip is damaged";
        if (!err && pass == 1) {
            // as installer/mod_layout.py, finish: the mod's own files are a mod alone only with its mod.json
            if (scripts_run(&scripts)) err = MOD_ZIP_SCRIPT;
            else if (!ngame && !only_data) err = NO_GAME_FILES;
            else if (has_twice(paths, ngame) || has_twice(roots, nroot)) err = "the zip has the same file twice";
        }
    }
    if (err && !strcmp(err, NO_GAME_FILES) && scripts_run(&scripts)) err = MOD_ZIP_SCRIPT;   // a script mod alone: say that, not that it's damaged
    for (int i = 0; i < ngame; i++) free(paths[i]);
    for (int i = 0; i < nroot; i++) free(roots[i]);
    free(paths);
    free(roots);
    free(s);
    free(e);
    scripts_free(&scripts);
    return err;
}

const char *mod_zip_unpack_romfs(const uint8_t *zip, size_t size, const char *folder) { return unpack(zip, size, folder, 0); }
const char *mod_zip_unpack_game_files(const uint8_t *zip, size_t size, const char *folder) { return unpack(zip, size, folder, 1); }

// ---- a whole zip into a folder (the in-game update's Setup package, runtime/update_get.c)

const char *mod_zip_unpack_all(const uint8_t *zip, size_t size, const char *folder, int strip_top,
                               int (*tick)(uint32_t done, uint32_t total, void *ctx), void *ctx) {
    size_t eocd = 0, cd_off = 0;
    uint32_t entries = 0;
    const char *err = zip_open(zip, size, &eocd, &entries, &cd_off);
    if (err) return err;
    Parts *s = malloc(sizeof *s);
    ZipEntry *e = malloc(sizeof *e);
    if (!s || !e) { free(s); free(e); return MOD_ZIP_NO_MEMORY; }
    char top[256] = "";   // strip_top: the one folder every entry is in (make_release.py write_zip: XCX-Setup/...)
    uint64_t total = 0;
    // pass 0 checks every entry (names, methods, sizes, the shared top folder) before pass 1 writes anything
    for (int pass = 0; pass < 2 && !err; pass++) {
        size_t p = cd_off;
        for (uint32_t i = 0; i < entries && !err; i++) {
            int kind = 0;
            if ((err = zip_entry(zip, eocd, &p, e, s, &kind))) break;
            if (strip_top) {
                if (s->n < 2 && kind) { err = "the zip has a file outside its top folder"; break; }
                if (!top[0]) snprintf(top, sizeof top, "%s", s->part[0]);
                else if (strcmp(top, s->part[0])) { err = "the zip has more than one top folder"; break; }
            }
            if (!kind) continue;
            char host[4200];
            size_t at = (size_t)snprintf(host, sizeof host, "%s/", folder);
            if (at >= sizeof host || !join_parts(s, strip_top ? 1 : 0, s->n, host + at, sizeof host - at)) {
                err = MOD_ZIP_LONG;
                break;
            }
            if (pass == 0) {
                err = zip_entry_usable(e, &total);
                continue;
            }
            if (tick && !tick(i, entries, ctx)) { err = MOD_ZIP_STOPPED; break; }
            err = zip_extract(zip, eocd, e, host, MOD_ZIP_WRITE_FAILED);
        }
    }
    if (!err && tick) tick(entries, entries, ctx);
    free(s);
    free(e);
    return err;
}

// ---- a zip the player brought (the archive reader, runtime/mod_archive_read.c)

int mod_zip_name(const char *name, char *out, size_t cap) {
    Parts s;
    int kind = split_name(name, &s);
    if (kind >= 0 && !join_parts(&s, 0, s.n, out, cap)) return -1;
    return kind;
}

// Code page 437 above 0x7f, the zip format's own when nothing says UTF-8.
static const uint16_t CP437[128] = {
    0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7, 0x00ea, 0x00eb, 0x00e8, 0x00ef, 0x00ee, 0x00ec, 0x00c4, 0x00c5,
    0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9, 0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192,
    0x00e1, 0x00ed, 0x00f3, 0x00fa, 0x00f1, 0x00d1, 0x00aa, 0x00ba, 0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510,
    0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f, 0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580,
    0x03b1, 0x00df, 0x0393, 0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4, 0x03a6, 0x0398, 0x03a9, 0x03b4, 0x221e, 0x03c6, 0x03b5, 0x2229,
    0x2261, 0x00b1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00f7, 0x2248, 0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0};

// name, not valid UTF-8, read as code page 437 into itself; 0 when it does not fit.
static int from_cp437(char *name, size_t cap) {
    char out[1024];
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        unsigned c = *p < 0x80 ? *p : CP437[*p - 0x80];
        if (n + 4 > sizeof out) return 0;
        if (c < 0x80) out[n++] = (char)c;
        else if (c < 0x800) out[n++] = (char)(0xC0 | c >> 6), out[n++] = (char)(0x80 | (c & 0x3F));
        else out[n++] = (char)(0xE0 | c >> 12), out[n++] = (char)(0x80 | (c >> 6 & 0x3F)), out[n++] = (char)(0x80 | (c & 0x3F));
    }
    out[n] = 0;
    if (n >= cap) return 0;
    memcpy(name, out, n + 1);
    return 1;
}

const char *mod_zip_walk(const uint8_t *zip, size_t size, int (*each)(const ModZipItem *item, void *ctx),
                         int (*put)(const uint8_t *data, size_t n, void *ctx), void *ctx) {
    size_t eocd = 0, p = 0;
    uint32_t entries = 0;
    const char *err = zip_open(zip, size, &eocd, &entries, &p);
    if (err) return err;
    if (rd16(zip + eocd + 4) || rd16(zip + eocd + 6)) return MOD_ZIP_VOLUME;
    ZipEntry *e = malloc(sizeof *e);
    if (!e) return MOD_ZIP_NO_MEMORY;
    uint64_t total = 0;
    for (uint32_t i = 0; i < entries && !err; i++) {
        uint32_t nlen;
        if ((err = zip_header(zip, eocd, &p, e, &nlen))) break;
        if (memchr(e->name, 0, nlen)) { err = MOD_ZIP_UNSAFE; break; }
        if (!(e->flags & 0x800) && !utf8_ok(e->name) && !from_cp437(e->name, sizeof e->name)) { err = MOD_ZIP_LONG; break; }
        char name[1024];
        int kind = mod_zip_name(e->name, name, sizeof name);
        unsigned type = e->attr >> 28;   // the Unix file type; 0 from a system that has none
        if (kind == -2) { err = MOD_ZIP_LONG; break; }
        if (kind < 0 || (type != 0 && type != 010 && type != 004)) { err = MOD_ZIP_UNSAFE; break; }
        if (kind && (err = zip_entry_usable(e, &total))) break;
        ModZipItem item = {i, name, kind ? e->usize : 0, !kind};
        int want = each(&item, ctx);
        if (want < 0) break;
        if (!want || !kind) continue;
        const uint8_t *data;
        uint8_t *made;
        if ((err = zip_data(zip, eocd, e, &data, &made))) break;
        int go = !e->usize || put(data, e->usize, ctx);
        free(made);
        if (!go) break;
    }
    free(e);
    return err;
}

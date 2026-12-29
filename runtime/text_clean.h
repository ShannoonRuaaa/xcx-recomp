// A text someone else wrote (a mod's name on its card), made fit to show and to write in a line of its own:
// runtime/mod_catalog_card.c, runtime/mod_catalog_docs.c.
#pragma once
#include <stddef.h>
#include <string.h>

// The bytes of the UTF-8 character that starts at s (n bytes left), 0 when there is no valid one. A 0 byte ends the look,
// so for a C string any n will do.
static inline size_t text_utf8_len(const char *s, size_t n) {
    const unsigned char *u = (const unsigned char *)s;
    if (!n) return 0;
    if (u[0] < 0x80) return 1;
    const size_t len = u[0] >= 0xC2 && u[0] <= 0xDF ? 2 : (u[0] & 0xF0) == 0xE0 ? 3 : u[0] >= 0xF0 && u[0] <= 0xF4 ? 4 : 0;
    if (!len || n < len) return 0;
    for (size_t i = 1; i < len; i++)
        if ((u[i] & 0xC0) != 0x80) return 0;
    // written longer than it need be, half of a surrogate pair, or past the last character there is
    if ((u[0] == 0xE0 && u[1] < 0xA0) || (u[0] == 0xED && u[1] > 0x9F) || (u[0] == 0xF0 && u[1] < 0x90) ||
        (u[0] == 0xF4 && u[1] > 0x8F)) return 0;
    return len;
}

// The len bytes at s, in place; returns the bytes left. Line breaks and tabs become spaces (with lines, "\n" stays: a description of several paragraphs). Characters that
// show nothing and change how what stands around them reads go: the other control characters, zero-width spaces, and
// those that turn the writing direction around, with which "gpj.exe" shows as "exe.jpg". So do bytes that are no
// character. Everything else stays as it is, letters of every script, their joiners and marks, emoji.
static inline size_t text_clean_n(char *s, size_t len, int lines) {
    char *o = s;
    for (const char *p = s, *e = s + len; p < e;) {
        const size_t n = text_utf8_len(p, (size_t)(e - p));
        const unsigned char *u = (const unsigned char *)p;
        if (!n) {
            p++;
            continue;
        }
        const unsigned c = n == 1 ? u[0] : n == 2 ? (u[0] & 31u) << 6 | (u[1] & 63u)
                         : n == 3 ? (u[0] & 15u) << 12 | (u[1] & 63u) << 6 | (u[2] & 63u) : 0x10000;   // the rest stay
        if (c == '\n' && lines) *o++ = '\n';
        else if ((c >= '\t' && c <= '\r') || c == 0x85 || c == 0x2028 || c == 0x2029) *o++ = ' ';   // every kind of new line
        else if (c < ' ' || (c >= 0x7F && c <= 0x9F) || c == 0xAD || c == 0x200B || c == 0x2060 || c == 0xFEFF ||
                 c == 0x061C || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069)) {}
        else {
            memmove(o, p, n);
            o += n;
        }
        p += n;
    }
    return (size_t)(o - s);
}

static inline void text_clean(char *s, int lines) { s[text_clean_n(s, strlen(s), lines)] = 0; }

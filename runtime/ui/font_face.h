// Select a system font face before giving it to ImGui. Its atlas builder asserts on a missing face.
#pragma once
#include <limits.h>
#include <stdint.h>

// Use the same parser as Dear ImGui's imgui_draw.cpp. Its copy is private to that file.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "third_party/imgui/imstb_truetype.h"
#undef STB_TRUETYPE_IMPLEMENTATION
#undef STBTT_STATIC

static int font_has_face(const unsigned char *data, uint64_t size, int face) {
    // stb reads the collection offset table without a size. Check the entry and the face header fit.
    if (face < 0 || size <= 100 || size > INT_MAX || (uint64_t)face >= (size - 12) / 4) return 0;
    int offset = stbtt_GetFontOffsetForIndex(data, face);
    return offset >= 0 && (uint64_t)offset <= size - 12;
}

static int menu_font_face(const unsigned char *data, uint64_t size, int preferred, int fallback) {
    // Noto CJK follows the menu's language order. Fontconfig may match the same face for all four languages.
    if (font_has_face(data, size, preferred)) return preferred;
    return font_has_face(data, size, fallback) ? fallback : -1;
}

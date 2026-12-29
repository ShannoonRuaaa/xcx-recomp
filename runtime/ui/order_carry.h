#pragma once
#include <cstdio>
#include <cstring>
// The mod being moved in the mod catalog's Load order tab (ui/mods_page.cpp): picked up, carried to a place, put down or
// put back. It only remembers; nothing is written until the page puts it down. No ImGui and no files here.
struct OrderCarry {
    char id[65] = "";
    int from = 0, at = 0;   // its place in the list, and where it would land
    int n = 0;              // the mods in the list; 0: nothing is held
    bool mouse = false;     // dragged: the rows stay where they are, and a line shows where it lands
    bool held() const { return n > 0; }
    bool moved() const { return at != from; }
    void pick(const char *mod, int i, int count, bool by_mouse) {
        snprintf(id, sizeof id, "%s", mod);
        from = at = i, n = count, mouse = by_mouse;
    }
    void to(int place) { at = place < 0 ? 0 : place >= n ? n - 1 : place; }
    void let_go() { n = 0; }
    // The mod drawn at a place while one is carried, as its index in the list.
    int shown(int place) const {
        if (!held() || mouse) return place;
        if (place == at) return from;
        const int q = place < at ? place : place - 1;   // without the held one
        return q >= from ? q + 1 : q;
    }
};

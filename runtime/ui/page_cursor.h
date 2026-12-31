// The cursor of a scrolled page that has text and a few buttons (What's new, update_ui.cpp): the keyboard and the pad go
// through the buttons and scroll the text around them. tests/page_cursor_check.cpp presses the keys.
#pragma once
#include <float.h>
#include <math.h>
#include <initializer_list>
#include "imgui.h"
#include "imgui_internal.h"

// besides the caller's own item numbers; kStartLast and below: items the cursor starts on only when there is no other
constexpr int kNoItem = -1, kCloseButton = -3, kStartLast = -4;

// A button of the page, or the one under it that closes the window: y0 and y1 are its place on the page, unscrolled.
struct PageButton { ImGuiID id; int item; ImGuiWindow *window; float y0, y1; };
struct PageCursor {
    ImVector<PageButton> btn;   // this frame's, from the top, the first n; the caller sets n to 0 before it draws the page
    int n = 0;
    int at = kNoItem;     // the item the cursor was last on
    bool boxes = false;   // everything on the page is in a button: Up and Down always go to the next one, however far
    bool tabs = false;    // there are tabs over the page: Up at its top goes to them
    bool on_tabs = false; // the cursor is on them, and on none of the buttons
    int tab_step = 0;     // this frame: the tab to go to from there, -1 the one before, 1 the one after
};

static inline void page_note(PageCursor *pc, const PageButton &b) {
    if (pc->n == pc->btn.Size) pc->btn.push_back(b);
    else pc->btn[pc->n] = b;
    pc->n++;
}

// Notes the item just submitted as one of them; true when it is chosen and can be seen: a key or A doesn't choose an item
// that the right stick or the wheel has scrolled away. A click does, on whatever part shows.
static inline bool page_button(PageCursor *pc, int item, bool chosen) {
    ImGuiWindow *win = ImGui::GetCurrentWindow();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const float top = win->DC.CursorStartPos.y;
    page_note(pc, {ImGui::GetItemID(), item, win, a.y - top, b.y - top});
    const float mid = (a.y + b.y) * 0.5f;
    if (chosen && pc->on_tabs) {   // a key's press is the tabs', a click takes the cursor into the page
        if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left)) return false;
        pc->on_tabs = false;
    }
    return chosen && (ImGui::IsMouseReleased(ImGuiMouseButton_Left) || (mid > win->InnerRect.Min.y && mid < win->InnerRect.Max.y));
}

// Notes the item just submitted, below the page and outside it, as the button that closes the window; true when it is
// chosen: with the cursor on the tabs a key's press is theirs, though ImGui's own focus is still on this button.
static inline bool page_close(PageCursor *pc, float page_h, bool chosen) {
    page_note(pc, {ImGui::GetItemID(), kCloseButton, ImGui::GetCurrentWindow(), page_h, page_h});
    return chosen && (!pc->on_tabs || ImGui::IsMouseReleased(ImGuiMouseButton_Left));
}

// The page's cursor, once every button is known: page is the scrolled child. Keeps the cursor on one of the window's
// buttons (on F1 behind it, an A would press one of F1's rows), and past the first and the last button makes Up and Down
// scroll the page, so a notice above them and the notes below are reached without the right stick too. Returns the item
// the cursor is on while it can be seen, else kNoItem. opening: the page shows for the first time, at start_scroll with the
// cursor on start_item (kNoItem: the first button).
// With tabs, Up at the top of the page goes on to them; there Left and Right ask for the next one, and Down or A goes back
// into the page.
static inline int page_cursor(PageCursor *pc, ImGuiWindow *page, bool opening, int start_item, float start_scroll) {
    ImGuiContext *g = ImGui::GetCurrentContext();
    const PageButton *at = nullptr, *start = nullptr;
    const PageButton *lowest = nullptr;   // the page's last button
    pc->tab_step = 0;
    pc->on_tabs &= pc->tabs;
    float first = FLT_MAX, last = -FLT_MAX;
    for (int i = 0; i < pc->n; i++) {
        const PageButton &b = pc->btn[i];
        if (b.window == page && (!lowest || b.y0 >= lowest->y0)) lowest = &b;
        if (g->NavId == b.id) pc->at = b.item;
        first = fminf(first, b.y0), last = fmaxf(last, b.y0);
    }
    if (opening) pc->at = start_item;
    for (int i = 0; i < pc->n; i++) {
        if (pc->btn[i].item == pc->at) at = &pc->btn[i];
        // the page's first item, else Classic's Close; kStartLast's only when it is alone
        if (!start || start->item <= kStartLast) start = &pc->btn[i];
    }
    if (!at && start) at = start, pc->at = at->item;
    const bool ours = g->NavWindow && g->NavWindow->RootWindow == page->RootWindow;
    if (at && (opening || !ours || !g->NavId)) {
        ImGui::SetFocusID(at->id, at->window);
        // shown at once, whatever was used last: at the title screen nothing has been pressed yet, and with the cursor
        // hidden ImGui spends the first A on showing it, so Try it would take two presses
        if (opening) g->NavCursorVisible = true;
    }
    if (opening) {
        ImGui::SetScrollY(page, start_scroll);
        return kNoItem;
    }
    const float step = ImGui::GetFontSize() * 4;
    const float view = page->InnerRect.GetHeight();
    const bool in_page = at && at->window == page;
    auto above = [&](const PageButton *b) { return b && (b->y0 + b->y1) * 0.5f <= page->Scroll.y; };
    auto below = [&](const PageButton *b) { return b && (b->y0 + b->y1) * 0.5f >= page->Scroll.y + view; };
    const bool seen = !in_page || (!above(at) && !below(at));
    // The keys' moves, as ImGui asks for them in this frame and before it acts on them. It goes from button to button; where
    // that leaves the text the player reads, the page scrolls instead and the cursor stays where it is: Page Up and
    // Page Down (the window scrolls for those), Home and End, and Up and Down with no other button that way or the next one
    // more than a step out of view. With the cursor's own button out of view, Up and Down take one that is in view, else scroll
    if (g->NavMoveSubmitted) {
        const bool edge = g->NavMoveFlags & ImGuiNavMoveFlags_ScrollToEdgeY;   // Home asks for Down, End for Up
        const bool by_page = g->NavMoveFlags & ImGuiNavMoveFlags_IsPageMove;
        const bool up = g->NavMoveDir == ImGuiDir_Up, down = g->NavMoveDir == ImGuiDir_Down;
        const PageButton *close = nullptr, *go = nullptr;
        const PageButton *top = nullptr, *bottom = nullptr;    // the first and the last button in view
        const PageButton *before = nullptr, *after = nullptr;  // the nearest ones over and under the cursor's
        for (int i = 0; i < pc->n; i++) {
            const PageButton &b = pc->btn[i];
            if (b.item == kCloseButton) close = &b;
            if (b.window != page) continue;
            if (!above(&b) && !below(&b)) {
                if (!top || b.y0 < top->y0) top = &b;
                if (!bottom || b.y0 > bottom->y0) bottom = &b;
            }
            if (in_page && b.y1 <= at->y0 && (!before || b.y0 > before->y0)) before = &b;
            if (in_page && b.y0 >= at->y1 && (!after || b.y0 < after->y0)) after = &b;
        }
        bool ours_now = true;
        float to = page->Scroll.y;
        // the page is at its top: nothing over its first button is left to read (with text outside the buttons, only at 0)
        const bool at_top = page->Scroll.y <= (pc->boxes && in_page ? first : 0);
        if (pc->on_tabs && !edge && !by_page) {
            pc->tab_step = g->NavMoveDir == ImGuiDir_Left ? -1 : g->NavMoveDir == ImGuiDir_Right ? 1 : 0;
            if (down) pc->on_tabs = false, go = top;
        } else if (pc->tabs && up && !edge && !by_page && at_top && (!at || at->y0 <= first || (in_page && above(at)))) {
            pc->on_tabs = true, to = 0;
        } else if (edge) to = down ? 0 : page->ScrollMax.y;
        else if (by_page) {}   // the window's own keys
        else if (up && (!at || at->y0 <= first || (in_page && above(at)))) to -= step;
        else if (up && (!in_page || below(at))) {   // from Close too
            if (bottom) go = bottom;
            else to -= step;
        } else if (up && !pc->boxes && before && before->y0 < page->Scroll.y - step) to -= step;
        else if (down && in_page && !seen && top) go = top;
        else if (down && (!at || at->y0 >= last || above(lowest) || (in_page && !seen) ||
                          (!pc->boxes && after && after->y1 > page->Scroll.y + view + step))) {
            if (close && at != close && page->Scroll.y >= page->ScrollMax.y) go = close;   // Classic, the end of the text
            else to += step;
        } else ours_now = false;
        if (ours_now) {
            ImGui::NavMoveRequestCancel();
            if (go) ImGui::SetFocusID(go->id, go->window);
            else if (to != page->Scroll.y) ImGui::SetScrollY(page, fmaxf(to, 0));
            g->NavCursorVisible = true;   // SetFocusID hides it, and A does nothing while it is hidden
        }
    }
    // A on an item scrolled out of view brings it back instead of choosing it (page_button)
    bool press = false;
    for (ImGuiKey k : {ImGuiKey_GamepadFaceDown, ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space}) press |= ImGui::IsKeyPressed(k, false);
    if (press && pc->on_tabs) {
        pc->on_tabs = false, g->NavCursorVisible = true;
        return kNoItem;
    }
    if (press && !seen) ImGui::SetScrollY(page, fmaxf((at->y0 + at->y1 - view) * 0.5f, 0));
    // a click on the page hides the cursor, and then a press chooses nothing: the first one shows it again
    if (press && at) g->NavCursorVisible = true;
    return at && seen && !pc->on_tabs ? at->item : kNoItem;
}

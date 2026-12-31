// tests/page_cursor_test.py: What's new's page as runtime/ui/update_ui.cpp builds it (a scrolled child with cards, small
// items, Credits and a long text; Classic has Close under it), without the game: presses the keys and the D-pad and checks
// where the cursor and the page are. Dear ImGui's asserts are on, as in the game.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <initializer_list>
#include "ui/menu_nav.h"
#include "ui/page_cursor.h"

enum { VIEW = 300 };
static struct { float lead, tail; int buttons; bool classic; float apart; bool boxes, tabs; } page_is;   // apart: every button on its own line, this far apart
static bool last_first;   // the first button is one the cursor starts on only when it is alone (the releases that were skipped)
static PageCursor cur;
static bool opening;
static int at, chosen, bad, stepped;   // stepped: the tabs asked for, one after another
static float scroll, scroll_max, open_scroll;
static int open_item;
static const char *now = "";

static void check(bool ok, const char *what, int line) {
    if (!ok) printf("%s, line %d: %s (at %d, last on %d, scroll %.0f of %.0f)\n", now, line, what, at, cur.at, scroll, scroll_max), bad++;
}
#define CHECK(c) check((c), #c, __LINE__)

static void button(int n, float x, float y, float w) {
    const int i = n == 0 && last_first ? kStartLast : n;
    ImGui::SetCursorPos(ImVec2(x, y));
    ImGui::PushID(i);
    const bool hit = ImGui::Button("b", ImVec2(w, 40));
    if (page_button(&cur, i, hit)) chosen = i;
    ImGui::PopID();
}

static void frame(void) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(100, 100)), ImGui::SetNextWindowSize(ImVec2(700, 420));
    ImGui::Begin("##new", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    cur.n = 0;
    if (opening) ImGui::SetNextWindowScroll(ImVec2(-1, open_scroll));
    ImGui::BeginChild("##page", ImVec2(680, VIEW), ImGuiChildFlags_NavFlattened);
    ImGuiWindow *page = ImGui::GetCurrentWindow();
    // 0 1 2 side by side, 3 and 4 and then 5 and 6 in two columns, 7 alone (Credits)
    const float y = page_is.lead;
    float end = y;
    for (int i = 0; i < page_is.buttons; i++) {
        if (page_is.apart > 0) {
            button(i, 0, y + i * page_is.apart, 640);
            end = y + i * page_is.apart + 40;
            continue;
        }
        const float by = i < 3 ? y : i < 5 ? y + 80 : i < 7 ? y + 130 : y + 200;
        button(i, i < 3 ? i * 220.0f : i < 7 ? ((i - 3) % 2) * 330.0f : 0, by, i < 3 ? 200.0f : i < 7 ? 310.0f : 640.0f);
        end = by + 40;
    }
    const float all = end + page_is.tail;
    ImGui::SetCursorPos(ImVec2(0, all - 1)), ImGui::Dummy(ImVec2(1, 1));
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) ImGui::SetScrollY(ImGui::GetScrollY() + VIEW * 0.8f);   // as notes_scroll
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) ImGui::SetScrollY(ImGui::GetScrollY() - VIEW * 0.8f);
    ImGui::EndChild();
    if (page_is.classic) {
        const bool pressed = ImGui::Button("Close", ImVec2(200, 40));
        if (page_close(&cur, all, pressed)) chosen = kCloseButton;
    }
    cur.boxes = page_is.boxes, cur.tabs = page_is.tabs;
    at = page_cursor(&cur, page, opening, open_item, open_scroll);
    stepped += cur.tab_step;
    opening = false;
    scroll = page->Scroll.y, scroll_max = page->ScrollMax.y;
    ImGui::End();
    ImGui::Render();
}

static void frames(int n) { while (n--) frame(); }

static void press(ImGuiKey key, int times = 1) {
    while (times--) {
        ImGui::GetIO().AddKeyEvent(key, true), frames(3);
        ImGui::GetIO().AddKeyEvent(key, false), frames(3);
    }
}

static bool next_boxes, next_tabs;   // for the pages opened from here on
static void open(const char *name, float lead, int buttons, float tail, bool classic, int item = kNoItem, float from = 0, float apart = 0) {
    now = name;
    page_is = {lead, tail, buttons, classic, apart, next_boxes, next_tabs};
    cur.on_tabs = false, stepped = 0;
    frames(2);
    open_item = item, open_scroll = from, opening = true;
    frames(3);
}

static bool visible(void) { return ImGui::GetCurrentContext()->NavCursorVisible; }

// The stick or the wheel: scrolls without the cursor.
static void stick(float to) {
    ImGuiWindow *page = nullptr;
    for (ImGuiWindow *w : ImGui::GetCurrentContext()->Windows)
        if (strstr(w->Name, "##page")) page = w;
    ImGui::SetScrollY(page, to), frames(3);
}

static void keys(bool pad) {
    const ImGuiKey up = pad ? ImGuiKey_GamepadDpadUp : ImGuiKey_UpArrow, down = pad ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow;
    const ImGuiKey a = pad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter;
    for (int classic = 0; classic < 2; classic++) {
        open("only text", 0, 0, 900, classic);   // Every change's tab
        press(down), CHECK(scroll > 0);
        press(down, 40), CHECK(scroll == scroll_max);
        press(a), CHECK(scroll == scroll_max || classic);
        press(up, 60), CHECK(scroll == 0);

        open("more buttons than any release so far", 60, 90, 100, classic, kNoItem, 0, 50);
        press(down, 89), CHECK(at == 89);
        chosen = kNoItem, press(a), CHECK(chosen == 89);

        open("through the buttons", 60, 8, 900, classic);
        CHECK(at == 0 && scroll == 0 && visible());
        press(down), CHECK(at == 3);
        press(down), CHECK(at == 5);
        press(down), CHECK(at == 7);

        open("Down after the stick", 60, 8, 900, classic);
        stick(500);
        press(down), CHECK(scroll > 500 && scroll < 600);
        press(up, 2), CHECK(scroll < 500 && scroll > 400);
        press(up, 40), CHECK(scroll == 0 && at == 0);
        chosen = kNoItem, press(a), CHECK(chosen == 0);

        open("a button above, others in view", 60, 8, 900, classic);
        stick(110);
        press(down), CHECK(scroll >= 60 && at >= 3 && at <= 4);

        open("A brings the button back", 60, 8, 900, classic);
        stick(700);
        chosen = kNoItem, press(a), CHECK(chosen == kNoItem && at == 0);
        press(a), CHECK(chosen == 0);

        open("to the end and back", 60, 8, 900, classic);
        press(down, 60), CHECK(scroll == scroll_max);
        if (classic) CHECK(at == kCloseButton);
        press(up, 80), CHECK(scroll == 0 && visible() && at != kCloseButton);

        open("text before the first button", 700, 2, 400, classic);
        stick(100);
        press(up), CHECK(scroll < 100);
        press(up, 10), CHECK(scroll == 0);
        press(down, 60), CHECK(scroll == scroll_max);

        open("a button far below", 60, 2, 400, classic, kNoItem, 0, 1000);
        for (int i = 0; i < 40 && at != 1; i++) {
            const float was = scroll;
            press(down), CHECK(scroll - was <= VIEW);   // no text is passed unseen
        }
        CHECK(at == 1);
        for (int i = 0; i < 40 && at != 0; i++) {
            const float was = scroll;
            press(up), CHECK(was - scroll <= VIEW);
        }
        CHECK(at == 0);

        open("the cursor's button below the view", 20, 8, 300, classic, 5, 500, 100);
        stick(0);
        press(up), CHECK(scroll == 0 && at >= 1 && at <= 2);
        open("the cursor's button below the view", 20, 8, 300, classic, 5, 500, 100);
        stick(0);
        press(down), CHECK(scroll == 0 && at == 0);

        open("Up from Close with only text in view", 700, 1, 900, classic);
        press(down, 60), stick(200);
        for (int i = 0; i < 5 && scroll > 0; i++) {
            const float was = scroll;
            press(up), CHECK(scroll < was);
        }

        open("no buttons", 60, 0, 900, classic);
        press(down, 5), CHECK(classic || scroll > 0);
        press(down, 60), press(up, 80), CHECK(scroll == 0);

        open("nothing to scroll", 10, 3, 20, classic);
        press(down, 3), press(up, 3), CHECK(scroll == 0 && at >= 0 && at < 3);

        last_first = true;
        open("a line that names skipped releases, over the cards", 60, 8, 900, classic);
        CHECK(at == 1);
        press(up, 3), CHECK(scroll == 0);
        open("the way back to that line", 60, 8, 900, classic, kStartLast);
        CHECK(at == kStartLast);
        open("that line alone", 60, 1, 900, classic);
        CHECK(at == (classic ? kCloseButton : kStartLast));
        last_first = false;

        open("the way back", 60, 8, 900, classic, 5, 90);
        CHECK(at == 5 && scroll == 90);
    }
}

// The tabs over the page: Up at its top goes to them, Left and Right ask for the next one there, Down and A come back.
static void tabs(bool pad) {
    const ImGuiKey up = pad ? ImGuiKey_GamepadDpadUp : ImGuiKey_UpArrow, down = pad ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow;
    const ImGuiKey left = pad ? ImGuiKey_GamepadDpadLeft : ImGuiKey_LeftArrow, right = pad ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow;
    const ImGuiKey a = pad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter;
    next_tabs = true;
    for (int boxes = 0; boxes < 2; boxes++) {
        next_boxes = boxes;
        open("up to the tabs", 16, 8, 900, false);
        CHECK(at == 0 && !cur.on_tabs);
        press(right), CHECK(at == 1 && !stepped);   // on the page it goes between the buttons
        press(up, boxes ? 1 : 2), CHECK(cur.on_tabs && at == kNoItem && scroll == 0);
        press(up), CHECK(cur.on_tabs);
        press(right), CHECK(stepped == 1 && cur.on_tabs);
        press(left, 2), CHECK(stepped == -1 && cur.on_tabs);
        chosen = kNoItem, press(a), CHECK(chosen == kNoItem && !cur.on_tabs);   // into the page, choosing nothing there
        press(a), CHECK(chosen >= 0);
        press(up, 2), CHECK(cur.on_tabs);
        press(down), CHECK(!cur.on_tabs && at >= 0 && at <= 2 && visible());
        press(down), CHECK(at == 3);

        open("the tabs from the end of the page", 16, 8, 900, false);
        press(down, 60), CHECK(scroll == scroll_max);
        press(up, 80), CHECK(cur.on_tabs && scroll == 0);

        open("the tabs over text alone", 0, 0, 900, false);
        press(down, 3), CHECK(scroll > 0 && !cur.on_tabs);
        press(up, 2), CHECK(!cur.on_tabs);
        press(up, 2), CHECK(cur.on_tabs && scroll == 0);
        press(down), CHECK(!cur.on_tabs);
        press(down), CHECK(scroll > 0);
    }
    // with a Close button under the page, which keeps ImGui's focus on a page without buttons: A on the tabs doesn't press it
    next_boxes = false;
    for (int buttons : {0, 1, 8}) {
        open("the tabs over a page with Close", 16, buttons, 900, true);
        press(up, 80), CHECK(cur.on_tabs && scroll == 0);
        press(right), CHECK(stepped == 1 && cur.on_tabs);
        chosen = kNoItem, press(a), CHECK(chosen == kNoItem && !cur.on_tabs);
        press(a), CHECK(buttons ? chosen >= 0 : chosen == kCloseButton);
    }
    // cards taller than the view is long: every press goes to the next, and never only scrolls
    next_boxes = true;
    open("from card to card", 16, 6, 20, false, kNoItem, 0, 280);
    for (int i = 1; i < 6; i++) press(down), CHECK(at == i);
    for (int i = 4; i >= 0; i--) press(up), CHECK(at == i);
    press(up), CHECK(cur.on_tabs);
    next_boxes = next_tabs = false;
    open("no tabs", 16, 8, 900, false);
    press(up, 5), CHECK(!cur.on_tabs && at == 0);
}

static void keyboard_only(void) {
    for (int classic = 0; classic < 2; classic++) {
        open("Page Down and Page Up", 60, 8, 900, classic);
        for (int i = 1; i <= 3; i++) press(ImGuiKey_PageDown), CHECK(scroll == 240 * i);
        press(ImGuiKey_PageUp), CHECK(scroll == 480);
        press(ImGuiKey_PageUp, 4), CHECK(scroll == 0 && at == 0 && visible());

        open("Home and End", 60, 8, 900, classic);
        press(ImGuiKey_PageDown, 3);
        press(ImGuiKey_Home), CHECK(scroll == 0 && at == 0);
        press(ImGuiKey_End), CHECK(scroll == scroll_max);
        press(ImGuiKey_Home), CHECK(scroll == 0 && at == 0);

        open("the last button below the view", 60, 8, 900, classic, 7, 0);
        press(ImGuiKey_DownArrow, 2);
        open("the last button below the view", 500, 8, 900, classic, 7, 500);
        press(ImGuiKey_PageUp, 2), CHECK(at == kNoItem);
        const float was = scroll;
        press(ImGuiKey_DownArrow), CHECK(scroll > was);

        open("Home from a button far down", 20, 8, 300, classic, 5, 500, 100);
        press(ImGuiKey_Home), CHECK(scroll == 0);
        press(ImGuiKey_DownArrow), CHECK(scroll == 0 && at == 0);

        open("Space and the keypad's Enter bring the button back", 60, 8, 900, classic);
        for (ImGuiKey k : {ImGuiKey_Space, ImGuiKey_KeypadEnter}) {
            stick(700);
            chosen = kNoItem, press(k), CHECK(chosen == kNoItem && at == 0);
            press(k), CHECK(chosen == 0);
        }

        open("Page Down after the pad", 60, 8, 900, classic);
        press(ImGuiKey_GamepadDpadDown), stick(600), press(ImGuiKey_PageDown), CHECK(visible());
    }
}

static void click(float x, float y) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y), frames(2);
    io.AddMouseButtonEvent(0, true), frames(2);
    io.AddMouseButtonEvent(0, false), frames(2);
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX), frames(2);
}

static void mouse(void) {
    open("a click on a button with little of it in view", 60, 8, 900, false);
    stick(90);   // 10 of the first row's 40 pixels show
    chosen = kNoItem, click(150, 105), CHECK(chosen == 0);

    open("Enter after a click on the text", 60, 8, 900, false);
    chosen = kNoItem, click(150, 345), CHECK(chosen == kNoItem);
    press(ImGuiKey_Enter, 2), CHECK(chosen == 0);
}

// Whatever was pressed before, Down leads to the end, and Up to the top with a button under the cursor.
static void any_order(void) {
    static const ImGuiKey all[] = {ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_PageUp,
        ImGuiKey_PageDown, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft,
        ImGuiKey_GamepadDpadRight};
    srand(1);
    for (int round = 0; round < 150; round++) {
        const float lead = (float)(rand() % 3 * 300);
        open("any order", lead, 1 + rand() % 8, (float)(rand() % 1200), rand() % 2, kNoItem, 0, (float)(rand() % 3 * 150));
        for (int i = 0; i < 12; i++) {
            if (rand() % 4) press(all[rand() % IM_ARRAYSIZE(all)]);
            else stick((float)(rand() % (1 + (int)scroll_max)));
        }
        const bool pad = rand() % 2;
        press(pad ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow, 60), CHECK(scroll == scroll_max);
        press(pad ? ImGuiKey_GamepadDpadUp : ImGuiKey_UpArrow, 70), CHECK(scroll == 0 && visible() && cur.at != kCloseButton);
        chosen = kNoItem;
        press(pad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter, 2), CHECK(chosen >= 0);
    }
}

int main(void) {
    ImGui::CreateContext();
    menu_nav_setup();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720), io.DeltaTime = 1 / 60.0f, io.IniFilename = nullptr;
    unsigned char *px;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    ImGui::GetStyle().WindowPadding = ImVec2(0, 0);
    keys(false), keys(true), tabs(false), tabs(true), keyboard_only(), mouse(), any_order();
    ImGui::DestroyContext();
    return printf(bad ? "%d failed\n" : "ok\n", bad), bad != 0;
}

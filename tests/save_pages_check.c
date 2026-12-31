// The save slot pages of runtime/save_pages.c: the file name each page maps the game's three manual slots to, the
// page range and the labels. Built and run by tests/save_pages_check.py; prints each failure and exits 1 on any.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "host.h"
#include "swkbd.h"

// save_pages.c calls the guest through rt_call; widget integration checks below record these calls.
typedef struct {
    uint64_t fn, a0, a1, a2;
    int n;
    int title_busy;
    char text[160];
} SpCall;
static SpCall sp_calls[64];
static int sp_ncalls;
static int sp_record;
static int sp_fail_find;
static int sp_fail_as_text;
static uint64_t sp_vtable[8];
static uint8_t sp_panes[16][0x80];
static int sp_next_pane;
static uint64_t sp_vis_fn = 0x7000999900ull;

static int sp_title_busy_peek(void);

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    uint64_t a0 = 0, a1 = 0, a2 = 0;
    va_list ap;
    va_start(ap, n);
    if (n > 0) a0 = va_arg(ap, uint64_t);
    if (n > 1) a1 = va_arg(ap, uint64_t);
    if (n > 2) a2 = va_arg(ap, uint64_t);
    va_end(ap);

    if (!sp_record) { (void)c; return 0; }

    if (sp_ncalls < (int)(sizeof sp_calls / sizeof sp_calls[0])) {
        SpCall *rec = &sp_calls[sp_ncalls++];
        memset(rec, 0, sizeof *rec);
        rec->fn = fn;
        rec->n = n;
        rec->a0 = a0;
        rec->a1 = a1;
        rec->a2 = a2;
        rec->title_busy = sp_title_busy_peek();
        if (fn == 0x700091720cull && a1) {
            snprintf(rec->text, sizeof rec->text, "%s", (const char *)(uintptr_t)a1);
        }
    }
    // Clobber volatile state to verify ui_widgets preserves Cpu.
    c->x[0] = 0xdead0000ull;
    c->nzcv ^= 0xf0000000u;

    if (fn == 0x700055f16cull) {
        if (sp_fail_find) return 0;
        int idx = sp_next_pane++ & 15;
        uint64_t vt = (uint64_t)(uintptr_t)sp_vtable;
        memcpy(sp_panes[idx], &vt, 8);
        return (uint64_t)(uintptr_t)sp_panes[idx];
    }
    if (fn == 0x7000915110ull) {
        return sp_fail_as_text ? 0 : a0;
    }
    return 0;
}
void rt_log(const char *fmt, ...) { (void)fmt; }
// The name entry and the profile file are not reached by the checks below, except the file's text through these.
static char file_text[2048];
int fs_host_profile_file(const char *name, char *out, size_t cap) { return snprintf(out, cap, "/profile/%s", name) < (int)cap; }
static int file_exists;   // plat_file_exists answers this; plat_file_read never gives a file
static int64_t file_size;   // plat_file_size answers this: -1 missing, 0 empty, above 0 has text
int plat_file_exists(const char *path) { (void)path; return file_exists; }
int64_t plat_file_size(const char *path) { (void)path; return file_size; }
uint8_t *plat_file_read(const char *path, uint64_t *size) { (void)path, (void)size; return NULL; }
int plat_file_write_atomic(const char *path, const void *data, size_t n) {
    (void)path;
    snprintf(file_text, sizeof file_text, "%.*s", (int)n, (const char *)data);
    return 1;
}
int text_entry_run(const SwkbdRequest *req, uint16_t *out, size_t cap, size_t *n) { (void)req, (void)out, (void)cap; *n = 0; return 0; }
size_t swkbd_utf8_to_utf16(const char *s, uint16_t *out, size_t cap) { size_t n = 0; while (s[n] && n < cap) out[n] = (uint8_t)s[n], n++; return n; }
size_t swkbd_utf16_to_utf8(const uint16_t *s, size_t n, char *out, size_t cap) { size_t i = 0; for (; i < n && i + 1 < cap; i++) out[i] = (char)s[i]; out[i] = 0; return i; }
static int save_busy;
int fs_save_busy(void) { return save_busy; }
void input_block(int on) { (void)on; }
int kern_core_away(void) { return 0; }
void kern_core_back(int *away) { (void)away; }
int kern_host_track;
void kern_host_left(void *thread) { (void)thread; }

#include "../runtime/ui_widgets.c"
#include "../runtime/saves_need.h"
// runtime/saves_need.c: the question before a save loads is up, and a slot's label
static int asking;
int saves_need_held(void) { return asking; }
static int screens;
void saves_need_screen_opens(void) { screens++; }
int saves_need_label(const char *slot, char *out, size_t cap) { (void)slot; if (cap) out[0] = 0; return 0; }

#include "../runtime/save_pages.c"

static int sp_title_busy_peek(void) { return title.busy; }

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void expect_map(const char *in, const char *want) {
    char out[96] = "";
    int r = save_pages_remap_path(in, out, sizeof out);
    if (want) CHECK(r && !strcmp(out, want), "%s -> '%s' (want %s)", in, out, want);
    else CHECK(!r, "%s was mapped to '%s'", in, out);
}

int main(void) {
    CHECK(save_pages_current() == 0, "starts on the first page");
    expect_map("/sts/game/gamedata01", NULL);   // page 1 is the game's own naming
    expect_map("/sts/game/gamedata03.tmb", NULL);

    CHECK(save_pages_set(1), "page 2 is a change");
    CHECK(!save_pages_set(1), "page 2 again is not");
    expect_map("/sts/game/gamedata01", "/sts/game/gamedata04");
    expect_map("/sts/game/gamedata02.tmb", "/sts/game/gamedata05.tmb");
    expect_map("/sts/game/gamedata03", "/sts/game/gamedata06");
    expect_map("/sts/game/gamedataa", NULL);        // the auto save never moves
    expect_map("/sts/game/gamedataa.tmb", NULL);
    expect_map("/sts/game/gamedata04", NULL);       // only the game's own three names map
    expect_map("/sts/game/gamedata00", NULL);
    expect_map("/sts/game/gamedata01.bak", NULL);
    expect_map("/sts/game/gamedata1", NULL);
    expect_map("/sts/game/systemdata", NULL);
    expect_map("/sts/game/socialdata", NULL);
    expect_map("/sts/other/gamedata01", NULL);

    CHECK(save_pages_set(SAVE_PAGE_COUNT - 1), "last page");
    expect_map("/sts/game/gamedata03.tmb", "/sts/game/gamedata30.tmb");   // 30 manual slots in all
    CHECK(save_pages_set(99) == 0 && save_pages_current() == SAVE_PAGE_COUNT - 1, "clamped high");
    CHECK(save_pages_set(-5) && save_pages_current() == 0, "clamped low");

    char out[8];
    CHECK(save_pages_set(1) && !save_pages_remap_path("/sts/game/gamedata01", out, 4), "a name that does not fit is refused");

    save_pages_set(SAVE_PAGE_COUNT - 1);
    CHECK(save_pages_step(1) && save_pages_current() == 0, "next wraps to the first page");
    CHECK(save_pages_step(-1) && save_pages_current() == SAVE_PAGE_COUNT - 1, "previous wraps to the last page");
    CHECK(save_pages_step(-3) && save_pages_current() == SAVE_PAGE_COUNT - 4, "steps by delta");

    char label[32];
    save_pages_set(1);
    save_pages_label(label, sizeof label);
    CHECK(!strcmp(label, "Page 2/10"), "label '%s'", label);

    // page names
    char nm[SAVE_PAGE_NAME_MAX * 4 + 1];
    save_pages_name(2, nm, sizeof nm);
    CHECK(!strcmp(nm, "Page 3") && !save_pages_has_name(2), "an unnamed page is 'Page N': '%s'", nm);
    CHECK(save_pages_set_name(2, "Mods run"), "naming is a change");
    CHECK(!save_pages_set_name(2, "Mods run"), "the same name is not");
    save_pages_name(2, nm, sizeof nm);
    CHECK(!strcmp(nm, "Mods run") && save_pages_has_name(2), "named '%s'", nm);
    save_pages_set_name(3, "  Lin [ST:icon p1=l] \t\x01 ");
    save_pages_name(3, nm, sizeof nm);
    CHECK(!strcmp(nm, "Lin ST:icon p1=l"), "brackets, controls and the ends are dropped: '%s'", nm);
    save_pages_set_name(4, "abcdefghijklmnopqrstuvwxyz0123456789");
    save_pages_name(4, nm, sizeof nm);
    CHECK(strlen(nm) == SAVE_PAGE_NAME_MAX, "cut at %d characters: '%s'", SAVE_PAGE_NAME_MAX, nm);
    save_pages_set_name(5, "\xc3\xa9\xc3\xa9\xc3");   // two whole characters, then a cut one
    save_pages_name(5, nm, sizeof nm);
    CHECK(!strcmp(nm, "\xc3\xa9\xc3\xa9"), "a cut character is dropped: '%s'", nm);
    save_pages_set_name(6, "\xe3\x83\x9e\xe3\x83\x83");   // multi-byte characters count as characters
    save_pages_name(6, nm, sizeof nm);
    CHECK(!strcmp(nm, "\xe3\x83\x9e\xe3\x83\x83"), "UTF-8 kept: '%s'", nm);
    CHECK(save_pages_set_name(2, "") && !save_pages_has_name(2), "empty text takes the name away");
    CHECK(!save_pages_set_name(-1, "x") && !save_pages_set_name(SAVE_PAGE_COUNT, "x"), "no such page");

    char text[1024];
    size_t len = save_pages_names_format(text, sizeof text);
    CHECK(len && !strstr(text, "\n3\t") && !strncmp(text, "4\tLin ST:icon p1=l\n5\t", 21), "format: '%s'", text);
    for (int i = 0; i < SAVE_PAGE_COUNT; i++) save_pages_set_name(i, "");
    save_pages_names_parse("2\tMods run\r\n11\tout of range\n0\tnone\nbad line\n10\tChar: Elma\n");
    save_pages_name(1, nm, sizeof nm);
    CHECK(!strcmp(nm, "Mods run"), "parsed page 2: '%s'", nm);
    save_pages_name(9, nm, sizeof nm);
    CHECK(!strcmp(nm, "Char: Elma"), "parsed page 10: '%s'", nm);
    CHECK(!save_pages_has_name(0) && !save_pages_has_name(2), "lines out of range or malformed set nothing");
    save_pages_set_name(1, "Round trip");
    save_pages_names_format(text, sizeof text);
    for (int i = 0; i < SAVE_PAGE_COUNT; i++) save_pages_set_name(i, "");
    save_pages_names_parse(text);
    save_pages_name(1, nm, sizeof nm);
    CHECK(!strcmp(nm, "Round trip"), "a saved name reads back: '%s'", nm);

    // the page the screen was left on is kept with the names
    save_pages_set(4);
    save_pages_remember();
    save_pages_names_format(text, sizeof text);
    save_pages_set(0);
    last_page = 0;
    save_pages_names_parse(text);
    CHECK(last_page == 4 && save_pages_current() == 0, "the last page reads back, and reading does not move the page: %d %d", last_page, save_pages_current());
    save_pages_set(0);
    save_pages_remember();
    save_pages_names_format(text, sizeof text);
    CHECK(!strstr(text, "last"), "the first page writes no line");
    save_pages_set(3);
    last_page = 3;
    save_pages_names_parse("last\t99\n");
    CHECK(last_page == 3, "a last page out of range is ignored");
    save_pages_set(0);
    save_pages_remember();

    // the page of the newest manual save is kept too; Continue moves the page there
    save_pages_names_parse("newest\t7\n");
    rt_save_pages_continue();
    CHECK(save_pages_current() == 6, "Continue moves to the newest save's page: %d", save_pages_current());
    save_pages_names_format(text, sizeof text);
    CHECK(strstr(text, "newest\t7\n"), "the newest save's page is written");
    save_pages_names_parse("newest\t99\n");
    rt_save_pages_continue();
    CHECK(save_pages_current() == 6, "a newest page out of range is ignored");
    save_pages_names_parse("newest\t1\n");
    save_pages_names_format(text, sizeof text);
    CHECK(!strstr(text, "newest"), "the first page writes no newest line");
    save_pages_set(0);

    // the pad hook: a press that comes with a page change must not reach the game's cursor tests
    {
        enum { A = 0x4 };   // the game's confirm bit (main+0x666294 tests W20 for bits 2, 1 and 9)
        uint8_t *scene = calloc(1, SCENE_LOADING + 64);
        memcpy(scene + 0xf1afc, &(uint32_t){0x36}, 4);
        memcpy(scene + 0x121b08, (uint8_t[]){0, 0, 1, 0, 1, 0}, 6);   // a save was made, and the list is shown
        for (int i = 0; i < 4; i++) scene[SCENE_ROWS + i * ROW_SIZE] = 4, scene[SCENE_ROWS + i * ROW_SIZE + 9] = 1;   // all loaded
        save_pages_set(0);
        uint32_t r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A | PAD_R);
        CHECK(r == 0 && save_pages_current() == 1, "R with A: the page changes and the game sees nothing: %#x page %d", r, save_pages_current());
        CHECK(!memcmp(scene + 0x121b08, (uint8_t[]){1, 0, 1, 0, 0, 0}, 6),
              "the page change sets the loading byte, clears the list byte and keeps the one that says a save was made");
        // the row loader keeps its batch bit up until the last row's thumbnail is read, and the screen draws the rows only
        // once it is down: a page change has to raise it, as the game does where it asks for rows
        uint32_t batch;
        memcpy(&batch, scene + 0xf1afc, 4);
        CHECK(batch == 0x31, "the page change starts a load batch and keeps the loader's bits 3 and up: %#x", batch);
        for (int i = 0; i < 4; i++) {
            uint32_t state;
            memcpy(&state, scene + SCENE_ROWS + i * ROW_SIZE, 4);
            int valid = scene[SCENE_ROWS + i * ROW_SIZE + 9];
            CHECK(state == (i ? 1u : 4u) && valid == !i, "row %d is %s: state %u valid %d", i, i ? "requested" : "left alone", state, valid);
        }
        r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A);
        CHECK(r == A && save_pages_current() == 1, "A alone goes through: %#x", r);
        asking = 1;
        r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A | PAD_R);
        CHECK(r == 0 && save_pages_current() == 1, "the question about a save is up: nothing moves: %#x page %d", r, save_pages_current());
        asking = 0;
        r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A | PAD_L | PAD_R);
        CHECK(r == (A | PAD_L | PAD_R) && save_pages_current() == 1, "L and R together change nothing: %#x", r);
        save_busy = 1;
        r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A | PAD_R | PAD_Y);
        CHECK(r == A && save_pages_current() == 1, "no page change or rename while a save is written: %#x page %d", r, save_pages_current());
        r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A | PAD_L);
        CHECK(r == A && save_pages_current() == 1, "L is ignored while a save is written: %#x", r);
        save_busy = 0;
        r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A | PAD_Y);
        CHECK(r == 0 && rename_cooldown == 30, "Y opens the name entry and the game sees nothing: %#x", r);
        r = rt_save_pages_pad((uint64_t)(uintptr_t)scene, A | PAD_Y);
        CHECK(r == A && rename_cooldown == 29, "Y is hidden right after the entry: %#x", r);
        rename_cooldown = 0;
        free(scene);
        save_pages_set(0);
        save_pages_remember();
    }

    // a file with text in it that cannot be read is not taken as read, and nothing is written until it has been
    {
        file_exists = 1;
        file_size = 40;
        names_loaded = 0;
        file_text[0] = 0;
        save_pages_set_name(1, "Kept");
        names_save();
        CHECK(!names_loaded && !file_text[0], "an unreadable file is not written over: loaded %d text '%s'", names_loaded, file_text);
        file_exists = 0;
        file_size = -1;
        names_save();
        CHECK(names_loaded && strstr(file_text, "Kept"), "a missing file counts as read, and then the names are written: '%s'", file_text);
        // an empty file (the game writes one itself with no names and both kept pages at 1) counts as read too
        file_exists = 1;
        file_size = 0;
        names_loaded = 0;
        file_text[0] = 0;
        names_save();
        CHECK(names_loaded && strstr(file_text, "Kept"), "an empty file counts as read, and then the names are written: '%s'", file_text);
        file_exists = 0;
        file_size = -1;
        save_pages_set_name(1, "");
    }

    // centring: a wider name needs fewer blanks before it, and none goes out of range
    char sp1[MAX_SPACES + 1], sp2[MAX_SPACES + 1], sp3[MAX_SPACES + 1];
    name_spacer("Te", sp1, sizeof sp1);
    name_spacer("Page 4", sp2, sizeof sp2);
    name_spacer("WWWWWWWWWWWWWWWWWWWWWWWW", sp3, sizeof sp3);
    CHECK(strlen(sp1) > strlen(sp2) && strlen(sp2) > strlen(sp3), "blanks %zu %zu %zu", strlen(sp1), strlen(sp2), strlen(sp3));
    name_spacer("", sp1, sizeof sp1);
    CHECK(strlen(sp1) <= MAX_SPACES && strspn(sp1, " ") == strlen(sp1), "an empty name stays in range");
    name_spacer("\xe4\xb8\xad\xe3\x81\x82\xe4\xb8\xad\xe3\x81\x82", sp2, sizeof sp2);
    CHECK(strlen(sp2) > 0 && strlen(sp2) < strlen(sp1), "full-width characters count as wide");

    // widget integration: rt_save_pages_rows() + title_label() via ui_widgets
    {
        memset(sp_vtable, 0, sizeof sp_vtable);
        sp_vtable[4] = sp_vis_fn;   // +0x20 visibility slot
        memset(sp_panes, 0, sizeof sp_panes);
        uint8_t title_widget[0x80] = {0};
        title_widget[STYLE_FLAG] = 1;
        title_widget[STYLE_KIND] = 2;
        uint16_t style_id = 0x0345;
        memcpy(title_widget + STYLE_ID, &style_id, 2);

        uint8_t scene_buf[0x300] = {0};
        uint64_t scene = (uint64_t)(uintptr_t)scene_buf;

        save_pages_set(1);   // page 2 -> slots No. 04..06
        save_pages_set_name(1, "Boss Prep");
        load_screen = 1;
        title.state = TITLE_HAVE;
        title.busy = 0;
        title.widget = (uint64_t)(uintptr_t)title_widget;
        snprintf(title.text, sizeof title.text, "Load Game");
        snprintf(title.empty, sizeof title.empty, "No save data");
        frame_handle[0] = 0x12345678ull;
        frame_handle[1] = 3;

        Cpu c;
        memset(&c, 0, sizeof c);
        c.x[0] = scene;
        c.x[5] = 0x55551234ull;
        c.nzcv = 0x40000000u;
        rt_fpcr_sync(&c);
        Cpu snap = c;

        // 1. All widgets resolve: 3 rows * 4 calls + 3*2 empty * 3 calls + title(1) + 2 title panes * 4 calls = 39 calls
        sp_record = 1; sp_ncalls = 0; sp_next_pane = 0; sp_fail_find = 0; sp_fail_as_text = 0;
        rt_save_pages_rows(&c);
        CHECK(sp_ncalls == 39, "expected 39 guest calls when all widgets resolve, got %d", sp_ncalls);
        CHECK(memcmp(&c, &snap, sizeof c) == 0, "rt_save_pages_rows must preserve full Cpu");
        CHECK(title.busy == 0, "title.busy must return to 0");
        // Verify row 1..3 handles, pane pointer identity, labels, and visibility calls
        for (int r = 0; r < 3; r++) {
            int base = r * 4;
            uint64_t want_pane = (uint64_t)(uintptr_t)sp_panes[r];
            char want[24];
            snprintf(want, sizeof want, "No. %02d", 4 + r);
            CHECK(sp_calls[base + 0].fn == MAIN + 0x55f16c &&
                  sp_calls[base + 0].a0 == scene + ROW_GROUPS + (uint64_t)(r + 1) * ROW_GROUP_SIZE &&
                  sp_calls[base + 0].a1 == MAIN + S_TYPE_LABEL, "row %d find", r + 1);
            CHECK(sp_calls[base + 1].fn == MAIN + 0x915110 && sp_calls[base + 1].a0 == want_pane,
                  "row %d as_text pane", r + 1);
            CHECK(sp_calls[base + 2].fn == MAIN + 0x91720c && sp_calls[base + 2].a0 == sp_calls[base + 1].a0 &&
                  !strcmp(sp_calls[base + 2].text, want),
                  "row %d text '%s' want '%s'", r + 1, sp_calls[base + 2].text, want);
            CHECK(sp_calls[base + 3].fn == sp_vis_fn && sp_calls[base + 3].a0 == sp_calls[base + 1].a0 &&
                  sp_calls[base + 3].a1 == 1, "row %d show", r + 1);
        }
        // Verify empty-row handles, dual pane paths, pane pointer identity, text, and title.busy == 1 during set
        for (int r = 0; r < 3; r++) {
            char want[64];
            snprintf(want, sizeof want, "No save data   No. %02d", 4 + r);
            for (int k = 0; k < 2; k++) {
                int base = 12 + (r * 2 + k) * 3;
                uint64_t want_pane = (uint64_t)(uintptr_t)sp_panes[3 + r * 2 + k];
                CHECK(sp_calls[base + 0].fn == MAIN + 0x55f16c &&
                      sp_calls[base + 0].a0 == scene + EMPTY_GROUPS + (uint64_t)(r + 1) * ROW_GROUP_SIZE &&
                      sp_calls[base + 0].a1 == MAIN + (k ? S_EMPTY_LABEL2 : S_EMPTY_LABEL),
                      "empty row %d.%d find", r + 1, k);
                CHECK(sp_calls[base + 1].fn == MAIN + 0x915110 && sp_calls[base + 1].a0 == want_pane,
                      "empty row %d.%d as_text pane", r + 1, k);
                CHECK(sp_calls[base + 2].fn == MAIN + 0x91720c && sp_calls[base + 2].a0 == sp_calls[base + 1].a0 &&
                      !strcmp(sp_calls[base + 2].text, want) && sp_calls[base + 2].title_busy == 1,
                      "empty row %d.%d text '%s' busy=%d", r + 1, k, sp_calls[base + 2].text, sp_calls[base + 2].title_busy);
            }
        }
        // Verify title ("Load Game" shortened to "Load"), spacer, and coloured name with matched style
        CHECK(sp_calls[30].fn == MAIN + 0x91720c && sp_calls[30].a0 == title.widget &&
              sp_calls[30].title_busy == 1 && !strcmp(sp_calls[30].text, "Load   [ST:icon p1=l] Page 2/10 [ST:icon p1=r]"),
              "title text '%s'", sp_calls[30].text);
        CHECK(sp_calls[31].fn == MAIN + 0x55f16c && !strcmp((const char *)(uintptr_t)sp_calls[31].a1, SPACER_PANE),
              "spacer pane lookup");
        CHECK(sp_calls[32].fn == MAIN + 0x915110 && sp_calls[32].a0 == (uint64_t)(uintptr_t)sp_panes[9],
              "spacer as_text pane");
        CHECK(sp_calls[33].fn == MAIN + 0x91720c && sp_calls[33].a0 == sp_calls[32].a0, "spacer text pane");
        CHECK(sp_calls[34].fn == sp_vis_fn && sp_calls[34].a0 == sp_calls[32].a0 && sp_calls[34].a1 == 1,
              "spacer visible");
        CHECK(sp_calls[35].fn == MAIN + 0x55f16c && !strcmp((const char *)(uintptr_t)sp_calls[35].a1, NAME_PANE),
              "name pane lookup");
        CHECK(sp_calls[36].fn == MAIN + 0x915110 && sp_calls[36].a0 == (uint64_t)(uintptr_t)sp_panes[10],
              "name as_text pane");
        CHECK(sp_calls[37].fn == MAIN + 0x91720c && sp_calls[37].a0 == sp_calls[36].a0 &&
              !strcmp(sp_calls[37].text, "[ST:col p1=lightblue3]Boss Prep") &&
              sp_calls[37].title_busy == 1, "name text '%s'", sp_calls[37].text);
        CHECK(sp_calls[38].fn == sp_vis_fn && sp_calls[38].a0 == sp_calls[36].a0 && sp_calls[38].a1 == 1,
              "name visible");
        if (sp_ncalls > 37 && sp_calls[37].a0) {
            const uint8_t *name_pane_mem = (const uint8_t *)(uintptr_t)sp_calls[37].a0;
            uint16_t copied_style = 0;
            memcpy(&copied_style, name_pane_mem + STYLE_ID, 2);
            CHECK(name_pane_mem[STYLE_FLAG] == 1 && name_pane_mem[STYLE_KIND] == 2 && copied_style == style_id,
                  "name pane style copied from title widget");
        }

        // 2. Child lookup fails: 3 + 6 + 1(title) + 2 = 12 calls
        sp_ncalls = 0; sp_fail_find = 1; sp_fail_as_text = 0;
        rt_save_pages_rows(&c);
        CHECK(sp_ncalls == 12 && title.busy == 0, "expected 12 calls when find fails, got %d", sp_ncalls);

        // 3. Text cast fails: (3 + 6 + 2) * 2 + 1(title) = 23 calls
        sp_ncalls = 0; sp_fail_find = 0; sp_fail_as_text = 1;
        rt_save_pages_rows(&c);
        CHECK(sp_ncalls == 23 && title.busy == 0, "expected 23 calls when as_text fails, got %d", sp_ncalls);

        sp_record = 0;
    }

    const int opened = screens;
    rt_save_pages_open();
    CHECK(screens == opened + 1, "a screen that opens drops a pick held on the one before");

    puts(fails ? "save_pages_check: FAILED" : "save_pages_check: ok");
    return fails != 0;
}

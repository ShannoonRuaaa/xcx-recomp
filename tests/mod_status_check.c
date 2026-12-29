// runtime/mod_status.c on its own, for tests/mod_status_test.py: the lines' layout (numbers in order and by place, %%,
// other % text, cut at a whole character), a line belonging to the mod state it was set in, the menu language at the
// time it is drawn, the bounds a call is refused for and the limits it takes, and a full table making room from lines of an earlier state.
// Linked with runtime/ui_text.c for the real texts. Prints "ok <n>" or one "FAIL <check>" per failure; the exit code is
// the failure count.
#include "../runtime/mod_status.c"
#include <stdlib.h>

// What mod_status.c and ui_text.c call, as the game would answer: one thread here, so the lock only has to balance.
static int locked, lock_errors;
void plat_mutex_lock(PlatMutex *m) { (void)m; if (locked++) lock_errors++; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; if (--locked) lock_errors++; }
static int logged;
void rt_log(const char *fmt, ...) { (void)fmt; logged++; }
static uint32_t loads = 1;
uint32_t mod_state_loads(void) { return loads; }
static const char *lang = "en";
static unsigned version = 1;
const char *cfg_value(const char *key) { return !strcmp(key, "XCX_MENU_LANG") ? lang : NULL; }
unsigned cfg_version(void) { return version; }
const char *ov_language(void) { return "en-US"; }
const char *plat_ui_language(void) { return "en"; }
int plat_font_path(const char *name, char *out, size_t cap, int use_fc, int *face) { *face = 0; (void)use_fc; (void)name; snprintf(out, cap, "font"); return 1; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    (void)path;
    *size = 128;
    uint8_t *data = calloc(1, *size);
    data[1] = 1;   // single-face sfnt header
    return data;
}

static int checks, failures;
static void verify(int yes, const char *what) {
    ++checks;
    if (!yes) { ++failures; printf("FAIL %s\n", what); }
}
static void menu_language(const char *l) { lang = l; version++; }
static const char *line_of(const char *mod) {
    static char out[MOD_STATUS_TEXT];
    mod_status_line(mod, out, sizeof out);
    return out;
}
static const char *format(const char *text, const int32_t *args, int n, size_t cap) {
    static char out[MOD_STATUS_TEXT];
    return mod_status_format(text, args, n, out, cap);
}

int main(void) {
    const int32_t three[3] = {3, 120, -2};
    verify(!strcmp(format("Level %d, %d points to the next", three, 3, 256), "Level 3, 120 points to the next"),
           "the numbers in order");
    verify(!strcmp(format("%2$d points, level %1$d", three, 3, 256), "120 points, level 3"), "the numbers by place");
    verify(!strcmp(format("%d %d %d %d", three, 3, 256), "3 120 -2 0"), "a number the call didn't give is 0");
    verify(!strcmp(format("100%% %s %x %5$d %", three, 3, 256), "100% %s %x %5$d %"),
           "%% is a percent sign, any other % is text: nothing past the numbers is read");
    const int32_t four[4] = {1, 2, 3, 4};
    verify(!strcmp(format("%4$d %3$d %2$d %1$d %0$d", four, 4, 256), "4 3 2 1 %0$d"),
           "four numbers by place; %0$d is text");
    verify(!strcmp(format("abcdef", NULL, 0, 4), "abc"), "cut to the room given");
    verify(!strcmp(format("Уровень", NULL, 0, 4), "У"), "cut at a whole character, never inside one");
    verify(!strcmp(format("€€", NULL, 0, 6), "€"), "cut at a whole three-byte character");

    // no line until one is set; then the line in the menu language, drawn in the language of the moment
    char out[MOD_STATUS_TEXT] = "x";
    verify(!mod_status_line("classic-blade", out, sizeof out) && !out[0], "no line before a feature sets one");
    mod_status_set("classic-blade", UI_MODS_STATUS_NO_SAVE, NULL, 0);
    verify(!strcmp(line_of("classic-blade"), "No save loaded"), "the line in English");
    menu_language("zh-Hans");
    verify(!strcmp(line_of("classic-blade"), ui_text_in("zh-Hans", UI_MODS_STATUS_NO_SAVE)) &&
               strcmp(line_of("classic-blade"), ui_text_in("en", UI_MODS_STATUS_NO_SAVE)),
           "the same line in Simplified Chinese, once the menu is");
    menu_language("en");
    verify(!line_of("other-mod")[0], "another mod has no line");

    // a line belongs to the mod state it was set in: another save hides it until the feature sets it again
    loads = 2;
    verify(!mod_status_line("classic-blade", out, sizeof out) && !out[0], "another save loaded: the line is gone");
    mod_status_set("classic-blade", UI_MODS_STATE_PARTS, three, 2);   // "%d of %d parts on"
    verify(!strcmp(line_of("classic-blade"), "3 of 120 parts on"), "set again for the new save, with its numbers");
    mod_status_clear("classic-blade");
    verify(!line_of("classic-blade")[0], "cleared, the line is gone");
    mod_status_clear("classic-blade");   // twice is harmless

    // refused calls change nothing and say so in the log
    int before = logged;
    char long_id[80];
    memset(long_id, 'a', sizeof long_id - 1);
    long_id[sizeof long_id - 1] = 0;
    mod_status_set(long_id, UI_MODS_STATUS_NO_SAVE, NULL, 0);
    mod_status_set("", UI_MODS_STATUS_NO_SAVE, NULL, 0);
    mod_status_set(NULL, UI_MODS_STATUS_NO_SAVE, NULL, 0);
    mod_status_set("m", (UiTextId)UI_TEXT_COUNT, NULL, 0);
    mod_status_set("m", UI_MODS_STATUS_NO_SAVE, three, MOD_STATUS_ARGS + 1);
    mod_status_set("m", UI_MODS_STATUS_NO_SAVE, NULL, 1);
    verify(logged == before + 6, "each refused call is logged");
    verify(!line_of("m")[0] && count == 0, "a refused call sets nothing");
    long_id[64] = 0;   // 64 bytes, the longest a mods folder's name can be: taken
    mod_status_set(long_id, UI_MODS_STATE_PARTS, four, MOD_STATUS_ARGS);
    verify(logged == before + 6 && !strcmp(line_of(long_id), "1 of 2 parts on"), "a 64-byte id and four numbers are taken");
    mod_status_clear(long_id);

    // the table full: lines of an earlier state make room; with none left a new mod's line is refused
    char id[16];
    for (int i = 0; i < MOD_STATUS_MAX; i++) {
        snprintf(id, sizeof id, "mod%d", i);
        mod_status_set(id, UI_MODS_STATUS_NO_SAVE, NULL, 0);
    }
    before = logged;
    mod_status_set("late", UI_MODS_STATUS_NO_SAVE, NULL, 0);
    verify(logged == before + 1 && !line_of("late")[0], "full with this state's lines: a new mod's line is refused");
    mod_status_set("mod5", UI_MODS_STATE_PARTS, three, 2);
    verify(!strcmp(line_of("mod5"), "3 of 120 parts on"), "full, a mod with a line may still change it");
    loads = 3;
    mod_status_set("late", UI_MODS_STATUS_NO_SAVE, NULL, 0);
    verify(!strcmp(line_of("late"), "No save loaded") && count == MOD_STATUS_MAX,
           "another state: an old line makes room for the new one");
    char off[MOD_STATUS_TEXT];
    const int32_t rule[1] = {2};
    verify(!mod_status_rules_off("late", off, sizeof off) && !off[0], "a line about the save is not a fault");
    mod_status_set("late", UI_MODS_STATUS_RULES_LEFT_OUT_RULE, rule, 1);
    verify(mod_status_rules_off("late", off, sizeof off) && !strcmp(off, line_of("late")), "rules left out are one");
    verify(!lock_errors && !locked, "every lock taken is let go, never taken twice");

    if (!failures) printf("ok %d\n", checks);
    return failures;
}

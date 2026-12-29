// Exercise the real locale cache without loading a game or a graphics device.
#include <assert.h>
#include "ui_text.h"
#include "ui/font_face.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *setting = "", *system_lang = "en-US";
static unsigned version;
static int bad_match, bad_fixed;
static int font = 1, lookup = 1, requested;

unsigned cfg_version(void) { return version; }
const char *cfg_value(const char *name) {
    if (!strcmp(name, "XCX_MENU_LANG")) return setting;
    if (!strcmp(name, "XCX_MENU_FONT_FONTCONFIG")) return lookup ? "1" : "0";
    return "game";
}
const char *plat_ui_language(void) { return system_lang; }
const char *ov_language(void) { return "de"; }
int plat_font_path(const char *lang, char *out, size_t cap, int use_fc, int *face) {
    *face = 0;
    requested = use_fc;
    snprintf(out, cap, "%s", lang);
    return font;
}
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    (void)path;
    *size = 128;
    uint8_t *data = calloc(1, *size);
    if (!(requested ? bad_match : bad_fixed)) data[1] = 1;
    return data;
}
const char *cfg_get(const char *name) { return NULL; }
void rt_log(const char *fmt, ...) {}
static void check_lang(const char *value, const char *want) {
    if (!ui_text_defined(want, UI_MENU_TITLE)) want = "en";
    setting = value;
    version++;
    assert(!strcmp(menu_lang(), want));
    assert(!strcmp(menu_text(UI_MENU_TITLE), ui_text_in(want, UI_MENU_TITLE)));
    assert(!strcmp(ui_text(UI_SWKBD_CANCEL), "Abbrechen"));
}

static void check_faces(void) {
    // Single-face sfnt and a TTC with four offset entries. Only the headers are read here.
    unsigned char single[128] = {0, 1, 0, 0};
    unsigned char ttc[160] = {'t', 't', 'c', 'f', 0, 1, 0, 0, 0, 0, 0, 4,
                              0, 0, 0, 32, 0, 0, 0, 64, 0, 0, 0, 96, 0, 0, 0, 128};
    for (int i = 0; i < 4; i++) {
        assert(menu_font_face(single, sizeof single, i, 0) == 0);
        assert(menu_font_face(ttc, sizeof ttc, i, 1) == i);
    }
    ttc[11] = 2;
    assert(menu_font_face(ttc, sizeof ttc, 3, 1) == 1);
    assert(menu_font_face(ttc, sizeof ttc, 3, 2) == -1);
    assert(menu_font_face(ttc, sizeof ttc, 3, 65535) == -1);
    ttc[19] = 159;
    assert(menu_font_face(ttc, sizeof ttc, 3, 1) == -1);
    assert(menu_font_face(single, 4, 0, 0) == -1);
    single[1] = 0;
    assert(menu_font_face(single, sizeof single, 0, 0) == -1);
}

int main(void) {
    check_faces();
    static const char *const codes[] = {"en", "zh-Hans", "zh-Hant", "ja", "ko", "fr", "de", "it", "es", "nl", "pt"};
    for (size_t i = 0; i < sizeof codes / sizeof *codes; i++) {
        check_lang(codes[i], codes[i]);
        for (int id = 0; id < UI_TEXT_COUNT; id++) assert(ui_text_in(codes[i], id));   // never NULL, not even for a text without English
        for (int id = 0; id < UI_TEXT_COUNT; id++)
            if (ui_text_defined("en", id) && !ui_text_defined(codes[i], id))
                assert(ui_text_in(codes[i], id) == ui_text_in("en", id));
    }
    check_lang("zh-Hans", "zh-Hans");
    assert(!ui_text_defined("zh-Hans", UI_MENU_CONTINUE));
    assert(menu_text(UI_MENU_CONTINUE) == ui_text_in("en", UI_MENU_CONTINUE));
    system_lang = "zh_HK.UTF-8";
    check_lang("", "zh-Hant");
    check_lang("zh-Hans-TW", "zh-Hans");
    check_lang("ZH_hANT_CN", "zh-Hant");
    check_lang("zh-MO", "zh-Hant");
    check_lang("zh-CN-x-hant", "zh-Hans");
    check_lang("fr-CA", "fr");
    check_lang("es-419", "es");
    check_lang("pt_BR.UTF-8", "pt");
    check_lang("unknown", "en");
    check_lang("ru", "en");   // a setting from before Russian was removed
    check_lang("ja", "ja");
#ifndef _WIN32
    assert(requested);
    bad_match = 1;
    check_lang("ja", "ja");
    assert(!requested);   // invalid fontconfig result, usable fixed path
#endif
    bad_fixed = 1;
    check_lang("zh-TW", "en");
    check_lang("ja", "en");
    check_lang("ko", "en");
    bad_match = bad_fixed = 0;
    lookup = 0;
    check_lang("ja", "ja");
    assert(!requested);
    font = 0;
    check_lang("zh-TW", "en");
    check_lang("ko", "en");
    check_lang("ja", "en");
    check_lang("de", "de");
    return 0;
}

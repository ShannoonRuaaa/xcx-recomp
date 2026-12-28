// --probe-cfg: xcx.ini parsing, the environment override and a missing file (cfg.c). Needs no game files.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "frame_queue.h"
#include "gfx_wsys.h"
#include "host.h"
#include "input.h"
#include "input_map.h"
#include "low_memory.h"
#include "platform/platform.h"

static int fails;
#define CHECK(c, what) do { if (!(c)) { fails++; fprintf(stderr, "FAIL cfg: %s\n", what); } } while (0)
#define EQ(a, b) ((a) && !strcmp((a), (b)))

int probe_cfg(void) {
    char path[1024];
    if (!plat_exe_path(path, sizeof path)) return 1;
    char *cut = plat_last_sep(path);
    if (!cut) return 1;
    strcpy(cut + 1, "cfg-probe.ini");
    static const char ini[] =
        "\xEF\xBB\xBF# comment\r\n"
        "; another comment\r\n"
        "[frame rate]\r\n"
        "  fps60 = 0  \r\n"
        "Fps_Unlock=0\r\n"
        "[Display]\r\n"
        "GPU_name = \"My GPU 1\"\r\n"
        "XCX_Locale = de-DE\r\n"
        "lang =\r\n"
        "trace = a\r\n"
        "trace = b\r\n"
        "no_such_setting = 1\r\n"
        "no equals sign\r\n"
        "last = no newline at the end";
    plat_setenv("XCX_LOCALE", NULL);
    plat_setenv("XCX_FPS60", NULL);
    plat_setenv("XCX_FPS_UNLOCK", NULL);
    plat_setenv("XCX_CUTSCENE_30", NULL);
    CHECK(plat_file_write(path, ini, sizeof ini - 1), "write the probe ini");
    CHECK(cfg_load(path) == 1, "load the probe ini");
    CHECK(EQ(cfg_get("XCX_FPS60"), "0"), "value read, whitespace trimmed, lower-case key");
    CHECK(EQ(cfg_get("XCX_FPS_UNLOCK"), "0"), "key without spaces, mixed case");
    CHECK(EQ(cfg_get("XCX_GPU_NAME"), "My GPU 1"), "quoted value, section ignored");
    CHECK(EQ(cfg_get("XCX_LOCALE"), "de-DE"), "XCX_ prefix accepted in the file");
    CHECK(cfg_get("XCX_LANG") == NULL, "empty value is unset");
    CHECK(EQ(cfg_get("XCX_TRACE"), "b"), "later line wins");
    CHECK(cfg_get("XCX_CUTSCENE_30") == NULL, "absent key is NULL");
    CHECK(cfg_get("XCX_comment") == NULL, "comment is not a key");
    CHECK(EQ(cfg_get("XCX_NO_SUCH_SETTING"), "1"), "unknown key is still readable");
    plat_setenv("XCX_FPS60", "1");
    CHECK(EQ(cfg_get("XCX_FPS60"), "1"), "environment overrides the file");
    plat_setenv("XCX_FPS60", NULL);
    CHECK(EQ(cfg_get("XCX_FPS60"), "0"), "file value returns when the variable is removed");
    plat_file_delete(path);
    CHECK(cfg_load(path) == 0, "missing file is not an error");
    CHECK(cfg_get("XCX_FPS60") == NULL, "missing file leaves no keys");

    // cfg_set / cfg_save: only changed lines move, comments stay, a missing key goes under its section
    static const char before[] =
        "\xEF\xBB\xBF# my settings\r\n"
        "[frame rate]\r\n"
        "  FPS60 = 1\r\n"
        "; keep this\r\n"
        "\r\n"
        "[input]\r\n"
        "# Gamepad motion controls (0 = off) and vibration (0 = off).\r\n"
        "# motion = 1\r\n"
        "# rumble = 1\r\n"
        "rumble_curve = 0.6\r\n"
        "\r\n"
        "[files]\r\n"
        "romfs_mods = C:\\mods";
    static const char after[] =
        "\xEF\xBB\xBF# my settings\r\n"
        "[frame rate]\r\n"
        "  FPS60 = 0\r\n"
        "; keep this\r\n"
        "\r\n"
        "[input]\r\n"
        "# Gamepad motion controls (0 = off) and vibration (0 = off).\r\n"
        "# motion = 1\r\n"
        "motion = 0\r\n"
        "# rumble = 1\r\n"
        "rumble_curve = 0.6\r\n"
        "rumble_strength = 80\r\n"
        "\r\n"
        "[files]\r\n"
        "romfs_mods = C:\\mods\r\n"
        "\r\n"
        "[audio]\r\n"
        "volume = 40\r\n";
    plat_setenv("XCX_MOTION", NULL);
    plat_setenv("XCX_VOLUME", NULL);
    plat_setenv("XCX_RUMBLE_STRENGTH", NULL);
    CHECK(plat_file_write(path, before, sizeof before - 1), "write the save ini");
    CHECK(cfg_load(path) == 1, "load the save ini");
    unsigned v0 = cfg_version();
    cfg_set("XCX_FPS60", "0");
    cfg_set("XCX_MOTION", "0");
    cfg_set("XCX_RUMBLE_STRENGTH", "80");
    cfg_set("XCX_VOLUME", "40");
    CHECK(cfg_version() == v0 + 4, "cfg_set bumps the version");
    CHECK(EQ(cfg_get("XCX_FPS60"), "0") && EQ(cfg_get("XCX_VOLUME"), "40"), "cfg_set values are read back at once");
    CHECK(cfg_save_to(path) == 1, "cfg_save_to writes");
    uint64_t got_n = 0;
    uint8_t *got = plat_file_read(path, &got_n);
    CHECK(got && got_n == sizeof after - 1 && !memcmp(got, after, got_n),
          "saved file: changed line replaced, comments kept, missing keys under their sections");
    if (got && (got_n != sizeof after - 1 || memcmp(got, after, got_n))) fprintf(stderr, "---- saved:\n%s\n----\n", got);
    free(got);
    CHECK(cfg_save_to(path) == 1, "a save with nothing changed");
    got = plat_file_read(path, &got_n);
    CHECK(got && got_n == sizeof after - 1 && !memcmp(got, after, got_n), "a save with nothing changed keeps the file");
    free(got);
    CHECK(cfg_load(path) == 1 && EQ(cfg_get("XCX_FPS60"), "0") && EQ(cfg_get("XCX_MOTION"), "0") &&
          EQ(cfg_get("XCX_RUMBLE_STRENGTH"), "80") && EQ(cfg_get("XCX_VOLUME"), "40") &&
          EQ(cfg_get("XCX_ROMFS_MODS"), "C:\\mods"), "the saved file reads back");
    const char *held = cfg_get("XCX_VOLUME");
    plat_setenv("XCX_VOLUME", "70");
    cfg_set("XCX_VOLUME", "90");
    CHECK(cfg_from_env("XCX_VOLUME") && EQ(cfg_get("XCX_VOLUME"), "70"), "environment wins over cfg_set");
    CHECK(EQ(held, "40"), "a pointer cfg_get handed out stays valid after cfg_set");
    plat_setenv("XCX_VOLUME", NULL);
    CHECK(!cfg_from_env("XCX_VOLUME") && EQ(cfg_get("XCX_VOLUME"), "90"), "cfg_set value returns without the variable");
    plat_file_delete(path);
    CHECK(cfg_save_to(path) == 1, "cfg_save_to creates a missing file");
    got = plat_file_read(path, &got_n);
    CHECK(got && !strcmp((const char *)got, "[audio]\nvolume = 90\n"), "new file: the section and the key");
    free(got);

    // a file laid out in the older example (graphics rows in [display], voices in [language]) keeps its layout: a
    // missing key goes after its commented example line wherever it is; without one, under its section today
    static const char old_layout[] =
        "[display]\n"
        "# grass_distance = 1\n"
        "fullscreen = 1\n"
        "[language]\n"
        "# voice_lang = ja\n";
    static const char old_after[] =
        "[display]\n"
        "# grass_distance = 1\n"
        "grass_distance = 2\n"
        "fullscreen = 1\n"
        "[language]\n"
        "# voice_lang = ja\n"
        "voice_lang = en\n"
        "\n"
        "[graphics]\n"
        "aniso = 16\n";
    plat_setenv("XCX_GRASS_DISTANCE", NULL);
    plat_setenv("XCX_VOICE_LANG", NULL);
    plat_setenv("XCX_ANISO", NULL);
    CHECK(plat_file_write(path, old_layout, sizeof old_layout - 1) && cfg_load(path) == 1, "load an old-layout ini");
    cfg_set("XCX_GRASS_DISTANCE", "2");
    cfg_set("XCX_VOICE_LANG", "en");
    cfg_set("XCX_ANISO", "16");
    CHECK(cfg_save_to(path) == 1, "save the old-layout ini");
    got = plat_file_read(path, &got_n);
    CHECK(got && got_n == sizeof old_after - 1 && !memcmp(got, old_after, got_n),
          "old layout: keys after their examples in the old sections, a key without one in its new section");
    if (got && (got_n != sizeof old_after - 1 || memcmp(got, old_after, got_n)))
        fprintf(stderr, "---- saved:\n%s\n----\n", got);
    free(got);
    // an example line in the key's own section wins over one elsewhere in the file
    static const char both[] = "[display]\n# aniso = 0\n[graphics]\n# aniso = 0\n";
    static const char both_after[] = "[display]\n# aniso = 0\n[graphics]\n# aniso = 0\naniso = 8\n";
    CHECK(plat_file_write(path, both, sizeof both - 1) && cfg_load(path) == 1, "load an ini with two example lines");
    cfg_set("XCX_ANISO", "8");
    CHECK(cfg_save_to(path) == 1, "save the ini with two example lines");
    got = plat_file_read(path, &got_n);
    CHECK(got && got_n == sizeof both_after - 1 && !memcmp(got, both_after, got_n),
          "two example lines: the key goes after the one in its own section");
    free(got);
    plat_file_delete(path);

    plat_setenv("XCX_FRAME_QUEUE", NULL);
    CHECK(frame_reuse_time(100, 16) == 116, "default pacing waits an extra display period");
    cfg_set("XCX_FRAME_QUEUE", "1");
    CHECK(frame_reuse_time(100, 16) == 100, "queue allows reuse at the presentation slot");
    cfg_set("XCX_FRAME_QUEUE", "0");
    CHECK(frame_reuse_time(100, 16) == 116, "disabling the queue restores the wait live");
    CHECK(frame_reuse_time(100, 0) == 100, "no extra wait without a display period");

    // Defaults table: the menu's "default" marks and Reset
    const CfgMeta *m = cfg_meta("FPS_UNLOCK");
    CHECK(m && EQ(m->def, "1") && !m->live, "meta: fps_unlock defaults to 1 and needs a restart");
    m = cfg_meta("ASYNC_PREEMPT");
    CHECK(m && EQ(m->values, "0|1|2") && !m->live, "meta: async_preempt takes 0|1|2 and needs a restart");
    m = cfg_meta("STICK_DEADZONE_L");
    CHECK(m && EQ(m->def, "7.63") && EQ(m->values, "0..50") && m->live, "meta: stick deadzone is 7.63 by default, 0..50, live");
    m = cfg_meta("STICK_DEADZONE_SHAPE");
    CHECK(m && EQ(m->def, "axis") && EQ(m->values, "axis|round") && m->live, "meta: deadzone shape is per axis by default, live");
    m = cfg_meta("STICK_CENTER_R");
    CHECK(m && EQ(m->def, "") && m->live, "meta: stick center has no default and is live");
    m = cfg_meta("GRASS_DISTANCE");
    CHECK(m && EQ(m->def, "1") && EQ(m->values, "1|1.5|2|3") && m->live, "meta: grass distance is 1 by default, up to 3, live");
    m = cfg_meta("GRASS_FAR");
    CHECK(m && EQ(m->def, "full") && EQ(m->values, "full|lighter") && m->live, "meta: far grass is full by default, live");
    m = cfg_meta("OBJECT_LOD_RANGE");
    CHECK(m && EQ(m->def, "0") && !strncmp(m->values, "0|10|", 5) && strstr(m->values, "|1000") && m->live,
          "meta: object lod range is 0 by default, up to 1000, live");
    m = cfg_meta("OBJECT_LOD_MODE");
    CHECK(m && EQ(m->def, "auto") && EQ(m->values, "auto|fixed") && m->live, "meta: object lod mode is auto by default, live");
    m = cfg_meta("CROWD_DISTANCE");
    CHECK(m && EQ(m->def, "1") && EQ(m->values, "1|1.5|2|3|4") && m->live, "meta: crowd distance is 1 by default, up to 4, live");
    m = cfg_meta("xcx_vk_present");
    CHECK(m && EQ(m->key, "VK_PRESENT") && EQ(m->values, "mailbox|fifo|immediate") && m->live,
          "meta: prefix and case are accepted");
    m = cfg_meta("RUMBLE_STRENGTH");
    CHECK(m && EQ(m->def, "130") && EQ(m->values, "0..300"), "meta: rumble strength 130 in 0..300");
    m = cfg_meta("ANISO");
    CHECK(m && EQ(m->def, "0") && EQ(m->values, "0|2|4|8|16") && m->live,
          "meta: the game's anisotropy is the live default");
    m = cfg_meta("PERF_OVERLAY");
    CHECK(m && EQ(m->def, "off") && EQ(m->values, "off|fps|full") && m->live, "meta: perf_overlay is live, off by default");
    m = cfg_meta("PERF_OVERLAY_SCALE");
    CHECK(m && EQ(m->def, "100") && EQ(m->values, "50..125") && m->live,
          "meta: perf_overlay_scale is live, 100 percent by default");
    m = cfg_meta("VOICE_LANG");
    CHECK(m && EQ(m->def, "") && EQ(m->values, "ja|en") && m->live, "meta: voice_lang is automatic (unset) by default, ja|en, live");
    m = cfg_meta("DAY_LENGTH");   // day_length.c: 24 real minutes is the game's own day
    CHECK(m && EQ(m->def, "24") && EQ(m->values, "0..1440") && m->live, "meta: day_length is 24 by default, 0..1440, live");
    m = cfg_meta("AO");
    CHECK(m && EQ(m->def, "original") && EQ(m->values, "original|light|medium|strong|ray") && m->live,
          "ambient occlusion keeps the original default and offers live screen-space rays");
    m = cfg_meta("DAWN_DUSK");   // dawn_dusk.c: original is the game's own light
    CHECK(m && EQ(m->def, "original") && EQ(m->values, "original|smoothed|extended") && m->live,
          "meta: dawn_dusk is original by default, original|smoothed|extended, live");
    m = cfg_meta("DARK_NIGHTS");
    CHECK(m && EQ(m->def, "original") && EQ(m->values, "original|darker|darkest") && m->live,
          "meta: dark_nights is original by default, original|darker|darkest, live");
    m = cfg_meta("BATTLE_RESULTS");   // battle_results.c
    CHECK(m && EQ(m->def, "original") && EQ(m->values, "original|streamlined") && m->live,
          "meta: battle_results is original by default, original|streamlined, live");
    m = cfg_meta("BATTLE_SPOILS");   // battle_spoils.c
    CHECK(m && EQ(m->def, "original") && EQ(m->values, "original|streamlined") && m->live,
          "meta: battle_spoils is original by default, original|streamlined, live");
    // the display mode: the menu's Window, Borderless and Fullscreen; 0 and 1 of older files keep their meaning
    m = cfg_meta("FULLSCREEN");
    CHECK(m && EQ(m->def, "0") && EQ(m->values, "0|borderless|1") && m->live, "meta: fullscreen takes 0|borderless|1");
    {
        char keep[64];
        int had = plat_getenv("XCX_FULLSCREEN", keep, sizeof keep);
        static const struct { const char *v, *back; int mode; } modes[] = {
            {"0", "0", GFX_WINDOWED}, {"borderless", "borderless", GFX_BORDERLESS}, {"1", "1", GFX_FULLSCREEN},
            {"yes", "1", GFX_FULLSCREEN}};
        int ok = 1;
        for (size_t i = 0; i < sizeof modes / sizeof *modes; i++) {
            plat_setenv("XCX_FULLSCREEN", modes[i].v);
            ok &= gfx_cfg_window_mode() == modes[i].mode && EQ(gfx_window_mode_value(modes[i].mode), modes[i].back);
        }
        plat_setenv("XCX_FULLSCREEN", had ? keep : NULL);
        CHECK(ok, "window mode: 0 window, borderless, 1 and other values fullscreen, each written back as the menu does");
    }
    CHECK(cfg_meta("BIND_A") == NULL && cfg_meta("FPS_COUNTER") == NULL && cfg_meta("NO_SUCH") == NULL,
          "meta: keys the menu does not show are NULL");

    // cfg_reset: the key's active lines leave xcx.ini, the commented example stays
    static const char rbase[] = "[audio]\n# volume = 100\n[input]\nmotion = 0\n";
    static const char *const vol[] = {"VOLUME"};
    plat_setenv("XCX_VOLUME", NULL);
    CHECK(plat_file_write(path, rbase, sizeof rbase - 1), "write the reset ini");
    CHECK(cfg_load(path) == 1, "load the reset ini");
    cfg_set("XCX_VOLUME", "40");
    CHECK(cfg_save_to(path) == 1 && cfg_last_save_ok(), "reset: volume saved");
    got = plat_file_read(path, &got_n);
    CHECK(got && strstr((const char *)got, "\nvolume = 40\n"), "reset: the active line is in the file");
    free(got);
    unsigned v1 = cfg_version();
    CHECK(cfg_reset(vol, 1) == 1, "reset: one key reset");
    CHECK(cfg_version() > v1 && cfg_get("XCX_VOLUME") == NULL, "reset: the value is gone in memory, the version moved");
    CHECK(cfg_reset(vol, 1) == 0, "reset: a key already reset counts 0");
    CHECK(cfg_save_to(path) == 1, "reset: save");
    got = plat_file_read(path, &got_n);
    CHECK(got && got_n == sizeof rbase - 1 && !memcmp(got, rbase, got_n) && strstr((const char *)got, "# volume = 100"),
          "reset: no active volume line, the commented example and the other keys stay");
    if (got && (got_n != sizeof rbase - 1 || memcmp(got, rbase, got_n))) fprintf(stderr, "---- saved:\n%s\n----\n", got);
    free(got);
    cfg_set("XCX_VOLUME", "55");
    CHECK(cfg_reset(vol, 1) == 1 && cfg_get("XCX_VOLUME") == NULL, "reset: a value set after a save resets too");
    cfg_set("XCX_VOLUME", "60");
    CHECK(cfg_save_to(path) == 1 && EQ(cfg_get("XCX_VOLUME"), "60"), "reset then set before the save: the set wins");
    got = plat_file_read(path, &got_n);
    CHECK(got && strstr((const char *)got, "\nvolume = 60\n"), "reset then set: the new line is written");
    free(got);

    // an active line with an empty value has no entry in memory; Reset still removes it from the file
    static const char rempty[] = "[audio]\n# volume = 100\nvolume =\n[input]\nmotion = 0\n";
    CHECK(plat_file_write(path, rempty, sizeof rempty - 1) && cfg_load(path) == 1 && cfg_get("XCX_VOLUME") == NULL,
          "reset: load an ini with an empty value");
    CHECK(cfg_reset(vol, 1) == 0 && cfg_save_to(path) == 1, "reset: an empty-valued key saves");
    got = plat_file_read(path, &got_n);
    CHECK(got && got_n == sizeof rbase - 1 && !memcmp(got, rbase, got_n), "reset: the empty-valued line is gone");
    free(got);
    cfg_set("XCX_VOLUME", "60");
    CHECK(cfg_save_to(path) == 1, "reset: volume 60 again for the environment case");

    // a key the environment sets is skipped and keeps its file line
    CHECK(cfg_load(path) == 1 && EQ(cfg_get("XCX_VOLUME"), "60"), "reset: reload");
    plat_setenv("XCX_VOLUME", "70");
    CHECK(cfg_reset(vol, 1) == 0, "reset: an environment-set key is skipped");
    plat_setenv("XCX_VOLUME", NULL);
    CHECK(EQ(cfg_get("XCX_VOLUME"), "60"), "reset: the skipped key keeps its value");
    CHECK(cfg_save_to(path) == 1, "reset: save after a skip");
    got = plat_file_read(path, &got_n);
    CHECK(got && strstr((const char *)got, "\nvolume = 60\n"), "reset: the skipped key keeps its file line");
    free(got);

    // a failed save: the call fails, cfg_last_save_ok says so, the value stays set and a later save works
    CHECK(cfg_last_save_ok() == 1, "save status: ok after a good save");
    cfg_set("XCX_VOLUME", "20");
    char bad[1100];
    snprintf(bad, sizeof bad, "%s", path);
    strcpy(plat_last_sep(bad) + 1, "no-such-dir/cfg-probe.ini");
    CHECK(cfg_save_to(bad) == 0 && cfg_last_save_ok() == 0 && EQ(cfg_get("XCX_VOLUME"), "20"),
          "save status: an unwritable path fails, the value stays");
    cfg_set("XCX_VOLUME", "21");
    CHECK(plat_file_write(path, rbase, sizeof rbase - 1), "write the read-only ini");
    CHECK(plat_file_set_readonly(path, 1), "set the file read-only");
    CHECK(cfg_save_to(path) == 0 && cfg_last_save_ok() == 0 && EQ(cfg_get("XCX_VOLUME"), "21"),
          "save status: a read-only file fails, cfg_get returns the new value");
    plat_file_set_readonly(path, 0);
    CHECK(cfg_save_to(path) == 1 && cfg_last_save_ok() == 1, "save status: the retry after the failure works");
    got = plat_file_read(path, &got_n);
    CHECK(got && strstr((const char *)got, "\nvolume = 21\n"), "save status: the retried save wrote the value");
    free(got);
    plat_file_delete(path);
    cfg_load(path);
    CHECK(rumble_motor(0, 0.6f, 1.3f) == 0 && rumble_motor(0.5f, 0.6f, 0) == 0, "rumble: zero amplitude or strength is silent");
    CHECK(rumble_motor(1, 0.6f, 3) == 65535 && rumble_motor(5, 1, 1) == 65535, "rumble: saturates at 65535");
    CHECK(rumble_motor(0.25f, 1, 1) > 16000 && rumble_motor(0.25f, 1, 1) < 16800, "rumble: curve 1, strength 100% is linear");
    CHECK(rumble_motor(0.1f, 0.6f, 1.3f) > rumble_motor(0.1f, 1, 1.3f), "rumble: curve lifts weak values");
    CHECK(rumble_motor(0.3f, 0.6f, 1.3f) > rumble_motor(0.3f, 0.6f, 1), "rumble: strength scales");
    // Keyboard and mouse bindings (input_map.c)
    uint8_t dn[KEY_COUNT] = {0};
    int32_t st[2];
    CHECK(input_map_buttons(dn) == 0, "keys: nothing held, no buttons");
    dn[KEY_MOUSE_L] = 1;
    CHECK(input_map_buttons(dn) == 1ull << B_A, "keys: left mouse button is A");
    dn[KEY_LCTRL] = dn[KEY_Z] = 1;
    CHECK(input_map_buttons(dn) == (1ull << B_A | 1ull << B_ZL), "keys: Left Ctrl and Z both press ZL");
    memset(dn, 0, sizeof dn);
    dn[KEY_SPACE] = dn[KEY_TAB] = dn[KEY_T] = dn[KEY_LSHIFT] = dn[KEY_3] = 1;
    CHECK(input_map_buttons(dn) == (1ull << B_ZR | 1ull << B_PLUS | 1ull << B_MINUS | 1ull << B_STICK_L | 1ull << B_RIGHT),
          "keys: Space ZR, Tab Plus, T Minus, Left Shift stick click, 3 D-pad right");
    memset(dn, 0, sizeof dn);
    dn[KEY_W] = 1;
    input_map_stick(dn, 0, st);
    CHECK(st[0] == 0 && st[1] == 32767, "keys: W is left stick up");
    dn[KEY_A] = 1;
    input_map_stick(dn, 0, st);
    CHECK(st[0] == -23170 && st[1] == 23170, "keys: W A is a diagonal on the unit circle");
    input_walk_configure("lalt", 0.51);
    dn[KEY_LALT] = dn[KEY_LEFT] = 1;
    input_map_stick(dn, 0, st);
    CHECK(st[0] == -11817 && st[1] == 11817, "walk: diagonal has the same movement scale");
    input_map_stick(dn, 1, st);
    CHECK(st[0] == -32767 && !st[1], "walk: camera stays at full speed");
    dn[KEY_A] = dn[KEY_LEFT] = 0;
    input_walk_configure("lalt", 0.25);
    input_map_stick(dn, 0, st);
    CHECK(!st[0] && st[1] == 8192, "walk: live scale change");
    input_walk_configure("lalt", 1.5);
    input_map_stick(dn, 0, st);
    CHECK(st[1] == 16711, "walk: invalid scale uses the default");
    dn[KEY_LALT] = 0;
    input_map_stick(dn, 0, st);
    CHECK(st[1] == 32767, "walk: releasing the modifier restores full movement");
    input_walk_configure("none", 0.51);
    dn[KEY_W] = dn[KEY_A] = dn[KEY_S] = 1;
    dn[KEY_D] = 1;
    input_map_stick(dn, 0, st);
    CHECK(st[0] == 0 && st[1] == 0, "keys: opposite keys cancel");
    memset(dn, 0, sizeof dn);
    dn[KEY_LEFT] = 1;
    input_map_stick(dn, 1, st);
    CHECK(st[0] == -32767 && st[1] == 0, "keys: left arrow is right stick left");
    input_map_stick(dn, 0, st);
    CHECK(st[0] == 0 && st[1] == 0, "keys: arrows leave the left stick alone");
    input_mouse_stick(30, 0, 1.0 / 60, 1, st);
    CHECK(st[0] == 32767 * 1800 / 3000 && st[1] == 0, "mouse: 30 counts in 1/60 s is 60% right");
    input_mouse_stick(0, -10, 1.0 / 60, 1, st);
    CHECK(st[0] == 0 && st[1] > 0, "mouse: moving up is stick up");
    input_mouse_stick(30, 0, 1.0 / 30, 1, st);
    CHECK(st[0] == 32767 * 900 / 3000, "mouse: the same counts over twice the time are half the deflection");
    input_mouse_stick(15, 0, 1.0 / 60, 2, st);
    CHECK(st[0] == 32767 * 1800 / 3000, "mouse: doubling sensitivity halves the counts needed (15 counts at 2 = 30 at 1)");
    input_mouse_stick(1000, 1000, 1.0 / 60, 1, st);
    CHECK((int64_t)st[0] * st[0] + (int64_t)st[1] * st[1] <= 32768ll * 32768, "mouse: clamped to the unit circle");
    input_mouse_stick(30, 0, 1.0 / 60, 0, st);
    CHECK(st[0] == 0 && st[1] == 0, "mouse: sensitivity 0 is off");
    // Gamepad sticks (input_map.c). Per axis at 7.63 % with no offset is the runtime's original cut, raw value for value.
    {
        static const int32_t raw[] = {-32768, -32767, -20000, -2501, -2500, -2499, -1, 0, 1, 2499, 2500, 2501, 20000, 32767};
        int same = 1;
        for (unsigned i = 0; i < sizeof raw / sizeof *raw; i++)
            for (unsigned j = 0; j < sizeof raw / sizeof *raw; j++) {
                int32_t ox = raw[i] < -32767 ? -32767 : raw[i], oy = raw[j] < -32767 ? -32767 : raw[j];
                ox = ox > -2500 && ox < 2500 ? 0 : ox;
                oy = oy > -2500 && oy < 2500 ? 0 : -oy;
                input_stick_shape(raw[i], raw[j], 0, 0, 0.0763f, 0, st);
                same &= st[0] == ox && st[1] == oy;
            }
        CHECK(same, "stick: per axis at the default is the original cut (|axis| < 2500 is 0, the rest unchanged)");
    }
    input_stick_shape(3000, 30000, 3000, 0, 0.0763f, 0, st);
    CHECK(st[0] == 0 && st[1] == -30000, "stick: per axis, a calibrated center takes the offset off that axis only");
    input_stick_shape(32767, 0, 3000, 0, 0.0763f, 0, st);
    CHECK(st[0] == 32767, "stick: per axis, with a center offset the near edge still reaches full deflection");
    input_stick_shape(2400, 0, 0, 0, 0.0763f, 1, st);
    CHECK(st[0] == 0 && st[1] == 0, "stick: round, inside the deadzone is center");
    input_stick_shape(2000, 2000, 0, 0, 0.0763f, 1, st);
    CHECK(st[0] > 0 && st[1] < 0, "stick: round (each axis under the deadzone, the length past it, moves)");
    input_stick_shape(2000, 2000, 0, 0, 0.0763f, 0, st);
    CHECK(st[0] == 0 && st[1] == 0, "stick: per axis, the same diagonal is center");
    input_stick_shape(32767, 0, 0, 0, 0.0763f, 1, st);
    CHECK(st[0] == 32767 && st[1] == 0, "stick: round, the edge is still full deflection");
    input_stick_shape(0, -32768, 0, 0, 0.0763f, 1, st);
    CHECK(st[0] == 0 && st[1] == 32767, "stick: round, SDL up (negative y) is stick up");
    input_stick_shape(2700, 0, 0, 0, 0.0763f, 1, st);
    CHECK(st[0] > 0 && st[0] < 1000, "stick: round, just past the deadzone starts small, not at the deadzone's size");
    input_stick_shape(3000, -1000, 3000, -1000, 0.0763f, 1, st);
    CHECK(st[0] == 0 && st[1] == 0, "stick: round, resting at the calibrated center is center");
    input_stick_shape(32767, 0, 3000, 0, 0.0763f, 1, st);
    CHECK(st[0] == 32767, "stick: round, with a center offset the near edge still reaches full deflection");
    input_stick_shape(100, 0, 0, 0, 0, 1, st);
    CHECK(st[0] == 100, "stick: deadzone 0 passes the stick through");
    int32_t cx, cy;
    CHECK(input_stick_center_parse(" 1200 , -300 ", &cx, &cy) && cx == 1200 && cy == -300, "stick center: x,y parses");
    CHECK(!input_stick_center_parse("1,2,3", &cx, &cy) && cx == 0 && cy == 0, "stick center: a bad value is no offset");
    CHECK(input_stick_center_parse("99999,-99999", &cx, &cy) && cx == INPUT_STICK_CENTER_MAX && cy == -INPUT_STICK_CENTER_MAX &&
              INPUT_STICK_CENTER_MAX == 16384, "stick center: clamped to 16384");
    // Gamepad layouts (input_map.c)
    CHECK(input_pad_layout_pick("auto", 1) == PAD_LAYOUT_NINTENDO && input_pad_layout_pick(NULL, 0) == PAD_LAYOUT_XBOX,
          "pad layout: automatic is Nintendo for an east button labelled A, Xbox otherwise");
    CHECK(input_pad_layout_pick("Xbox", 1) == PAD_LAYOUT_XBOX && input_pad_layout_pick("nintendo", 0) == PAD_LAYOUT_NINTENDO,
          "pad layout: a set layout wins over the labels");
    uint8_t pd[PAD_COUNT] = {0};
    pd[PAD_SOUTH] = pd[PAD_NORTH] = 1;
    CHECK(input_map_pad_buttons(pd, PAD_LAYOUT_NINTENDO) == (1ull << B_B | 1ull << B_X) &&
          input_map_pad_buttons(pd, PAD_LAYOUT_XBOX) == (1ull << B_A | 1ull << B_Y),
          "pad layout: south and north are B and X by position, A and Y on Xbox");
    pd[PAD_SOUTH] = pd[PAD_NORTH] = 0;
    pd[PAD_START] = pd[PAD_ZR] = 1;
    CHECK(input_map_pad_buttons(pd, PAD_LAYOUT_XBOX) == (1ull << B_PLUS | 1ull << B_ZR), "pad layout: Xbox keeps the other buttons");
    CHECK(input_map_bind("A", "pad:west") && input_map_pad_buttons((uint8_t[PAD_COUNT]){[PAD_WEST] = 1}, PAD_LAYOUT_XBOX) ==
                                                 (1ull << B_A | 1ull << B_X),
          "pad layout: a bind line adds its physical button in every layout");
    CHECK(input_map_pad_buttons((uint8_t[PAD_COUNT]){[PAD_SOUTH] = 1}, PAD_LAYOUT_XBOX) == 0,
          "pad layout: a bind line replaces the layout's own button");
    input_map_reset();
    // Bind lines for stick directions and default parts; the remapping rows' edits (input_map.c)
    memset(dn, 0, sizeof dn);
    dn[KEY_I] = 1;
    CHECK(input_map_bind("LSTICK_UP", "key:i, pad:south") == 1, "bind: a stick direction takes keys, skips pad entries");
    input_map_stick(dn, 0, st);
    CHECK(st[1] == 32767, "bind: I moves forward after bind_LSTICK_UP = key:i");
    dn[KEY_I] = 0, dn[KEY_W] = 1;
    input_map_stick(dn, 0, st);
    CHECK(st[1] == 0, "bind: W no longer moves forward");
    CHECK(input_map_bind("A", "key:default, pad:north") == 1, "bind: key:default with a pad entry");
    memset(dn, 0, sizeof dn);
    dn[KEY_E] = 1;
    CHECK(input_map_buttons(dn) == 1ull << B_A &&
              input_map_pad_buttons((uint8_t[PAD_COUNT]){[PAD_NORTH] = 1}, PAD_LAYOUT_XBOX) == (1ull << B_A | 1ull << B_Y),
          "bind: key:default keeps E, pad:north adds the top button in every layout");
    CHECK(input_map_bind("B", "key:j, pad:default") == 1 &&
              input_map_pad_buttons((uint8_t[PAD_COUNT]){[PAD_EAST] = 1}, PAD_LAYOUT_XBOX) == 1ull << B_B &&
              input_map_pad_buttons((uint8_t[PAD_COUNT]){[PAD_SOUTH] = 1}, PAD_LAYOUT_NINTENDO) == 1ull << B_B,
          "bind: pad:default keeps each layout's own button");
    input_map_reset();
    InputMap mp = input_map;
    char line[256];
    input_map_line(&mp, B_ZR, line, sizeof line);
    CHECK(!line[0], "edit: an action at its defaults needs no line");
    CHECK(input_map_set_key(&mp, B_A, 0, KEY_SPACE) == B_ZR, "edit: Space taken from ZR");
    input_map_line(&mp, B_A, line, sizeof line);
    CHECK(!strcmp(line, "key:space, key:mouse_l, pad:default"), "edit: A's line has Space in place of E");
    input_map_line(&mp, B_ZR, line, sizeof line);
    CHECK(!strcmp(line, "key:x, pad:default"), "edit: ZR keeps X");
    CHECK(input_map_set_key(&mp, B_ZL, 1, KEY_NONE) == -1, "edit: clearing a key takes from no one");
    uint8_t ks[8];
    CHECK(input_map_keys_of(&mp, B_ZL, ks, 8) == 1 && ks[0] == KEY_LCTRL, "edit: ZL keeps its first key only");
    mp = input_map;
    CHECK(input_map_set_pad(&mp, B_X, PAD_LAYOUT_XBOX, PAD_SOUTH) == B_A, "edit: south swaps X with A (Xbox layout)");
    uint8_t ps[8];
    CHECK(input_map_pads_of(&mp, B_A, PAD_LAYOUT_XBOX, ps, 8) == 1 && ps[0] == PAD_WEST, "edit: A takes X's west button");
    CHECK(input_map_pads_of(&mp, B_A, PAD_LAYOUT_NINTENDO, ps, 8) == 1 && ps[0] == PAD_WEST &&
              input_map_pads_of(&mp, B_B, PAD_LAYOUT_NINTENDO, ps, 8) == 1 && ps[0] == PAD_EAST,
          "edit: the face buttons are pinned in every layout after a gamepad edit");
    input_map_line(&mp, B_X, line, sizeof line);
    CHECK(!strcmp(line, "key:default, pad:south"), "edit: X's line is key:default, pad:south");
    input_map_set_pad(&mp, B_X, PAD_LAYOUT_XBOX, PAD_WEST);   // and back
    input_map_line(&mp, B_A, line, sizeof line);
    CHECK(!line[0] && input_map_pads_of(&mp, B_A, PAD_LAYOUT_NINTENDO, ps, 8) == 1 && ps[0] == PAD_EAST,
          "edit: swapping back restores every layout's defaults");
    mp = input_map;
    input_map_set_key(&mp, B_SL_UP, 0, KEY_NONE);
    input_map_line(&mp, B_SL_UP, line, sizeof line);
    CHECK(!strcmp(line, "none"), "edit: a stick direction without keys is none");
    // defaults live in the CfgMeta table: cfg_value and the typed accessors fall back to it
    cfg_load("cfg-probe-missing.ini");
    plat_setenv("XCX_FPS_UNLOCK", NULL);
    plat_setenv("XCX_MOUSE_SENS", NULL);
    plat_setenv("XCX_FREE_CORES", NULL);
    CHECK(cfg_bool("XCX_FPS_UNLOCK") == 1, "default: unset FPS_UNLOCK is on");
    plat_setenv("XCX_ANISO", NULL);
    CHECK(cfg_int("XCX_ANISO") == 0, "default: the game's anisotropy is kept");
    plat_setenv("XCX_ANISO", "0");
    CHECK(cfg_int("XCX_ANISO") == 0, "anisotropy: 0 keeps the game's values");
    plat_setenv("XCX_ANISO", "8");
    CHECK(cfg_int("XCX_ANISO") == 8, "anisotropy: a level of 8");
    plat_setenv("XCX_ANISO", "not-a-number");
    CHECK(cfg_int("XCX_ANISO") == 0, "anisotropy: invalid input falls back to the default");
    plat_setenv("XCX_ANISO", NULL);
    CHECK(EQ(cfg_value("XCX_VK_PRESENT"), "mailbox") && cfg_int("XCX_SPLIT_DRAWS") == 64, "default: text and integer");
    plat_setenv("XCX_MOUSE_SENS", "2.5");
    CHECK(cfg_double("XCX_MOUSE_SENS") == 2.5, "double: the environment value");
    plat_setenv("XCX_MOUSE_SENS", "fast");
    CHECK(cfg_double("XCX_MOUSE_SENS") == 1.0, "double: a value that does not parse gives the default");
    plat_setenv("XCX_MOUSE_SENS", NULL);
    cfg_set("XCX_MOUSE_SENS", "3");
    CHECK(cfg_double("XCX_MOUSE_SENS") == 3.0 && cfg_int("XCX_MOUSE_SENS") == 3, "a cfg_set value beats the default");
    CHECK(cfg_bool("XCX_FREE_CORES") == 0, "free_cores unset: off");
    plat_setenv("XCX_FREE_CORES", "0");
    CHECK(cfg_bool("XCX_FREE_CORES") == 0, "free_cores 0 gives the same as unset");
    plat_setenv("XCX_FREE_CORES", "1");
    CHECK(cfg_bool("XCX_FREE_CORES") == 1, "free_cores 1: on");
    plat_setenv("XCX_FREE_CORES", NULL);
    cfg_load("cfg-probe-missing.ini");
    // Exercise with both --set low_memory=1 and the default. The profile never replaces explicit choices.
    const CfgMeta *low = cfg_meta("LOW_MEMORY");
    CHECK(low && !low->live && EQ(low->def, "0"), "low memory: opt in at startup");
    plat_setenv("XCX_PREWARM_XLATE", NULL);
    plat_setenv("XCX_VRAM_HEADROOM", NULL);
    const char *keys[] = {"XCX_VMA_BLOCK_MIB", "XCX_TEX_VRAM_PRESSURE"};
    const char *defaults[] = {"16", "75"};
    const int n_keys = (int)(sizeof keys / sizeof *keys);
    if (cfg_low_memory()) {
        for (int i = 0; i < n_keys; i++) {
            plat_setenv(keys[i], NULL);
            CHECK(EQ(cfg_get(keys[i]), defaults[i]), "low memory supplies missing settings");
            plat_setenv(keys[i], "0");
            CHECK(EQ(cfg_get(keys[i]), "0"), "explicit zero takes precedence over low memory");
            plat_setenv(keys[i], NULL);
        }
        CHECK(EQ(cfg_get("XCX_PREWARM_XLATE"), "1"), "low memory: one translation worker");
        CHECK(EQ(cfg_get("XCX_VRAM_HEADROOM"), "0"), "low memory: no spare Vulkan blocks");
    } else {
        CHECK(!cfg_get("XCX_PREWARM_XLATE") && !cfg_get("XCX_VRAM_HEADROOM"), "default: automatic worker and block policy");
    }
    cfg_set("XCX_PREWARM_XLATE", "3");
    CHECK(EQ(cfg_get("XCX_PREWARM_XLATE"), "3"), "explicit worker count overrides the memory preset");
    int listed = 0;
    for (int i = 0; cfg_meta_at(i); i++) {
        const CfgMeta *m = cfg_meta_at(i);
        if (!*m->def) continue;
        listed++;
        char name[96];
        snprintf(name, sizeof name, "XCX_%s", m->key);
        plat_setenv(name, NULL);
        const char *expected = m->def;
        if (cfg_low_memory())
            for (int j = 0; j < n_keys; j++)
                if (!strcmp(name, keys[j])) expected = defaults[j];
        CHECK(EQ(cfg_value(name), expected), "cfg_value returns the effective default");
        int ok = 0;
        if (!m->values) ok = 1;
        else if (strstr(m->values, "..")) {
            double lo = strtod(m->values, NULL), hi = strtod(strstr(m->values, "..") + 2, NULL);
            double d = strtod(m->def, NULL);
            ok = d >= lo && d <= hi;
        } else {
            size_t dl = strlen(m->def);
            for (const char *v = m->values; *v;) {
                size_t n = strcspn(v, "|");
                ok |= n == dl && !strncmp(v, m->def, n);
                v += n + (v[n] == '|');
            }
        }
        if (!ok) fprintf(stderr, "FAIL cfg: default '%s' of %s is not one of its values '%s'\n", m->def, m->key, m->values), fails++;
    }
    CHECK(listed >= 30, "the defaults table was walked");
    printf("probe-cfg: %s\n", fails ? "FAIL" : "ok");
    return fails ? 1 : 0;
}

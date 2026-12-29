// Which language's text a mod changes (runtime/mod_language.c), for tests/mod_language_test.py: <mods> <the game's folder>, then a mod's
// id or, after "file ", paths of an archive ("|" between) a line on stdin.
#include "../runtime/mod_language.c"

static const char *mods, *folder;
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}
const char *romfs_mods_dir(void) { return mods; }
const char *ov_language(void) {   // one that has its text in folder
    static const char *const code[][2] = {{"jp", "ja"}, {"kr", "ko"}, {"cn", "zh-Hans"}, {"tw", "zh-Hant"}, {"fr", "fr"}, {"ge", "de"}, {"it", "it"}, {"sp", "es"}};
    for (size_t i = 0; i < sizeof code / sizeof *code; i++)
        if (!strcmp(code[i][0], folder)) return code[i][1];
    return "en-US";
}
const char *menu_text(UiTextId id) {
    static const char *const names[] = {"English", "Japanese", "French", "Spanish", "German", "Italian", "Simplified Chinese", "Traditional Chinese", "Korean"};
    return id == UI_CAT_LANG_LINE ? "only %s" : names[id - UI_CAT_LANG_EN];
}

int main(int argc, char **argv) {
    char line[1200], out[64];
    if (argc < 3) return 2;
    mods = argv[1], folder = argv[2];
    while (fgets(line, sizeof line, stdin)) {
        ModLanguages l = {0};
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "file ", 5)) mod_language_add_mod(&l, line);
        else for (char *p = strtok(line + 5, "|"); p; p = strtok(NULL, "|")) mod_language_add(&l, p);
        const int said = mod_language_line(&l, out, sizeof out);
        printf("%s\n", said ? out : out[0] ? "?" : "-");
    }
    return 0;
}

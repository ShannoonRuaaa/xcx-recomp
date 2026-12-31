// What a mod says about saves by the files an install has just placed (mod_catalog_saves.h).
#include "mod_catalog_saves.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_ids.h"
#include "mod_journal.h"
#include "mod_read.h"
#include "romfs_mods.h"
#include "text_clean.h"
#include "ui_text.h"

// The version that waits for the next start, which is what runs from then on, else the one in the mod's folder. 1 when it waits.
static int folder_of(const char *id, char *out, size_t cap) {
    const char *root = romfs_mods_dir();
    snprintf(out, cap, "%s", id);
    ModJournalLine *line = root ? malloc(MOD_JOURNAL_MAX * sizeof *line) : NULL;
    const int n = line ? mod_journal_lines(root, line, MOD_JOURNAL_MAX) : 0;
    int waits = 0;
    for (int i = 0; i < n && !waits; i++)
        if (!strcmp(line[i].id, id)) waits = 1, snprintf(out, cap, "%s/%s", line[i].back ? ".queue/back" : ".queue/ready", id);
    free(line);
    return waits;
}

static int sentence(const ModValue *v, char out[CAT_SAVES_TEXT]) {   // as mod_catalog_card.c takes it: one that is too long is left out
    const char *s = mod_value_text(v);
    if (!s || !*s || strlen(s) >= CAT_SAVES_TEXT) return 0;
    snprintf(out, CAT_SAVES_TEXT, "%s", s);
    text_clean(out, 0);
    return out[0] != 0;
}

int cat_saves_placed(const char *id, CatRow *r) {
    static const char *const words[] = {"", "every", "new", "marked"};   // by MOD_SAVES_*
    static const ModReadCaps caps = {1 << 20, 64, 1 << 20};
    char folder[CAT_ID + 16], path[4300];
    const char *root = romfs_mods_dir();
    const int waits = folder_of(id, folder, sizeof folder);
    if (!root || snprintf(path, sizeof path, "%s/%s/mod.json", root, folder) >= (int)sizeof path) return 0;
    ModDoc *d = mod_doc_read(path, &caps, NULL, NULL);
    if (!d) return 0;
    const ModValue *top = mod_doc_root(d), *need = mod_value_get(top, "saves_need"), *card = mod_value_get(top, "card");
    const int got_card = card ? 1 : 2;
    const char *which = mod_value_text(mod_value_get(need, "which")), *flag = mod_value_text(mod_value_get(need, "flag"));
    r->saves_which = MOD_SAVES_NONE, r->saves_text[0] = 0;
    for (int i = MOD_SAVES_EVERY; which && i <= MOD_SAVES_MARKED; i++)
        if (!strcmp(which, words[i])) r->saves_which = i;
    if ((r->saves_which == MOD_SAVES_MARKED) != (flag && *flag)) r->saves_which = MOD_SAVES_NONE;
    const char *lang = menu_lang();   // English is the "text" itself
    const ModValue *text = strcmp(lang, "en") ? mod_value_get(mod_value_get(mod_value_get(card, "text"), lang), "saves_need") : NULL;
    if (r->saves_which && !sentence(text, r->saves_text) && !sentence(mod_value_get(need, "text"), r->saves_text)) r->saves_text[0] = 0;
    mod_doc_free(d);
    if (!r->saves_which || waits) return got_card;
    ModManifest *m = calloc(1, sizeof *m);   // the runtime has the last word on a promise it can't keep, as on the row (mod_catalog_source.c)
    const int got = m ? mod_manifest_look(id, m) : 0;
    if (got < 0 || (got && !m->saves_which)) r->saves_which = MOD_SAVES_NONE;
    if (got == 1) mod_manifest_free(m);
    free(m);
    return got_card;
}

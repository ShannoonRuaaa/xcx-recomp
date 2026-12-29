// Mods' feats (mod_feats.h): their texts and what a declaration must hold. Nothing here needs the game or the save, so
// the Lua host's tests take this file as it is (tests/mods/game_stub.c).
#include "mod_feats.h"
#include "mod_text.h"
#include <stdio.h>
#include <string.h>

// The mod id rule's letters, a letter first.
static int id_ok(const char *s) {
    if (s[0] < 'a' || s[0] > 'z') return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_' || *s == '.')) return 0;
    return 1;
}

int mod_feats_text(ModFeatText *t, const char *lang, size_t lang_len, const char *s, size_t len, size_t max) {
    if (lang_len < 2 || lang_len >= sizeof t->t[0].lang || !len || len > max || max > MOD_FEAT_DESC_MAX) return 0;
    for (size_t i = 0; i < lang_len; i++)
        if (!((lang[i] >= 'a' && lang[i] <= 'z') || (lang[i] >= 'A' && lang[i] <= 'Z') || lang[i] == '-')) return 0;
    if (!mod_text_valid(s, len)) return 0;
    int k = 0;
    while (k < t->n && (strlen(t->t[k].lang) != lang_len || memcmp(t->t[k].lang, lang, lang_len))) k++;
    if (k == MOD_FEAT_LANGS) return 0;
    memcpy(t->t[k].lang, lang, lang_len), t->t[k].lang[lang_len] = 0;
    memcpy(t->t[k].s, s, len), t->t[k].s[len] = 0;
    if (k == t->n) t->n++;
    return 1;
}

static const char *in_lang(const ModFeatText *t, const char *lang, size_t n) {
    for (int i = 0; i < t->n; i++)
        if (strlen(t->t[i].lang) == n && !memcmp(t->t[i].lang, lang, n)) return t->t[i].s;
    return NULL;
}

const char *mod_feats_pick(const ModFeatText *t, const char *lang) {
    const char *s = in_lang(t, lang, strlen(lang));
    if (!s) s = in_lang(t, lang, strcspn(lang, "-"));
    if (!s) s = in_lang(t, "en", 2);
    return s ? s : "";
}

int mod_feats_check(const ModFeatSet *set, char *err, size_t cap) {
    if (!in_lang(&set->title, "en", 2)) return snprintf(err, cap, "the feats have no \"title\" in English"), 0;
    if (set->n < 1 || set->n > MOD_FEATS_PER_MOD)
        return snprintf(err, cap, "a mod has 1 to %d feats", MOD_FEATS_PER_MOD), 0;
    for (int i = 0; i < set->n; i++) {
        const ModFeat *f = &set->feat[i];
        if (!id_ok(f->id))
            return snprintf(err, cap, "feat %d: an \"id\" is 1 to %d lower case letters, digits, '-', '_' and '.', a letter first",
                            i + 1, MOD_FEAT_ID_MAX), 0;
        for (int k = 0; k < i; k++)
            if (!strcmp(set->feat[k].id, f->id)) return snprintf(err, cap, "feat \"%s\" twice", f->id), 0;
        if (!in_lang(&f->name, "en", 2) || !in_lang(&f->desc, "en", 2))
            return snprintf(err, cap, "feat \"%s\" needs a \"name\" and a \"desc\" in English", f->id), 0;
        for (int l = 0; l < f->name.n; l++)
            if (strlen(f->name.t[l].s) > MOD_FEAT_NAME_MAX)
                return snprintf(err, cap, "feat \"%s\": a name is at most %d bytes", f->id, MOD_FEAT_NAME_MAX), 0;
        for (int k = 0; k < FEAT_TIERS; k++)
            if (f->goals[k] <= (k ? f->goals[k - 1] : 0))
                return snprintf(err, cap, "feat \"%s\": \"goals\" are %d rising whole numbers from 1", f->id, FEAT_TIERS), 0;
    }
    for (int l = 0; l < set->title.n; l++)
        if (strlen(set->title.t[l].s) > MOD_FEAT_NAME_MAX)
            return snprintf(err, cap, "the feats' title is at most %d bytes", MOD_FEAT_NAME_MAX), 0;
    return 1;
}

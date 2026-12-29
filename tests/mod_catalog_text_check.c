// The text helpers the catalog's files share (runtime/mod_catalog_text.h). Built and run by mod_catalog_text_test.py.
#include "../runtime/mod_catalog_text.c"

static int g_fail;
#define CHECK(ok, what) do { if (!(ok)) { printf("FAIL line %d: %s\n", __LINE__, what); g_fail++; } } while (0)

const char *menu_text(UiTextId id) { return id == UI_CAT_SETUP_MORE ? "%s and %d more" : "?"; }

static void texts(void) {
    char out[16];
    cat_text_copy(out, sizeof out, "plain");
    CHECK(!strcmp(out, "plain"), out);
    cat_text_copy(out, 5, "abc\xC3\xA9");   // the last letter needs two bytes and one is left
    CHECK(!strcmp(out, "abc"), out);
    cat_text_copy(out, 6, "abc\xC3\xA9");
    CHECK(!strcmp(out, "abc\xC3\xA9"), out);
    cat_text_copy(out, sizeof out, "");
    CHECK(!out[0], "empty");

    char up[] = "Far grass, \xD0\xB0\xD1\x8F \xC3\xA9";
    cat_md_upper(up, sizeof up - 1);
    CHECK(!strcmp(up, "FAR GRASS, \xD0\x90\xD0\xAF \xC3\xA9"), up);
}

static void names(void) {
    static const char n[5][CAT_NAME] = {"Far grass", "Pose Kit", "Feats", "Tailwind", "Photo Mode Plus"};
    char out[72];
    cat_names_text(n, 0, 0, out, sizeof out);
    CHECK(!out[0], out);
    cat_names_text(n, 1, 1, out, sizeof out);
    CHECK(!strcmp(out, "Far grass"), out);
    cat_names_text(n, 3, 3, out, sizeof out);
    CHECK(!strcmp(out, "Far grass, Pose Kit, Feats"), out);
    cat_names_text(n, 5, 5, out, sizeof out);
    CHECK(!strcmp(out, "Far grass, Pose Kit, Feats and 2 more"), out);
    cat_names_text(n, 5, 5, out, 24);
    CHECK(!strcmp(out, "Far grass and 4 more"), out);   // no room for the second
}

static CatJson *parse(const char *s) {
    char err[120] = "";
    CatJson *j = cat_json_parse(s, strlen(s), err, sizeof err);
    if (!j) CHECK(err[0], "an error says why");
    return j;
}

static void json(void) {
    CatJson *j = parse("{\"a\": \"x\\n\\u00e9\\ud83d\\ude00\", \"n\": -1.5e1, \"t\": true, \"z\": null, \"l\": [1, {\"k\": \"v\"}]}");
    CHECK(j && j->type == CATJ_OBJECT, "an object");
    char s[32];
    CHECK(cat_json_string(j, "a", s, sizeof s) && !strcmp(s, "x\n\xC3\xA9\xF0\x9F\x98\x80"), s);
    CHECK(cat_json_string(j, "a", s, 6) && !strcmp(s, "x\n\xC3\xA9"), "cut before a whole character");
    CHECK(!cat_json_string(j, "n", s, sizeof s) && !s[0], "a number is no string");
    CHECK(!cat_json_get(j, "none") && !cat_json_get(NULL, "a"), "absent");
    CHECK(cat_json_get(j, "n")->num == -15 && cat_json_get(j, "t")->num == 1 && cat_json_get(j, "z")->type == CATJ_NULL, "the plain values");
    const CatJson *l = cat_json_get(j, "l");
    CHECK(l && l->type == CATJ_ARRAY && l->child->num == 1 && l->child->next && cat_json_get(l->child->next, "k"), "a list");
    cat_json_free(j);

    static const char *const bad[] = {"", "{", "{\"a\":}", "{\"a\":1,}", "[1 2]", "\"open", "nul", "{} x", "{\"a\":\"\\q\"}"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(!(j = parse(bad[i])), bad[i]);

    char deep[64];
    for (int depth = 1; depth <= 30; depth += 29) {   // 1 is fine, 30 is past the limit
        memset(deep, '[', (size_t)depth), memset(deep + depth, ']', (size_t)depth), deep[2 * depth] = 0;
        j = parse(deep);
        CHECK(!!j == (depth == 1), "the depth");
        cat_json_free(j);
    }
    const size_t big = JSON_MAX + 1;
    char *b = malloc(big + 1);
    memset(b, ' ', big), b[big] = 0, b[0] = '1';
    CHECK(!(j = parse(b)), "a file too large");
    b[big - 1] = 0;
    CHECK((j = parse(b)) != NULL, "the largest one");
    cat_json_free(j);
    free(b);

    char q[40];
    cat_json_quote("a\"b\\c\n\x01", q, sizeof q);
    CHECK(!strcmp(q, "\"a\\\"b\\\\c\\n\\u0001\""), q);
    CHECK((j = parse(q)) && !strcmp(j->str, "a\"b\\c\n\x01"), "read back as it was");
    cat_json_free(j);
    cat_json_quote("too long for it", q, 8);
    CHECK(!strcmp(q, "\"\""), q);
}

int main(void) {
    texts(), names(), json();
    printf(g_fail ? "%d failed\n" : "OK\n", g_fail);
    return g_fail != 0;
}

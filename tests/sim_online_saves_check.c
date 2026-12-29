// Host check of what simulated online writes to disk (docs/sim-online/saves.md): runtime/sim_text.c, the one part that
// writes a file, is driven with a stand-in text file and a profile folder, and every file call it makes is recorded.
// In every Online mode (the load's online prompt is ours in Off too) it writes one file per language the game opens,
// <profile>/sim-online/<folder>/common_ms.bdat, and nothing under the profile's save data; on a game build without
// online play it isn't asked for the text at all. Also the switch in the run: the rows' cells in the game's copy follow
// the Online mode (sim_text_refresh). Run by tests/sim_online_saves_test.py. No game files.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/sim_text.c"

#define TEXT_KEY "bdat/us/common_ms.bdat"

// ---- stubs for what sim_text.c reaches
static int active, available = 1, prompt_on, owners[OPT_COUNT];
int sim_online_active(void) { return active; }
int sim_online_available(void) { return available; }
int sim_online_prompt_on(void) { return prompt_on; }
static int coop;
int online_coop_available(void) { return coop; }
static int kept_out;   // a mod that is not for co-op runs
int online_kept_out(int mode) { return kept_out && mode == ONLINE_COOP; }
int plat_mem_readable(uint64_t addr, size_t n) { return addr && n; }
int online_owner(int opt) { return opt >= 0 && opt < OPT_COUNT ? owners[opt] : OWN_GAME; }
int sim_owns(int opt) { return online_owner(opt) == OWN_SIM; }

static RtConfig config = {.profile = "PROFILE"};
const RtConfig *rt_config(void) { return &config; }

void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

// Every path a file call names, in order: "read <path>", "mkdir <path>", "write <path>".
static char calls[16][1400];
static int ncalls;
static void note(const char *what, const char *path) {
    if (ncalls < 16) snprintf(calls[ncalls++], sizeof calls[0], "%s %s", what, path);
}
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    note("read", path);
    *size = 0;
    return NULL;
}
uint64_t plat_now_ns(void) { return 0; }
void plat_file_mkdir_p(const char *path) { note("mkdir", path); }
static size_t written;
int plat_file_write_atomic(const char *path, const void *data, size_t n) {
    (void)data;
    note("write", path);
    written = n;
    return 1;
}

// The game's text file as the archive gives it: a BDAT file with no tables (enough for sim_text.c to copy it).
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    (void)mount, (void)key, (void)why, (void)cap;
    uint8_t *d = calloc(1, 16);
    if (d) memcpy(d, "BDAT", 4), *n = 16;
    return d;
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// ---- made-up BDAT files for apply() (no game data): a table of rc rows, each an id (type 9) and a string (type 7)
enum { THDR = 48, TCOLS = 8, TSL = 8 };
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t at(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static size_t table(uint8_t *t, uint32_t name, const uint32_t *ids, uint32_t rc, uint32_t co) {
    uint32_t ro = THDR + TCOLS, so = ro + 8 * rc;
    memset(t, 0, so + TSL);
    memcpy(t, "BDAT", 4);
    put32(t + 4, 0x3004), put32(t + 8, 2), put32(t + 12, rc), put32(t + 24, co), put32(t + 32, ro), put32(t + 36, 8);
    put32(t + 40, so), put32(t + 44, TSL);
    t[THDR] = 9, t[THDR + 3] = 7;
    for (uint32_t r = 0; r < rc; r++) put32(t + ro + 8 * r, ids[r]);   // string cells 0: the empty string at the start
    put32(t + so + 1, name);
    return so + TSL;
}
static size_t file(uint8_t *f, const uint8_t *const *tabs, const size_t *lens, uint32_t count) {
    size_t o = 16 + 4 * count;
    memcpy(f, "BDAT", 4);
    put32(f + 8, count);
    for (uint32_t i = 0; i < count; i++) {
        put32(f + 16 + 4 * i, (uint32_t)o);
        memcpy(f + o, tabs[i], lens[i]);
        o += lens[i];
    }
    put32(f + 12, (uint32_t)o);
    return o;
}

static const uint8_t *const *one_of(const uint8_t *t, size_t len) {
    static const uint8_t *one[1];
    (void)len;
    one[0] = t;
    return one;
}

// Each line's texts in language lang, as sim_text_serve picks them.
static const char *const *texts_in(int lang) {
    static const char *texts[NLINES];
    int for_run, missing;
    pick(lang, texts, &for_run, &missing);
    return texts;
}

static void check_apply(void) {
    static uint8_t a[512], b[512], f[4096];
    const uint32_t tips[] = {lines[0].row, 0x12345678u, lines[1].row, lines[2].row};   // one row that isn't ours
    const uint32_t other[] = {lines[0].row};
    size_t la = table(a, TIPS, tips, 4, THDR), lb = table(b, 0x11111111u, other, 1, THDR);
    size_t outn, n;
    int done;

    // Our three tips go in, each cell points at its string, the row that isn't ours keeps its cell, and the table after
    // (another name, with one of our row ids in it) moves along unchanged.
    const uint8_t *two[] = {a, b};
    const size_t two_len[] = {la, lb};
    n = file(f, two, two_len, 2);
    uint8_t *o = apply(f, n, texts_in(US), &outn, &done);
    CHECK(o && done == 3);
    if (o) {
        const uint8_t *t = o + at(o + 16);
        uint32_t so = at(t + 40), ro = at(t + 32);
        CHECK(!strcmp((const char *)t + so + at(t + ro + 4), lines[0].text[US]));
        CHECK(at(t + ro + 12) == 0);
        CHECK(!strcmp((const char *)t + so + at(t + ro + 20), lines[1].text[US]));
        size_t tlen = (so + at(t + 44) + 3) & ~(size_t)3;
        CHECK(at(o + 20) == at(o + 16) + tlen);
        CHECK(!memcmp(o + at(o + 20), b, lb));
        CHECK(at(o + 12) == outn);
        free(o);
    }

    // A line with no text in the language: its cell keeps the game's own line, the others go in.
    {
        const char *texts[NLINES];
        memcpy(texts, texts_in(JP), sizeof texts);
        texts[1] = NULL;
        n = file(f, two, two_len, 2);
        o = apply(f, n, texts, &outn, &done);
        CHECK(o && done == 2);
        if (o) {
            const uint8_t *t = o + at(o + 16);
            uint32_t so = at(t + 40), ro = at(t + 32);
            CHECK(!strcmp((const char *)t + so + at(t + ro + 4), lines[0].text[JP]));
            CHECK(at(t + ro + 20) == 0);   // the game's cell, untouched
            CHECK(!strcmp((const char *)t + so + at(t + ro + 28), lines[2].text[JP]));
            free(o);
        }
    }

    // A file that repeats our table: each line still goes in once, inside the buffer apply() sized.
    const uint8_t *four[] = {a, a, a, a};
    const size_t four_len[] = {la, la, la, la};
    n = file(f, four, four_len, 4);
    o = apply(f, n, texts_in(US), &outn, &done);
    CHECK(o && done == 3);
    free(o);

    // Online mode Off: the lines go in (any can show after a switch in the run), every cell still the game's.
    active = 0;
    n = file(f, two, two_len, 2);
    o = apply(f, n, texts_in(US), &outn, &done);
    CHECK(o && done == 0);
    if (o) {
        const uint8_t *t = o + at(o + 16);
        uint32_t ro = at(t + 32);
        CHECK(at(t + ro + 4) == 0 && at(t + ro + 20) == 0 && at(t + ro + 28) == 0);
        // Switched on in the run: the game's copy (here the file as served) gets our cells, the row that isn't ours
        // keeps its own; switched off again, the game's cells come back.
        // The game's reads of the file as fs_host.c reports them: the header into a scratch buffer (not the copy), then
        // the body in two pieces into its copy. Only once every table is in does the asked-for refresh run.
        served_n = outn, tables_at = 16 + 4 * 2;
        static uint8_t scratch[64];
        sim_text_note_read(scratch, 0, tables_at);
        CHECK(!copy);
        size_t half = (outn - tables_at) / 2;
        sim_text_note_read(o + tables_at, (int64_t)tables_at, half);
        active = 1;
        sim_text_refresh();
        sim_text_poll();
        CHECK(!copy && at(t + ro + 4) == 0);   // half the body read: nothing changed yet
        sim_text_note_read(o + tables_at + half, (int64_t)(tables_at + half), outn - tables_at - half);
        CHECK(copy == o);
        sim_text_poll();
        CHECK(!strcmp((const char *)t + at(t + 40) + at(t + ro + 4), lines[0].text[US]));
        CHECK(at(t + ro + 12) == 0);
        active = 0;
        refresh_now();
        CHECK(at(t + ro + 4) == 0 && at(t + ro + 20) == 0);
        // A cell that holds neither the game's value nor ours (the copy changed under us) is left as it is.
        put32((uint8_t *)t + ro + 4, 0x7777);
        active = 1;
        refresh_now();
        CHECK(at(t + ro + 4) == 0x7777);
        copy = NULL;
        free(o);
    }
    active = 1;

    // A table that starts inside the file's header: refused, nothing written past the buffer.
    n = file(f, one_of(a, la), &la, 1);
    put32(f + 16, 0);
    o = apply(f, n, texts_in(US), &outn, &done);
    CHECK(!o);
    free(o);

    // Column offsets past the table (wrapping in 32 bits, or just past its end): nothing read there, nothing placed.
    const uint32_t cos[] = {0xFFFFFFFDu, 0xFFFFFFFFu, 4000u};
    for (int i = 0; i < 3; i++) {
        size_t lh = table(a, TIPS, tips, 4, cos[i]);
        const uint8_t *one[] = {a};
        n = file(f, one, &lh, 1);
        o = apply(f, n, texts_in(US), &outn, &done);
        CHECK(done == 0);
        free(o);
    }
}

// The load's online prompt's rows: in Off with the prompt's set on, every prompt line is placed (the message's two
// variants on one row), each choice's cell points at its text and the message at the variant for "no add-on"; the
// simulated online lines keep the game's cells. With the set off, every cell stays the game's.
static void check_prompt_rows(int lang) {   // in every language of the game
    static uint8_t s[1024], f[4096];
    const uint32_t ids[] = {1549847829u, 0x5CCC5C05u, 0x2B79E083u, 0x58FEA5E0u, 545504484u};
    size_t ls = table(s, SCREENS, ids, 5, THDR), outn, n;
    int done;
    active = 0, prompt_on = 1;
    n = file(f, one_of(s, ls), &ls, 1);
    // The message says why Co-op is grayed, without a co-op add-on and while a mod that is not for co-op runs; else that it plays with friends.
    static const int says[2][2] = {{PROMPT_NO_COOP, PROMPT_NO_COOP}, {PROMPT_COOP, PROMPT_KEPT_OUT}};   // by coop, kept_out
    for (int way = 3; way >= 0; way--) {
        coop = way >> 1, kept_out = way & 1;
        uint8_t *m = apply(f, n, texts_in(lang), &outn, &done);
        CHECK(m && done == 4);
        if (!m) continue;
        const uint8_t *t = m + at(m + 16);
        int seen = 0;
        for (int k = 0; k < NLINES; k++) {
            if (lines[k].kind != PROMPT_COOP && lines[k].kind != PROMPT_NO_COOP && lines[k].kind != PROMPT_KEPT_OUT) continue;
            for (uint32_t r = 0; r < 5; r++) {
                if (ids[r] != lines[k].row) continue;
                const char *got = (const char *)t + at(t + 40) + at(t + at(t + 32) + 8 * r + 4);
                CHECK(!strcmp(got, lines[k].text[lang]) == (lines[k].kind == says[coop][kept_out]));
                seen++;
            }
        }
        CHECK(seen == 3);
        free(m);
    }
    coop = kept_out = 0;
    uint8_t *o = apply(f, n, texts_in(lang), &outn, &done);
    CHECK(o && done == 4);
    int msg = -1;
    for (int k = 0; k < NLINES; k++) {
        if (lines[k].kind == ALL) continue;
        CHECK(line_row[k] != 0);
        if (lines[k].row == 1549847829u && msg < 0) msg = line_row[k];
        else if (lines[k].row == 1549847829u) CHECK(line_row[k] == msg);   // every variant on the one row
    }
    if (o) {
        const uint8_t *t = o + at(o + 16);
        uint32_t so = at(t + 40), ro = at(t + 32);
        for (uint32_t r = 0; r < 5; r++) {
            const char *got = at(t + ro + 8 * r + 4) ? (const char *)t + so + at(t + ro + 8 * r + 4) : NULL;
            const char *want = NULL;
            for (int k = 0; k < NLINES; k++)
                if (lines[k].row == ids[r] && lines[k].kind != ALL && lines[k].kind != PROMPT_COOP && lines[k].kind != PROMPT_KEPT_OUT) want = lines[k].text[lang];
            CHECK(want ? got && !strcmp(got, want) : !got);
        }
        free(o);
    }
    prompt_on = 0;
    o = apply(f, n, texts_in(lang), &outn, &done);
    CHECK(o && done == 0);
    free(o);

    // Simulated online on and the prompt on: the message row has two lines for the run (the Messages line, then the
    // prompt's), counted once, and the prompt's wins; when the prompt goes off (a text mod's copy without one of its
    // rows), the refresh puts the Messages line back in the game's copy.
    active = 1, prompt_on = 1;
    for (int k = 0; k < OPT_COUNT; k++) owners[k] = OWN_SIM;
    const char *texts[NLINES];
    int for_run, missing;
    pick(lang, texts, &for_run, &missing);
    o = apply(f, n, texts, &outn, &done);
    CHECK(o && done == 5 && missing == 0);
    int distinct = 0;   // rows with a line for the run, each once
    for (int k = 0; k < NLINES; k++) {
        int on = for_world(k), later = 0;
        for (int j = k + 1; on && j < NLINES; j++)
            later |= lines[j].table == lines[k].table && lines[j].row == lines[k].row && for_world(j);
        distinct += on && !later;
    }
    CHECK(for_run == distinct);
    const char *messages = NULL, *asked = NULL;
    for (int k = 0; k < NLINES; k++)
        if (lines[k].row == 1549847829u) {
            if (lines[k].kind == ALL) messages = lines[k].text[lang];
            if (lines[k].kind == PROMPT_NO_COOP) asked = lines[k].text[lang];
        }
    if (o) {
        const uint8_t *t = o + at(o + 16);
        uint32_t so = at(t + 40), ro = at(t + 32);
        CHECK(asked && !strcmp((const char *)t + so + at(t + ro + 4), asked));
        copy = o;
        prompt_on = 0;
        refresh_now();
        CHECK(messages && !strcmp((const char *)t + so + at(t + ro + 4), messages));
        copy = NULL;
        free(o);
    }
    active = 1;
}

int main(void) {
    char out[1400];

    // A game build without online play: the text isn't wanted, so the game's own file is served and nothing is written.
    available = 0;
    CHECK(!sim_text_wanted(TEXT_KEY) && !sim_text_wanted(NULL));
    CHECK(sim_text_language("bdat/jp/common_ms.bdat") < 0);
    available = 1;
    // Online mode Off: wanted all the same (the load's online prompt); in every language, as
    // the prompt has text in all nine.
    active = 0;
    CHECK(sim_text_wanted(TEXT_KEY) && sim_text_wanted(NULL));
    for (int l = 0; l < NLANGS; l++) {
        char key[40];
        snprintf(key, sizeof key, "bdat/%s/common_ms.bdat", folders[l]);
        CHECK(sim_text_wanted(key));
    }

    // Online mode on (Simulated): one file, in <profile>/sim-online/us/, made from the game's copy.
    active = 1;
    for (int o = 0; o < OPT_COUNT; o++) owners[o] = OWN_SIM;
    CHECK(sim_text_wanted(TEXT_KEY));
    CHECK(!sim_text_wanted("bdat/us/other.bdat"));
    ncalls = 0;
    CHECK(sim_text_serve(TEXT_KEY, "romfs", NULL, out, sizeof out) == 1);
    CHECK(!strcmp(out, "PROFILE/sim-online/us/common_ms.bdat"));
    CHECK(served[0] && !sim_text_prompt_ready());   // a file with no prompt rows in: the game's box stays
    int writes = 0;
    for (int i = 0; i < ncalls; i++) {
        printf("  %s\n", calls[i]);
        const char *path = strchr(calls[i], ' ') + 1;
        CHECK(!strncmp(path, "PROFILE/sim-online", 18));   // only simulated online's own folder
        CHECK(!strstr(path, "save"));                       // nothing under the game's save data
        writes += !strncmp(calls[i], "write ", 6);
    }
    CHECK(writes == 1 && written >= 16);

    check_apply();
    for (int l = 0; l < NLANGS; l++) check_prompt_rows(l);

    // Every language's file is ours, each made from that language's copy and written to its own folder; a folder the
    // game doesn't ship, and any other file, is not.
    CHECK(sim_text_wanted(NULL));
    CHECK(sim_text_language("bdat/jp/common_ms.bdat") == JP && sim_text_language("bdat/tw/common_ms.bdat") == TW);
    CHECK(sim_text_language("bdat/nl/common_ms.bdat") < 0 && sim_text_language("bdat/jp/common.bdat") < 0);
    CHECK(sim_text_language("bdat/usx/common_ms.bdat") < 0 && sim_text_language("bdat/us/common_ms.bdatx") < 0);
    CHECK(!sim_text_wanted("bdat/common_ms.bdat"));
    ncalls = 0;
    // One file per run (the game opens the one of its language): another asked for after it is left as the game's.
    snprintf(served, sizeof served, "PROFILE/sim-online/us/common_ms.bdat");
    CHECK(sim_text_serve("bdat/jp/common_ms.bdat", "romfs", NULL, out, sizeof out) == 0 && ncalls == 0);
    served[0] = 0;   // a run in Japanese
    CHECK(sim_text_serve("bdat/jp/common_ms.bdat", "romfs", NULL, out, sizeof out) == 1);
    CHECK(!strcmp(out, "PROFILE/sim-online/jp/common_ms.bdat"));
    served[0] = 0;
    CHECK(sim_text_serve("bdat/nl/common_ms.bdat", "romfs", NULL, out, sizeof out) == 0);

    // Every line has a text in all nine languages (a missing one shows the game's own line, never English), each with
    // the English line's highlight tags.
    int nprompt = 0;
    for (int k = 0; k < NLINES; k++) {
        nprompt += lines[k].kind != ALL;
        for (int l = 0; l < NLANGS; l++) {
            const char *t = lines[k].text[l];
            if (!t) {
                printf("FAIL line %d (row %u) has no %s text\n", k, lines[k].row, folders[l]);
                fails++;
                continue;
            }
            int tags = 0, en = 0;
            for (const char *p = t; (p = strstr(p, "[ST:")); p++) tags++;
            for (const char *p = lines[k].text[US]; (p = strstr(p, "[ST:")); p++) en++;
            if (tags != en) {
                printf("FAIL line %d (row %u) %s: %d tags, English has %d\n", k, lines[k].row, folders[l], tags, en);
                fails++;
            }
        }
    }
    // A row with a hybrid line: exactly one of its two lines goes in, the usual one while simulated online serves every
    // way into a squad, the hybrid one once a co-op add-on serves one (Hybrid: Play with Friends is the add-on's), and the
    // squad screen's "simulated, nothing uploaded" message keeps the game's words then.
    int nhybrid = 0;
    for (int k = 0; k < NLINES; k++) nhybrid += lines[k].hybrid;
    CHECK(nhybrid >= 2);
    CHECK(!prompt_on);   // the prompt's lines aren't for this run here
    const int ways_in[] = {OPT_FRIENDS, OPT_CREATE, OPT_PASSCODE, -1};   // -1: none is the add-on's
    for (int w = 0; w < 4; w++) {
        int ext = ways_in[w] >= 0;
        if (ext) owners[ways_in[w]] = OWN_EXT;
        const char *texts[NLINES];
        int for_run, missing;
        int have = pick(KR, texts, &for_run, &missing);
        CHECK(missing == 0 && have == NLINES);   // every line goes in the file, the prompt's too
        CHECK(for_run == NLINES - nprompt - nhybrid - ext);   // one line per row; with the add-on, the message goes too
        for (int k = 0; k < NLINES; k++) {
            if (lines[k].kind != ALL) continue;
            int same = 0, on = 0;
            for (int j = 0; j < NLINES; j++)
                if (lines[j].kind == ALL && lines[j].table == lines[k].table && lines[j].row == lines[k].row)
                    same++, on += for_world(j);
            if (lines[k].hybrid || same > 1) CHECK(on == 1 && for_world(k) == (lines[k].hybrid == ext));
            if (lines[k].row == 545504484u) CHECK(for_world(k) == !ext);
        }
        CHECK(rows_left() == ext);   // with the add-on only the message is left; the two tutorial rows change
        if (ext) owners[ways_in[w]] = OWN_SIM;
    }
    // Quick Assignment itself not simulated online's (only test keys do that): the hybrid line, which says its squad is
    // simulated, isn't written either, and the row keeps the game's words.
    owners[OPT_QUICK] = OWN_EXT;
    for (int k = 0; k < NLINES; k++)
        if (lines[k].row == 1947596136u || lines[k].row == 2198958457u) CHECK(!for_world(k));
    owners[OPT_QUICK] = OWN_SIM;

    // A text mod's copy as the base: read from where the mod manager put it, written to the same one place.
    ncalls = 0;
    served[0] = 0;
    CHECK(sim_text_serve(TEXT_KEY, "romfs", "MODS/common_ms.bdat", out, sizeof out) == 0);   // unreadable: not served
    CHECK(ncalls == 1 && !strcmp(calls[0], "read MODS/common_ms.bdat"));

    if (fails) return 1;
    printf("ok: simulated online writes only <profile>/sim-online/<language>/common_ms.bdat; its rows follow the Online "
           "mode\n");
    return 0;
}

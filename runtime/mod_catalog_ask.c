// When --mod-catalog opens the catalog: see mod_catalog_ask.h.
#include "mod_catalog_ask.h"

#include "host.h"
#include "platform/platform.h"

static bool g_ask;            // waits for the title screen
static uint64_t g_title_at;   // when the title screen came up, 0 elsewhere

void catalog_ask(void) {
    static const char mark[] = "XCX_MOD_CATALOG_ASKED";
    char v[8];
    if (g_ask || plat_getenv(mark, v, sizeof v) > 0) return;
    plat_setenv(mark, "1");
    g_ask = true;
}

bool catalog_ask_waits(void) { return g_ask; }

bool catalog_ask_tick(uint64_t now_ms, bool title, bool busy) {
    if (!g_ask) return false;
    if (!title) {
        if (g_title_at) {   // the player went into the game first: not at some later visit to the title
            g_ask = false;
            rt_log("catalog: --mod-catalog dropped, the title screen is gone");
        }
        g_title_at = 0;
        return false;
    }
    if (!g_title_at) g_title_at = now_ms ? now_ms : 1;
    if (busy || now_ms - g_title_at < CATALOG_ASK_MS) return false;
    g_ask = false;
    return true;
}

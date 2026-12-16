// Run the real resolution selection without a game or graphics device.
#include <assert.h>
#include "resolution.c"
static const char *size;
static int fit;
const char *cfg_value(const char *name) { return !strcmp(name, "XCX_OUTPUT_RES") ? size : "game"; }
int cfg_bool(const char *name) { assert(!strcmp(name, "XCX_UI_FIT")); return fit; }
const char *cfg_get(const char *name) { return NULL; }
void rt_log(const char *fmt, ...) {}
void *rt_patch_page(void) { return NULL; }
void rt_patch_switch(int set, int on) {}
int rt_patch_set(const char *name) { return -1; }
int plat_mem_read(uint64_t addr, void *out, size_t n) { return 0; }
int plat_mem_protect(uint64_t addr, uint64_t n, int prot) { return 0; }

static void check_size(const char *value, int enabled, float want) {
    memset(&R, 0, sizeof R);
    size = value;
    fit = enabled;
    decide();
    assert(res_ui_fit() == 1.0f);
    R.on = 1;   // simulate a successful resolution table write
    assert(res_ui_fit() == want);
}

int main(void) {
    check_size("1920x1080", 1, 1);
    check_size("1280x800", 1, 1);
    check_size("3440x1440", 1, 2560.0f / 3440);
    check_size("5120x1440", 1, 0.5f);
    check_size("7680x2160", 0, 1);
    check_size("9000x1080", 1, 1);
    return 0;
}

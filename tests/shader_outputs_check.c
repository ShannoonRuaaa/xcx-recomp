// Read a synthetic shader pair through the same file and digest code as a draw.
#include <stdio.h>
#include "platform/platform.h"

// Simulate a full disk after the first pair reaches the temporary file.
static int fail_write;
static int64_t test_write(PlatFile *f, const void *data, uint32_t n, uint64_t off) {
    if (fail_write && !--fail_write) return -1;
    return plat_file_pwrite(f, data, n, off);
}
#define plat_file_pwrite test_write
#include "shader_outputs.h"

void rt_mods_shutdown(void) {}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    if (!strcmp(argv[2], "fail")) fail_write = 2;
    int background = !strcmp(argv[2], "background");
    if (fail_write || background || !strcmp(argv[2], "pack")) {
        char path[1152];
        snprintf(path, sizeof path, "%s/" SHADER_OUTPUT_FILE, argv[1]);
        ShaderOutputs old = {0};
        outputs_open(&old, path);
        printf("%d", outputs_pack(argv[1], &old, background));
        if (old.file) plat_file_close(old.file);
        free(old.entries);
        return 0;
    }
    ShaderOutputs out = {0};
    outputs_open(&out, argv[1]);
    uint8_t key[32] = {0}, *code, *text;
    key[0] = atoi(argv[2]);
    uint64_t a, b;
    if (outputs_read(&out, key, &code, &a, &text, &b)) {
        if (text[b]) return 3;
        printf("%llu %llu %d %s", (unsigned long long)a, (unsigned long long)b, code[0], text);
        free(code);
        free(text);
    } else printf("miss");
    if (out.file) plat_file_close(out.file);
    free(out.entries);
    return 0;
}

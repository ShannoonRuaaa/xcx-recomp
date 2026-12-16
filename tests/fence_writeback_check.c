#include <assert.h>
#include "fence_writeback.h"

int main(void) {
    assert(wb_policy(-1, 262144, 512, 128) == WB_ALWAYS && wb_policy(-1, 262145, 512, 128) == WB_EXPLICIT);
    assert(wb_policy(65536, 65536, 512, 32) == WB_ALWAYS && wb_policy(65536, 65537, 512, 32) == WB_OCCASIONAL);
    assert(wb_policy(0, 512, 1, 1) == WB_ALWAYS && wb_policy(0, 65536, 128, 128) == WB_ALWAYS &&
          wb_policy(0, 262144, 256, 256) == WB_ALWAYS);
    uint64_t last_frame = 0;
    uint8_t count = 0;
    for (uint64_t i = 1; i <= 17; i++) {
        wb_render(i, &last_frame, &count);
        wb_render(i, &last_frame, &count);
        assert(count == (i < 16 ? i : 16));
    }
    wb_render(19, &last_frame, &count);
    assert(count == 1);
    return 0;
}

#include <assert.h>
#include "tex_trim.h"

int main(void) {
    assert(!vk_texture_trim_goal(900, 1000, 90) && vk_texture_trim_goal(901, 1000, 90) == 101);
    assert(!vk_texture_trim_goal(1100, 1000, 0) && !vk_texture_trim_goal(900, 0, 50));
    assert(vk_texture_trim_goal(11, 1000, 1) == 11 && vk_texture_trim_goal(701, 1000, 70) == 101);
    assert(!vk_texture_trim_goal(1000, 1000, 100) && vk_texture_trim_goal(1001, 1000, 100) == 101);
    for (unsigned p = 1; p <= 10; p++) {
        assert(vk_texture_trim_goal(10 * p, 1000, p) == 0);
        assert(vk_texture_trim_goal(10 * p + 1, 1000, p) == 10 * p + 1);
    }
    return 0;
}

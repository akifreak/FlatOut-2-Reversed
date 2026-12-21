#include "physics/world.h"

#include <assert.h>

int main(void)
{
    uint32_t flags = 0;
    assert(fo2_body_enter_sweep(&flags) && flags == 0x230);
    assert(!fo2_body_enter_sweep(&flags) && flags == 0x230);
    assert(fo2_body_leave_motion(&flags) && flags == 0x200);
    assert(!fo2_body_leave_motion(&flags) && flags == 0x200);
    flags = 0x30;
    assert(!fo2_body_leave_motion(&flags) && flags == 0x30);
    flags = 0x200;
    assert(!fo2_body_enqueue(&flags, 0) && flags == 0x200);
    assert(fo2_body_enqueue(&flags, 1) && flags == 0x1200);
    assert(!fo2_body_enqueue(&flags, 1));
    flags = 0x200;
    assert(fo2_body_join_flags(&flags) && flags == 0x201);
    assert(!fo2_body_join_flags(&flags));
    {
        /* A sentinel with one node takes a second at the end. */
        static _Alignas(16) unsigned char arena[0x100];
        enum { SENTINEL = 0x10, FIRST = 0x30, SECOND = 0x50 };
        uint32_t *words = (uint32_t *)arena;
        words[SENTINEL / 4] = FIRST;
        words[SENTINEL / 4 + 1] = FIRST;
        words[SENTINEL / 4 + 3] = 1;
        words[FIRST / 4] = SENTINEL;
        words[FIRST / 4 + 1] = SENTINEL;
        const Fo2BodyLink link = fo2_world_link_body(arena, SENTINEL, SECOND, 0xb0d1);
        assert(link.old_last == FIRST && link.count == 2);
        assert(words[SENTINEL / 4] == SECOND && words[SENTINEL / 4 + 1] == FIRST);
        assert(words[FIRST / 4 + 1] == SECOND && words[SECOND / 4] == FIRST);
        assert(words[SECOND / 4 + 1] == SENTINEL && words[SECOND / 4 + 2] == 0xb0d1);
        assert(words[SENTINEL / 4 + 3] == 2);
    }
    assert(fo2_body_release_flags(0xFFFFFFFFu) == 0xFFFDFFBEu);
    assert(fo2_body_release_flags(0x1201) == 0x1200);
    return 0;
}

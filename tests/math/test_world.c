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
    assert(fo2_body_release_flags(0xFFFFFFFFu) == 0xFFFDFFBEu);
    assert(fo2_body_release_flags(0x1201) == 0x1200);
    return 0;
}

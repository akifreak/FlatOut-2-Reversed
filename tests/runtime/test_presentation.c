#include "presentation.h"
#include <assert.h>

static void check(uint32_t bw, uint32_t bh, uint32_t ww, uint32_t wh,
                  uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    Fo2PresentRect r;
    assert(fo2_present_rect(bw, bh, ww, wh, &r));
    assert(r.left == x && r.right == x + width);
    assert(r.top == y && r.bottom == y + height);
}

int main(void)
{
    Fo2PresentRect r;
    assert(!fo2_present_rect(0, 720, 1280, 800, &r));
    assert(!fo2_present_rect(1280, 720, 0, 0, &r));
    assert(!fo2_present_rect(1280, 720, 1920, 1080, &r));
    assert(!fo2_present_rect(1280, 720, 1366, 768, &r));

    check(1280, 720, 1280, 800, 0, 40, 1280, 720);
    check(1920, 1080, 1024, 768, 0, 96, 1024, 576);
    check(1280, 960, 1920, 1080, 240, 0, 1440, 1080);
    check(1920, 1080, 5120, 1440, 1280, 0, 2560, 1440);
    check(1920, 1080, 1001, 800, 0, 118, 1001, 563);
    check(1280, 720, 1, 100, 0, 49, 1, 1);
    check(4000, 1000, 1, 100, 0, 49, 1, 1);
    check(1280, 720, 100, 1, 49, 0, 2, 1);

    /* A half-percent deviation triggers fitting. Cross products may exceed 32 bits. */
    check(200, 200, 201, 200, 0, 0, 200, 200);
    check(100000, 50000, 100000, 100000, 0, 25000, 100000, 50000);
    return 0;
}

#include "physics/narrowphase.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(int condition, const char *what)
{
    if (!condition) {
        fprintf(stderr, "test_narrowphase: %s\n", what);
        exit(EXIT_FAILURE);
    }
}

static void test_pair_limit(void)
{
    /* The limits, each side of every boundary, with and without the flag. */
    static const struct { int pairs, flagged, plain; } cases[] = {
        {-5, 4, 8}, {0, 4, 8}, {1, 4, 8}, {0x10, 4, 8}, {0x11, 2, 4}, {0x20, 2, 4},
        {0x21, 1, 4}, {0x30, 1, 4}, {0x31, 1, 2}, {0x60, 1, 2}, {0x61, 1, 1}, {1000, 1, 1},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        check(fo2_narrow_pair_limit(cases[i].pairs, true) == cases[i].flagged, "flagged limit");
        check(fo2_narrow_pair_limit(cases[i].pairs, false) == cases[i].plain, "plain limit");
    }
}

int main(void)
{
    test_pair_limit();
    puts("test_narrowphase passed");
    return 0;
}

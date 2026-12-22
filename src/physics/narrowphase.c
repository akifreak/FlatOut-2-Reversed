#include "physics/narrowphase.h"

#include <string.h>

int fo2_narrow_pair_limit(int pairs, bool flag)
{
    if (flag)
        return pairs > 0x20 ? 1 : pairs > 0x10 ? 2 : 4;
    return pairs > 0x60 ? 1 : pairs > 0x30 ? 2 : pairs > 0x10 ? 4 : 8;
}

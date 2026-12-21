#include "physics/world.h"

bool fo2_body_enter_sweep(uint32_t *flags)
{
    if (*flags & FO2_BODY_IN_SWEEP)
        return false;
    *flags |= FO2_BODY_IN_SWEEP | FO2_BODY_MOVED;
    return true;
}

bool fo2_body_leave_motion(uint32_t *flags)
{
    if (!(*flags & FO2_BODY_IN_SWEEP) || !(*flags & FO2_BODY_MOVED))
        return false;
    *flags &= ~(uint32_t)FO2_BODY_MOVED;
    return true;
}

bool fo2_body_enqueue(uint32_t *flags, uint32_t attachment)
{
    if (!attachment || (*flags & FO2_BODY_QUEUED))
        return false;
    *flags |= FO2_BODY_QUEUED;
    return true;
}

uint32_t fo2_body_release_flags(uint32_t flags)
{
    return flags & FO2_BODY_RELEASE_MASK;
}

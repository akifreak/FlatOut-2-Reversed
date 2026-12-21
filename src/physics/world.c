#include "physics/world.h"

#include <stddef.h>

typedef struct { uint32_t prev, next, body; } BodyNode;
typedef struct { uint32_t last, first, unknown, count; } BodySentinel;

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

bool fo2_body_join_flags(uint32_t *flags)
{
    if (*flags & FO2_BODY_ACTIVE)
        return false;
    *flags |= FO2_BODY_ACTIVE;
    return true;
}

Fo2BodyLink fo2_world_link_body(unsigned char *base, uint32_t sentinel_address, uint32_t node_address,
                                uint32_t body)
{
    BodySentinel *sentinel = (BodySentinel *)(base + sentinel_address);
    BodyNode *node = (BodyNode *)(base + node_address);
    const Fo2BodyLink link = {sentinel->last, sentinel->count + 1u};
    sentinel->last = node_address;
    node->next = sentinel_address;
    sentinel->count = link.count;
    node->prev = link.old_last;
    node->body = body;
    ((BodyNode *)(base + link.old_last))->next = node_address;
    return link;
}

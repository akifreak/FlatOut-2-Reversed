#include "physics/world.h"

#include <stddef.h>
#include <stdlib.h>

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

typedef struct { uint32_t count, first; } BodyGroup;
enum { BODY_GROUP = 0xB0, BODY_NEXT = 0xB4, BODY_STATE = 0xB8, BODY_CHAINED = 0x40 };

static uint32_t *body_word(unsigned char *base, uint32_t body, uint32_t offset)
{
    return (uint32_t *)(base + body + offset);
}

void fo2_group_push(unsigned char *base, uint32_t group, uint32_t body)
{
    BodyGroup *header = (BodyGroup *)(base + group);
    ++header->count;
    *body_word(base, body, BODY_GROUP) = group;
    *body_word(base, body, BODY_NEXT) = header->first;
    header->first = body;
}

uint32_t fo2_group_release(unsigned char *base, uint32_t group)
{
    uint32_t visited = 0;
    for (uint32_t body = ((BodyGroup *)(base + group))->first; body;
         body = *body_word(base, body, BODY_NEXT)) {
        *body_word(base, body, BODY_GROUP) = 0;
        *body_word(base, body, BODY_STATE) &= ~(uint32_t)BODY_CHAINED;
        ++visited;
    }
    return visited;
}

void fo2_group_adopt(unsigned char *base, uint32_t group)
{
    for (uint32_t body = ((BodyGroup *)(base + group))->first; body;
         body = *body_word(base, body, BODY_NEXT))
        *body_word(base, body, BODY_GROUP) = group;
}

void fo2_pair_mode(uint32_t record[2], uint8_t object_byte)
{
    record[1] = 0;
    record[0] = (object_byte & 1) ? 3u : 1u;
}

enum {
    BODY_SENSOR = 0x80000,     /* reported but not solved */
    BODY_TOUCHED = 0x100000,
    BODY_FIXED = 0x20000
};

static uint32_t word(const unsigned char *base, uint32_t address)
{
    return *(const uint32_t *)(base + address);
}

static void set_word(unsigned char *base, uint32_t address, uint32_t value)
{
    *(uint32_t *)(base + address) = value;
}

static bool joint_links(const unsigned char *base, uint32_t body, uint32_t other)
{
    const uint32_t sentinel = body + 0x130;
    for (uint32_t node = word(base, sentinel + 4); node != sentinel; node = word(base, node + 4))
        if (word(base, word(base, node + 8) + 4) == other)
            return true;
    return false;
}

Fo2ContactScan fo2_world_scan_contacts(unsigned char *base, uint32_t world,
                                       const Fo2ContactHooks *hooks,
                                       uint32_t marked[FO2_CONTACT_MARK_CAPACITY],
                                       uint32_t joined[FO2_CONTACT_JOIN_CAPACITY])
{
    Fo2ContactScan scan = {0};
    set_word(base, world + 0x908, word(base, world + 0x904));
    set_word(base, world + 0x8f0, word(base, world + 0x8ec));
    const uint32_t sentinel = world + 0x8dc;
    for (uint32_t node = word(base, sentinel + 4); node != sentinel; node = word(base, node + 4)) {
        const uint32_t body = word(base, node + 8);
        const uint32_t flags = word(base, body + 0xb8), mask = word(base, body + 0xa4);
        for (uint32_t link = word(base, body + 0x98); link; link = word(base, link + 4)) {
            const uint32_t tag = word(base, link);
            const uint32_t record = link - 12 * (tag & 1u) - 4;
            const uint32_t box = tag & ~1u;
            if (word(base, record) || !(word(base, box + 0x60) & mask))
                continue;
            const uint32_t other = word(base, box + 0x6c);
            if (joint_links(base, body, other))
                continue;
            set_word(base, record, 1);
            const uint32_t other_flags = word(base, other + 0xb8);
            bool skip = false;
            if ((flags & BODY_FIXED) && ((other_flags & BODY_FIXED) || !(other_flags & 1u)))
                skip = true;
            if (!skip) {
                const uint32_t delta = word(base, body + 0x88) - word(base, other + 0x88);
                const uint32_t distance = (int32_t)delta < 0 ? 0u - delta : delta;
                const uint32_t gap = distance - word(base, other + 0x8c) - word(base, body + 0x8c);
                skip = (int32_t)gap >= 0 ||
                       !hooks->overlap(hooks->context, body, other);
            }
            if (skip || ((other_flags | flags) & BODY_SENSOR)) {
                if (scan.marked >= FO2_CONTACT_MARK_CAPACITY)
                    abort();
                marked[scan.marked++] = record;
                if (!skip) {
                    if (flags & BODY_SENSOR)
                        set_word(base, body + 0xb8, word(base, body + 0xb8) | BODY_TOUCHED);
                    if (other_flags & BODY_SENSOR)
                        set_word(base, other + 0xb8, word(base, other + 0xb8) | BODY_TOUCHED);
                }
                continue;
            }
            hooks->push_contact(hooks->context, record, other);
            if (word(base, other + 0xb8) & 0x41u)
                continue;
            const uint32_t group = word(base, other + 0xb0);
            if (!group) {
                set_word(base, other + 0xb8, word(base, other + 0xb8) | 0x40u);
                if (scan.joined >= FO2_CONTACT_JOIN_CAPACITY)
                    abort();
                joined[scan.joined++] = other;
                continue;
            }
            for (uint32_t member = word(base, group + 4); member; member = word(base, member + 0xb4)) {
                set_word(base, member + 0xb8, word(base, member + 0xb8) | 0x40u);
                if (scan.joined >= FO2_CONTACT_JOIN_CAPACITY)
                    abort();
                joined[scan.joined++] = member;
            }
        }
    }
    scan.first_marked = scan.marked ? marked[0] : 0;
    for (uint32_t i = scan.marked; i-- > 0;)
        set_word(base, marked[i], 0);
    for (uint32_t i = 0; i < scan.joined; ++i)
        hooks->join(hooks->context, joined[i]);
    return scan;
}

Fo2VectorReserve fo2_vector_reserve_records(unsigned char *base, uint32_t vector, uint32_t count,
                                            Fo2Reallocate reallocate, void *context)
{
    const uint32_t begin = word(base, vector), end = word(base, vector + 4), limit = word(base, vector + 8);
    Fo2VectorReserve result = {false, count * 36u, limit - begin, begin, end - begin, 0};
    if (result.room >= result.bytes)
        return result;
    result.new_begin = reallocate(context, begin, result.bytes);
    result.grown = true;
    set_word(base, vector, result.new_begin);
    set_word(base, vector + 4, result.new_begin + result.used);
    set_word(base, vector + 8, result.new_begin + result.bytes);
    return result;
}

void fo2_world_run_queue(unsigned char *base, uint32_t world, Fo2QueueCallback callback, void *context)
{
    const uint32_t end = word(base, world + 0x8d4);
    for (uint32_t cursor = word(base, world + 0x8d0); cursor != end;) {
        const uint32_t body = word(base, cursor);
        callback(context, body, word(base, world + 0x20724), word(base, body + 0x144), cursor, end);
        cursor += 4;
        set_word(base, body + 0xb8, word(base, body + 0xb8) & ~(uint32_t)FO2_BODY_QUEUED);
    }
    set_word(base, world + 0x8d4, word(base, world + 0x8d0));
}

Fo2BodyRemoval fo2_world_remove_body(unsigned char *base, uint32_t world, uint32_t body,
                                     const Fo2RemoveHooks *hooks)
{
    Fo2BodyRemoval r = {0};
    if (!(word(base, body + 0xb8) & FO2_BODY_IN_SWEEP))
        return r;
    r.in_sweep = true;
    hooks->release(hooks->context, body);
    hooks->leave_sweep(hooks->context, body);
    r.flags = word(base, body + 0xb8) & ~(uint32_t)FO2_BODY_IN_SWEEP;
    set_word(base, body + 0xb8, r.flags);
    if (!(r.flags & FO2_BODY_QUEUED))
        return r;
    r.queued = true;
    const uint32_t end = word(base, world + 0x8d4);
    set_word(base, body + 0xb8, r.flags & ~(uint32_t)FO2_BODY_QUEUED);
    uint32_t slot = word(base, world + 0x8d0);
    r.last_a = slot;
    r.last_b = end;
    if (slot != end) {
        for (;;) {
            r.last_a = word(base, slot);
            r.last_b = body;
            if (r.last_a == body)
                break;
            slot += 4;
            r.last_a = slot;
            r.last_b = end;
            if (slot == end)
                break;
        }
    }
    r.position = slot;
    r.old_end = end;
    r.slots = (uint32_t)((int32_t)(end - slot) >> 2);
    if ((int32_t)r.slots > 1) {
        r.moved = true;
        hooks->move(hooks->context, slot, slot + 4, r.slots * 4u - 4u);
    }
    set_word(base, world + 0x8d4, end - 4u);
    return r;
}

static void create_vector(unsigned char *base, uint32_t vector, const Fo2WorldHooks *hooks)
{
    set_word(base, vector, 0);
    set_word(base, vector + 4, 0);
    set_word(base, vector + 8, 0);
    const uint32_t block = hooks->allocate(hooks->context, FO2_WORLD_BLOCK_BYTES);
    set_word(base, vector, block);
    set_word(base, vector + 4, block);
    set_word(base, vector + 8, block + FO2_WORLD_BLOCK_BYTES);
}

void fo2_world_create(unsigned char *base, uint32_t world, const Fo2WorldHooks *hooks)
{
    hooks->init_sweep(hooks->context, world);
    create_vector(base, world + 0x8d0, hooks);
    const uint32_t sentinel = world + 0x8dc;
    set_word(base, sentinel + 0xc, 0);
    set_word(base, sentinel, sentinel);
    set_word(base, sentinel + 4, sentinel);
    create_vector(base, world + 0x8ec, hooks);
    create_vector(base, world + 0x8f8, hooks);
    create_vector(base, world + 0x904, hooks);
    for (uint32_t i = 0; i < FO2_WORLD_OBJECTS; ++i)
        set_word(base, world + 0xf720 + FO2_WORLD_OBJECT_BYTES * i, 0x0067bc0c);
    const uint32_t records = world + 0x20754;
    set_word(base, records, 0);
    set_word(base, records + 4, 0);
    set_word(base, records + 8, 0);
    hooks->reserve_records(hooks->context, records, 0x18);
    set_word(base, world + 0x20748, 0);
    set_word(base, world + 0xf71c, 0);
    set_word(base, world + 0xf714, 0);
    set_word(base, world + 0x20720, 0);
    set_word(base, world + 0x2074c, 0);
    set_word(base, world + 0x2073c, 0x3dcccccd);
    set_word(base, world + 0x20738, 0x3727c5ac);
    set_word(base, world + 0x20740, 0x3e800000);
    set_word(base, world + 0x20744, 0x3fa00000);
    set_word(base, world + 0x910, 0x3f800000);
}

void fo2_world_destroy(unsigned char *base, uint32_t world, const Fo2WorldDestroyHooks *hooks)
{
    const uint32_t records = word(base, world + 0x20754);
    set_word(base, world + 0x20758, records);
    hooks->release(hooks->context, records);
    for (uint32_t i = FO2_WORLD_OBJECTS; i-- > 0;)
        set_word(base, world + 0x20720 - FO2_WORLD_OBJECT_BYTES * (FO2_WORLD_OBJECTS - i), 0x0066a064);
    hooks->release(hooks->context, word(base, world + 0x904));
    hooks->release(hooks->context, word(base, world + 0x8f8));
    hooks->release(hooks->context, word(base, world + 0x8ec));
    hooks->clear_list(hooks->context, world + 0x8dc);
    hooks->release(hooks->context, word(base, world + 0x8d0));
    hooks->release_pool(hooks->context, world + 0x858);
}

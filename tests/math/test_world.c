#include "physics/world.h"

#include <assert.h>

static uint32_t move_log[3];

static uint32_t reallocate_stub(void *context, uint32_t old_block, uint32_t bytes)
{
    (void)context;
    (void)old_block;
    (void)bytes;
    return 0x80;
}

static void noop_hook(void *context, uint32_t body)
{
    (void)context;
    (void)body;
}

static void move_hook(void *context, uint32_t destination, uint32_t source, uint32_t bytes)
{
    (void)context;
    move_log[0] = destination;
    move_log[1] = source;
    move_log[2] = bytes;
}

static uint32_t allocated, reserved_count, released[8], released_count, cleared;

static void init_hook(void *context, uint32_t world)
{
    (void)context;
    (void)world;
}

static uint32_t allocate_hook(void *context, uint32_t bytes)
{
    (void)context;
    assert(bytes == 0x1000);
    return 0x100000u + 0x10000u * ++allocated;
}

static void reserve_hook(void *context, uint32_t vector, uint32_t count)
{
    (void)context;
    reserved_count = count;
    assert(vector == 0x1000 + 0x20754);
}

static void release_hook(void *context, uint32_t block)
{
    (void)context;
    released[released_count++] = block;
}

static void clear_hook(void *context, uint32_t sentinel)
{
    (void)context;
    cleared = sentinel;
}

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
    {
        /* A vector of 36-byte records grows only when it is too small. */
        static _Alignas(16) unsigned char arena[0x100];
        uint32_t *words = (uint32_t *)arena;
        words[0] = 0x40;
        words[1] = 0x40 + 36;
        words[2] = 0x40 + 72;
        Fo2VectorReserve r = fo2_vector_reserve_records(arena, 0, 2, reallocate_stub, 0);
        assert(!r.grown && r.room == 72 && r.bytes == 72 && words[0] == 0x40);
        r = fo2_vector_reserve_records(arena, 0, 3, reallocate_stub, 0);
        assert(r.grown && r.used == 36 && words[0] == 0x80 && words[1] == 0x80 + 36 && words[2] == 0x80 + 108);
    }
    {
        /* A queued body leaves the queue and the slots behind it move forward. */
        static _Alignas(16) unsigned char arena[0x1000];
        uint32_t *w = (uint32_t *)arena;
        enum { WORLD = 0x100, QUEUE = 0x800, BODY = 0x400 };
        move_log[0] = 0;
        w[(WORLD + 0x8d0) / 4] = QUEUE;
        w[(WORLD + 0x8d4) / 4] = QUEUE + 12;
        w[QUEUE / 4] = 1;
        w[QUEUE / 4 + 1] = BODY;
        w[QUEUE / 4 + 2] = 3;
        w[(BODY + 0xb8) / 4] = FO2_BODY_IN_SWEEP | FO2_BODY_QUEUED | 1;
        const Fo2RemoveHooks hooks = {noop_hook, noop_hook, move_hook, 0};
        const Fo2BodyRemoval r = fo2_world_remove_body(arena, WORLD, BODY, &hooks);
        assert(r.in_sweep && r.queued && r.moved && r.position == QUEUE + 4 && r.slots == 2);
        assert(w[(BODY + 0xb8) / 4] == 1 && w[(WORLD + 0x8d4) / 4] == QUEUE + 8);
        assert(move_log[0] == QUEUE + 4 && move_log[1] == QUEUE + 8 && move_log[2] == 4);
    }
    {
        /* The world takes four blocks in order and 0x400 objects; it frees them in the other order. */
        static _Alignas(16) unsigned char arena[0x22000];
        const uint32_t world = 0x1000;
        const uint32_t *w = (const uint32_t *)(arena + world);
        const Fo2WorldHooks hooks = {init_hook, allocate_hook, reserve_hook, 0};
        fo2_world_create(arena, world, &hooks);
        assert(allocated == 4 && reserved_count == 0x18);
        assert(w[0x8d0 / 4] == 0x110000 && w[0x8d4 / 4] == 0x110000 && w[0x8d8 / 4] == 0x111000);
        assert(w[0x8ec / 4] == 0x120000 && w[0x8f8 / 4] == 0x130000 && w[0x904 / 4] == 0x140000);
        assert(w[0x908 / 4] == 0x140000 && w[0x90c / 4] == 0x141000);
        assert(w[0x8dc / 4] == world + 0x8dc && w[0x8e0 / 4] == world + 0x8dc && w[0x8e8 / 4] == 0);
        assert(w[0xf720 / 4] == 0x67bc0c && w[(0xf720 + 0x44 * 0x3ff) / 4] == 0x67bc0c);
        assert(w[0x20738 / 4] == 0x3727c5ac && w[0x910 / 4] == 0x3f800000);
        ((uint32_t *)(arena + world))[0x20754 / 4] = 0x777000;
        const Fo2WorldDestroyHooks down = {release_hook, clear_hook, release_hook, 0};
        fo2_world_destroy(arena, world, &down);
        assert(released_count == 6 && released[0] == 0x777000 && released[1] == 0x140000);
        assert(released[2] == 0x130000 && released[3] == 0x120000 && released[4] == 0x110000);
        assert(released[5] == world + 0x858 && cleared == world + 0x8dc);
        assert(w[0x20758 / 4] == 0x777000);
        assert(w[0xf720 / 4] == 0x66a064 && w[(0x20720 - 0x44) / 4] == 0x66a064);
    }
    return 0;
}

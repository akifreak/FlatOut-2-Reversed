#include "physics/world_step.h"

#include <string.h>

enum {
    WORLD_QUEUE = 0x8D0,          /* vector of bodies that wait for their callback */
    WORLD_BODIES = 0x8DC,         /* sentinel of the circular list of bodies */
    WORLD_FIRST_BODY = 0x8E0,
    WORLD_ISLAND_BODIES = 0x8EC,  /* vector: the bodies of the island being built */
    WORLD_ISLAND_JOINTS = 0x8F8,  /* vector: its joints */
    WORLD_CONTACT_COUNT = 0xF714,
    WORLD_JOINT_COUNT = 0x20720,
    WORLD_FLAGS = 0x20748,
    BODY_STATE = 0xB8, BODY_VELOCITY = 0xD0, BODY_SPIN = 0xE0, BODY_MARK = 0xEC,
    BODY_FORCE = 0xF0, BODY_JOINTS = 0xFC, BODY_TORQUE = 0x100,
    BODY_SLOW_STEPS = 0x114, BODY_STEPS = 0x116,
    BODY_ARGUMENT = 0x144, BODY_STEP_FUNCTION = 0x14C, BODY_QUEUE_FUNCTION = 0x150,
    LINK_JOINT = 0, LINK_OTHER = 4, LINK_NEXT = 8,
    JOINT_VISITED = 0x0C
};

/* Bits of the state word at +0xB8 that the step reads or writes. */
enum {
    STATE_MOVED = 0x30,        /* the sweep needs the body's new bounds */
    STATE_AWAKE = 0x80,        /* a body with it keeps its island out of the freeze */
    STATE_QUEUED = 0x1000,
    STATE_NO_SLEEP = 0x10000,
    STATE_FROZEN = 0x20000,
    STATE_RESTING = 0x4,       /* with 0x10000: the bodies that P5 looks at */
    /* the flags at +0x20748 of the world */
    WORLD_FREEZE_ISLANDS = 0x2,
    WORLD_THAW_ALL = 0x4
};

/* P5's limits: more than 12 slow steps or more than 2000 steps in all (the
 * counters are signed 16-bit words). The two speeds, squared, are the floats at
 * 0x0067E19C (0.0225) and 0x0067E198 (1.44). */
enum { SLOW_STEPS_LIMIT = 12, STEPS_LIMIT = 2000, SLOW_LINEAR_BITS = 0x3CB851EC, SLOW_ANGULAR_BITS = 0x3FB851EC };

static uint32_t word(const unsigned char *base, uint32_t address)
{
    uint32_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_word(unsigned char *base, uint32_t address, uint32_t value)
{
    memcpy(base + address, &value, sizeof value);
}

static uint16_t half(const unsigned char *base, uint32_t address)
{
    uint16_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_half(unsigned char *base, uint32_t address, uint16_t value)
{
    memcpy(base + address, &value, sizeof value);
}

static float real(const unsigned char *base, uint32_t address)
{
    float value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static float float_from_bits(uint32_t bits)
{
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

/* A vector of guest words: begin, end, end of the allocation. */
enum { VECTOR_BEGIN = 0, VECTOR_END = 4, VECTOR_LIMIT = 8 };

/* The original's growth, the same at its four sites: only a full vector
 * grows, to three halves of its length but at least four words. */
static void make_room(unsigned char *base, uint32_t vector, const Fo2WorldStepHooks *hooks)
{
    const uint32_t begin = word(base, vector + VECTOR_BEGIN);
    const uint32_t end = word(base, vector + VECTOR_END);
    const uint32_t limit = word(base, vector + VECTOR_LIMIT);
    if (end != limit)
        return;
    const int32_t used = (int32_t)(end - begin) >> 2;
    const int32_t wanted = used < 4 ? 4 : (int32_t)(3u * (uint32_t)used) >> 1;
    const int32_t room = (int32_t)(limit - begin) >> 2;
    if (room >= wanted)
        return;
    const uint32_t bytes = (uint32_t)wanted << 2;
    const uint32_t block = hooks->resize(hooks->context, begin, bytes);
    set_word(base, vector + VECTOR_BEGIN, block);
    set_word(base, vector + VECTOR_END, block + ((uint32_t)used << 2));
    set_word(base, vector + VECTOR_LIMIT, block + bytes);
}

static void push_word(unsigned char *base, uint32_t vector, uint32_t value,
                      const Fo2WorldStepHooks *hooks)
{
    make_room(base, vector, hooks);
    const uint32_t end = word(base, vector + VECTOR_END);
    set_word(base, end, value);
    set_word(base, vector + VECTOR_END, end + 4);
}

static void empty_vector(unsigned char *base, uint32_t vector)
{
    set_word(base, vector + VECTOR_END, word(base, vector + VECTOR_BEGIN));
}

void fo2_world_step(unsigned char *base, uint32_t world, uint32_t step,
                    const Fo2WorldStepHooks *hooks)
{
    const uint32_t sentinel = world + WORLD_BODIES;
    const uint32_t islands_bodies = world + WORLD_ISLAND_BODIES;
    const uint32_t islands_joints = world + WORLD_ISLAND_JOINTS;

    /* P0 */
    set_word(base, world + WORLD_CONTACT_COUNT, 0);
    set_word(base, world + WORLD_JOINT_COUNT, 0);
    hooks->scan_contacts(hooks->context, world);

    /* P1 */
    for (uint32_t node = word(base, world + WORLD_FIRST_BODY); node != sentinel;
         node = word(base, node + 4)) {
        const uint32_t body = word(base, node + 8);
        hooks->rebuild_joint_chain(hooks->context, body);
        const uint32_t function = word(base, body + BODY_STEP_FUNCTION);
        set_word(base, body + BODY_MARK, 0);
        if (function)
            hooks->body_callback(hooks->context, function, step, word(base, body + BODY_ARGUMENT));
    }

    /* P2 */
    hooks->narrowphase(hooks->context, world);
    empty_vector(base, islands_bodies);
    empty_vector(base, islands_joints);

    /* P3: every body without a mark seeds an island. The bodies still to visit
     * wait on a stack; a body is marked when it is taken off the stack (the
     * seed) or when it is put on it (the others). */
    uint32_t work[FO2_WORLD_STEP_WORKLIST];
    for (uint32_t node = word(base, world + WORLD_FIRST_BODY); node != sentinel;
         node = word(base, node + 4)) {
        const uint32_t seed = word(base, node + 8);
        if (word(base, seed + BODY_MARK))
            continue;
        uint32_t waiting = 0, flags = 0;
        work[waiting++] = seed;
        while (waiting) {
            const uint32_t body = work[--waiting];
            push_word(base, islands_bodies, body, hooks);
            set_word(base, body + BODY_MARK, 1);
            flags |= word(base, body + BODY_STATE);
            for (uint32_t link = word(base, body + BODY_JOINTS); link;
                 link = word(base, link + LINK_NEXT)) {
                const uint32_t joint = word(base, link + LINK_JOINT);
                if (word(base, joint + JOINT_VISITED))
                    continue;
                set_word(base, joint + JOINT_VISITED, 1);
                push_word(base, islands_joints, joint, hooks);
                const uint32_t other = word(base, link + LINK_OTHER);
                if (other && !word(base, other + BODY_MARK) && waiting < FO2_WORLD_STEP_WORKLIST) {
                    work[waiting++] = other;
                    set_word(base, other + BODY_MARK, 1);
                }
            }
        }
        const bool freeze_islands = base[world + WORLD_FLAGS] & WORLD_FREEZE_ISLANDS;
        if (freeze_islands && !(flags & STATE_AWAKE)) {
            /* Nothing in the island wants to move: hold it. */
            const uint32_t end = word(base, world + WORLD_ISLAND_BODIES + VECTOR_END);
            for (uint32_t slot = word(base, islands_bodies); slot != end; slot += 4) {
                const uint32_t body = word(base, slot);
                set_word(base, body + BODY_STATE, word(base, body + BODY_STATE) | STATE_FROZEN);
                for (uint32_t i = 0; i < 12; i += 4) {
                    set_word(base, body + BODY_FORCE + i, 0);
                    set_word(base, body + BODY_TORQUE + i, 0);
                }
            }
        } else {
            hooks->solve(hooks->context, world, islands_bodies, islands_joints);
            if (freeze_islands) {
                const uint32_t end = word(base, world + WORLD_ISLAND_BODIES + VECTOR_END);
                for (uint32_t slot = word(base, islands_bodies); slot != end; slot += 4) {
                    const uint32_t body = word(base, slot);
                    set_word(base, body + BODY_STATE, word(base, body + BODY_STATE) & ~(uint32_t)STATE_FROZEN);
                }
            }
        }
        empty_vector(base, islands_bodies);
        empty_vector(base, islands_joints);
    }

    /* P4: the sweep, the moved bits, the queue. */
    hooks->update_sweep(hooks->context, world, sentinel);
    for (uint32_t node = word(base, world + WORLD_FIRST_BODY); node != sentinel;
         node = word(base, node + 4)) {
        const uint32_t body = word(base, node + 8);
        uint32_t flags = word(base, body + BODY_STATE) & ~(uint32_t)STATE_MOVED;
        const uint32_t attachment = word(base, body + BODY_QUEUE_FUNCTION);
        set_word(base, body + BODY_STATE, flags);
        if (attachment && !(flags & STATE_QUEUED)) {
            flags |= STATE_QUEUED;
            set_word(base, body + BODY_STATE, flags);
            push_word(base, world + WORLD_QUEUE, body, hooks);
        }
    }

    /* P5: the bodies that rest go into the first vector. */
    empty_vector(base, islands_bodies);
    for (uint32_t node = word(base, world + WORLD_FIRST_BODY); node != sentinel;
         node = word(base, node + 4)) {
        const uint32_t body = word(base, node + 8);
        const uint32_t flags = word(base, body + BODY_STATE);
        if ((flags & (STATE_RESTING | STATE_NO_SLEEP)) && !(flags & STATE_FROZEN)) {
            if (fo2_body_is_slow(real(base, body + BODY_VELOCITY), real(base, body + BODY_VELOCITY + 4),
                                 real(base, body + BODY_VELOCITY + 8), real(base, body + BODY_SPIN),
                                 real(base, body + BODY_SPIN + 4), real(base, body + BODY_SPIN + 8)))
                set_half(base, body + BODY_SLOW_STEPS, (uint16_t)(half(base, body + BODY_SLOW_STEPS) + 1));
            else
                set_half(base, body + BODY_SLOW_STEPS, 0);
            set_half(base, body + BODY_STEPS, (uint16_t)(half(base, body + BODY_STEPS) + 1));
            if (!(flags & STATE_NO_SLEEP) &&
                ((int16_t)half(base, body + BODY_SLOW_STEPS) > SLOW_STEPS_LIMIT ||
                 (int16_t)half(base, body + BODY_STEPS) > STEPS_LIMIT))
                push_word(base, islands_bodies, body, hooks);
        }
        if (base[world + WORLD_FLAGS] & WORLD_THAW_ALL)
            set_word(base, body + BODY_STATE, word(base, body + BODY_STATE) & ~(uint32_t)STATE_FROZEN);
    }

    /* P6: they leave the world. The vector is read again after every release. */
    int32_t count = (int32_t)(word(base, islands_bodies + VECTOR_END) - word(base, islands_bodies)) >> 2;
    if (count) {
        uint32_t index = 0;
        do {
            const uint32_t body = word(base, word(base, islands_bodies) + 4 * index);
            hooks->release_body(hooks->context, world, body);
            ++index;
            count = (int32_t)(word(base, islands_bodies + VECTOR_END) - word(base, islands_bodies)) >> 2;
        } while (index < (uint32_t)count);
    }
}

bool fo2_body_is_slow(float vx, float vy, float vz, float wx, float wy, float wz)
{
    const double linear = ((double)vx * vx + (double)vy * vy) + (double)vz * vz;
    if (linear > (double)float_from_bits(SLOW_LINEAR_BITS))
        return false;
    const double angular = ((double)wx * wx + (double)wy * wy) + (double)wz * wz;
    return !(angular > (double)float_from_bits(SLOW_ANGULAR_BITS));
}

#include "physics/world_step.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The world step on a small guest: the bodies' islands, the freeze, the vectors'
 * growth, the counters of P5 and the order of the calls. */
enum {
    WORLD = 0x1000, SENTINEL = WORLD + 0x8DC, NODES = 0x30000, BODIES = 0x31000, BODY_STRIDE = 0x180,
    LINKS = 0x40000, JOINTS = 0x41000, HEAP = 0x50000, HEAP_STRIDE = 0x1000, MEMORY = 0x60000
};

static unsigned char memory[MEMORY];

static void check(int condition, const char *what)
{
    if (!condition) {
        fprintf(stderr, "test_world_step: %s\n", what);
        exit(EXIT_FAILURE);
    }
}

static uint32_t get(uint32_t address)
{
    uint32_t value;
    memcpy(&value, memory + address, sizeof value);
    return value;
}

static void put(uint32_t address, uint32_t value)
{
    memcpy(memory + address, &value, sizeof value);
}

static void putf(uint32_t address, float value)
{
    memcpy(memory + address, &value, sizeof value);
}

static uint16_t get16(uint32_t address)
{
    uint16_t value;
    memcpy(&value, memory + address, sizeof value);
    return value;
}

typedef struct {
    char calls[256];
    unsigned count, blocks;
    uint32_t solved_bodies[8][32], solved_joints[8][32];
    unsigned solved, solved_body_count[8], solved_joint_count[8];
    uint32_t callback_steps[4], callback_arguments[4];
    unsigned callbacks;
    unsigned released[8], released_count;
    uint32_t resize_sizes[16], resize_old[16];
    unsigned resizes;
} Log;

static Log log_;

static void note(char c)
{
    log_.calls[log_.count++] = c;
}

static void scan(void *c, uint32_t world) { (void)c; check(world == WORLD, "scan world"); note('S'); }
static void rebuild(void *c, uint32_t body) { (void)c; (void)body; note('r'); }
static void callback(void *c, uint32_t function, uint32_t step, uint32_t argument)
{
    (void)c;
    check(function == 0x1234, "callback function");
    log_.callback_steps[log_.callbacks] = step;
    log_.callback_arguments[log_.callbacks++] = argument;
    note('c');
}
static void narrowphase(void *c, uint32_t world) { (void)c; (void)world; note('N'); }
static uint32_t resize(void *c, uint32_t block, uint32_t bytes)
{
    (void)c;
    const uint32_t result = HEAP + HEAP_STRIDE * log_.blocks++;
    log_.resize_old[log_.resizes] = block;
    log_.resize_sizes[log_.resizes++] = bytes;
    if (block)
        memmove(memory + result, memory + block, bytes);
    return result;
}
static void solve(void *c, uint32_t world, uint32_t bodies, uint32_t joints)
{
    (void)c;
    check(bodies == world + 0x8EC && joints == world + 0x8F8, "solver vectors");
    const unsigned i = log_.solved++;
    const uint32_t begin = get(bodies), end = get(bodies + 4);
    for (uint32_t p = begin; p != end; p += 4)
        log_.solved_bodies[i][log_.solved_body_count[i]++] = get(p);
    for (uint32_t p = get(joints); p != get(joints + 4); p += 4)
        log_.solved_joints[i][log_.solved_joint_count[i]++] = get(p);
    note('V');
}
static void sweep(void *c, uint32_t world, uint32_t sentinel)
{
    (void)c;
    check(sentinel == world + 0x8DC, "sweep sentinel");
    note('W');
}
static void release(void *c, uint32_t world, uint32_t body)
{
    (void)c;
    check(world == WORLD, "release world");
    log_.released[log_.released_count++] = body;
    note('R');
}

static const Fo2WorldStepHooks hooks = {NULL, scan, rebuild, callback, narrowphase, resize, solve, sweep, release};

static uint32_t body_at(unsigned i) { return BODIES + BODY_STRIDE * i; }

/* A world of `count` bodies in its list, no joints, no vectors. */
static void make_world(unsigned count)
{
    memset(memory, 0, sizeof memory);
    log_ = (Log){0};
    uint32_t previous = SENTINEL;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t node = NODES + 0x10 * i;
        put(node, previous);
        put(node + 8, body_at(i));
        put(previous + 4, node);
        previous = node;
    }
    put(previous + 4, SENTINEL);
    put(SENTINEL, previous);
    put(WORLD + 0xF714, 77);
    put(WORLD + 0x20720, 78);
}

/* A joint between a and b (b may be -1: against the track): two links, one in
 * the chain of each body. */
static void join(unsigned joint, unsigned a, int b)
{
    const uint32_t j = JOINTS + 0x50 * joint, link_a = LINKS + 0x20 * joint, link_b = link_a + 0x10;
    put(link_a, j);
    put(link_a + 4, b < 0 ? 0 : body_at((unsigned)b));
    put(link_a + 8, get(body_at(a) + 0xFC));
    put(body_at(a) + 0xFC, link_a);
    if (b >= 0) {
        put(link_b, j);
        put(link_b + 4, body_at(a));
        put(link_b + 8, get(body_at((unsigned)b) + 0xFC));
        put(body_at((unsigned)b) + 0xFC, link_b);
    }
}

static void test_order_and_islands(void)
{
    make_world(5);
    /* 0 - 1 - 2 are one island, 3 is alone, 4 is joined with 3 and the track. */
    join(0, 0, 1);
    join(1, 1, 2);
    join(2, 3, 4);
    join(3, 4, -1);
    put(body_at(1) + 0x14C, 0x1234);
    put(body_at(1) + 0x144, 99);
    put(body_at(2) + 0xEC, 5);          /* the marks are cleared in P1 */
    put(WORLD + 0x8EC, 0x7000);         /* a vector with room: no growth */
    put(WORLD + 0x8F0, 0x7000);
    put(WORLD + 0x8F4, 0x7000 + 64);
    put(WORLD + 0x8F8, 0x7100);
    put(WORLD + 0x8FC, 0x7100);
    put(WORLD + 0x900, 0x7100 + 64);
    fo2_world_step(memory, WORLD, 0x3c23d70a, &hooks);
    check(get(WORLD + 0xF714) == 0 && get(WORLD + 0x20720) == 0, "counts zeroed");
    check(!strcmp(log_.calls, "SrrcrrrNVVW"), "order of calls");
    check(log_.callbacks == 1 && log_.callback_steps[0] == 0x3c23d70a && log_.callback_arguments[0] == 99,
          "callback arguments");
    check(log_.solved == 2, "two islands");
    /* The first island: the seed, then the last joint pushed first (the chain is
     * a stack, so joint 0 of body 0 is visited, then body 1's chain reads joint 1 first). */
    check(log_.solved_body_count[0] == 3 && log_.solved_body_count[1] == 2, "island sizes");
    check(log_.solved_bodies[0][0] == body_at(0) && log_.solved_bodies[0][1] == body_at(1) &&
          log_.solved_bodies[0][2] == body_at(2), "island 0 order");
    check(log_.solved_joint_count[0] == 2 && log_.solved_joints[0][0] == JOINTS &&
          log_.solved_joints[0][1] == JOINTS + 0x50, "island 0 joints");
    check(log_.solved_bodies[1][0] == body_at(3) && log_.solved_bodies[1][1] == body_at(4), "island 1");
    check(log_.solved_joint_count[1] == 2, "island 1 joints");
    check(get(WORLD + 0x8F0) == get(WORLD + 0x8EC) && get(WORLD + 0x8FC) == get(WORLD + 0x8F8),
          "vectors emptied");
    check(get(JOINTS + 0xC) == 1 && get(JOINTS + 0x50 * 3 + 0xC) == 1, "joints visited");
}

static void test_growth(void)
{
    /* 20 bodies in a chain: the vector of bodies starts empty (no allocation). */
    make_world(20);
    for (unsigned i = 0; i + 1 < 20; ++i)
        join(i, i, (int)i + 1);
    fo2_world_step(memory, WORLD, 0, &hooks);
    check(log_.solved == 1 && log_.solved_body_count[0] == 20, "one island of 20");
    /* Words: from nothing to 4, then 6, 9, 13, 19, 28 (three halves of the used words);
     * the joints (19) stop at 19. */
    check(log_.resizes == 11, "eleven growths");
    check(get(WORLD + 0x8F4) - get(WORLD + 0x8EC) == 112 && get(WORLD + 0x8EC) != 0, "28 words for the bodies");
    check(get(WORLD + 0x900) - get(WORLD + 0x8F8) == 76, "19 words for the joints");
}

static void test_freeze(void)
{
    /* World flag 2: an island without a body with 0x80 is frozen, one with it is solved. */
    make_world(3);
    join(0, 0, 1);
    memory[WORLD + 0x20748] = 2;
    put(body_at(0) + 0xB8, 0x1);
    put(body_at(1) + 0xB8, 0x1 | 0x20000);
    put(body_at(2) + 0xB8, 0x80 | 0x20000);
    for (unsigned i = 0; i < 3; ++i)
        for (uint32_t k = 0xF0; k < 0x10C; k += 4)
            if (k != 0xFC)
                put(body_at(i) + k, 0x11111111);
    fo2_world_step(memory, WORLD, 0, &hooks);
    check(log_.solved == 1 && log_.solved_bodies[0][0] == body_at(2), "only the awake island is solved");
    check(get(body_at(0) + 0xB8) == (0x1 | 0x20000) && get(body_at(1) + 0xB8) == (0x1 | 0x20000),
          "frozen island");
    check(get(body_at(0) + 0xF0) == 0 && get(body_at(0) + 0xF8) == 0 && get(body_at(0) + 0x100) == 0 &&
          get(body_at(0) + 0x108) == 0 && get(body_at(0) + 0xFC) != 0 && get(body_at(0) + 0xEC) == 1,
          "force and torque cleared, the rest kept");
    check(get(body_at(2) + 0xB8) == 0x80, "solved island thawed");
    check(get(body_at(2) + 0xF0) == 0x11111111, "solved island's force kept");
    /* Without the flag everything is solved and nothing thawed or frozen. */
    make_world(2);
    put(body_at(0) + 0xB8, 0x20000);
    fo2_world_step(memory, WORLD, 0, &hooks);
    check(log_.solved == 2 && get(body_at(0) + 0xB8) == 0x20000, "no flag, no change");
}

static void test_queue_and_sweep(void)
{
    make_world(3);
    put(body_at(0) + 0xB8, 0x30 | 0x200);
    put(body_at(0) + 0x150, 0x4321);
    put(body_at(1) + 0xB8, 0x1000 | 0x30);
    put(body_at(1) + 0x150, 0x4321);          /* queued already */
    put(body_at(2) + 0xB8, 0x10);
    put(WORLD + 0x8D0, HEAP);                  /* queue: full, two words */
    put(WORLD + 0x8D4, HEAP + 8);
    put(WORLD + 0x8D8, HEAP + 8);
    put(HEAP, 0xAAAA);
    put(HEAP + 4, 0xBBBB);
    log_.blocks = 1;
    fo2_world_step(memory, WORLD, 0, &hooks);
    check(get(body_at(0) + 0xB8) == (0x200 | 0x1000) && get(body_at(1) + 0xB8) == 0x1000 &&
          get(body_at(2) + 0xB8) == 0, "moved bits cleared, queued bit set");
    check(get(WORLD + 0x8D0) == HEAP + 2 * HEAP_STRIDE && get(WORLD + 0x8D4) == HEAP + 2 * HEAP_STRIDE + 12 &&
          get(WORLD + 0x8D8) == HEAP + 2 * HEAP_STRIDE + 16, "queue grown to four words");
    check(get(HEAP + 2 * HEAP_STRIDE) == 0xAAAA && get(HEAP + 2 * HEAP_STRIDE + 4) == 0xBBBB &&
          get(HEAP + 2 * HEAP_STRIDE + 8) == body_at(0), "queue contents");
    /* The first growth is the island vector's (an empty vector), the second the queue's. */
    check(log_.resize_old[0] == 0 && log_.resize_old[1] == HEAP && log_.resize_sizes[1] == 16, "growth asked for 16 bytes");
}

static void test_rest(void)
{
    make_world(6);
    for (unsigned i = 0; i < 6; ++i)
        put(body_at(i) + 0xB8, 0x4);
    put(body_at(1) + 0xB8, 0x4 | 0x20000);     /* frozen: not counted */
    put(body_at(2) + 0xB8, 0x4 | 0x10000);     /* counted, never goes */
    put(body_at(3) + 0xB8, 0x2);               /* neither bit: not counted */
    putf(body_at(4) + 0xD0, 1.0f);             /* fast: the counter restarts */
    put(body_at(5) + 0xB8, 0x4);
    putf(body_at(5) + 0xE0, 1.2f);             /* above 1.44: restarts the count, but the 2001st step goes */
    put(body_at(0) + 0x114, 12);               /* 12 slow steps, the next makes 13 */
    put(body_at(4) + 0x114, 12);
    put(body_at(1) + 0x114, 12);
    put(body_at(2) + 0x114, 12);
    put(body_at(3) + 0x114, 12);
    put(body_at(5) + 0x116, 2000);             /* the 2001st step */
    memory[WORLD + 0x20748] = 4;
    fo2_world_step(memory, WORLD, 0, &hooks);
    check(log_.released_count == 2 && log_.released[0] == body_at(0) && log_.released[1] == body_at(5),
          "bodies 0 and 5 rest");
    check(get16(body_at(0) + 0x114) == 13 && get16(body_at(0) + 0x116) == 1, "counters of body 0");
    check(get16(body_at(4) + 0x114) == 0 && get16(body_at(4) + 0x116) == 1, "fast body restarts");
    check(get16(body_at(1) + 0x114) == 12 && get16(body_at(1) + 0x116) == 0, "frozen body untouched");
    check(get16(body_at(2) + 0x114) == 13 && get16(body_at(2) + 0x116) == 1, "no-sleep body counts");
    check(get16(body_at(3) + 0x114) == 12, "body without the bit untouched");
    check(get(body_at(1) + 0xB8) == 0x4, "world flag 4 thaws");
    /* The counters wrap as 16-bit words and the compare is signed. */
    make_world(1);
    put(body_at(0) + 0xB8, 0x4);
    put(body_at(0) + 0x114, 0x7FFF);
    put(body_at(0) + 0x116, 0x7FFF);
    fo2_world_step(memory, WORLD, 0, &hooks);
    check(get16(body_at(0) + 0x114) == 0x8000 && get16(body_at(0) + 0x116) == 0x8000 &&
          log_.released_count == 0, "a negative counter is not above the limit");
}

static void test_slow(void)
{
    check(fo2_body_is_slow(0, 0, 0, 0, 0, 0), "still");
    check(fo2_body_is_slow(0.149f, 0, 0, 0, 0, 0), "below the limit");
    check(!fo2_body_is_slow(0.15f, 0, 0, 0, 0, 0), "0.15f squared is just above 0.0225f");
    check(!fo2_body_is_slow(0.16f, 0, 0, 0, 0, 0), "above the linear limit");
    check(fo2_body_is_slow(0.05f, 0.05f, 0.05f, 1.0f, 0.5f, 0.2f), "slow in both");
    check(!fo2_body_is_slow(0, 0, 0, 1.2f, 0.1f, 0), "above the angular limit");
    check(fo2_body_is_slow(__builtin_nanf(""), 0, 0, 0, 0, 0), "NaN is not above the linear limit");
    check(fo2_body_is_slow(0, 0, 0, __builtin_nanf(""), 0, 0), "NaN is not above the angular limit");
    check(!fo2_body_is_slow(__builtin_nanf(""), 0, 0, 5, 0, 0), "NaN linear, fast angular");
}

int main(void)
{
    test_slow();
    test_order_and_islands();
    test_growth();
    test_freeze();
    test_queue_and_sweep();
    test_rest();
    puts("test_world_step passed");
    return 0;
}

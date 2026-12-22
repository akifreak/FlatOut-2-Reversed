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

static unsigned char memory[0x60000];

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

static float getf(uint32_t address)
{
    float value;
    memcpy(&value, memory + address, sizeof value);
    return value;
}

static void putf(uint32_t address, float value)
{
    memcpy(memory + address, &value, sizeof value);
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

enum {
    WORLD = 0x1000, FRAME = 0x30000, BODY_A = 0x34000, BODY_B = 0x34400, NODE_A = 0x35000,
    NODE_B = 0x35100, PAIR = 0x35200, PAIR_LIST = 0x35300, VECTOR_A = 0x35400, VECTOR_B = 0x35440,
    KEEP_A = 0x36000, KEEP_B = 0x36100
};

static unsigned calls_pair, calls_joint, calls_copy, calls_event;
static uint32_t joint_contact, event_argument;
static int contacts_to_make;

static int mock_pair(void *context, uint32_t world, uint32_t first, uint32_t second,
                     uint32_t contacts, int limit)
{
    (void)context;
    (void)world;
    (void)first;
    (void)second;
    (void)limit;
    ++calls_pair;
    for (int i = 0; i < contacts_to_make; ++i) {
        const uint32_t c = contacts + 0x38u * (uint32_t)i;
        memset(memory + c, 0, 0x38);
        putf(c + 8, 0.5f);          /* the point */
        putf(c + 0x14, 1.0f);       /* the normal: +z */
        putf(c + 0x30, 0.1f);       /* the depth */
    }
    return contacts_to_make;
}

static void mock_inherit(void *context, uint32_t body, uint32_t other) { (void)context; (void)body; (void)other; }
static void mock_group(void *context, uint32_t group) { (void)context; (void)group; }
static void mock_body_callback(void *context, uint32_t function, uint32_t step, uint32_t argument)
{
    (void)context; (void)function; (void)step; (void)argument;
}

static void mock_joint(void *context, uint32_t world, uint32_t body, uint32_t other, uint32_t contact,
                       uint32_t flags)
{
    (void)context;
    (void)world;
    (void)body;
    (void)other;
    (void)flags;
    ++calls_joint;
    joint_contact = contact;
}

static void mock_copy(void *context, uint32_t to, uint32_t from)
{
    (void)context;
    ++calls_copy;
    memcpy(memory + to, memory + from, 0x38);
}

static void mock_event(void *context, uint32_t function, uint32_t event)
{
    (void)context;
    (void)function;
    ++calls_event;
    event_argument = event;
}

static uint32_t mock_resize(void *context, uint32_t block, uint32_t bytes)
{
    (void)context;
    (void)block;
    (void)bytes;
    abort();
}

static void mock_body(void *context, uint32_t body) { (void)context; (void)body; }

static int mock_mesh(void *context, uint32_t grid, uint32_t body, uint32_t contacts, uint32_t table,
                     int limit, int flag)
{
    (void)context; (void)grid; (void)body; (void)contacts; (void)table; (void)limit; (void)flag;
    return 0;
}

static const Fo2NarrowHooks hooks = {
    NULL, mock_pair, mock_inherit, mock_group, mock_body_callback, mock_joint, mock_copy,
    mock_event, mock_resize, mock_body, mock_body, mock_mesh
};

/* Two unit boxes at rest on each other in the world's one pair: the first
 * falls with speed 1 along the contact normal. */
static void build_pair(void)
{
    memset(memory, 0, sizeof memory);
    const uint32_t bodies[2] = {BODY_A, BODY_B};
    for (int i = 0; i < 2; ++i) {
        putf(bodies[i] + 0x00, 1.0f);
        putf(bodies[i] + 0x14, 1.0f);
        putf(bodies[i] + 0x28, 1.0f);
        putf(bodies[i] + 0x10C, 1.0f);   /* weight */
        putf(bodies[i] + 0xDC, 1.0f);
        put(bodies[i] + 0x140, i ? VECTOR_B : VECTOR_A);
    }
    putf(BODY_A + 0xD8, -1.0f);          /* the first body moves down */
    put(VECTOR_A, KEEP_A);
    put(VECTOR_A + 4, KEEP_A);
    put(VECTOR_A + 8, KEEP_A + 0x38 * 4);
    put(VECTOR_B, KEEP_B);
    put(VECTOR_B + 4, KEEP_B);
    put(VECTOR_B + 8, KEEP_B + 0x38 * 4);
    put(NODE_A + 0x6C, BODY_A);
    put(NODE_B + 0x6C, BODY_B);
    put(PAIR + 4, NODE_A | 1);
    put(PAIR + 0x10, NODE_B);
    put(PAIR_LIST, PAIR);
    put(WORLD + 0x904, PAIR_LIST);
    put(WORLD + 0x908, PAIR_LIST + 4);
    contacts_to_make = 1;
    calls_pair = calls_joint = calls_copy = calls_event = 0;
}

static void test_pair(void)
{
    build_pair();
    put(BODY_A + 0xB8, 0x100);
    put(BODY_B + 0xB8, 0x100);
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(calls_pair == 1 && get(PAIR) == 0, "the pair is collided and its hit count reset");
    check(calls_joint == 1 && joint_contact == WORLD + 0x914, "the contact becomes a joint");
    check(get(WORLD + 0xF714) == 1, "the world counts it");
    const uint32_t c = WORLD + 0x914;
    check(getf(c + 0x18 + 8) == -1.0f && getf(c + 0x24 + 8) == 0.0f, "the point velocities");
    check(getf(FRAME + 0x84) == 1.0f, "the strongest contact's value");
    check(getf(FRAME + 0x6C + 8) == -1.0f && getf(FRAME + 0x78 + 8) == 0.5f,
          "the strongest contact's velocity and point");
    check(calls_copy == 2 && get(VECTOR_A + 4) == KEEP_A + 0x38 && get(VECTOR_B + 4) == KEEP_B + 0x38,
          "both bodies keep the pressing contact");
    check(getf(KEEP_A + 0x24) == 0.5f, "its impulse");
    check(getf(KEEP_A + 0x08) == 0.5f && getf(KEEP_A + 0x14) == 1.0f, "in the first body's frame");
    check(getf(KEEP_B + 0x14) == -1.0f && getf(KEEP_B + 0x18 + 8) == 1.0f,
          "the second body sees it reversed");
    check(getf(KEEP_A + 0x28) == 0.0f && getf(KEEP_B + 0x28) == 2.0f, "the shares");
    check(get(KEEP_A + 0x30) == BODY_A && get(KEEP_A + 0x34) == BODY_B &&
          get(KEEP_B + 0x30) == BODY_B && get(KEEP_B + 0x34) == BODY_A, "the bodies of the records");
    check(calls_event == 0, "no event without a function");
}

static void test_event_and_threshold(void)
{
    build_pair();
    put(WORLD + 0x2074C, 0x1234);
    putf(WORLD + 0x20750, 1.0f);
    put(BODY_B + 0xB8, 0x400);
    put(BODY_A + 0x11C, 0xBEEF0007u);
    put(BODY_B + 0x11C, 0x00090008u);
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(calls_event == 1 && event_argument == FRAME + 0x6C, "the strongest contact is reported");
    check(memory[FRAME + 0x88] == 7 && memory[FRAME + 0x8A] == 8, "with the bodies' ids");
    check(calls_copy == 0, "no body asked for records");

    build_pair();
    put(WORLD + 0x2074C, 0x1234);
    putf(WORLD + 0x20750, 1.5f);
    put(BODY_B + 0xB8, 0x400);
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(calls_event == 0, "a contact below the limit is not reported");

    build_pair();
    contacts_to_make = 0;
    putf(WORLD + 0x20750, 0.0f);
    put(WORLD + 0x2074C, 0x1234);
    put(BODY_A + 0xB8, 0x400);
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(calls_event == 1 && getf(FRAME + 0x84) == 0.0f, "an empty pair at a zero limit still reports");
}

static void test_watch(void)
{
    build_pair();
    put(BODY_B + 0xB8, 0x40);
    putf(BODY_B + 0x120, 0.5f);
    putf(BODY_B + 0x124, 7.0f);
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    /* the first body's point speed along the normal: -(-1 * 1 * 1) = 1 > 0.5 */
    check(get(BODY_B + 0xB8) == 0 && getf(BODY_B + 0x120) == 7.0f, "the watch fires and ends");
    build_pair();
    put(BODY_B + 0xB8, 0x40);
    putf(BODY_B + 0x120, 1.0f);
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(get(BODY_B + 0xB8) == 0x40, "a watch at its threshold does not fire");
}

int main(void)
{
    test_pair_limit();
    test_pair();
    test_event_and_threshold();
    test_watch();
    puts("test_narrowphase passed");
    return 0;
}

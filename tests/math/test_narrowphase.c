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
static uint32_t joint_other, joint_flags;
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
    joint_other = other;
    joint_flags = flags;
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

static unsigned calls_resize;
static uint32_t resized_bytes;

static uint32_t mock_resize(void *context, uint32_t block, uint32_t bytes)
{
    (void)context;
    ++calls_resize;
    resized_bytes = bytes;
    check(block == 0, "the first block is new");
    return 0x37000;
}

static unsigned calls_detach, calls_release, calls_mesh;
static uint32_t detached, released, mesh_body, mesh_contacts, mesh_limit;
static int mesh_flag, mesh_to_make;
static float mesh_speed[4];

static void mock_detach(void *context, uint32_t body) { (void)context; ++calls_detach; detached = body; }
static void mock_release(void *context, uint32_t body) { (void)context; ++calls_release; released = body; }

static int mock_mesh(void *context, uint32_t grid, uint32_t body, uint32_t contacts, uint32_t table,
                     int limit, int flag)
{
    (void)context; (void)grid; (void)table;
    ++calls_mesh;
    mesh_body = body;
    mesh_contacts = contacts;
    mesh_limit = (uint32_t)limit;
    mesh_flag = flag;
    for (int i = 0; i < mesh_to_make; ++i) {
        const uint32_t c = contacts + 0x38u * (uint32_t)i;
        memset(memory + c, 0, 0x38);
        putf(c + 0, 1.0f + (float)i);
        putf(c + 0x14, 1.0f);              /* the normal: +z */
        putf(c + 0x20, mesh_speed[i]);     /* the relative velocity along z */
        put(c + 0x34, (uint32_t)i);        /* the triangle's tag */
    }
    return mesh_to_make;
}

static const Fo2NarrowHooks hooks = {
    NULL, NULL, mock_pair, mock_inherit, mock_group, mock_body_callback, mock_joint, mock_copy,
    mock_event, mock_resize, mock_detach, mock_release, mock_mesh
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
    put(WORLD + 0x8DC, WORLD + 0x8DC);   /* an empty circular list of bodies */
    put(WORLD + 0x8E0, WORLD + 0x8DC);
    contacts_to_make = 1;
    mesh_to_make = 0;
    calls_pair = calls_joint = calls_copy = calls_event = 0;
    calls_detach = calls_release = calls_mesh = calls_resize = 0;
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

enum { WALKER = 0x38000, STILL = 0x38400, NODE_W = 0x35500, NODE_S = 0x35540, EVENTS = 0x38800 };

/* Put bodies on the world's list of bodies (nodes of previous, next, body). */
static void list_bodies(const uint32_t *nodes, const uint32_t *bodies, int count)
{
    uint32_t previous = WORLD + 0x8DC;
    for (int i = 0; i < count; ++i) {
        put(nodes[i] + 0, previous);
        put(nodes[i] + 8, bodies[i]);
        put(previous + 4, nodes[i]);
        previous = nodes[i];
    }
    put(previous + 4, WORLD + 0x8DC);
    put(WORLD + 0x8DC, previous);
}

static void test_watched_bodies(void)
{
    build_pair();
    contacts_to_make = 0;
    const uint32_t nodes[2] = {NODE_W, NODE_S}, bodies[2] = {WALKER, STILL};
    list_bodies(nodes, bodies, 2);
    put(WALKER + 0xB8, 0x40 | 0x800);
    put(STILL + 0xB8, 0x800);
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(calls_resize == 1 && resized_bytes == 16, "the first watched body makes room for four");
    check(get(WORLD + 0x8EC) == 0x37000 && get(WORLD + 0x8F0) == 0x37004 &&
          get(WORLD + 0x8F4) == 0x37010 && get(0x37000) == WALKER, "it is gathered");
    check(calls_detach == 1 && calls_release == 1 && detached == WALKER && released == WALKER,
          "and let go of");
    check(get(WALKER + 0xB8) == 0 && get(STILL + 0xB8) == 0, "its watch ends, the pending impact bit goes");
    check(calls_mesh == 0, "nothing asks the mesh");
}

static void test_mesh_pass(void)
{
    build_pair();
    contacts_to_make = 0;
    const uint32_t nodes[1] = {NODE_W}, bodies[1] = {WALKER};
    list_bodies(nodes, bodies, 1);
    put(WORLD + 0x8E8, 3);
    put(WORLD + 0x2074C, 0x1234);
    putf(WORLD + 0x20750, 2.5f);
    put(WORLD + 0x20754, EVENTS);
    put(WORLD + 0x20758, EVENTS);
    put(WORLD + 0x2075C, EVENTS + 0x24 * 2);
    put(WORLD + 0xF714, 5);
    put(WALKER + 0xB8, 0x2 | 0x8 | 0x400 | 0x800);
    put(WALKER + 0x11C, 7);
    mesh_to_make = 2;
    mesh_speed[0] = -2.0f;
    mesh_speed[1] = 3.0f;
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(calls_mesh == 1 && mesh_body == WALKER && mesh_contacts == WORLD + 0x914 + 5 * 0x38,
          "the mesh is asked at the world's cursor");
    check(mesh_limit == 5 && mesh_flag == 0, "a world with few bodies asks for five contacts");
    check(calls_joint == 2 && joint_other == 0 && joint_flags == 8, "each contact is a joint against the track");
    check(get(WORLD + 0xF714) == 7, "the world counts both");
    check(calls_event == 1 && event_argument == FRAME + 0x38, "the strongest is reported");
    check(getf(FRAME + 0x50) == 3.0f && getf(FRAME + 0x44) == 2.0f && get(FRAME + 0x58) == WALKER &&
          memory[FRAME + 0x56] == 2 && memory[FRAME + 0x54] == 7, "its value, point, kind, ids");
    check(get(WORLD + 0x20758) == EVENTS + 0x24 && getf(EVENTS + 0x18) == 3.0f &&
          get(EVENTS + 0x20) == WALKER, "and put on the world's list of events");

    /* A full list of events is not extended; a body that is not in motion is skipped. */
    put(WORLD + 0x20758, EVENTS + 0x24 * 2);
    put(WORLD + 0xF714, 5);
    put(WORLD + 0x8E8, 0x51);
    calls_mesh = 0;
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(mesh_limit == 1 && get(WORLD + 0x20758) == EVENTS + 0x24 * 2, "many bodies ask for one contact");
    put(WALKER + 0xB8, 0);
    calls_mesh = 0;
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(calls_mesh == 0, "a body without motion is skipped");
}

static void test_mesh_records(void)
{
    build_pair();
    contacts_to_make = 0;
    const uint32_t nodes[1] = {NODE_W}, bodies[1] = {WALKER};
    list_bodies(nodes, bodies, 1);
    putf(WALKER + 0x00, 1.0f);
    putf(WALKER + 0x14, 1.0f);
    putf(WALKER + 0x28, 1.0f);
    putf(WALKER + 0x30, 10.0f);
    putf(WALKER + 0x34, 20.0f);
    putf(WALKER + 0x38, 30.0f);
    putf(WALKER + 0x10C, 0.5f);
    put(WALKER + 0x140, VECTOR_A);
    put(VECTOR_A, KEEP_A);
    put(VECTOR_A + 4, KEEP_A);
    put(VECTOR_A + 8, KEEP_A + 0x38 * 2);
    put(WORLD + 0xF71C, 0x39000);
    put(0x39000 + 0x10 + 20, 0x8001);         /* the table entry of tag 1 */
    put(WALKER + 0xB8, 0x2 | 0x2000 | 0x400);
    mesh_to_make = 3;
    mesh_speed[0] = -2.0f;
    mesh_speed[1] = 4.0f;
    mesh_speed[2] = 1.0f;
    fo2_narrowphase(memory, WORLD, FRAME, &hooks);
    check(get(VECTOR_A + 4) == KEEP_A + 0x38 * 2, "the vector fills up and stops there");
    check(getf(KEEP_A + 0x00) == 1.0f - 10.0f && getf(KEEP_A + 0x04) == -20.0f &&
          getf(KEEP_A + 0x08) == -30.0f, "points are in the body's frame");
    check(getf(KEEP_A + 0x14) == 1.0f && getf(KEEP_A + 0x20) == -2.0f, "normals too, velocities as they are");
    check(getf(KEEP_A + 0x24) == 1.0f && getf(KEEP_A + 0x28) == 1.0f, "the impulse from the weight");
    check(get(KEEP_A + 0x2C) == 0u && get(KEEP_A + 0x30) == WALKER, "tag and body");
    check(get(KEEP_A + 0x38 + 0x2C) == 0x80010001u, "a masked surface word of the second");
    check(getf(KEEP_A + 0x38 + 0x24) == -2.0f, "its impulse");
    check(getf(FRAME + 0x50) == 4.0f, "the strongest of the two kept");
}

int main(void)
{
    test_pair_limit();
    test_pair();
    test_event_and_threshold();
    test_watch();
    test_watched_bodies();
    test_mesh_pass();
    test_mesh_records();
    puts("test_narrowphase passed");
    return 0;
}

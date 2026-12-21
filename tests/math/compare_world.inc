#include "physics/world.h"

/* A sweep with one body outside it, and a list of queued bodies that is
 * sometimes full so that its growth runs. The three routines of the world
 * each start from the same state and are compared with their lifted twins. */
static void build_world(int n, const float left[16], const float right[16])
{
    enum { BODY = GRID + 0x1000, VECTOR = GRID + 0x1400, NODES = GRID + 0x1600 };
    uint32_t state = 0x31415 + (uint32_t)n * 7727u;
    memset(memory + GRID, 0, GRID + 0x1800 - GRID);
    reset_guest(left, right);
    g_eax = GRID;
    sub_0056E180();
    MEM32(GRID + 0x858) = BLOCK;
    MEM32(GRID + 0x85c) = 28;
    MEM32(GRID + 0x860) = 4;
    MEM32(GRID + 0x86c) = 1;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(BLOCK + 32 * i) = i < 7 ? BLOCK + 32 * (i + 1) : 0;
    const uint32_t kinds[] = {FO2_BODY_ACTIVE, 0x10, 0x20, FO2_BODY_IN_SWEEP, FO2_BODY_QUEUED,
                              0x40, 0x20000, 0x8000};
    uint32_t flags = 0;
    for (unsigned i = 0; i < 8; ++i)
        if (scene_random(&state) & 1) flags |= kinds[i];
    MEM32(BODY + 0xb8) = flags;
    MEM32(BODY + 0x150) = n % 3 ? 0x1234 : 0;
    MEM32(BODY + 0x15c) = (unsigned)n / 3 % 2;
    MEM32(BODY + 0x12c) = 0xfeed;
    MEM32(BODY + 0x160) = NODES + 0x20;
    memcpy(memory + BODY, n % 2 ? left : right, 64);
    float geometry[6];
    for (unsigned k = 0; k < 3; ++k) {
        geometry[k] = (float)((int32_t)(scene_random(&state) % 41) - 20) / 1024.0f;
        geometry[3 + k] = (float)(scene_random(&state) % 6) / 1024.0f;
    }
    memcpy(memory + BODY + 0x108, geometry, sizeof geometry);
    MEM32(BODY + 0xbc) = BODY + 0x100;
    MEM32(BODY + 0x60 + 0x40) = 1;
    if (flags & FO2_BODY_IN_SWEEP) {
        /* A body that claims to be in the sweep has endpoints in its lists. */
        reset_guest(left, right);
        g_eax = BODY;
        g_edi = GRID;
        g_fpu_cw = 0;
        sub_0056E540();
    }
    const unsigned queued = (unsigned)n % 5;
    MEM32(GRID + 0x8d0) = VECTOR;
    MEM32(GRID + 0x8d4) = VECTOR + 4 * (queued < 4 ? queued : 4);
    MEM32(GRID + 0x8d8) = VECTOR + 16;
    for (unsigned i = 0; i < 4; ++i)
        MEM32(VECTOR + 4 * i) = 0x40000 + i;
    MEM32(GRID + 0x8e8) = 3;
    MEM32(NODES) = NODES + 0x20;
    MEM32(NODES + 4) = NODES + 0x40;
    MEM32(NODES + 0x20) = NODES;
    MEM32(NODES + 0x24) = NODES + 0x40;
    MEM32(NODES + 0x40) = NODES + 0x20;
    MEM32(NODES + 0x44) = NODES;
    MEM32(NODES) = NODES + 0x40;
    MEM32(NODES + 4) = NODES + 0x20;
    reset_guest(left, right);
    g_fpu_cw = (n % 4) << 10;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    MEM32(0x69d2fc) = 0;
    memset(memory + STACK - 600, 0x5a, 600);
}

static void compare_inertia(int n, const float left[16], const float right[16]);
static void compare_groups(int n, const float left[16], const float right[16]);
static void compare_scan(int n, const float left[16], const float right[16]);
static void compare_step(int n, const float left[16], const float right[16]);
static void compare_joint(int n, const float left[16], const float right[16]);
static void compare_queue(int n, const float left[16], const float right[16]);
static void compare_lifetime(int n, const float left[16], const float right[16]);

static void compare_world(int n, const float left[16], const float right[16])
{
    compare_inertia(n, left, right);
    compare_groups(n, left, right);
    compare_scan(n, left, right);
    compare_step(n, left, right);
    compare_joint(n, left, right);
    compare_queue(n, left, right);
    compare_lifetime(n, left, right);
    enum { BODY = GRID + 0x1000, NODES = GRID + 0x1600, SIZE = 0x1800 };
    build_world(n, left, right);
    g_eax = GRID;
    g_esi = BODY;
    check_adapter("enter sweep", n, sub_00565C40, __wrap_sub_00565C40, GRID, SIZE);
    build_world(n, left, right);
    g_eax = BODY;
    g_ecx = GRID;
    check_adapter("leave motion", n, sub_00565E30, __wrap_sub_00565E30, GRID, SIZE);
    /* A world with one body in its list takes another. Every second case has
     * a spare node, the others an empty pool for the refill. */
    build_world(n, left, right);
    MEM32(GRID + 0x8dc) = NODES + 0x20;
    MEM32(GRID + 0x8dc + 4) = NODES + 0x20;
    MEM32(GRID + 0x8dc + 0xc) = 1;
    MEM32(NODES + 0x20) = GRID + 0x8dc;
    MEM32(NODES + 0x24) = GRID + 0x8dc;
    MEM32(0x69d2fc) = n & 1 ? NODES + 0x60 : 0;
    MEM32(0x69d2fc + 4) = 12;
    MEM32(0x69d2fc + 8) = 4;
    MEM32(0x69d2fc + 0xc) = 0;
    MEM32(0x69d2fc + 0x10) = 0;
    MEM32(0x69d2fc + 0x14) = 1;
    MEM32(NODES + 0x60) = n & 2 ? NODES + 0x80 : 0;
    MEM32(NODES + 0x80) = 0;
    g_ebx = BODY;
    g_ecx = GRID;
    check_adapter("join world", n, sub_00565D50, __wrap_sub_00565D50, GRID, SIZE);
    build_world(n, left, right);
    g_eax = BODY;
    g_edi = GRID;
    check_adapter("release body", n, sub_00565DC0, __wrap_sub_00565DC0, GRID, SIZE);
}

/* The inertia of a body in world space, from its basis and two diagonals. */
static void compare_inertia(int n, const float left[16], const float right[16])
{
    float expected[16];
    reset_guest(left, right);
    g_eax = RIGHT;
    g_esi = LEFT;
    g_edi = RIGHT + 16;
    g_ecx = OUT;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_edx = 0x0badf00d;
    memset(memory + OUT, 0x5a, 0x80);
    memset(memory + STACK - 200, 0x5a, 200);
    MEM32(STACK + 4) = OUT + 0x40;
    check_adapter("world inertia", n, sub_00572C10, __wrap_sub_00572C10, LEFT, OUT + 0x80 - LEFT);
    fo2_world_inertia(expected, left, right);
    for (int row = 0; row < 3; ++row)
        if (memcmp(memory + OUT + row * 16, expected + row * 4, 12)) abort();
    fo2_world_inertia(expected, left, right + 4);
    for (int row = 0; row < 3; ++row)
        if (memcmp(memory + OUT + 0x40 + row * 16, expected + row * 4, 12)) abort();
    ++comparisons;
}

/* Chains of bodies, three of them, with the header at the front. */
static void compare_groups(int n, const float left[16], const float right[16])
{
    enum { HEADER = GRID + 0x1000, BODIES = GRID + 0x1100, BODY_STRIDE = 0x100 };
    const unsigned count = (unsigned)n % 3;
    memset(memory + HEADER, 0, 0x500);
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t body = BODIES + BODY_STRIDE * i;
        MEM32(body + 0xb8) = 0x1234567u * (i + 1) | (n & 1 ? 0x40u : 0);
        MEM32(body + 0xb0) = 0xdead0000u + i;
        MEM32(body + 0xb4) = i + 1 < count ? body + BODY_STRIDE : 0;
        MEM8(body + 8) = (uint8_t)(n >> i);
    }
    MEM32(HEADER) = count;
    MEM32(HEADER + 4) = count ? BODIES : 0;
    reset_guest(left, right);
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = BODIES + BODY_STRIDE * 2;
    g_eax = HEADER;
    g_edx = 0x0badf00d;
    check_adapter("group push", n, sub_0056F750, __wrap_sub_0056F750, GRID, 0x1800);
    g_esp = STACK;
    g_eax = HEADER;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    check_adapter("group release", n, sub_0056F770, __wrap_sub_0056F770, GRID, 0x1800);
    g_esp = STACK;
    g_eax = 0x0c0ffee0;
    g_ecx = HEADER;
    g_edx = 0x0badf00d;
    check_adapter("group adopt", n, sub_0056F7A0, __wrap_sub_0056F7A0, GRID, 0x1800);
    g_esp = STACK;
    g_ecx = BODIES + BODY_STRIDE * (unsigned)(n % 3);
    MEM32(STACK + 4) = HEADER + 0x80;
    MEM32(HEADER + 0x80) = 0x5a5a5a5a;
    MEM32(HEADER + 0x84) = 0x5a5a5a5a;
    check_adapter("pair mode", n, sub_0056F2B0, __wrap_sub_0056F2B0, GRID, 0x1800);
}

/* Four bodies, some of them in the world's list, with pair records between
 * them, each record in the chains of both bodies. Flags, masks, joint links and
 * groups are drawn from the case number. */
static void compare_scan(int n, const float left[16], const float right[16])
{
    enum {
        ESP = 0x400000, HEADER = GRID + 0xa00, LISTED = GRID + 0xa10, POOL = GRID + 0xa80,
        RECORDS = GRID + 0xb80, VECTOR = GRID + 0x1400, BODIES = GRID + 0x1440, STRIDE = 0x1c0,
        GEOMETRY = GRID + 0x2000, WORLD_SIZE = 0x2000
    };
    uint32_t state = 0x2468ace + (uint32_t)n * 104729u;
    memset(memory + GRID, 0, WORLD_SIZE);
    memset(memory + GEOMETRY, 0, 0x400);
    reset_guest(left, right);
    uint32_t body[4], listed = 0, record = RECORDS;
    const uint32_t kinds[] = {FO2_BODY_ACTIVE, 0x40, 0x20000, 0x80000, 0x100000};
    for (unsigned i = 0; i < 4; ++i) {
        body[i] = BODIES + STRIDE * i;
        /* A turned unit frame: the boxes of nearby bodies then overlap often. */
        memset(memory + body[i], 0, 64);
        for (unsigned row = 0; row < 3; ++row)
            for (unsigned col = 0; col < 3; ++col) {
                const float entry = (row == col) + (float)((int32_t)(scene_random(&state) % 9) - 4) / 32.0f;
                memcpy(memory + body[i] + 16 * row + 4 * col, &entry, 4);
            }
        for (unsigned k = 0; k < 3; ++k) {
            const float place = (float)((int32_t)(scene_random(&state) % 17) - 8) / 8.0f;
            memcpy(memory + body[i] + 0x30 + 4 * k, &place, 4);
        }
        uint32_t flags = 0;
        for (unsigned k = 0; k < 5; ++k)
            if (scene_random(&state) % (k ? 3 : 4) < (k ? 1u : 3u)) flags |= kinds[k];
        MEM32(body[i] + 0xb8) = flags;
        MEM32(body[i] + 0xa0) = 1u << scene_random(&state) % 3;
        MEM32(body[i] + 0xa4) = 1 + scene_random(&state) % 7;
        MEM32(body[i] + 0xac) = body[i];
        MEM32(body[i] + 0x88) = (uint32_t)((int32_t)(scene_random(&state) % 41) - 20);
        MEM32(body[i] + 0x8c) = scene_random(&state) % 24;
        MEM32(body[i] + 0xbc) = GEOMETRY + 0x100 * i;
        for (unsigned k = 0; k < 3; ++k) {
            const float center = (float)((int32_t)(scene_random(&state) % 41) - 20) / 16.0f;
            const float extent = (float)(1 + scene_random(&state) % 8) / 8.0f;
            memcpy(memory + GEOMETRY + 0x100 * i + 8 + 4 * k, &center, 4);
            memcpy(memory + GEOMETRY + 0x100 * i + 0x14 + 4 * k, &extent, 4);
        }
        MEM32(body[i] + 0x134) = body[i] + 0x130;
        MEM32(body[i] + 0x130) = body[i] + 0x130;
        if (scene_random(&state) % 4 == 0) {
            const uint32_t node = body[i] + 0x180, joint = body[i] + 0x1a0;
            MEM32(body[i] + 0x134) = node;
            MEM32(node + 4) = body[i] + 0x130;
            MEM32(node + 8) = joint;
            MEM32(joint + 4) = body[(i + 1 + scene_random(&state) % 3) % 4];
        }
    }
    for (unsigned i = 0; i < 4; ++i)
        for (unsigned j = i + 1; j < 4; ++j) {
            if (scene_random(&state) % 3 == 0) continue;
            MEM32(record) = scene_random(&state) % 5 == 0;
            MEM32(record + 4) = (body[j] + 0x40) | 0;
            MEM32(record + 8) = MEM32(body[i] + 0x98);
            MEM32(body[i] + 0x98) = record + 4;
            MEM32(record + 16) = (body[i] + 0x40) | 1;
            MEM32(record + 20) = MEM32(body[j] + 0x98);
            MEM32(body[j] + 0x98) = record + 16;
            record += 0x20;
        }
    /* The world's list holds the bodies that are marked active. */
    MEM32(GRID + 0x8dc + 4) = GRID + 0x8dc;
    MEM32(GRID + 0x8dc) = GRID + 0x8dc;
    uint32_t last = GRID + 0x8dc;
    for (unsigned i = 0; i < 4; ++i) {
        if (!(MEM32(body[i] + 0xb8) & FO2_BODY_ACTIVE)) continue;
        const uint32_t node = LISTED + 16 * listed++;
        MEM32(node) = last;
        MEM32(node + 4) = GRID + 0x8dc;
        MEM32(node + 8) = body[i];
        MEM32(last == GRID + 0x8dc ? last + 4 : last + 4) = node;
        last = node;
    }
    MEM32(GRID + 0x8dc) = last;
    MEM32(GRID + 0x8dc + 0xc) = listed;
    /* Bodies two and three may form a group. */
    if (n & 1) {
        MEM32(HEADER) = 2;
        MEM32(HEADER + 4) = body[2];
        MEM32(body[2] + 0xb0) = HEADER;
        MEM32(body[2] + 0xb4) = body[3];
        MEM32(body[3] + 0xb0) = HEADER;
    }
    const unsigned capacity = n % 4 == 3 ? 8 : (unsigned)n % 4;
    MEM32(GRID + 0x904) = VECTOR;
    MEM32(GRID + 0x908) = VECTOR;
    MEM32(GRID + 0x90c) = VECTOR + 4 * capacity;
    MEM32(GRID + 0x8ec) = VECTOR + 0x30;
    MEM32(GRID + 0x8f0) = VECTOR + 0x30 + 8;
    MEM32(0x69d2fc) = POOL;
    MEM32(0x69d2fc + 4) = 12;
    MEM32(0x69d2fc + 8) = 4;
    MEM32(0x69d2fc + 0xc) = 0;
    MEM32(0x69d2fc + 0x10) = 0;
    MEM32(0x69d2fc + 0x14) = 1;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(POOL + 32 * i) = i < 7 ? POOL + 32 * (i + 1) : 0;
    g_fpu_cw = (n % 4) << 10;
    g_esp = ESP;
    MEM32(ESP + 4) = GRID;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    check_adapter("contact scan", n, sub_00565F10, __wrap_sub_00565F10, GRID, WORLD_SIZE);
}

/* A step of the solver with up to four bodies and four joints, some of which
 * have a second body, some do not, and some are skipped. The joint solver
 * is a stand-in that records its arguments in the joint. */
static void compare_step(int n, const float left[16], const float right[16])
{
    enum { WORLD = 0x100000, OBJECT = WORLD + 0x20720, VECTORS = OBJECT + 0x40, JOINTS = OBJECT + 0x100,
           BODIES = OBJECT + 0x300, GEOMETRY = OBJECT + 0x900, VTABLE = OBJECT + 0xa00, SIZE = 0x1100 };
    memset(memory + OBJECT, 0, SIZE);
    reset_guest(left, right);
    uint32_t state = 0x7654321 + (uint32_t)n * 15485863u;
    const unsigned body_count = (unsigned)n % 5, joint_count = (unsigned)n / 5 % 5;
    uint32_t body[4];
    for (unsigned i = 0; i < 4; ++i) {
        const float *a = i % 2 ? right : left, *b = i % 2 ? left : right;
        Fo2RigidBody rigid;
        memset(&rigid, 0x5a, sizeof rigid);
        Fo2BodyInertia inertia = {0};
        rigid.mass = 0.1f + fabsf(a[11]);
        rigid.inverse_mass = 1.0f / rigid.mass;
        for (int k = 0; k < 3; ++k) {
            inertia.diagonal[k] = 0.25f + fabsf(b[12 + k]);
            inertia.inverse_diagonal[k] = 1.0f / inertia.diagonal[k];
            rigid.velocity[k] = a[4 + k];
            rigid.angular_velocity[k] = a[7 + k];
            rigid.force[k] = b[k];
            rigid.torque[k] = b[4 + k];
        }
        body[i] = BODIES + 0x180 * i;
        rigid.inertia_address = GEOMETRY + 0x40 * i;
        memcpy(rigid.transform, a, sizeof rigid.transform);
        memcpy(rigid.orientation, b + 8, sizeof rigid.orientation);
        rigid.orientation[3] = 1.0f;
        rigid.flags = scene_random(&state) & 0xff;
        memcpy(memory + body[i], &rigid, sizeof rigid);
        memcpy(memory + GEOMETRY + 0x40 * i, &inertia, sizeof inertia);
    }
    const float step = (float)(n % 31) * 0.002f;
    memcpy(memory + OBJECT + 4, &step, 4);
    MEM32(OBJECT + 8) = 0x3f000000;
    MEM32(VECTORS) = VECTORS + 0x20;
    MEM32(VECTORS + 4) = VECTORS + 0x20 + 4 * body_count;
    MEM32(VECTORS + 8) = JOINTS + 0x100;
    MEM32(VECTORS + 0xc) = JOINTS + 0x100 + 4 * joint_count;
    for (unsigned i = 0; i < body_count; ++i)
        MEM32(VECTORS + 0x20 + 4 * i) = body[i];
    for (unsigned j = 0; j < joint_count; ++j) {
        const uint32_t joint = JOINTS + 0x80 * j;
        MEM32(JOINTS + 0x100 + 4 * j) = joint;
        MEM32(joint) = VTABLE;
        MEM32(joint + 0x44) = scene_random(&state) % 3;
        MEM32(joint + 0x4c) = scene_random(&state);
        const float joint_scale = 0.5f + (float)(scene_random(&state) % 8) / 8.0f;
        memcpy(memory + joint + 0x10, &joint_scale, 4);
        MEM32(joint + 8) = body_count && scene_random(&state) % 3 ? 4 : (scene_random(&state) & 3) & ~4u;
        MEM32(joint + 0x18) = body[scene_random(&state) % (body_count ? body_count : 1)];
        MEM32(joint + 0x28) = scene_random(&state) % 3 ? body[scene_random(&state) % (body_count ? body_count : 1)] : 0;
    }
    MEM32(VTABLE) = 0x00a00000u;
    MEM32(VTABLE + 4) = 0x00a00010u;
    const float fps = 1.0f / (0.01f + (float)(n % 7) * 0.003f), cfm = 0.001f * (float)(n % 5);
    memcpy(memory + OBJECT + 8, &fps, 4);
    memcpy(memory + OBJECT + 0x18, &cfm, 4);
    MEM32(OBJECT + 0x1c) = 0x3e4ccccd;
    g_esp = STACK;
    MEM32(STACK + 4) = WORLD;
    g_edx = VECTORS;
    g_ecx = VECTORS + 8;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_fpu_cw = 0;
    memset(memory + STACK - 896, 0x5a, 896);
    check_adapter("solver step", n, sub_00573780, __wrap_sub_00573780, OBJECT, SIZE);
}

/* The constraint of one joint, with one or two bodies and a limit object
 * that sometimes breaks the joint. */
static void compare_joint(int n, const float left[16], const float right[16])
{
    enum { WORLD = 0x100000, OBJECT = WORLD + 0x20720, PAIR = OBJECT + 0x80, SLOT_PAIR = OBJECT + 0x90,
           LIMIT = OBJECT + 0xc0, JOINT = OBJECT + 0x100, BODIES = OBJECT + 0x300, SLOTS = OBJECT + 0x600,
           VTABLE = OBJECT + 0xa00, SIZE = 0x1100 };
    memset(memory + OBJECT, 0, SIZE);
    reset_guest(left, right);
    uint32_t state = 0x13579bd + (uint32_t)n * 2654435761u;
    uint32_t body[2];
    for (unsigned i = 0; i < 2; ++i) {
        const float *a = i ? right : left, *b = i ? left : right;
        Fo2RigidBody rigid;
        memset(&rigid, 0, sizeof rigid);
        rigid.mass = 0.1f + fabsf(a[11]);
        rigid.inverse_mass = 1.0f / rigid.mass;
        for (int k = 0; k < 3; ++k) {
            rigid.velocity[k] = a[4 + k];
            rigid.angular_velocity[k] = a[7 + k];
            rigid.force[k] = b[k];
            rigid.torque[k] = b[4 + k];
        }
        rigid.flags = (scene_random(&state) & 1 ? 0x40000u : 0u) | (scene_random(&state) & 0xff);
        rigid.joints.prev = rigid.joints.next = (uint32_t)(BODIES + 0x180 * i + offsetof(Fo2RigidBody, joints));
        body[i] = BODIES + 0x180 * i;
        memcpy(memory + body[i], &rigid, sizeof rigid);
        /* The inverse inertia: three rows of four floats, symmetric and positive definite. */
        double q[3][3];
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned c = 0; c < 3; ++c)
                q[r][c] = (double)((int32_t)(scene_random(&state) % 2001) - 1000) / 1000.0;
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned c = 0; c < 4; ++c) {
                double sum = r == c ? 0.05 : 0.0;
                for (unsigned k = 0; k < 3 && c < 3; ++k)
                    sum += q[r][k] * q[c][k];
                const float value = (float)sum;
                memcpy(memory + SLOTS + 0x40 * i + 16 * r + 4 * c, &value, 4);
            }
    }
    const unsigned second = (unsigned)n % 2;
    MEM32(PAIR) = body[0];
    MEM32(PAIR + 4) = second ? body[1] : 0;
    MEM32(SLOT_PAIR) = SLOTS;
    MEM32(SLOT_PAIR + 4) = SLOTS + 0x40;
    MEM32(VTABLE) = 0x00a00000u;
    MEM32(VTABLE + 4) = 0x00a00010u;
    MEM32(JOINT) = VTABLE;
    MEM32(JOINT + 8) = 4u | (scene_random(&state) & 0x30);
    const float joint_scale = 0.5f + (float)(scene_random(&state) % 8) / 8.0f;
    memcpy(memory + JOINT + 0x10, &joint_scale, 4);
    MEM32(JOINT + 0x44) = (unsigned)n / 2 % 7;
    MEM32(JOINT + 0x48) = scene_random(&state) % (MEM32(JOINT + 0x44) + 1 < 3 ? MEM32(JOINT + 0x44) + 1 : 3);
    MEM32(JOINT + 0x4c) = scene_random(&state);
    if (n / 14 % 3) {
        MEM32(JOINT + 0x34) = LIMIT;
        MEM32(LIMIT) = (scene_random(&state) & 0x1e) | (n / 3 % 2 ? 2u : 0u);
        for (unsigned k = 0; k < 2; ++k) {
            const float bound = ldexpf(1.0f, (int)(scene_random(&state) % 9) - 6);
            memcpy(memory + LIMIT + 4 + 4 * k, &bound, 4);
        }
    }
    const float step = 0.01f, fps = 1.0f / (0.01f + (float)(n % 7) * 0.003f);
    memcpy(memory + OBJECT + 4, &step, 4);
    memcpy(memory + OBJECT + 8, &fps, 4);
    /* Rows that depend on each other need a positive softness. */
    const float cfm = 0.001f * (float)(n % 5 + 1);
    memcpy(memory + OBJECT + 0x18, &cfm, 4);
    MEM32(OBJECT + 0x1c) = 0x3e4ccccd;
    MEM32(0x69d2fc) = 0;
    g_esp = STACK;
    MEM32(STACK + 4) = WORLD;
    MEM32(STACK + 8) = JOINT;
    MEM32(STACK + 12) = PAIR;
    MEM32(STACK + 16) = SLOT_PAIR;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    g_eax = 0x7788aabb;
    g_fpu_cw = 0;
    /* The whole saved region is filled. The solver's object (world + 0x870) lies
     * outside the compared object and is compared as a second region. Both runs
     * reach the lifted solver, which records its arguments. */
    for (unsigned i = 0; i < STACK_BELOW + 64; ++i)
        memory[STACK - STACK_BELOW + i] = (unsigned char)(scene_random(&state) | 0x40);
    MEM32(STACK + 4) = WORLD;
    MEM32(STACK + 8) = JOINT;
    MEM32(STACK + 12) = PAIR;
    MEM32(STACK + 16) = SLOT_PAIR;
    lcps_tables();
    check_extra_address = WORLD + 0x870;
    check_extra_size = 0x60;
    /* The lifted joint leaves the dead frames of the routines it calls before the
     * solver (the weighting, the matrix and the right-hand side) in the solver's
     * frame. The readable joint calls the C versions and leaves none. Five words of
     * the solver's locals that it does not write in every case show it: they are
     * left out. The solver's own slots are compared in full by the case of the solver. */
    const uint32_t joint_block = 0x980;  /* the block of 0x5a0 bytes of the joint's frame */
    check_ignore_low = joint_block - 0x6c;
    check_ignore_high = joint_block - 0x48;
    observed_solver_calls = 0;
    check_adapter("joint constraint", n, sub_00572FB0, __wrap_sub_00572FB0, OBJECT, SIZE);
    check_extra_size = 0;
    check_ignore_low = check_ignore_high = 0;
    if (observed_solver_calls && observed_solver_esp + 48 != joint_block) {
        fprintf(stderr, "joint constraint case %d: the block of the joint moved (solver at %x)\n", n,
                observed_solver_esp);
        exit(EXIT_FAILURE);
    }
    if (observed_solver_calls % 2 || observed_solver_calls > OBSERVED_SOLVES ||
        memcmp(observed_solver_args, observed_solver_args + observed_solver_calls / 2,
               observed_solver_calls / 2 * sizeof observed_solver_args[0])) {
        fprintf(stderr, "joint constraint case %d: the solver saw other arguments (%u calls)\n", n,
                observed_solver_calls);
        exit(EXIT_FAILURE);
    }
}

/* The queue of the world, whose lifted growth, run and removal use the allocator
 * (sub_006035E0), the memmove (sub_005FFC40) and the lifted routines
 * sub_00566220, sub_00565EA0 and sub_00565CB0. The callback of a queued body
 * (address 0x00A00020) records its arguments in the body and logs the calls. */
static void queue_callback_stub(void)
{
    const uint32_t step = MEM32(g_esp + 4), argument = MEM32(g_esp + 8);
    MEM32(g_esi + 0x148) = argument * 5u + step;
    MEM32(g_esi + 0xb8) |= 0x8;
    MEM32(GRID + 0x1ff0) = MEM32(GRID + 0x1ff0) * 3u + g_esi;
    g_eax = step ^ argument;
    g_ecx = 7;
    g_edx = MEM32(g_esi + 0xb8);
    g_esp += 4;
}

static void compare_queue(int n, const float left[16], const float right[16])
{
    enum { VECTOR = GRID + 0x1800, OLD = GRID + 0x1840, QUEUE = GRID + 0x1b00, BODIES = GRID + 0x1c00,
           SIZE = 0x2800 };
    uint32_t state = 0x7a3c1 + (uint32_t)n * 6007u;
    /* A vector of 36-byte records with room for some of them. */
    reset_guest(left, right);
    memset(memory + GRID, 0, 0x2000);
    for (unsigned i = 0; i < 0x100; ++i)
        memory[OLD + i] = (unsigned char)scene_random(&state);
    const unsigned used = (unsigned)n % 3, room = used + (unsigned)(n / 3) % 3;
    MEM32(VECTOR) = OLD;
    MEM32(VECTOR + 4) = OLD + 36 * used;
    MEM32(VECTOR + 8) = OLD + 36 * room;
    g_eax = (unsigned)n % 7 % 5;
    g_esi = VECTOR;
    g_ebx = 0x13572468;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    memset(memory + STACK - 600, 0x5a, 600);
    check_adapter("vector reserve", n, sub_00566220, __wrap_sub_00566220, GRID, 0x2000);

    /* The queue holds up to four bodies with the callback and the queued bit. */
    reset_guest(left, right);
    memset(memory + GRID, 0, SIZE);
    const unsigned queued = (unsigned)n % 5;
    MEM32(GRID + 0x20724) = scene_random(&state);
    MEM32(GRID + 0x8d0) = QUEUE;
    MEM32(GRID + 0x8d4) = QUEUE + 4 * queued;
    MEM32(GRID + 0x8d8) = QUEUE + 16;
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t body = BODIES + 0x200 * i;
        MEM32(QUEUE + 4 * i) = body;
        MEM32(body + 0xb8) = scene_random(&state) & 0x1209;
        MEM32(body + 0x144) = scene_random(&state);
        MEM32(body + 0x150) = 0x00a00020;
    }
    g_ebx = GRID;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_eax = 0x0c0ffee0;
    g_ecx = 0x1badcafe;
    g_edx = 0x0badf00d;
    memset(memory + STACK - 600, 0x5a, 600);
    check_adapter("queue run", n, sub_00565EA0, __wrap_sub_00565EA0, GRID, SIZE);

    /* A body in the sweep leaves the world and the queue; some bodies are
     * flagged as queued without being in it. */
    build_world(n, left, right);
    enum { BODY = GRID + 0x1000, VECTOR2 = GRID + 0x1400 };
    const uint32_t initial = MEM32(BODY + 0xb8);
    if (!(initial & FO2_BODY_IN_SWEEP)) {
        MEM32(BODY + 0xb8) = initial | FO2_BODY_IN_SWEEP;
        reset_guest(left, right);
        g_eax = BODY;
        g_edi = GRID;
        g_fpu_cw = 0;
        sub_0056E540();
    }
    uint32_t flags = initial | FO2_BODY_IN_SWEEP;
    if (n % 11 == 0)
        flags &= ~(uint32_t)FO2_BODY_IN_SWEEP;
    flags = (flags & ~(uint32_t)FO2_BODY_QUEUED) | (n % 4 != 3 ? FO2_BODY_QUEUED : 0);
    MEM32(BODY + 0xb8) = flags;
    const unsigned count = 1 + (unsigned)n % 4, place = (unsigned)n / 4 % 5;
    for (unsigned i = 0; i < 5; ++i)
        MEM32(VECTOR2 + 4 * i) = 0x40000 + i;
    if (place < count)
        MEM32(VECTOR2 + 4 * place) = BODY;
    MEM32(GRID + 0x8d0) = VECTOR2;
    MEM32(GRID + 0x8d4) = VECTOR2 + 4 * count;
    MEM32(GRID + 0x8d8) = VECTOR2 + 20;
    reset_guest(left, right);
    g_fpu_cw = (n % 4) << 10;
    g_eax = BODY;
    g_ecx = GRID;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_edx = 0x0badf00d;
    MEM32(0x69d2fc) = n & 1 ? GRID + 0x1700 : 0;
    memset(memory + STACK - 600, 0x5a, 600);
    check_adapter("remove body", n, sub_00565CB0, __wrap_sub_00565CB0, GRID, 0x1800);
}

/* The construction and the destruction of the world touch 0x21000 bytes of the
 * world. The lifted routine and the adapter run from the same state, and the
 * whole object and the stub's log of freed blocks are compared. The windows of
 * check_adapter then cover the CPU, the stack and the pool. The routines are
 * sub_00565A10 and sub_00565B90; the release of the sweep's pool is the lifted
 * sub_0054D440. */
enum { LIFETIME_WORLD = 0x300000, LIFETIME_SIZE = 0x21000, FREE_LOG = 0x121380 };

static void compare_whole_world(const char *name, int n, void (*lift)(void), void (*adapter)(void))
{
    static unsigned char entry_memory[LIFETIME_SIZE], expected[LIFETIME_SIZE];
    unsigned char *stack = memory + STACK - STACK_BELOW;
    unsigned char saved[STACK_BELOW + 64], pool[0x18];
    const RecompCpu entry = g_cpu;
    memcpy(entry_memory, memory + LIFETIME_WORLD, LIFETIME_SIZE);
    memcpy(saved, stack, sizeof saved);
    memcpy(pool, memory + 0x69d2fc, sizeof pool);
    const uint32_t log = MEM32(FREE_LOG);
    lift();
    memcpy(expected, memory + LIFETIME_WORLD, LIFETIME_SIZE);
    const uint32_t expected_log = MEM32(FREE_LOG);
    g_cpu = entry;
    memcpy(memory + LIFETIME_WORLD, entry_memory, LIFETIME_SIZE);
    memcpy(stack, saved, sizeof saved);
    memcpy(memory + 0x69d2fc, pool, sizeof pool);
    MEM32(FREE_LOG) = log;
    adapter();
    compare_bytes(name, n, "world", expected, memory + LIFETIME_WORLD, LIFETIME_SIZE);
    if (MEM32(FREE_LOG) != expected_log) {
        fprintf(stderr, "%s case %d: freed blocks differ\n", name, n);
        exit(EXIT_FAILURE);
    }
    g_cpu = entry;
    memcpy(memory + LIFETIME_WORLD, entry_memory, LIFETIME_SIZE);
    memcpy(stack, saved, sizeof saved);
    memcpy(memory + 0x69d2fc, pool, sizeof pool);
    MEM32(FREE_LOG) = log;
}

static void compare_lifetime(int n, const float left[16], const float right[16])
{
    enum { WORLD = LIFETIME_WORLD };
    uint32_t state = 0x51ed + (uint32_t)n * 9973u;
    /* Construction: the allocator is a fixed block, the sweep starts empty. */
    reset_guest(left, right);
    for (unsigned i = 0; i < LIFETIME_SIZE / 4; ++i)
        MEM32(WORLD + 4 * i) = scene_random(&state);
    g_fpu_cw = (n % 4) << 10;
    g_edi = WORLD;
    g_ebx = 0x13572468;
    g_esi = 0x12345678;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    g_eax = 0x1badcafe;
    memset(memory + STACK - 600, 0x5a, 600);
    MEM32(0x69d2fc) = 0;
    compare_whole_world("create world", n, sub_00565A10, __wrap_sub_00565A10);
    check_adapter("create world", n, sub_00565A10, __wrap_sub_00565A10, WORLD + 0x8d0, 0x100);

    /* Destruction: blocks of the world, a list of bodies with up to three
     * nodes and a chain of up to three blocks of the sweep's pool. */
    reset_guest(left, right);
    for (unsigned i = 0; i < LIFETIME_SIZE / 4; ++i)
        MEM32(WORLD + 4 * i) = scene_random(&state);
    const uint32_t sentinel = WORLD + 0x8dc, nodes = WORLD + 0x1000;
    const unsigned count = (unsigned)n % 4;
    uint32_t last = sentinel;
    MEM32(sentinel) = sentinel;
    MEM32(sentinel + 4) = sentinel;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t node = nodes + 0x20 * i;
        MEM32(node) = last;
        MEM32(node + 4) = sentinel;
        MEM32(last + (last == sentinel ? 4 : 4)) = node;
        last = node;
    }
    MEM32(sentinel) = last;
    MEM32(sentinel + 0xc) = count;
    MEM32(WORLD + 0x20754) = 0x11000 + 0x100 * (1 + (unsigned)n % 5);
    MEM32(WORLD + 0x904) = 0x12000 + 0x10 * (unsigned)(n % 7);
    MEM32(WORLD + 0x8f8) = 0x12100;
    MEM32(WORLD + 0x8ec) = 0x12200 + (unsigned)n;
    MEM32(WORLD + 0x8d0) = 0x12300;
    const unsigned blocks = (unsigned)n / 4 % 4;
    const uint32_t pool = WORLD + 0x858, chain = WORLD + 0x2000;
    MEM32(pool + 0xc) = blocks ? chain : 0;
    MEM32(pool + 0x10) = 0x100;
    for (unsigned i = 0; i < blocks; ++i) {
        const uint32_t block = chain + 0x200 * i;
        MEM32(block + 0x100 - 8) = i + 1 < blocks ? chain + 0x200 * (i + 1) : 0;
        MEM32(block + 0x100 - 4) = 0x100;
    }
    MEM32(0x69d2fc) = n & 1 ? WORLD + 0x3000 : 0;
    MEM32(0x69d2fc + 4) = 12;
    MEM32(FREE_LOG) = 0;
    g_fpu_cw = (n % 4) << 10;
    g_esi = WORLD;
    g_ebx = 0x13572468;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    g_eax = 0x1badcafe;
    memset(memory + STACK - 600, 0x5a, 600);
    compare_whole_world("destroy world", n, sub_00565B90, __wrap_sub_00565B90);
    check_adapter("destroy world", n, sub_00565B90, __wrap_sub_00565B90, WORLD + 0x858, 0x1800);
}

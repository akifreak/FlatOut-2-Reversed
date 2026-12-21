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

static void compare_world(int n, const float left[16], const float right[16])
{
    compare_inertia(n, left, right);
    compare_groups(n, left, right);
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

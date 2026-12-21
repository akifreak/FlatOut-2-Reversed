/* 0x00570040, the query of a collision mesh for the contacts of a box.
 *
 * Its callees are reached through hooks, which in this test call the lifted
 * functions, so the comparison does not depend on their readable versions.
 * Besides 0x00570040 the lift reaches, and this file names for the
 * extraction (it is not recursive): sub_0056D6D0 sub_00562BB0 sub_0056D3D0
 * sub_00571080 sub_00570910 sub_0056F7D0 sub_005B1940 sub_006042B0, and
 * through the dispatch table of sub_0056D3D0 (compare_triangles.inc)
 * sub_0056CE10 sub_0056CFA0 sub_0056D120 sub_0056D1C0 sub_0056D250
 * sub_0056D330 with sub_0040CFD0 and sub_0040CFE0.
 *
 * The wide triangle formats index vertices up to 4 MB past the table, so the
 * table sits where those reads stay inside the guest memory; the bytes there
 * are the same in both runs.
 *
 * The frame of the original is 0x1fd4 bytes of intermediate results that are
 * dead on return. The comparison covers what the caller can see: the
 * registers (without ecx, edx and the flags, which the only caller overwrites
 * before it reads them), the saved registers, the arguments, the contact
 * records and the world. */
enum {
    MCOL_WORLD = 0x440000, MCOL_WORLD_SIZE = 0x4000,
    MCOL_GRID = MCOL_WORLD, MCOL_BODY = MCOL_WORLD + 0x100, MCOL_SHAPE = MCOL_WORLD + 0x200,
    MCOL_TABLE = MCOL_WORLD + 0x300, MCOL_TREE = MCOL_WORLD + 0x1000,
    MCOL_PACKED = MCOL_WORLD + 0x2000, MCOL_OUT = MCOL_WORLD + 0x3000,
    MCOL_VERTICES = MCOL_WORLD + 0x60000, MCOL_VERTEX_BYTES = 0x30000,
    MCOL_STACK_LOW = MCOL_WORLD + 0x40000, MCOL_STACK_HIGH = MCOL_WORLD + 0x50000
};

static uint32_t mcol_random(void)
{
    static uint32_t state = 0x570040;
    state = state * 1664525u + 1013904223u;
    return state ^ state >> 15;
}

static float mcol_float(float low, float high)
{
    return low + (high - low) * (float)(mcol_random() & 0xffff) / 65535.0f;
}

static uint32_t mcol_pool;

/* A node of the tree of cells: nothing, a leaf holding a block pair for the
 * triangle unpacker, or an inner node with two children. */
static void mcol_node(uint32_t node, int depth)
{
    const uint32_t r = mcol_random();
    if (depth >= 4 || r % 5 == 0) {
        if (r % 12 == 0) {
            MEM32(node) = mcol_random() & ~4u;
            MEM32(node + 4) = mcol_random();
            return;
        }
        MEM32(node) = (mcol_random() % 0x80) << 9 | (mcol_random() % 6) << 6 |
                      (mcol_random() & 0x38) | 7;
        MEM32(node + 4) = (mcol_random() % 0x400) << 13 | (mcol_random() & 63) << 7 |
                          (r % 7 == 0 ? 0 : 1 + mcol_random() % 16);
        return;
    }
    const uint32_t children = mcol_pool;
    mcol_pool += 16;
    MEM32(node) = (children - MCOL_TREE) << 8 | 4 | r % 3;
    const int32_t low = (int32_t)(mcol_random() % 20000) - 10000;
    const int32_t high = low + (int32_t)(mcol_random() % 4000) - 2000;
    const uint16_t halves[2] = {(uint16_t)(int16_t)low, (uint16_t)(int16_t)(r % 4 ? high : low + 1)};
    memcpy(memory + node + 4, halves, sizeof halves);
    mcol_node(children, depth + 1);
    mcol_node(children + 8, depth + 1);
}

static void mcol_world(int n)
{
    static bool vertices;
    if (!vertices) {
        for (uint32_t i = 0; i < MCOL_VERTEX_BYTES; i += 2) {
            const int16_t v = (int16_t)(mcol_random() >> 4);
            memcpy(memory + MCOL_VERTICES + i, &v, 2);
        }
        vertices = true;
    }
    memset(memory + MCOL_WORLD, 0x5a, MCOL_WORLD_SIZE);
    for (uint32_t i = 0; i < 0x200; ++i)
        memory[MCOL_PACKED + i] = (unsigned char)mcol_random();

    /* The grid: a cell is one unit of the vertices' coordinates; its cells cover
     * most of the 16-bit range, so a far box misses it. */
    const float unit = (1.0f + 0.25f * (float)(n % 3)) / 16384.0f;
    for (int i = 0; i < 3; ++i) {
        MEMF(MCOL_GRID + 4 * i) = (n % 5 ? 1.0f : 0.5f) / unit;
        MEMF(MCOL_GRID + 0xc + 4 * i) = unit;
        MEM32(MCOL_GRID + 0x18 + 4 * i) = (uint32_t)(int32_t)(n % 11 ? -20000 : -2000);
        MEM32(MCOL_GRID + 0x24 + 4 * i) = (uint32_t)(int32_t)(n % 7 ? 20000 : 5000);
    }
    MEM32(MCOL_GRID + 0x34) = MCOL_TREE;
    MEM32(MCOL_GRID + 0x38) = MCOL_PACKED;
    MEM32(MCOL_GRID + 0x3c) = MCOL_VERTICES;
    mcol_pool = MCOL_TREE + 8;
    mcol_node(MCOL_TREE, n % 4 == 0 ? 3 : 0);
    for (uint32_t tag = 0; tag < 64; ++tag) {
        MEM32(MCOL_TABLE + 20 * tag) = mcol_random();
        memory[MCOL_TABLE + 20 * tag + 0xc] = (unsigned char)(mcol_random() % 4 ? 1 : 0);
    }

    /* The body: a rotation, a position, a velocity; its shape's center and half extents. */
    float matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (n % 17) {
        float axis[3] = {mcol_float(-1, 1), mcol_float(-1, 1), mcol_float(-1, 1)};
        const float length = sqrtf(axis[0]*axis[0] + axis[1]*axis[1] + axis[2]*axis[2]) + 1e-3f;
        for (int i = 0; i < 3; ++i)
            axis[i] /= length;
        const float angle = mcol_float(0, 6.2831853f), c = cosf(angle), s = sinf(angle), t = 1 - c;
        const float x = axis[0], y = axis[1], z = axis[2];
        const float rotation[3][3] = {
            {t*x*x + c,   t*x*y + s*z, t*x*z - s*y},
            {t*x*y - s*z, t*y*y + c,   t*y*z + s*x},
            {t*x*z + s*y, t*y*z - s*x, t*z*z + c},
        };
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                matrix[4*r + k] = rotation[r][k];
    }
    const float reach = n % 13 == 0 ? 30.0f : 3.0f;
    for (int i = 0; i < 3; ++i)
        matrix[12 + i] = mcol_float(-reach, reach);
    memcpy(memory + MCOL_BODY, matrix, sizeof matrix);
    for (uint32_t i = 0x40; i < 0x100; i += 4)
        MEMF(MCOL_BODY + i) = mcol_float(-1, 1);
    memcpy(memory + MCOL_BODY + 0x30, matrix + 12, 12);
    MEM32(MCOL_BODY + 0xbc) = MCOL_SHAPE;
    for (int i = 0; i < 3; ++i) {
        MEMF(MCOL_SHAPE + 8 + 4 * i) = mcol_float(-0.3f, 0.3f);
        MEMF(MCOL_SHAPE + 0x14 + 4 * i) = n % 19 ? mcol_float(0.3f, 1.4f) : 0.0f;
    }
    memset(memory + MCOL_OUT, n & 255, 0x800);
}

static void mcol_compare_cpu(int n, const RecompCpu *expected)
{
    RecompCpu lift = *expected, adapter = g_cpu;
    lift.r_ecx = adapter.r_ecx;
    lift.r_edx = adapter.r_edx;
    lift.flag_k = adapter.flag_k;
    lift.flag_a = adapter.flag_a;
    lift.flag_b = adapter.flag_b;
    lift.flag_cf = adapter.flag_cf;
    memset(lift.st_win, 0, (size_t)lift.fp_sp * sizeof lift.st_win[0]);
    memset(lift.st_i64_win, 0, (size_t)lift.fp_sp * sizeof lift.st_i64_win[0]);
    memset(adapter.st_win, 0, (size_t)adapter.fp_sp * sizeof adapter.st_win[0]);
    memset(adapter.st_i64_win, 0, (size_t)adapter.fp_sp * sizeof adapter.st_i64_win[0]);
    compare_bytes("mesh query", n, "CPU", &lift, &adapter, sizeof lift);
}

static void compare_mesh_query(int n, const float left[16], const float right[16])
{
    enum { STACK_BYTES = MCOL_STACK_HIGH - MCOL_STACK_LOW };
    static unsigned char world[MCOL_WORLD_SIZE], stack[STACK_BYTES];
    static unsigned char after_world[MCOL_WORLD_SIZE], after_stack[STACK_BYTES];
    reset_guest(left, right);
    mcol_world(n);
    for (uint32_t i = 0; i < STACK_BYTES; ++i)
        memory[MCOL_STACK_LOW + i] = (unsigned char)(mcol_random() >> 3);
    const uint32_t entry = MCOL_STACK_HIGH - 0x40 + 4u * (uint32_t)(n % 4);
    MEM32(entry) = 0xdead0000u;
    MEM32(entry + 4) = 0x11111111u;
    MEM32(entry + 8) = MCOL_GRID;
    MEM32(entry + 12) = MCOL_BODY;
    MEM32(entry + 16) = MCOL_OUT + 8u * (uint32_t)(n % 3);
    MEM32(entry + 20) = MCOL_TABLE;
    MEM32(entry + 24) = mcol_random() % 7;
    MEM32(entry + 28) = (uint32_t)(n % 2);
    g_esp = entry;
    g_eax = 0x13572468;
    g_ecx = 0x24681357;
    g_edx = 0x11223344;
    g_ebx = 0x55667788;
    g_ebp = 0x99aabbcc;
    g_esi = 0x12340000u + (uint32_t)n;
    g_edi = 0xddeeff00;
    g_flag_k = FK_CMP;
    g_flag_a = 3;
    g_flag_b = 5;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
    g_fp_top = n % 2;
    if (g_fp_top)
        g_st[0] = 1.25;

    const RecompCpu start = g_cpu;
    memcpy(world, memory + MCOL_WORLD, sizeof world);
    memcpy(stack, memory + MCOL_STACK_LOW, sizeof stack);
    sub_00570040();
    const RecompCpu expected = g_cpu;
    memcpy(after_world, memory + MCOL_WORLD, sizeof after_world);
    memcpy(after_stack, memory + MCOL_STACK_LOW, sizeof after_stack);
    const uint32_t found = g_eax;

    g_cpu = start;
    memcpy(memory + MCOL_WORLD, world, sizeof world);
    memcpy(memory + MCOL_STACK_LOW, stack, sizeof stack);
    __wrap_sub_00570040();
    mcol_compare_cpu(n, &expected);
    compare_bytes("mesh query", n, "world", after_world, memory + MCOL_WORLD, sizeof after_world);
    /* The saved registers, the saved ebp and the arguments; the frame between is dead. */
    const uint32_t top = (entry - 4) & ~15u, saved = top - 0x1fd4 - 12;
    compare_bytes("mesh query", n, "saved registers", after_stack + (saved - MCOL_STACK_LOW),
                  memory + saved, 12);
    compare_bytes("mesh query", n, "arguments", after_stack + (top - MCOL_STACK_LOW),
                  memory + top, MCOL_STACK_HIGH - top);
    if (found > 32) {
        fprintf(stderr, "mesh query case %d: %u contacts\n", n, found);
        exit(EXIT_FAILURE);
    }
    static unsigned long long contacts[34];
    ++contacts[found];
    if (n == CASES - 1)
        for (unsigned i = 0; i < 34; ++i)
            if (contacts[i])
                fprintf(stderr, "mesh query: %u contacts in %llu cases\n", i, contacts[i]);

    for (size_t i = 0; i < sizeof targets / sizeof targets[0]; ++i) {
        if (targets[i].adapter == __wrap_sub_00570040 && targets[i].reference == sub_00570040) {
            ++targets[i].checks;
            return;
        }
    }
    fprintf(stderr, "Unregistered adapter/reference pair for the mesh query\n");
    exit(EXIT_FAILURE);
}

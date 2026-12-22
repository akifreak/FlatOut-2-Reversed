/* The narrowphase 0x005692B0 against the lift. Lifted callees reached by the
 * cases, named so that check.py extracts them: sub_005691C0 sub_0056A6B0
 * sub_0056F770 sub_0056A850 sub_00564AA0 sub_00565DC0 sub_00436A30
 * sub_00570040 sub_005692B0 sub_00436A90 (its growth path is dead code). The readable callees run through their adapters
 * on the adapter's side and lifted on the lift's. Prefix npc_. */
extern void __wrap_sub_005692B0(void);

enum {
    NPC_ENTRY = 0x1F0000, NPC_FROM = 0x1E0000, NPC_TO = 0x262000, NPC_MESH = 0x440000, NPC_MESH_SIZE = 0x4000,
    NPC_WORLD = 0x200000, NPC_BODIES = 0x240000, NPC_SHAPES = 0x250000, NPC_NODES = 0x251000,
    NPC_PAIRS = 0x252000, NPC_PAIR_LIST = 0x252800, NPC_VECTORS = 0x253000, NPC_STORAGE = 0x254000,
    NPC_BODY_NODES = 0x255000, NPC_SURFACES = 0x256000, NPC_TOUCHED = 0x257000, NPC_TABLE = 0x258000, NPC_EVENTS = 0x259000
};

/* The callbacks of the bodies and the world's event function: stubs that fold
 * their arguments into the memory under test and leave marked registers. */
static void npc_callback_stub(void)
{
    const uint32_t step = MEM32(g_esp + 4), argument = MEM32(g_esp + 8);
    MEM32(0x257100) = (MEM32(0x257100) * 31u + step) ^ argument;
    g_eax = argument ^ 0x1111u;
    g_ecx = step + 3;
    g_edx = 0x77u;
    g_esp += 4;
}

static void npc_event_stub(void)
{
    const uint32_t event = MEM32(g_esp + 4);
    MEM32(0x257104) = MEM32(0x257104) * 31u + MEM32(event + 0x18) + MEM32(event + 0x1C) + MEM32(event + 0x20);
    MEM32(0x257108) += 1;
    g_eax = event;
    g_ecx = 0x55u;
    g_edx = MEM32(event + 0x1C);
    g_esp += 4;
}

static uint32_t npc_state;
static uint32_t npc_rand(void)
{
    npc_state = npc_state * 1664525u + 1013904223u;
    return npc_state >> 8;
}
static float npc_uniform(float lo, float hi) { return lo + (hi - lo) * (float)npc_rand() * 0x1p-24f; }
static void npc_putf(uint32_t a, float v) { memcpy(memory + a, &v, 4); }

static int npc_bodies;
static uint32_t npc_mesh_body;

static void npc_build(int n)
{
    npc_state = 0x5692B0u + (uint32_t)n * 2654435761u;
    memset(memory + NPC_FROM, 0, NPC_TO - NPC_FROM);
    npc_bodies = 2 + (int)(npc_rand() % 3);
    static const uint32_t bits[] = {0x40, 0x100, 0x4000, 0x8000, 0x400};
    for (int i = 0; i < npc_bodies; ++i) {
        const uint32_t b = NPC_BODIES + 0x400u * (uint32_t)i, shape = NPC_SHAPES + 0x40u * (uint32_t)i;
        const float angle = npc_uniform(-3.14f, 3.14f);
        npc_putf(b + 0x00, cosf(angle)); npc_putf(b + 0x04, sinf(angle));
        npc_putf(b + 0x10, -sinf(angle)); npc_putf(b + 0x14, cosf(angle));
        npc_putf(b + 0x28, 1.0f); npc_putf(b + 0x3C, 1.0f);
        for (int k = 0; k < 3; ++k) {
            npc_putf(b + 0x30 + 4u * k, npc_uniform(-0.8f, 0.8f));
            npc_putf(b + 0xD0 + 4u * k, npc_uniform(-3, 3));
            npc_putf(b + 0xE0 + 4u * k, npc_uniform(-3, 3));
            npc_putf(shape + 8 + 4u * k, npc_uniform(-0.2f, 0.2f));
            npc_putf(shape + 0x14 + 4u * k, npc_uniform(0.4f, 1.0f));
        }
        MEM32(b + 0xBC) = shape;
        uint32_t state = 0x800;
        for (int k = 0; k < 5; ++k)
            if (npc_rand() & 1)
                state |= bits[k];
        MEM32(b + 0xB8) = state;
        npc_putf(b + 0xDC, npc_uniform(0.5f, 2)); npc_putf(b + 0x10C, npc_uniform(0.5f, 2));
        npc_putf(b + 0x120, npc_uniform(-1, 1)); npc_putf(b + 0x124, npc_uniform(-1, 1));
        MEM32(b + 0x128) = (npc_rand() & 1) ? 1000 : npc_rand() % 5;
        MEM32(b + 0x11C) = npc_rand();
        MEM32(b + 0x114) = npc_rand();
        const uint32_t vec = NPC_VECTORS + 0x20u * (uint32_t)i, storage = NPC_STORAGE + 0x400u * (uint32_t)i;
        MEM32(b + 0x140) = vec;
        if (npc_rand() & 1) MEM32(b + 0x158) = 0x00a00080u;
        if (npc_rand() & 1) MEM32(b + 0x154) = 0x00a00080u;
        MEM32(b + 0x144) = npc_rand();
        MEM32(vec) = storage; MEM32(vec + 4) = storage;
        MEM32(vec + 8) = storage + 0x38 * (npc_rand() % 3);
        MEM32(NPC_NODES + 0x10u * (uint32_t)i + 0x6C) = b;
    }
    const int pairs = 1 + (int)(npc_rand() % 4);
    for (int p = 0; p < pairs; ++p) {
        const uint32_t rec = NPC_PAIRS + 0x20u * (uint32_t)p;
        int a = (int)(npc_rand() % (uint32_t)npc_bodies), c = (int)(npc_rand() % (uint32_t)npc_bodies);
        if (a == c)
            c = (a + 1) % npc_bodies;
        MEM32(rec + 4) = (NPC_NODES + 0x10u * (uint32_t)a) | (npc_rand() & 1);
        MEM32(rec + 0x10) = NPC_NODES + 0x10u * (uint32_t)c;
        MEM32(NPC_PAIR_LIST + 4u * (uint32_t)p) = rec;
    }
    MEM32(NPC_WORLD + 0x904) = NPC_PAIR_LIST;
    MEM32(NPC_WORLD + 0x908) = NPC_PAIR_LIST + 4u * (uint32_t)pairs;
    if (npc_rand() & 1) {
        MEM32(NPC_WORLD + 0x2074C) = 0x00a00090u;
        npc_putf(NPC_WORLD + 0x20750, npc_uniform(0.0f, 3.0f));
    }
    npc_putf(NPC_WORLD + 0x20724, npc_uniform(0.01f, 0.1f));
    MEM32(NPC_WORLD + 0x20754) = NPC_EVENTS;
    MEM32(NPC_WORLD + 0x20758) = NPC_EVENTS;
    MEM32(NPC_WORLD + 0x2075C) = NPC_EVENTS + 0x24 * (npc_rand() % 6);
    MEM8(NPC_WORLD + 0x20748) = (uint8_t)(npc_rand() & 1);
    MEM32(NPC_WORLD + 0xF71C) = NPC_SURFACES;
    MEM32(NPC_TABLE + 8) = 0x00a00040u;
    for (uint32_t r = 0; r < 64; ++r)
        MEM32(NPC_WORLD + 0xF720 + 0x44 * r) = NPC_TABLE;
    MEM32(NPC_WORLD + 0xF714) = npc_rand() % 4;
    MEM32(NPC_WORLD + 0x8E8) = (uint32_t)npc_bodies + (n % 3 == 1);
    npc_mesh_body = 0;
    if (n % 3 == 1) {
        mcol_world(n);
        memset(memory + NPC_MESH + 0x100 + 0xB8, 0, 0xC8);
        npc_mesh_body = NPC_MESH + 0x100;
        const uint32_t b = npc_mesh_body, vec = NPC_VECTORS + 0x200, storage = NPC_STORAGE + 0x2000;
        static const uint32_t more[] = {0x2000, 0x400, 0x8, 0x1000000, 0x20000, 0x400000};
        uint32_t state = 0x2 | 0x800;
        for (int k = 0; k < 6; ++k)
            if (npc_rand() & 1)
                state |= more[k];
        MEM32(b + 0xB8) = state;
        MEM32(b + 0x140) = vec;
        MEM32(vec) = storage; MEM32(vec + 4) = storage; MEM32(vec + 8) = storage + 0x38 * (npc_rand() % 8);
        npc_putf(b + 0x10C, npc_uniform(0.5f, 2));
        MEM32(b + 0x11C) = npc_rand() % 3 ? npc_rand() : 0;
        if (npc_rand() & 1) MEM32(b + 0x154) = 0x00a00080u;
        MEM32(b + 0x144) = npc_rand();
        MEM32(NPC_WORLD + 0xF718) = MCOL_GRID;
        MEM32(NPC_WORLD + 0xF71C) = MCOL_TABLE;
    }
    /* The list of bodies: none is in motion (bit 2), so the mesh is not asked. */
    uint32_t previous = NPC_WORLD + 0x8DC;
    for (int i = 0; i < npc_bodies + (npc_mesh_body != 0); ++i) {
        const uint32_t node = NPC_BODY_NODES + 0x10u * (uint32_t)i;
        MEM32(node) = previous;
        MEM32(node + 8) = i < npc_bodies ? NPC_BODIES + 0x400u * (uint32_t)i : npc_mesh_body;
        MEM32(previous + 4) = node;
        previous = node;
    }
    MEM32(previous + 4) = NPC_WORLD + 0x8DC;
    MEM32(NPC_WORLD + 0x8DC) = previous;
    MEM32(NPC_WORLD + 0x8EC) = MEM32(NPC_WORLD + 0x8F0) = MEM32(NPC_WORLD + 0x8F4) = 0;
}

static void npc_enter(void)
{
    g_cpu = (RecompCpu){.r_esp = NPC_ENTRY, .fp_sp = RECOMP_X87_SLOTS / 2};
    g_ebp = 0x12340000u; g_ebx = 0x55667788u; g_esi = 0x98765432u; g_edi = 0x2468ace0u;
    MEM32(NPC_ENTRY) = RECOMP_RETADDR;
    MEM32(NPC_ENTRY + 4) = NPC_WORLD;
}

static unsigned char npc_expected[0x82000], npc_mesh_expected[NPC_MESH_SIZE];
static unsigned npc_touched_pairs, npc_best, npc_records;

static void compare_narrowphase(int n)
{
    static unsigned char saved[0x82000], mesh_saved[NPC_MESH_SIZE];
    npc_build(n);
    memcpy(saved, memory + NPC_FROM, sizeof saved);
    memcpy(mesh_saved, memory + NPC_MESH, sizeof mesh_saved);
    npc_enter();
    sub_005692B0();
    const RecompCpu expected = g_cpu;
    memcpy(npc_expected, memory + NPC_FROM, sizeof npc_expected);
    memcpy(npc_mesh_expected, memory + NPC_MESH, sizeof npc_mesh_expected);
    memcpy(memory + NPC_FROM, saved, sizeof saved);
    memcpy(memory + NPC_MESH, mesh_saved, sizeof mesh_saved);
    npc_enter();
    __wrap_sub_005692B0();
    if (g_esp != expected.r_esp || g_ebx != expected.r_ebx || g_esi != expected.r_esi ||
        g_edi != expected.r_edi || g_ebp != expected.r_ebp) {
        fprintf(stderr, "narrowphase case %d: registers differ\n", n);
        exit(EXIT_FAILURE);
    }
    if (npc_mesh_body) {
        /* The frame of the mesh query (0x1fd4 bytes) is dead on return. */
        const uint32_t top = (((NPC_ENTRY - 4) & ~15u) - 0x324u) - 12u - 0x30u;
        memcpy(memory + NPC_FROM, npc_expected, top - NPC_FROM);
    }
    if (getenv("NPC_VERBOSE")) {
        int shown = 0;
        for (size_t i = 0; i < sizeof npc_expected && shown < 60; ++i)
            if (npc_expected[i] != memory[NPC_FROM + i]) {
                fprintf(stderr, "  0x%x: lift %02x adapter %02x\n", (unsigned)(NPC_FROM + i), npc_expected[i], memory[NPC_FROM + i]);
                ++shown;
            }
    }
    compare_bytes("narrowphase", n, "memory", npc_expected, memory + NPC_FROM, sizeof npc_expected);
    compare_bytes("narrowphase", n, "mesh body", npc_mesh_expected, memory + NPC_MESH, sizeof npc_mesh_expected);
    for (size_t t = 0; t < sizeof targets / sizeof targets[0]; ++t)
        if (targets[t].adapter == __wrap_sub_005692B0)
            ++targets[t].checks;
    npc_records += MEM32(NPC_WORLD + 0xF714);
    for (int i = 0; i < npc_bodies; ++i)
        npc_best += MEM32(MEM32(NPC_BODIES + 0x400u * (uint32_t)i + 0x140) + 4) !=
                    MEM32(MEM32(NPC_BODIES + 0x400u * (uint32_t)i + 0x140));
    npc_touched_pairs += MEM32(NPC_WORLD + 0x20720);
    if (n == CASES - 1)
        fprintf(stderr, "narrowphase: %u contacts kept, %u bodies with a pressing record, %u joints\n",
                npc_records, npc_best, npc_touched_pairs);
}

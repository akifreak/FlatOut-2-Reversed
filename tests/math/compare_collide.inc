/* The helpers of the narrowphase: sub_0056A6B0 (impact source), sub_0056A850
 * (contact joint from the world's pool) and sub_0056AA50 (growth of the vector
 * of contact records). Lifted callee: sub_00566220 (named here so that the
 * reference extraction finds it). The indirect calls go to stand-ins at
 * 0x00A00030 (impact callback) and 0x00A00040 (the initialiser of a joint
 * record), reached through recomp_lookup_manual in compare_triangles.inc, which fold their arguments into the memory under test. */
static uint32_t col_state;

static uint32_t col_random(void)
{
    col_state = col_state * 1664525u + 1013904223u;
    return col_state >> 8;
}

static float col_float(void)
{
    static const float values[] = {0.0f, -0.0f, 0.25f, 0.5f, 1.0f, 1.5f, 3.0f, 7.0f, 49.0f, 50.0f,
                                   51.0f, 200.0f, -2.0f, 1e-3f, 0x1p20f, __builtin_nanf("")};
    return values[col_random() % (sizeof values / sizeof values[0])];
}

enum { COL_BASE = 0x700000, COL_MARK = 0xff0 };

/* The impact callback (a function pointer at +0x15C of the source): body and
 * argument on the stack. It marks the body and the source, and returns marked
 * registers. The registers of the caller stay as they are. */
static void col_impact_stub(void)
{
    const uint32_t body = MEM32(g_esp + 4), argument = MEM32(g_esp + 8);
    MEM32(body + 0x130) = MEM32(body + 0x130) * 3u + argument;
    MEM32(COL_BASE + COL_MARK) = MEM32(COL_BASE + COL_MARK) * 7u + body;
    g_eax = body ^ argument;
    g_ecx = 0x11 + argument;
    g_edx = MEM32(body + 0xb8) | 0x5000;
    g_esp += 4;
}

/* The initialiser of a contact record: ecx is the record. */
static void col_joint_stub(void)
{
    const uint32_t record = g_ecx;
    MEM32(record + 4) = MEM32(record + 4) * 5u + g_esi + 1u;
    MEM32(record + 0x34) = record ^ g_ebp;
    MEM32(record + 0x14) = 0x1234u + g_ebx;
    MEM32(record + 0x24) = g_edi;
    g_eax = record + 0x77;
    g_ecx = 0x31;
    g_edx = 0x57575757u;
    g_esp += 4;
}

static void col_pick_registers(int n)
{
    g_ebx = 0xb0b0b000u + (uint32_t)n;
    g_ebp = 0xe0e0e000u + (uint32_t)n;
    g_esi = 0x51510000u + (uint32_t)n;
    g_edi = 0xd1d10000u + (uint32_t)n;
    g_edx = 0xd0d0d000u + (uint32_t)n;
    g_flag_k = FK_ADD;
    g_flag_a = 0x7fffffffu;
    g_flag_b = 5;
    g_flag_cf = (uint32_t)n & 1u;
    g_fpu_cw = 0x27f;
    g_fp_top = n % 3;
    g_cpu.st_win[g_fp_sp] = 2.5 + n;
    g_cpu.st_win[g_fp_sp - 1] = 77.0 + n;
    g_cpu.st_win[g_fp_sp - 2] = 99.0 + n;
}

/* sub_0056A6B0: bodies at 0x200 bytes, a header and two sources. */
static void col_check_impact(int n)
{
    enum { A = 0, OTHER = 0x200, MEMBER = 0x400, GROUP = 0xa00, SOURCE = 0xc00, SIZE = 0x1000 };
    col_state = 0x1a2b3c4du + (uint32_t)n * 7919u;
    unsigned char *region = memory + COL_BASE;
    memset(region, 0, SIZE);
    for (uint32_t i = 0; i < SIZE; i += 4)
        MEM32(COL_BASE + i) = col_random() * 0x1001u;
    MEM32(COL_BASE + COL_MARK) = (uint32_t)n;
    const unsigned members = (unsigned)n % 5 > 3 ? 0 : (unsigned)n % 5;
    const bool grouped = (unsigned)n % 5 != 0;
    const uint32_t sources[2] = {COL_BASE + SOURCE, COL_BASE + SOURCE + 0x200};
    for (unsigned i = 0; i < 2; ++i) {
        MEM32(sources[i] + 0x144) = col_random();
        MEM32(sources[i] + 0x15c) = 0x00a00030u;
    }
    MEM32(COL_BASE + OTHER + 0x12c) = (col_random() & 3) == 0 ? 0 : sources[col_random() & 1];
    const unsigned total = (unsigned)n % 6 == 0 ? 0 : members;
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t body = i == 0 ? COL_BASE + A : COL_BASE + MEMBER + 0x200 * (i - 1);
        const uint32_t state = col_random();
        MEM32(body + 0xb8) = (state & 0x800 ? state : state & ~0x800u) |
                             ((col_random() & 1) ? 0x800u : 0);
        MEM32(body + 0x128) = (col_random() % 3) ? col_random() | 1 : 0;
        MEM32(body + 0xb0) = 0;
        MEM32(body + 0xb4) = 0;
    }
    if (grouped && n % 7 != 0) {
        MEM32(COL_BASE + GROUP) = total;
        MEM32(COL_BASE + GROUP + 4) = total ? COL_BASE + MEMBER : 0;
        MEM32(COL_BASE + A + 0xb0) = COL_BASE + GROUP;
        for (unsigned i = 0; i < total; ++i)
            MEM32(COL_BASE + MEMBER + 0x200 * i + 0xb0) = COL_BASE + GROUP;
        /* The members of the chain are the three body slots after the first. */
        for (unsigned i = 0; i < 3; ++i)
            MEM32(COL_BASE + MEMBER + 0x200 * i + 0xb4) = i + 1 < total ? COL_BASE + MEMBER + 0x200 * (i + 1) : 0;
    }
    reset_guest((const float[16]){0}, (const float[16]){0});
    col_pick_registers(n);
    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    g_esp = STACK + 4u * (unsigned)(n % 3);
    g_eax = COL_BASE + A;
    g_ecx = COL_BASE + OTHER;
    check_adapter("impact source", n, sub_0056A6B0, __wrap_sub_0056A6B0, COL_BASE, SIZE);
}

/* sub_0056A850: a world whose pool of records ends at its counter. */
static void col_check_joint(int n)
{
    enum { WORLD = COL_BASE, START = WORLD + 0x1d720, BODY = START, OTHER = START + 0x200,
           GEOMETRY = START + 0x400, SURFACES = START + 0x440, HEADS = START + 0x600,
           TABLE = START + 0x700, SIZE = 0x3004 };
    col_state = 0x2b3c4d5eu + (uint32_t)n * 104729u;
    reset_guest((const float[16]){0}, (const float[16]){0});
    for (uint32_t i = 0; i < 0x1000; i += 4)
        MEM32(START + i) = col_random() * 0x3001u;
    for (uint32_t i = 0x1000; i < SIZE - 4; i += 4)
        MEM32(START + i) = 0x5a5a0000u + i;
    const uint32_t classes[] = {0, 0x200000, 0x800000, 0xa00000, 0x400000, 0x1000000};
    const unsigned pick = (unsigned)n % 10;
    uint32_t count = 0x3c0 + col_random() % 0x40;
    if (n % 11 == 0)
        count = 0x400 + col_random() % 4;
    MEM32(WORLD + 0x20720) = count;
    MEM32(WORLD + 0xf71c) = SURFACES;
    MEMF(WORLD + 0x910) = col_float();
    MEM32(TABLE + 8) = 0x00a00040u;
    MEM32(TABLE + 0) = 0;
    for (uint32_t i = 0; i < 6; ++i) {
        MEM32(SURFACES + 20 * i) = col_random();
        MEMF(SURFACES + 20 * i + 4) = col_float();
        MEMF(SURFACES + 20 * i + 8) = col_float();
    }
    for (uint32_t i = 0; i < 2; ++i) {
        const uint32_t body = i ? OTHER : BODY;
        MEM32(body + 0xb8) = classes[col_random() % 6] | (col_random() & 0x7ff);
        MEMF(body + 0x118) = col_float();
        MEMF(body + 0x10c) = col_float();
        MEMF(body + 0xdc) = col_float();
        MEMF(body + 0x168) = col_float();
        MEM32(body + 0x13c) = col_random() % 3 ? 0 : col_random();
        MEM32(body + 0xfc) = (col_random() & 1) ? 0 : HEADS + 0x20 * i;
    }
    MEM32(GEOMETRY + 0x34) = col_random() % 6;
    /* A pool of records takes the table of methods from its first word. */
    for (uint32_t r = 0; r < 0x40; ++r)
        MEM32(WORLD + 0xf720 + 0x44 * (0x3c0 + r)) = TABLE;
    MEM32(WORLD + 0xf720 + 0x44 * 0x3c0 + 0) = TABLE;
    col_pick_registers(n);
    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    const uint32_t entry = g_esp = STACK + 4u * (unsigned)(n % 3);
    MEM32(entry + 4) = WORLD;
    MEM32(entry + 8) = BODY;
    MEM32(entry + 12) = GEOMETRY;
    MEM32(entry + 16) = (col_random() & 0xff) | (n % 4 == 0 ? 8u : 0u);
    g_edi = pick == 0 ? 0 : OTHER;
    g_eax = 0x13131313u;
    g_ecx = 0x24242424u;
    check_adapter("contact joint", n, sub_0056A850, __wrap_sub_0056A850, START, SIZE);
}

/* sub_0056AA50: a vector of 36-byte records. */
static void col_check_growth(int n)
{
    enum { VECTOR = COL_BASE + 0x100, OLD = COL_BASE + 0x200, SIZE = 0x400 };
    col_state = 0x3c4d5e6fu + (uint32_t)n * 15485863u;
    reset_guest((const float[16]){0}, (const float[16]){0});
    memset(memory + COL_BASE, 0x77, 0x2000);
    const uint32_t used = (uint32_t)n % 5 == 0 ? col_random() % 3 : col_random() % 200;
    const uint32_t room = used + col_random() % 4;
    const uint32_t extra = (n % 13 == 0) ? (col_random() % 36) : 0;
    MEM32(VECTOR) = OLD;
    MEM32(VECTOR + 4) = OLD + 36 * used + extra;
    MEM32(VECTOR + 8) = OLD + 36 * room;
    if (n % 17 == 0)
        MEM32(VECTOR + 4) = OLD - col_random() % 5000;
    col_pick_registers(n);
    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    g_esp = STACK + 4u * (unsigned)(n % 3);
    g_eax = VECTOR;
    g_ebx = col_random();
    g_edi = col_random();
    check_adapter("record growth", n, sub_0056AA50, __wrap_sub_0056AA50, VECTOR, 0x100);
}

static void compare_collide(int n, const float left[16], const float right[16])
{
    (void)left;
    (void)right;
    col_check_impact(n);
    col_check_joint(n);
    col_check_growth(n);
}

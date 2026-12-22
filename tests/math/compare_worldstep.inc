/* The world step 0x0056C850 against the lift. Prefix ws_.
 *
 * Lifted functions a case reaches, named so that check.py extracts them:
 * sub_0056C850 and its six callees sub_00565F10 sub_00564A20 sub_005692B0
 * sub_00573780 sub_0056EA50 sub_00565DC0 (their own callees are named in the
 * other .inc files). The step reaches the allocator sub_006035E0 directly.
 *
 * The step's callees run in one of two ways, chosen per case:
 *  - stand-ins (ws_stub_*): each logs its arguments into a hash in guest memory
 *    and changes the world in a way that the step can see (flags, vectors,
 *    counters), so that every branch of the step is reached with
 *    random worlds of up to 508 bodies, and the order and the arguments of the
 *    calls are compared;
 *  - the real ones: the lifted functions on the lift's side, the readable ones
 *    (through their adapters, reached through the dispatch) on the adapter's
 *    side.
 * check.py rewrites the lifted step's calls to its callees into calls of
 * ws_lift_*, which choose. The adapter calls the same callees through the
 * dispatcher in compare_triangles.inc (ws_route_*).
 *
 * The runner replays the world from one snapshot twice, on a private stack
 * filled with the word 3 (as the narrowphase's harness does: stale words of a
 * callee's frame are then the same in both runs), and compares the registers
 * the caller keeps, the x87 stack, the allocator's calls and every byte of the
 * world's regions except the dead stack. */
extern void __wrap_sub_0056C850(void);

/* The hook of the lifted function's entry (the runtime's race stamp and the
 * halved physics step). A case can ask it to skip the step or to change the
 * time step, as the runtime does. */
uint32_t g_recomp_skip_function;
static unsigned ws_hook_mode;
static uint32_t ws_hook_step;
void recomp_hook(uint32_t va)
{
    if (va != 0x0056C850u)
        abort();
    if (ws_hook_mode == 1)
        g_recomp_skip_function = 1;
    else if (ws_hook_mode == 2)
        MEM32(g_esp + 8) = ws_hook_step;
}

enum {
    WS_STACK_LOW = 0x760000, WS_STACK_TOP = 0x780000, WS_STACK_SNAPSHOT = 0x10000,
    WS_WORLD = 0x780000, WS_WORLD_SIZE = 0x20800,
    WS_LOG = 0x7A2000, WS_LOG_SIZE = 0x1000,
    WS_NODES = 0x7A3000, WS_NODES_SIZE = 0x2000,
    WS_STORE = 0x7A5000, WS_STORE_SIZE = 0x2000, WS_STORE_STEP = 0x800,
    WS_LINKS = 0x7B0000, WS_LINKS_SIZE = 0x6000,
    WS_JOINTS = 0x7C0000, WS_JOINT_STRIDE = 0x50, WS_JOINTS_SIZE = 0xE000,
    WS_BODIES = 0x7E0000, WS_BODY_STRIDE = 0x180,
    WS_HEAP = 0x820000, WS_HEAP_STRIDE = 0x1000, WS_HEAP_BLOCKS = 48,
    WS_GEOMETRY = 0x888000, WS_BLOCK = 0x888400, WS_POOL = 0x888800, WS_VTABLE = 0x888c00, WS_EXTRA_SIZE = 0x1000,
    WS_RINGS = WS_LINKS + 0x1000,
    WS_MAX_BODIES = 508, WS_MAX_JOINTS = 700, WS_EXTRA_BODIES = 4,
    WS_CALLBACK = 0x00a000a0u
};

/* How the callees run in this case. */
static bool ws_real;
static bool ws_shrink;
static unsigned ws_mask = 0x3f;   /* which callees are real in a real case (debugging: WS_REAL_MASK) */

static uint32_t ws_state;
static uint32_t ws_rand(void)
{
    ws_state = ws_state * 1664525u + 1013904223u;
    return ws_state >> 8;
}
static uint32_t ws_below(uint32_t n) { return ws_rand() % n; }
static bool ws_chance(unsigned percent) { return ws_below(100) < percent; }
static void ws_putf(uint32_t a, float v) { memcpy(memory + a, &v, 4); }

static uint32_t ws_hash(uint32_t h, uint32_t v) { return (h ^ v) * 0x9E3779B1u + (h >> 15); }

/* The log: [0] hash of everything, [1] calls, [2 + id] calls by id, then the first 24 entries. */
static void ws_log(uint32_t id, uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = MEM32(WS_LOG);
    h = ws_hash(ws_hash(ws_hash(ws_hash(h, id), a), b), c);
    MEM32(WS_LOG) = h;
    const uint32_t call = MEM32(WS_LOG + 4)++;
    ++MEM32(WS_LOG + 8 + 4 * id);
    if (call < 24) {
        const uint32_t entry = WS_LOG + 0x80 + 16 * call;
        MEM32(entry) = id;
        MEM32(entry + 4) = a;
        MEM32(entry + 8) = b;
        MEM32(entry + 12) = c;
    }
}

static void ws_mark_registers(uint32_t id)
{
    g_eax = 0x600d0000u ^ id;
    g_ecx = 0x600d1000u ^ id;
    g_edx = 0x600d2000u ^ id;
}

/* 0x00565F10, ret 4. Adds to the counts that the step has zeroed. */
static void ws_stub_scan(void)
{
    const uint32_t world = MEM32(g_esp + 4);
    ws_log(1, world, MEM32(world + 0xF714), MEM32(world + 0x20720));
    MEM32(world + 0xF714) += 3;
    MEM32(world + 0x20720) += 5;
    ws_mark_registers(1);
    g_esp += 8;
}

/* 0x00564A20 (ebx = body): the joints of the chain are not visited, unless they
 * ask not to be cleared (bit 0 of +0x10). */
static void ws_stub_rebuild(void)
{
    const uint32_t body = g_ebx;
    ws_log(2, body, MEM32(body + 0xB8), MEM32(body + 0xFC));
    for (uint32_t link = MEM32(body + 0xFC), guard = 0; link && guard < 4096; link = MEM32(link + 8), ++guard) {
        const uint32_t joint = MEM32(link);
        if (!(MEM32(joint + 0x10) & 1))
            MEM32(joint + 0xC) = 0;
    }
    MEM32(body + 0x118) += 1;
    ws_mark_registers(2);
    g_esp += 4;
}

/* 0x005692B0, ret 4: the bodies' bits change, and the vector of bodies gets a few. */
static void ws_stub_narrowphase(void)
{
    const uint32_t world = MEM32(g_esp + 4), sentinel = world + 0x8DC;
    uint32_t h = 0x5692B0u;
    unsigned seen = 0;
    for (uint32_t node = MEM32(sentinel + 4); node != sentinel && seen < 1024; node = MEM32(node + 4), ++seen) {
        const uint32_t body = MEM32(node + 8);
        const uint32_t each = ws_hash(h, body);
        h = ws_hash(h, MEM32(body + 0xB8));
        if ((each & 7) == 0)
            MEM32(body + 0xB8) ^= 0x80;
        if ((each & 0x38) == 0x10)
            MEM32(body + 0xB8) ^= 0x10000;
        if ((each & 0x1c0) == 0x40)
            MEM32(body + 0xB8) ^= 0x4;
        if ((each & 0xe00) == 0x200 && seen < 4) {
            const uint32_t end = MEM32(world + 0x8F0);
            if (end + 4 <= MEM32(world + 0x8F4)) {
                MEM32(end) = body;
                MEM32(world + 0x8F0) = end + 4;
            }
            const uint32_t joint_end = MEM32(world + 0x8FC);
            if (joint_end + 4 <= MEM32(world + 0x900)) {
                MEM32(joint_end) = body ^ 0xbad;
                MEM32(world + 0x8FC) = joint_end + 4;
            }
        }
    }
    ws_log(3, world, h, seen);
    ws_mark_registers(3);
    g_esp += 8;
}

/* 0x00573780, ret 4 (edx = the vector of bodies, ecx = the vector of joints). */
static void ws_stub_solve(void)
{
    const uint32_t world = MEM32(g_esp + 4), bodies = g_edx, joints = g_ecx;
    const uint32_t body_begin = MEM32(bodies), joint_begin = MEM32(joints);
    const uint32_t nb = (MEM32(bodies + 4) - body_begin) >> 2, nj = (MEM32(joints + 4) - joint_begin) >> 2;
    uint32_t h = world;
    for (uint32_t i = 0; i < nb && i < 1024; ++i) {
        const uint32_t body = MEM32(body_begin + 4 * i);
        h = ws_hash(h, body);
        MEM32(body + 0x120) = MEM32(body + 0x120) * 31u + i + 7u * nj;
    }
    for (uint32_t i = 0; i < nj && i < 1024; ++i) {
        const uint32_t joint = MEM32(joint_begin + 4 * i);
        h = ws_hash(h, joint);
        MEM32(joint + 0x14) = MEM32(joint + 0x14) * 31u + i + 11u * nb;
    }
    ws_log(4, nb, nj, h);
    ws_mark_registers(4);
    g_esp += 8;
}

/* 0x0056EA50, ret 8 (world, the list's sentinel): some bodies are marked as moved. */
static void ws_stub_sweep(void)
{
    const uint32_t world = MEM32(g_esp + 4), sentinel = MEM32(g_esp + 8);
    uint32_t h = world, seen = 0;
    for (uint32_t node = MEM32(sentinel + 4); node != sentinel && seen < 1024; node = MEM32(node + 4), ++seen) {
        const uint32_t body = MEM32(node + 8);
        h = ws_hash(h, body);
        if ((ws_hash(h, 0x56EA50u) & 3) == 0)
            MEM32(body + 0xB8) |= 0x30;
    }
    ws_log(5, sentinel - world, h, seen);
    ws_mark_registers(5);
    g_esp += 12;
}

/* 0x00565DC0 (eax = body, edi = world): the release mask, and sometimes a shorter vector. */
static void ws_stub_release(void)
{
    const uint32_t body = g_eax, world = g_edi;
    const uint32_t begin = MEM32(world + 0x8EC), end = MEM32(world + 0x8F0);
    ws_log(6, body, world, (end - begin) >> 2);
    MEM32(body + 0xB8) &= 0xFFFDFFBEu;
    if (ws_shrink && (ws_hash(body, 6) & 3) == 0 && end > begin)
        MEM32(world + 0x8F0) = end - 4;
    ws_mark_registers(6);
    g_esp += 4;
}

/* The function at +0x14C of a body (cdecl): the step and the argument. */
static void ws_callback(void)
{
    ws_log(7, MEM32(g_esp + 4), MEM32(g_esp + 8), 0);
    ws_mark_registers(7);
    g_esp += 4;
}

/* A real callee runs on a stack that holds the word 3 below its return address,
 * whatever the callees before it left there (the lifted step's callee-saved
 * registers differ from the adapter's, and callees pushed them): the stale words
 * that a callee reads are then the same in both runs. */
static void ws_scrub_stack(void)
{
    const uint32_t top = g_esp;
    if (ws_real && top > WS_STACK_TOP - WS_STACK_SNAPSHOT + 0x8000)
        memset(memory + top - 0x8000, 3, 0x8000);
}

/* The lifted step calls these (check.py replaced its calls). */
void ws_lift_00565F10(void) { if (ws_real && (ws_mask & 1)) { ws_scrub_stack(); sub_00565F10(); } else ws_stub_scan(); }
void ws_lift_00564A20(void) { if (ws_real && (ws_mask & 2)) { ws_scrub_stack(); sub_00564A20(); } else ws_stub_rebuild(); }
void ws_lift_005692B0(void) { if (ws_real && (ws_mask & 4)) { ws_scrub_stack(); sub_005692B0(); } else ws_stub_narrowphase(); }
void ws_lift_00573780(void) { if (ws_real && (ws_mask & 8)) { ws_scrub_stack(); sub_00573780(); } else ws_stub_solve(); }
void ws_lift_0056EA50(void) { if (ws_real && (ws_mask & 16)) { ws_scrub_stack(); sub_0056EA50(); } else ws_stub_sweep(); }
void ws_lift_00565DC0(void) { if (ws_real && (ws_mask & 32)) { ws_scrub_stack(); sub_00565DC0(); } else ws_stub_release(); }

/* The adapter's calls, from the dispatcher. */
void ws_route_00565F10(void) { if (ws_real && (ws_mask & 1)) { ws_scrub_stack(); __wrap_sub_00565F10(); } else ws_stub_scan(); }
void ws_route_00564A20(void) { if (ws_real && (ws_mask & 2)) { ws_scrub_stack(); __wrap_sub_00564A20(); } else ws_stub_rebuild(); }
void ws_route_005692B0(void) { if (ws_real && (ws_mask & 4)) { ws_scrub_stack(); __wrap_sub_005692B0(); } else ws_stub_narrowphase(); }
void ws_route_00573780(void) { if (ws_real && (ws_mask & 8)) { ws_scrub_stack(); __wrap_sub_00573780(); } else ws_stub_solve(); }
void ws_route_0056EA50(void) { if (ws_real && (ws_mask & 16)) { ws_scrub_stack(); __wrap_sub_0056EA50(); } else ws_stub_sweep(); }
void ws_route_00565DC0(void) { if (ws_real && (ws_mask & 32)) { ws_scrub_stack(); __wrap_sub_00565DC0(); } else ws_stub_release(); }
void ws_route_callback(void) { ws_callback(); }

/* ---- the fixture ---- */

static const float ws_speeds[] = {
    0.0f, -0.0f, 0.01f, -0.05f, 0.0866f, 0.0867f, 0.1f, 0.15f, 0.1499f, -0.1501f, 0.5f, 0.69f, 0.7f, 1.0f, 1.2f, -1.21f,
    3.0f, 100.0f, 0x1p-20f, 0x1p20f, __builtin_nanf(""), __builtin_inff(), -__builtin_inff()
};
static const uint16_t ws_counters[] = {
    0, 1, 2, 11, 12, 13, 14, 100, 1998, 1999, 2000, 2001, 2002, 0x7ffe, 0x7fff, 0x8000, 0xfffe, 0xffff
};

static uint32_t ws_body(unsigned i) { return WS_BODIES + WS_BODY_STRIDE * i; }

typedef struct {
    bool real;            /* the callees are the real ones */
    uint16_t cw;          /* the x87 control word (rounding) */
    unsigned bodies;      /* in the world's list */
    unsigned total;       /* with the ones outside */
    unsigned joints;
    uint32_t entry;
    uint32_t end;         /* the end of the bodies' memory */
} WsCase;

static uint32_t ws_body_flags(void)
{
    uint32_t f = ws_rand() & 0xff00ffu;
    if (ws_chance(30)) f |= 0x80; else f &= ~0x80u;
    if (ws_chance(25)) f |= 0x20000;
    if (ws_chance(15)) f |= 0x10000;
    if (ws_chance(60)) f |= 0x4; else f &= ~0x4u;
    if (ws_chance(20)) f |= 0x1000; else f &= ~0x1000u;
    if (ws_chance(25)) f |= 0x30; else f &= ~0x30u;
    if (ws_chance(80)) f |= 1;
    return f;
}

/* A vector of words in the storage of its slot: sometimes empty with no block,
 * sometimes with room for a few words, sometimes full of a few. */
static void ws_vector(uint32_t vector, unsigned slot)
{
    const uint32_t storage = WS_STORE + WS_STORE_STEP * slot;
    switch (ws_below(6)) {
    case 0: MEM32(vector) = MEM32(vector + 4) = MEM32(vector + 8) = 0; break;
    case 1: MEM32(vector) = MEM32(vector + 4) = MEM32(vector + 8) = storage; break;
    case 2: MEM32(vector) = MEM32(vector + 4) = storage; MEM32(vector + 8) = storage + 4 * (1 + ws_below(3)); break;
    case 3: MEM32(vector) = MEM32(vector + 4) = storage; MEM32(vector + 8) = storage + 4 * (4 + ws_below(100)); break;
    default: {
        const unsigned used = 1 + ws_below(5);
        MEM32(vector) = storage;
        MEM32(vector + 4) = storage + 4 * used;
        MEM32(vector + 8) = storage + 4 * (used + (ws_chance(50) ? 0 : ws_below(4)));
        for (unsigned i = 0; i < used; ++i)
            MEM32(storage + 4 * i) = ws_rand();
        break;
    }
    }
}

/* A joint between bodies a and b (b < 0: against the track) with its links. */
static void ws_join(unsigned joint, unsigned a, int b)
{
    const uint32_t j = WS_JOINTS + WS_JOINT_STRIDE * joint, link_a = WS_LINKS + 0x20 * joint, link_b = link_a + 0x10;
    MEM32(j + 0xC) = ws_chance(30);
    MEM32(j + 0x10) = ws_chance(15) ? 1u : ws_rand() & ~1u;
    MEM32(link_a) = j;
    MEM32(link_a + 4) = b < 0 ? 0 : ws_body((unsigned)b);
    MEM32(link_a + 8) = MEM32(ws_body(a) + 0xFC);
    MEM32(ws_body(a) + 0xFC) = link_a;
    if (b >= 0) {
        MEM32(link_b) = j;
        MEM32(link_b + 4) = ws_body(a);
        MEM32(link_b + 8) = MEM32(ws_body((unsigned)b) + 0xFC);
        MEM32(ws_body((unsigned)b) + 0xFC) = link_b;
    }
}

static WsCase ws_build(int n)
{
    ws_state = 0x56C850u + (uint32_t)n * 2654435761u;
    WsCase c = {0};
    /* Clear everything the step can touch, with a pattern in the world. */
    memset(memory + WS_STACK_TOP - WS_STACK_SNAPSHOT, 3, WS_STACK_SNAPSHOT);
    for (uint32_t i = 0; i < WS_WORLD_SIZE; i += 4)
        MEM32(WS_WORLD + i) = 0xC0DE0000u | (i & 0xffff);
    memset(memory + WS_LOG, 0, WS_LOG_SIZE);
    memset(memory + WS_NODES, 0, WS_NODES_SIZE);
    memset(memory + WS_STORE, 0x6d, WS_STORE_SIZE);
    memset(memory + WS_LINKS, 0, WS_LINKS_SIZE);
    memset(memory + WS_JOINTS, 0x5c, WS_JOINTS_SIZE);
    memset(memory + WS_BODIES, 0, WS_BODY_STRIDE * (WS_MAX_BODIES + WS_EXTRA_BODIES));
    memset(memory + WS_HEAP, 0xe7, WS_HEAP_STRIDE * WS_HEAP_BLOCKS);

    /* How many bodies, and the shape of the joints. */
    unsigned shape = ws_below(7);
    const unsigned size = ws_below(100);
    if (n % 997 == 5) {
        c.bodies = WS_MAX_BODIES; shape = 2;       /* a star of 508 bodies */
    } else if (n % 997 == 6) {
        c.bodies = WS_MAX_BODIES; shape = 1;       /* a chain of 508 */
    } else if (n % 997 == 7) {
        c.bodies = WS_MAX_BODIES; shape = 3;       /* random */
    } else if (size < 5) {
        c.bodies = 0;
    } else if (size < 55) {
        c.bodies = 1 + ws_below(6);
    } else if (size < 85) {
        c.bodies = 7 + ws_below(34);
    } else if (size < 97) {
        c.bodies = 41 + ws_below(160);
    } else {
        c.bodies = 201 + ws_below(WS_MAX_BODIES - 200);
    }
    c.total = c.bodies + (shape == 5 ? ws_below(WS_EXTRA_BODIES + 1) : 0);
    c.entry = WS_STACK_TOP - 0x40 + 4 * (uint32_t)(n % 4);

    ws_real = false;
    ws_shrink = ws_chance(25);
    ws_hook_mode = ws_below(100) < 6 ? 1 + ws_below(2) : 0;
    ws_hook_step = ws_rand() * 0x100u ^ ws_rand();

    /* The bodies. */
    for (unsigned i = 0; i < c.total; ++i) {
        const uint32_t b = ws_body(i);
        MEM32(b + 0xB8) = ws_body_flags();
        MEM32(b + 0xEC) = ws_chance(10) ? 1 + ws_below(5) : 0;
        MEM32(b + 0xFC) = 0;
        MEM32(b + 0x144) = ws_rand();
        MEM32(b + 0x14C) = ws_chance(40) ? WS_CALLBACK : 0;
        MEM32(b + 0x150) = ws_chance(50) ? 0x4000u + ws_below(100) : 0;
        MEM32(b + 0x118) = ws_rand();
        MEM32(b + 0x120) = ws_rand();
        for (unsigned k = 0; k < 3; ++k) {
            const bool edge = ws_chance(15);
            ws_putf(b + 0xD0 + 4 * k, edge ? ws_speeds[ws_below(sizeof ws_speeds / sizeof ws_speeds[0])] : ws_chance(70) ? 0.01f * (float)ws_below(6) : ws_speeds[ws_below(sizeof ws_speeds / sizeof ws_speeds[0])]);
            ws_putf(b + 0xE0 + 4 * k, ws_chance(60) ? 0.1f * (float)ws_below(7) : ws_speeds[ws_below(sizeof ws_speeds / sizeof ws_speeds[0])]);
        }
        const uint16_t slow = ws_counters[ws_below(sizeof ws_counters / sizeof ws_counters[0])];
        const uint16_t steps = ws_counters[ws_below(sizeof ws_counters / sizeof ws_counters[0])];
        memcpy(memory + b + 0x114, &slow, 2);
        memcpy(memory + b + 0x116, &steps, 2);
    }
    c.end = ws_body(c.total);

    /* The world's list of bodies. */
    const uint32_t sentinel = WS_WORLD + 0x8DC;
    uint32_t previous = sentinel;
    for (unsigned i = 0; i < c.bodies; ++i) {
        const uint32_t node = WS_NODES + 0x10 * i;
        MEM32(node) = previous;
        MEM32(node + 8) = ws_body(i);
        MEM32(previous + 4) = node;
        previous = node;
    }
    MEM32(previous + 4) = sentinel;
    MEM32(sentinel) = previous;
    MEM32(sentinel + 0xC) = c.bodies;

    /* The joints. */
    unsigned joints = 0;
    const unsigned m = c.bodies;
    switch (m ? shape : 0) {
    case 1:
        for (unsigned i = 0; i + 1 < m && joints < WS_MAX_JOINTS; ++i) ws_join(joints++, i, (int)i + 1);
        break;
    case 2: {
        const unsigned center = ws_chance(50) ? 0 : m - 1;
        for (unsigned i = 0; i < m && joints < WS_MAX_JOINTS; ++i)
            if (i != center) ws_join(joints++, center, (int)i);
        break;
    }
    case 3: {
        const unsigned count = n % 997 == 7 ? WS_MAX_JOINTS : ws_below(2 * m + 1);
        for (unsigned j = 0; j < count && joints < WS_MAX_JOINTS; ++j) {
            const unsigned a = ws_below(m);
            ws_join(joints++, a, ws_chance(10) ? -1 : (int)ws_below(m));
        }
        break;
    }
    case 4:
        for (unsigned i = 0; i < m && joints < WS_MAX_JOINTS; ++i) ws_join(joints++, i, (int)((i + 1) % m));
        for (unsigned j = 0; j < m / 4 && joints < WS_MAX_JOINTS; ++j) ws_join(joints++, ws_below(m), (int)ws_below(m));
        break;
    case 5:
        for (unsigned j = 0; j < 2 * c.total && joints < WS_MAX_JOINTS; ++j)
            ws_join(joints++, ws_below(c.total), ws_chance(15) ? -1 : (int)ws_below(c.total));
        break;
    case 6:
        for (unsigned j = 0; j < m / 2 + 1 && joints < WS_MAX_JOINTS; ++j)
            ws_join(joints++, ws_below(m), ws_chance(30) ? -1 : (int)ws_below(m));
        break;
    default:
        break;
    }
    c.joints = joints;

    /* The world: vectors, flags, counts. */
    ws_vector(WS_WORLD + 0x8EC, 0);
    ws_vector(WS_WORLD + 0x8F8, 1);
    ws_vector(WS_WORLD + 0x8D0, 2);
    MEM32(WS_WORLD + 0xF714) = ws_rand();
    MEM32(WS_WORLD + 0x20720) = ws_rand();
    MEM8(WS_WORLD + 0x20748) = (uint8_t)(ws_chance(60) ? ws_below(8) : ws_rand());
    return c;
}


/* Setup of a world for the real callees runs lifted code on a scratch stack. */
static void ws_lifted_setup_enter(uint32_t scratch)
{
    g_cpu = (RecompCpu){.r_esp = scratch, .fp_sp = RECOMP_X87_SLOTS / 2};
    MEM32(scratch) = RECOMP_RETADDR;
}

static float ws_unit(void) { return (float)ws_below(2001) / 1000.0f - 1.0f; }

/* A world that every real callee can run on: at most four bodies of a sweep
 * (placed by the lifted code, eight meters apart, so that no two overlap and
 * the scan finds no pairs), rigid bodies with a mass and an inertia, a few
 * joints with a ring of attachments each (the chain of joints is built by
 * 0x00564A20 in the step), nodes in the world's list that the bodies know
 * (+0x160), and the pool of nodes. */
static WsCase ws_build_real(int n)
{
    ws_state = 0x7E57u + (uint32_t)n * 2654435761u;
    WsCase c = {0};
    c.real = true;
    memset(memory + WS_WORLD, 0, WS_WORLD_SIZE);
    memset(memory + WS_LOG, 0, WS_LOG_SIZE);
    memset(memory + WS_NODES, 0, WS_NODES_SIZE);
    memset(memory + WS_STORE, 0x6d, WS_STORE_SIZE);
    memset(memory + WS_LINKS, 0, WS_LINKS_SIZE);
    memset(memory + WS_JOINTS, 0, WS_JOINTS_SIZE);
    memset(memory + WS_BODIES, 0, WS_BODY_STRIDE * (WS_MAX_BODIES + WS_EXTRA_BODIES));
    memset(memory + WS_HEAP, 0xe7, WS_HEAP_STRIDE * WS_HEAP_BLOCKS);
    memset(memory + WS_GEOMETRY, 0, WS_EXTRA_SIZE);
    c.bodies = c.total = 1 + ws_below(4);
    c.entry = WS_STACK_TOP - 0x40 + 4 * (uint32_t)(n % 4);
    ws_real = true;
    ws_shrink = false;
    ws_hook_mode = ws_below(100) < 5 ? 2 : 0;
    ws_hook_step = 0x3c23d70au + ws_below(1000);

    /* The sweep, as the lift builds it, and its pool of pair records. */
    const uint32_t scratch = WS_STACK_TOP - 0x2000;
    ws_lifted_setup_enter(scratch);
    g_eax = WS_WORLD;
    sub_0056E180();
    MEM32(WS_WORLD + 0x858) = WS_BLOCK;
    MEM32(WS_WORLD + 0x85c) = 28;
    MEM32(WS_WORLD + 0x860) = 4;
    MEM32(WS_WORLD + 0x86c) = 1;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(WS_BLOCK + 32 * i) = i < 7 ? WS_BLOCK + 32 * (i + 1) : 0;
    static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    memcpy(memory + WS_WORLD, identity, sizeof identity);

    /* The pool of list nodes (0x0069D2FC), as the scan's case builds it. */
    MEM32(0x69d2fc) = WS_POOL;
    MEM32(0x69d2fc + 4) = 12;
    MEM32(0x69d2fc + 8) = 4;
    MEM32(0x69d2fc + 0xc) = 0;
    MEM32(0x69d2fc + 0x10) = 0;
    MEM32(0x69d2fc + 0x14) = 1;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(WS_POOL + 32 * i) = i < 7 ? WS_POOL + 32 * (i + 1) : 0;
    MEM32(WS_VTABLE) = 0x00a00000u;
    MEM32(WS_VTABLE + 4) = 0x00a00010u;

    const uint32_t sentinel = WS_WORLD + 0x8DC;
    uint32_t previous = sentinel;
    for (unsigned i = 0; i < c.bodies; ++i) {
        const uint32_t b = ws_body(i), node = WS_NODES + 0x10 * i, geometry = WS_GEOMETRY + 0x40 * i;
        float bounds[6] = {8.0f * (float)i, 0.0f, 0.0f, 0.5f, 0.5f, 0.5f};
        MEM32(b + 0x60) = 1u << ws_below(3);
        MEM32(b + 0x64) = ws_below(8);
        MEM32(b + 0x68) = ws_below(3);
        MEM32(b + 0x6c) = b;
        memcpy(memory + WS_STORE + 0x1000, bounds, sizeof bounds);
        ws_lifted_setup_enter(scratch);
        MEM32(scratch + 4) = WS_WORLD;
        g_eax = WS_STORE + 0x1000;
        g_esi = b + 0x40;
        sub_0056E590();
        /* The body: the transform, the orientation, the motion, the inertia. */
        memcpy(memory + b, identity, sizeof identity);
        ws_putf(b + 0x30, 8.0f * (float)i + ws_unit() * 0.4f);
        ws_putf(b + 0x34, ws_unit() * 0.4f);
        ws_putf(b + 0x38, ws_unit() * 0.4f);
        for (unsigned k = 0; k < 3; ++k) {
            ws_putf(geometry + 8 + 4 * k, ws_unit() * 0.1f);
            ws_putf(geometry + 0x14 + 4 * k, 0.25f + (float)ws_below(5) / 10.0f);
            const float diagonal = 0.25f + (float)ws_below(8) / 8.0f;
            ws_putf(geometry + 0x20 + 4 * k, diagonal);
            ws_putf(geometry + 0x30 + 4 * k, 1.0f / diagonal);
            ws_putf(b + 0xD0 + 4 * k, ws_chance(40) ? 0.01f * (float)ws_below(6) : ws_unit() * 3.0f);
            ws_putf(b + 0xE0 + 4 * k, ws_chance(40) ? 0.1f * (float)ws_below(7) : ws_unit() * 3.0f);
            ws_putf(b + 0xF0 + 4 * k, ws_unit());
            ws_putf(b + 0x100 + 4 * k, ws_unit());
        }
        const float mass = 0.5f + (float)ws_below(8) / 4.0f;
        ws_putf(b + 0x10C, mass);
        ws_putf(b + 0xDC, 1.0f / mass);
        ws_putf(b + 0xC0, 0.0f); ws_putf(b + 0xC4, 0.0f); ws_putf(b + 0xC8, 0.0f); ws_putf(b + 0xCC, 1.0f);
        MEM32(b + 0xBC) = geometry;
        MEM32(b + 0xB8) = (ws_body_flags() & ~0x42u) | 1u;
        MEM32(b + 0xEC) = ws_chance(10) ? 1 + ws_below(5) : 0;
        MEM32(b + 0x144) = ws_rand();
        MEM32(b + 0x14C) = ws_chance(40) ? WS_CALLBACK : 0;
        MEM32(b + 0x150) = ws_chance(50) ? 0x4000u + ws_below(100) : 0;
        MEM32(b + 0x130) = MEM32(b + 0x134) = b + 0x130;
        MEM32(b + 0x160) = node;
        const uint16_t slow = ws_counters[ws_below(sizeof ws_counters / sizeof ws_counters[0])];
        const uint16_t steps = ws_counters[ws_below(sizeof ws_counters / sizeof ws_counters[0])];
        memcpy(memory + b + 0x114, &slow, 2);
        memcpy(memory + b + 0x116, &steps, 2);
        MEM32(node) = previous;
        MEM32(node + 8) = b;
        MEM32(previous + 4) = node;
        previous = node;
    }
    MEM32(previous + 4) = sentinel;
    MEM32(sentinel) = previous;
    MEM32(sentinel + 0xC) = c.bodies;
    c.end = ws_body(c.total);

    /* The joints: each has a link in the chain of both bodies (the second one
     * only with a second body) and a node in their rings. */
    const unsigned count = ws_below(5);
    unsigned rings = 0;
    for (unsigned k = 0; k < count; ++k) {
        const uint32_t j = WS_JOINTS + WS_JOINT_STRIDE * k;
        const unsigned a = ws_below(c.bodies);
        const int b = ws_chance(25) ? -1 : (int)ws_below(c.bodies);
        MEM32(j) = WS_VTABLE;
        MEM32(j + 8) = ws_chance(50) ? 4u : ws_below(4);
        MEM32(j + 0xC) = ws_chance(50);
        ws_putf(j + 0x10, 0.5f + (float)ws_below(8) / 8.0f);
        MEM32(j + 0x44) = ws_below(3);
        MEM32(j + 0x4c) = ws_rand();
        /* The first body is at +0x18, the second (or none: against the track) at +0x28.
         * The record at +0x24 sits in the chain of the first body and names the second;
         * the one at +0x14 sits in the chain of the second and names the first. */
        const uint32_t link_first = j + 0x24, link_second = j + 0x14;
        MEM32(j + 0x18) = ws_body(a);
        MEM32(j + 0x28) = b < 0 ? 0 : ws_body((unsigned)b);
        MEM32(link_first) = j;
        MEM32(link_second) = j;
        for (unsigned side = 0; side < (b < 0 ? 1u : 2u); ++side) {
            const uint32_t body = side ? ws_body((unsigned)b) : ws_body(a), node = WS_RINGS + 12 * rings++;
            const uint32_t sentinel_ring = body + 0x130, last = MEM32(sentinel_ring);
            MEM32(node) = last;
            MEM32(node + 4) = sentinel_ring;
            MEM32(node + 8) = side ? link_second : link_first;
            MEM32(last + 4) = node;
            MEM32(sentinel_ring) = node;
            ++MEM32(body + 0x13C);
        }
    }
    c.joints = count;

    /* The world's constants and vectors. */
    ws_vector(WS_WORLD + 0x8EC, 0);
    ws_vector(WS_WORLD + 0x8F8, 1);
    ws_vector(WS_WORLD + 0x8D0, 2);
    ws_putf(WS_WORLD + 0x20724, (float)(n % 31) * 0.002f);
    ws_putf(WS_WORLD + 0x20728, 1.0f / (0.01f + (float)(n % 7) * 0.003f));
    ws_putf(WS_WORLD + 0x20738, 0.001f * (float)(n % 5));
    MEM32(WS_WORLD + 0x2073c) = 0x3e4ccccdu;
    MEM8(WS_WORLD + 0x20748) = (uint8_t)ws_below(8);
    return c;
}

/* ---- the runner ---- */

typedef struct { uint32_t address, size; } WsRange;

static unsigned ws_ranges(const WsCase *c, WsRange out[16])
{
    unsigned k = 0;
    out[k++] = (WsRange){WS_STACK_TOP - WS_STACK_SNAPSHOT, WS_STACK_SNAPSHOT};
    out[k++] = (WsRange){WS_WORLD, WS_WORLD_SIZE};
    out[k++] = (WsRange){WS_LOG, WS_LOG_SIZE};
    out[k++] = (WsRange){WS_NODES, WS_NODES_SIZE};
    out[k++] = (WsRange){WS_STORE, WS_STORE_SIZE};
    out[k++] = (WsRange){WS_LINKS, WS_LINKS_SIZE};
    out[k++] = (WsRange){WS_JOINTS, WS_JOINTS_SIZE};
    out[k++] = (WsRange){WS_BODIES, c->end - WS_BODIES + 0x180};
    out[k++] = (WsRange){WS_HEAP, WS_HEAP_STRIDE * WS_HEAP_BLOCKS};
    out[k++] = (WsRange){0x69d2fc, 0x18};
    out[k++] = (WsRange){WS_GEOMETRY, WS_EXTRA_SIZE};
    return k;
}

static void ws_enter(const WsCase *c, uint32_t step)
{
    g_cpu = (RecompCpu){.r_esp = c->entry, .fp_sp = RECOMP_X87_SLOTS / 2};
    g_ebp = 0x12340000u; g_ebx = 0x55667788u; g_esi = 0x98765432u; g_edi = 0x2468ace0u;
    g_eax = 0x1111u; g_ecx = 0x2222u; g_edx = 0x3333u;
    g_fpu_cw = c->cw;
    MEM32(c->entry) = RECOMP_RETADDR;
    MEM32(c->entry + 4) = WS_WORLD;
    MEM32(c->entry + 8) = step;
    alloc_mode = WS_HEAP_BLOCKS;
    alloc_base = WS_HEAP;
    alloc_stride = WS_HEAP_STRIDE;
    alloc_cursor = 0;
    alloc_calls = 0;
    memset(alloc_log, 0, sizeof alloc_log);
}

typedef struct {
    RecompCpu cpu;
    uint32_t cursor, calls, log[64][2];
} WsResult;

static void ws_result(WsResult *r)
{
    r->cpu = g_cpu;
    r->cursor = alloc_cursor;
    r->calls = alloc_calls;
    memcpy(r->log, alloc_log, sizeof r->log);
}

static unsigned ws_big, ws_calls_total, ws_skips, ws_islands, ws_grown, ws_real_cases, ws_full_cases;

static void ws_fail(int n, const char *what, uint32_t a, uint32_t b)
{
    fprintf(stderr, "world step case %d: %s: lift %x, adapter %x\n", n, what, a, b);
    exit(EXIT_FAILURE);
}

/* The bytes of the regions in one buffer, in order. */
static size_t ws_gather(unsigned char *buffer, const WsRange *ranges, unsigned count)
{
    size_t total = 0;
    for (unsigned i = 0; i < count; ++i) {
        memcpy(buffer + total, memory + ranges[i].address, ranges[i].size);
        total += ranges[i].size;
    }
    return total;
}

static void ws_scatter(const unsigned char *buffer, const WsRange *ranges, unsigned count)
{
    size_t total = 0;
    for (unsigned i = 0; i < count; ++i) {
        memcpy(memory + ranges[i].address, buffer + total, ranges[i].size);
        total += ranges[i].size;
    }
}

static unsigned ws_gather_byte(const unsigned char *buffer, const WsRange *ranges, unsigned count, uint32_t address)
{
    size_t total = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (address >= ranges[i].address && address - ranges[i].address < ranges[i].size)
            return buffer[total + address - ranges[i].address];
        total += ranges[i].size;
    }
    return 0;
}

static bool ws_dead_stack(const WsCase *c, uint32_t address)
{
    return address >= WS_STACK_LOW && address < c->entry;
}

/* The first difference, with the case's shape; WS_VERBOSE lists more. */
static void ws_report(int n, const WsCase *c, uint32_t address, unsigned lift, unsigned adapter)
{
    fprintf(stderr, "world step case %d (%u bodies, %u joints, %s, hook %u): 0x%x: lift %02x, adapter %02x\n",
            n, c->bodies, c->joints, c->real ? "real callees" : "stand-ins", ws_hook_mode, address, lift, adapter);
    exit(EXIT_FAILURE);
}

static void compare_worldstep(int n)
{
    static unsigned char saved[2 * 1024 * 1024], expected[2 * 1024 * 1024];
    static unsigned char *full_before, *full_after;
    if (n == 0 && getenv("WS_REAL_MASK"))
        ws_mask = (unsigned)strtoul(getenv("WS_REAL_MASK"), NULL, 0);
    WsRange ranges[16];
    const bool real = n % 4 == 3;
    WsCase c = real ? ws_build_real(n) : ws_build(n);
    if (real)
        memset(memory + WS_STACK_TOP - WS_STACK_SNAPSHOT, 3, WS_STACK_SNAPSHOT);
    const unsigned count = ws_ranges(&c, ranges);
    const uint32_t step = ws_rand();
    c.cw = (uint16_t)(((unsigned)n % 4) << 10);

    /* A few cases replay the whole of the guest memory, to find what a callee
     * writes or reads outside the regions (a body at address 0, say). */
    const bool full = real ? n % 40 == 3 : n % 997 == 0;
    if (full) {
        if (!full_before) { full_before = malloc(sizeof memory); full_after = malloc(sizeof memory); }
        memcpy(full_before, memory, sizeof memory);
        ++ws_full_cases;
    }
    if (ws_gather(saved, ranges, count) > sizeof saved) abort();

    ws_enter(&c, step);
    g_recomp_skip_function = 0;
    sub_0056C850();
    WsResult lift;
    ws_result(&lift);
    ws_gather(expected, ranges, count);
    if (full) {
        memcpy(full_after, memory, sizeof memory);
        memcpy(memory, full_before, sizeof memory);
    } else {
        ws_scatter(saved, ranges, count);
    }

    ws_enter(&c, step);
    g_recomp_skip_function = 0;
    __wrap_sub_0056C850();
    WsResult adapter;
    ws_result(&adapter);
    alloc_mode = 0;

    if (g_esp != lift.cpu.r_esp) ws_fail(n, "esp", lift.cpu.r_esp, g_esp);
    if (g_ebx != lift.cpu.r_ebx) ws_fail(n, "ebx", lift.cpu.r_ebx, g_ebx);
    if (g_esi != lift.cpu.r_esi) ws_fail(n, "esi", lift.cpu.r_esi, g_esi);
    if (g_edi != lift.cpu.r_edi) ws_fail(n, "edi", lift.cpu.r_edi, g_edi);
    if (g_ebp != lift.cpu.r_ebp) ws_fail(n, "ebp", lift.cpu.r_ebp, g_ebp);
    if (g_fp_sp != lift.cpu.fp_sp) ws_fail(n, "x87 stack", (uint32_t)lift.cpu.fp_sp, (uint32_t)g_fp_sp);
    if (g_fp_top != lift.cpu.fp_top) ws_fail(n, "x87 top", (uint32_t)lift.cpu.fp_top, (uint32_t)g_fp_top);
    if (g_cpu.fpu_cw != lift.cpu.fpu_cw) ws_fail(n, "x87 control word", lift.cpu.fpu_cw, g_cpu.fpu_cw);
    if (adapter.calls != lift.calls) ws_fail(n, "allocator calls", lift.calls, adapter.calls);
    if (adapter.cursor != lift.cursor) ws_fail(n, "allocator cursor", lift.cursor, adapter.cursor);
    if (memcmp(adapter.log, lift.log, sizeof lift.log)) ws_fail(n, "allocator log", 0, 1);
    if (g_recomp_skip_function) ws_fail(n, "skip flag left set", 0, 1);

    /* The regions; the dead stack below the entry is left out, the entry words are compared. */
    size_t total = 0;
    int shown = 0;
    uint32_t first = 0;
    for (unsigned i = 0; i < count; ++i) {
        for (uint32_t k = 0; k < ranges[i].size; ++k) {
            const uint32_t address = ranges[i].address + k;
            if (ws_dead_stack(&c, address) || expected[total + k] == memory[address])
                continue;
            if (!shown++)
                first = address;
            if (getenv("WS_VERBOSE") && shown <= 40)
                fprintf(stderr, "  0x%x: lift %02x adapter %02x\n", address, expected[total + k], memory[address]);
        }
        total += ranges[i].size;
    }
    if (shown)
        ws_report(n, &c, first, ws_gather_byte(expected, ranges, count, first), memory[first]);
    if (full)
        for (size_t address = 0; address < sizeof memory; ++address)
            if (!ws_dead_stack(&c, (uint32_t)address) && full_after[address] != memory[address])
                ws_report(n, &c, (uint32_t)address, full_after[address], memory[address]);

    for (size_t t = 0; t < sizeof targets / sizeof targets[0]; ++t)
        if (targets[t].adapter == __wrap_sub_0056C850)
            ++targets[t].checks;
    ws_real_cases += real;
    ws_big += c.bodies >= 200;
    ws_calls_total += MEM32(WS_LOG + 4);
    ws_skips += ws_hook_mode == 1;
    ws_islands += MEM32(WS_LOG + 8 + 4 * 4);
    ws_grown += adapter.calls;
    if (n == CASES - 1)
        fprintf(stderr, "world step: %u cases with the real callees, %u with 200 or more bodies, %u stand-in calls, %u skipped steps, "
                "%u islands solved by a stand-in, %u allocations, %u replays of the whole memory\n",
                ws_real_cases, ws_big, ws_calls_total, ws_skips, ws_islands, ws_grown, ws_full_cases);
}

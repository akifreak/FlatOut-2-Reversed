/* The harness for the narrowphase, 0x005692B0 (prefix np_). Contracts: NOTES-NH.md.
 *
 * np_run(case, second) builds the guest state of a case, runs the lifted
 * function from it, restores the state, runs `second` (the lift again for the
 * self-check, a readable version for the comparison of the narrowphase) and
 * compares everything the function can reach: the whole guest memory except
 * the dead part of the private stack, the CPU (registers, flags, x87), the
 * allocator's calls and its cursor. The stand-ins of the callbacks and the
 * allocator log into guest memory, so their calls are part of the memory
 * comparison.
 *
 * Names the extraction needs (they are named here and nowhere else):
 * sub_005692B0 sub_00436A90 sub_00436A30 sub_00570040 sub_0056D6D0.
 *
 * The lifted function reaches the readable callees' lifted versions
 * (0x005691C0 0x0056A6B0 0x0056A850 0x0056AA50 0x00564AA0 0x00565DC0
 * 0x0056F770), the mesh query 0x00570040 with its callees (compare_meshcol.inc)
 * and the three register-argument helpers below. Indirect calls go to the
 * stand-ins np_callback_* at 0x00A00050 (body +0x158), 0x00A00060 (body +0x154)
 * and 0x00A00070 (world +0x2074C), dispatched in compare_triangles.inc. */

/* The guest ranges of the narrowphase tests. Nothing else in the harness uses
 * 0x500000-0x62FFFF. */
enum {
    NP_WORLD = 0x500000, NP_WORLD_SIZE = 0x20800,
    NP_BODIES = 0x522000, NP_BODY_STRIDE = 0x400, NP_BODY_MAX = 10,
    NP_SHAPE = 0x300,                      /* offsets inside a body's slot */
    NP_PARTS = 0x340,
    NP_VECTOR = 0x3c0,                     /* the body's vector of records at +0x140 */
    NP_HANDLES = 0x530000,                 /* 0x80 bytes each; +0x6c is the body */
    NP_PAIRS = 0x530800,                   /* 0x20 bytes each */
    NP_PAIR_VECTOR = 0x531000,             /* the world's vector of pair pointers */
    NP_NODES = 0x531800,                   /* 0x10 bytes each: the world's list */
    NP_QUEUE = 0x532000,                   /* initial storage of the body queue */
    NP_GROUPS = 0x532800,                  /* 0x10 bytes each: group headers */
    NP_JOINT_TABLE = 0x532900,             /* table of the joint pool's records */
    NP_WORLD_VECTOR = 0x533000,            /* storage of the world's 0x24-byte records */
    NP_RECORDS = 0x540000, NP_RECORD_BYTES = 0x1000, /* per-body vector storage */
    NP_LOG = 0x560000, NP_LOG_SIZE = 0x1000,
    NP_STACK_LOW = 0x564000, NP_STACK_TOP = 0x57F000,
    NP_HEAP = 0x580000, NP_HEAP_BLOCK = 0x8000, NP_HEAP_BLOCKS = 16
};
enum { NP_CB_BODY_PRE = 0x00a00050u, NP_CB_BODY_POST = 0x00a00060u, NP_CB_WORLD = 0x00a00070u };
enum { NP_CASES = 600, NP_CLASSES = 5, NP_STACK_MARGIN = 0x1800 };
/* Words of the log: [0] calls so far, [1] mode of the post callback (a number
 * of contacts it appends), then entries of eight words from +0x40. */
enum { NP_LOG_CALLS = 0, NP_LOG_APPEND = 1, NP_LOG_FIRST = 0x40, NP_LOG_ENTRY = 32, NP_LOG_ENTRIES = 100 };

typedef struct NpCase {
    const char *name;
    int n;
    unsigned cls;            /* 0..4, the coverage class of the fixture */
    unsigned ignore;         /* NP_IGNORE_* */
    /* filled in by np_build */
    uint32_t entry_esp, pairs, bodies, nodes;
    unsigned append;         /* contacts the post callback adds */
} NpCase;

/* What a comparison may leave out of the CPU comparison (the lifted function leaves
 * values in eax, ecx, edx and the flags that its caller overwrites; a case that
 * knows this says so). Everything else is compared: the other registers, esp,
 * the x87 stack from ST(0) on, its control word. */
enum { NP_IGNORE_EAX = 1, NP_IGNORE_ECX = 2, NP_IGNORE_EDX = 4, NP_IGNORE_FLAGS = 8 };

typedef void NpEntry(void);

/* ---- random numbers ---- */
static uint32_t np_state;

static uint32_t np_random(void)
{
    np_state = np_state * 1664525u + 1013904223u;
    return np_state ^ np_state >> 15;
}

static float np_float(float low, float high)
{
    return low + (high - low) * (float)(np_random() & 0xffff) / 65535.0f;
}

static bool np_chance(unsigned percent) { return np_random() % 100 < percent; }

/* ---- the stand-ins of the callbacks (the dispatcher is in compare_triangles.inc) ---- */
static void np_log_entry(uint32_t id, uint32_t a, uint32_t b, uint32_t c)
{
    const uint32_t calls = MEM32(NP_LOG + 4 * NP_LOG_CALLS);
    MEM32(NP_LOG + 4 * NP_LOG_CALLS) = calls + 1;
    if (calls < NP_LOG_ENTRIES) {
        const uint32_t entry = NP_LOG + NP_LOG_FIRST + NP_LOG_ENTRY * calls;
        MEM32(entry) = id;
        MEM32(entry + 4) = a;
        MEM32(entry + 8) = b;
        MEM32(entry + 12) = c;
        MEM32(entry + 16) = MEM32(NP_WORLD + 0xf714);
    }
}

/* The callbacks of a body: cdecl, the world's +0x20724 and the body's +0x144.
 * They return marked registers. Which body they were called for is not an
 * argument; the stand-in records the two words only. */
static void np_callback_pre(void)
{
    const uint32_t a = MEM32(g_esp + 4), b = MEM32(g_esp + 8);
    np_log_entry(1, a, b, 0);
    g_eax = 0x50505050u ^ b;
    g_ecx = 0x51515151u;
    g_edx = 0x52525252u;
    g_esp += 4;
}

/* The second body callback may add contacts to the world's array; the
 * narrowphase reloads the count afterwards. */
static void np_callback_post(void)
{
    const uint32_t a = MEM32(g_esp + 4), b = MEM32(g_esp + 8);
    uint32_t added = 0;
    for (unsigned i = 0; i < MEM32(NP_LOG + 4 * NP_LOG_APPEND); ++i) {
        const uint32_t count = MEM32(a + 0xf714);
        if (count >= 0x400)
            break;
        const uint32_t record = a + 0x914 + 0x38 * count;
        for (uint32_t k = 0; k < 14; ++k)
            MEM32(record + 4 * k) = (b + 0x9e3779b9u * (count + k)) ^ (count << 3);
        MEMF(record) = (float)(count & 15) * 0.0625f;
        MEM32(a + 0xf714) = count + 1;
        ++added;
    }
    np_log_entry(2, a, b, added);
    g_eax = 0x60606060u ^ b;
    g_ecx = 0x61616161u;
    g_edx = 0x62626262u;
    g_esp += 4;
}

/* The world's callback gets a pointer to a record. Its first three words are
 * the callback's to fill (the narrowphase leaves them unwritten at one of its
 * two calls), the words +0xc..+0x1f are inputs. */
static void np_callback_world(void)
{
    const uint32_t record = MEM32(g_esp + 4);
    uint32_t hash = 0x811c9dc5u;
    for (uint32_t k = 3; k < 8; ++k)
        hash = (hash ^ MEM32(record + 4 * k)) * 16777619u;
    np_log_entry(3, record, hash, 0);
    MEM32(record) = hash;
    MEM32(record + 4) = hash * 3u + 1u;
    MEM32(record + 8) = hash ^ 0x13572468u;
    g_eax = 0x70707070u ^ hash;
    g_ecx = 0x71717171u;
    g_edx = 0x72727272u;
    g_esp += 4;
}

/* ---- the mesh of the mesh pass: the layout of compare_meshcol.inc, built with this file's numbers
 * so that the other tests' random streams stay as they are ---- */
/* The wide formats index vertices with up to 21 bits, two bytes each: 4 MB past the table, and the dead stack words
 * at 0x564000-0x57F000 differ between the lift's frame and the readable query's frame. The strict comparison needs
 * the vertex reads to stay clear of them: the table sits above the stack and the heap, and the packed bytes have
 * their top bit clear, which keeps the reach under 2 MB (MF: the vertex reads into the stack were all of the strict
 * comparison's failures; the query itself was right). */
enum { NP_MESH = MCOL_WORLD, NP_MESH_SIZE = MCOL_WORLD_SIZE, NP_VERTICES = 0x602000 };
static uint32_t np_mesh_pool;

static void np_mesh_node(uint32_t node, int depth)
{
    const uint32_t r = np_random();
    if (depth >= 4 || r % 5 == 0) {
        if (r % 12 == 0) {
            MEM32(node) = np_random() & ~4u;
            MEM32(node + 4) = np_random();
            return;
        }
        MEM32(node) = (np_random() % 0x80) << 9 | (np_random() % 6) << 6 | (np_random() & 0x38) | 7;
        MEM32(node + 4) = (np_random() % 0x400) << 13 | (np_random() & 63) << 7 |
                          (r % 7 == 0 ? 0 : 1 + np_random() % 16);
        return;
    }
    const uint32_t children = np_mesh_pool;
    np_mesh_pool += 16;
    MEM32(node) = (children - MCOL_TREE) << 8 | 4 | r % 3;
    const int32_t low = (int32_t)(np_random() % 20000) - 10000;
    const int32_t high = low + (int32_t)(np_random() % 4000) - 2000;
    const uint16_t halves[2] = {(uint16_t)(int16_t)low, (uint16_t)(int16_t)(r % 4 ? high : low + 1)};
    memcpy(memory + node + 4, halves, sizeof halves);
    np_mesh_node(children, depth + 1);
    np_mesh_node(children + 8, depth + 1);
}

static void np_mesh(int n)
{
    for (uint32_t i = 0; i < MCOL_VERTEX_BYTES; i += 2) {
        const int16_t v = (int16_t)(np_random() >> 4);
        memcpy(memory + NP_VERTICES + i, &v, 2);
    }
    memset(memory + NP_MESH, 0x5a, NP_MESH_SIZE);
    for (uint32_t i = 0; i < 0x200; ++i)
        memory[MCOL_PACKED + i] = (unsigned char)(np_random() & 0x7f);
    const float unit = (1.0f + 0.25f * (float)(n % 3)) / 16384.0f;
    for (int i = 0; i < 3; ++i) {
        MEMF(MCOL_GRID + 4 * i) = (n % 5 ? 1.0f : 0.5f) / unit;
        MEMF(MCOL_GRID + 0xc + 4 * i) = unit;
        MEM32(MCOL_GRID + 0x18 + 4 * i) = (uint32_t)(int32_t)(n % 11 ? -20000 : -2000);
        MEM32(MCOL_GRID + 0x24 + 4 * i) = (uint32_t)(int32_t)(n % 7 ? 20000 : 5000);
    }
    MEM32(MCOL_GRID + 0x34) = MCOL_TREE;
    MEM32(MCOL_GRID + 0x38) = MCOL_PACKED;
    MEM32(MCOL_GRID + 0x3c) = NP_VERTICES;
    np_mesh_pool = MCOL_TREE + 8;
    np_mesh_node(MCOL_TREE, n % 4 == 0 ? 3 : 0);
    for (uint32_t tag = 0; tag < 64; ++tag) {
        MEM32(MCOL_TABLE + 20 * tag) = np_random();
        MEMF(MCOL_TABLE + 20 * tag + 4) = np_float(0.0f, 2.0f);
        MEMF(MCOL_TABLE + 20 * tag + 8) = np_float(0.0f, 2.0f);
        MEM32(MCOL_TABLE + 20 * tag + 0x10) = np_random() % 0x20;   /* the narrowphase takes a word of it */
        memory[MCOL_TABLE + 20 * tag + 0xc] = (unsigned char)(np_random() % 4 ? 1 : 0);
    }
}

/* ---- the fixtures ---- */
/* Pair counts at both sides of the limits 0x10, 0x20, 0x30, 0x60 of the selector;
 * the flag at +0x20748 takes both values for each. */
static const uint32_t np_edges[] = {0x0f, 0x10, 0x11, 0x1f, 0x20, 0x21, 0x2f, 0x30, 0x31, 0x5f, 0x60, 0x61, 0x70};
enum { NP_EDGES = sizeof np_edges / sizeof np_edges[0] };

static void np_rotation(float m[16])
{
    float axis[3] = {np_float(-1, 1), np_float(-1, 1), np_float(-1, 1)};
    const float length = sqrtf(axis[0]*axis[0] + axis[1]*axis[1] + axis[2]*axis[2]) + 1e-3f;
    for (int i = 0; i < 3; ++i)
        axis[i] /= length;
    const float angle = np_float(0, 6.2831853f), c = cosf(angle), s = sinf(angle), t = 1 - c;
    const float x = axis[0], y = axis[1], z = axis[2];
    const float r[3][3] = {
        {t*x*x + c,   t*x*y + s*z, t*x*z - s*y},
        {t*x*y - s*z, t*y*y + c,   t*y*z + s*x},
        {t*x*z + s*y, t*y*z - s*x, t*z*z + c},
    };
    memset(m, 0, 16 * sizeof(float));
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            m[4*i + k] = r[i][k];
    m[15] = 1.0f;
}

/* One body in its slot. `mesh` makes it a body of the mesh pass (bit 2). */
static void np_body(NpCase *c, unsigned i, bool mesh, uint32_t groups)
{
    const uint32_t b = NP_BODIES + NP_BODY_STRIDE * i;
    memset(memory + b, 0, NP_BODY_STRIDE);
    float m[16];
    np_rotation(m);
    const float reach = c->n % 7 == 0 ? 6.0f : 1.4f;
    for (int k = 0; k < 3; ++k)
        m[12 + k] = np_float(-reach, reach);
    memcpy(memory + b, m, sizeof m);
    memcpy(memory + b + 0x30, m + 12, 12);
    /* motion, mass, thresholds: ordinary floats */
    for (uint32_t k = 0x40; k < 0x2c0; k += 4)
        MEMF(b + k) = np_float(-1.0f, 1.0f);
    for (uint32_t k = 0xd0; k < 0xec; k += 4)
        MEMF(b + k) = np_float(-3.0f, 3.0f);
    MEMF(b + 0xdc) = np_float(0.0f, 2.0f);             /* an inverse mass or a scale */
    MEMF(b + 0x10c) = np_chance(10) ? 0.0f : np_float(0.05f, 2.0f);
    MEMF(b + 0x120) = np_float(-0.5f, 0.5f);
    MEMF(b + 0x124) = np_float(0.0f, 2.0f);
    uint32_t flags = np_random();
    if (c->cls <= 1)
        flags |= 0x100;
    if (mesh)
        flags |= 2;
    flags &= ~0x20000u;
    if (np_chance(60))
        flags &= ~0x1000000u;
    MEM32(b + 0xb8) = flags;
    MEM32(b + 0xbc) = b + NP_SHAPE;
    MEM32(b + 0x128) = np_chance(20) ? 0x3e8 : np_random() % 5;
    MEM32(b + 0x12c) = 0;                               /* the impact source */
    MEM32(b + 0x144) = np_random();
    MEM32(b + 0x150) = 0;
    MEM32(b + 0x154) = np_chance(55) ? NP_CB_BODY_POST : 0;
    MEM32(b + 0x158) = np_chance(55) ? NP_CB_BODY_PRE : 0;
    MEM32(b + 0x15c) = 0x00a00030u;                     /* impact callback of col_impact_stub */
    MEM32(b + 0xfc) = 0;                                /* the head of the joint list */
    MEM32(b + 0xb0) = 0;
    MEM32(b + 0xb4) = 0;
    MEM32(b + 0x13c) = 0;
    MEM32(b + 0x114) = np_random() & 0xff;
    MEM32(b + 0x11c) = np_chance(30) ? 0 : (np_random() & 0x3f);
    if (groups && np_chance(25)) {
        /* a group of this body alone: header {count, first} and the body's chain slot */
        const uint32_t header = groups + 0x10 * i;
        MEM32(header) = 1;
        MEM32(header + 4) = b;
        MEM32(b + 0xb0) = header;
    }
    /* the box: center and half extents; parts for the split shapes */
    const uint32_t shape = b + NP_SHAPE, parts = b + NP_PARTS;
    float bounds[6];
    for (int k = 0; k < 3; ++k) {
        bounds[k] = np_float(-0.2f, 0.2f);
        bounds[3 + k] = np_float(0.35f, 0.9f);
    }
    memcpy(memory + shape + 8, bounds, sizeof bounds);
    MEM32(shape + 4) = parts;
    for (int part = 0; part < 2; ++part) {
        float half[6];
        memcpy(half, bounds, sizeof half);
        const int axis = (int)(np_random() % 3);
        half[axis + 3] *= 0.5f;
        half[axis] += (part ? 1 : -1) * half[axis + 3];
        memcpy(memory + parts + 24 * part, half, sizeof half);
    }
    /* the vector of per-body records at +0x140: begin, end, capacity end */
    const uint32_t vector = b + NP_VECTOR, storage = NP_RECORDS + NP_RECORD_BYTES * i;
    const uint32_t used = np_chance(70) ? np_random() % 3 : 0;
    const uint32_t room = np_chance(15) ? 0 : 1 + np_random() % 8;
    MEM32(vector) = storage;
    MEM32(vector + 4) = storage + 0x38 * used;
    MEM32(vector + 8) = storage + 0x38 * (used + room);
    MEM32(b + 0x140) = vector;
    for (uint32_t k = 0; k < 0x38 * used; k += 4)
        MEM32(storage + k) = np_random();
}

static void np_build(NpCase *c)
{
    np_state = 0x5692B0u + 7919u * (uint32_t)c->n + 104729u * c->cls;
    reset_guest((const float[16]){0}, (const float[16]){0});
    memset(memory + NP_WORLD, 0, NP_WORLD_SIZE);
    memset(memory + NP_BODIES, 0, NP_BODY_MAX * NP_BODY_STRIDE);
    memset(memory + NP_HANDLES, 0, 0x4000);
    memset(memory + NP_LOG, 0, NP_LOG_SIZE);
    memset(memory + NP_HEAP, 0, NP_HEAP_BLOCK * NP_HEAP_BLOCKS);
    memset(memory + NP_RECORDS, 0, NP_RECORD_BYTES * NP_BODY_MAX);

    const bool mesh_pass = c->cls >= 3;
    const unsigned bodies = c->cls == 0 ? 2 : 2 + np_random() % (NP_BODY_MAX - 1);
    c->bodies = bodies;
    np_mesh(c->n);   /* the mesh: grid, tree, packed triangles, table of tags */
    for (unsigned i = 0; i < bodies; ++i) {
        np_body(c, i, mesh_pass && (i == 0 || np_chance(50)), NP_GROUPS);
        const uint32_t handle = NP_HANDLES + 0x80 * i;
        MEM32(handle + 0x6c) = NP_BODIES + NP_BODY_STRIDE * i;
    }

    /* the pairs */
    const unsigned k = (unsigned)c->n / NP_CLASSES;
    uint32_t pairs = c->cls == 0 ? 0 : c->cls == 1 ? 1 : 1 + np_random() % 9;
    bool edge = false;
    if (c->cls == 2 && k < 2 * NP_EDGES) {
        pairs = np_edges[k % NP_EDGES];
        edge = true;
    } else if (c->cls == 4 && np_chance(15)) {
        pairs = np_edges[np_random() % NP_EDGES];
    }
    c->pairs = pairs;
    const uint32_t distinct = pairs < 6 ? pairs : 6;
    for (uint32_t p = 0; p < distinct; ++p) {
        const uint32_t pair = NP_PAIRS + 0x20 * p;
        unsigned a = np_random() % bodies, b = np_random() % bodies;
        if (a == b)
            b = (b + 1) % bodies;
        MEM32(pair) = 1;
        MEM32(pair + 4) = (NP_HANDLES + 0x80 * a) | (np_chance(20) ? 1 : 0);
        MEM32(pair + 0x10) = (NP_HANDLES + 0x80 * b) | (np_chance(20) ? 1 : 0);
    }
    for (uint32_t p = 0; p < pairs; ++p)
        MEM32(NP_PAIR_VECTOR + 4 * p) = NP_PAIRS + 0x20 * (p % (distinct ? distinct : 1));
    MEM32(NP_WORLD + 0x904) = NP_PAIR_VECTOR;
    MEM32(NP_WORLD + 0x908) = NP_PAIR_VECTOR + 4 * pairs;

    /* the list of bodies: a circular list with the sentinel at +0x8dc */
    const uint32_t sentinel = NP_WORLD + 0x8dc;
    uint32_t listed = c->cls >= 3 ? bodies : (c->cls == 4 || np_chance(30)) ? np_random() % (bodies + 1) : 0;
    if (c->cls >= 3 && c->n % 11 == 5)
        listed = 0;
    c->nodes = listed;
    uint32_t previous = sentinel;
    for (uint32_t i = 0; i < listed; ++i) {
        const uint32_t node = NP_NODES + 0x10 * i;
        MEM32(node) = previous;
        MEM32(previous + 4) = node;
        MEM32(node + 8) = NP_BODIES + NP_BODY_STRIDE * i;
        MEM32(NP_BODIES + NP_BODY_STRIDE * i + 0x160) = node;
        MEM32(NP_BODIES + NP_BODY_STRIDE * i + 0xb8) |= 1;   /* in the world: +0x160 is its node */
        previous = node;
    }
    for (uint32_t i = listed; i < bodies; ++i)
        MEM32(NP_BODIES + NP_BODY_STRIDE * i + 0xb8) &= ~1u;
    MEM32(previous + 4) = sentinel;
    MEM32(sentinel) = previous;
    MEM32(NP_WORLD + 0x8e8) = c->n % 13 == 7 ? 0x51 : listed;   /* the count: only compared with 0x50 */
    if (c->n % 13 == 8)
        MEM32(NP_WORLD + 0x8e8) = 0x50;

    /* the queue of bodies (a vector of pointers) */
    const uint32_t queue_room = np_chance(50) ? 0 : np_random() % 4;
    MEM32(NP_WORLD + 0x8ec) = queue_room ? NP_QUEUE : 0;
    MEM32(NP_WORLD + 0x8f0) = queue_room ? NP_QUEUE : 0;
    MEM32(NP_WORLD + 0x8f4) = queue_room ? NP_QUEUE + 4 * queue_room : 0;

    /* contacts, mesh, surfaces, joint pool */
    uint32_t contacts = np_random() % 0x20;
    if (np_chance(10)) contacts = 0x3f0 + np_random() % 0x12;
    if (np_chance(8)) contacts = 0x3f8 + np_random() % 3;
    if (np_chance(5)) contacts = 0x3ff + (np_random() & 1);
    MEM32(NP_WORLD + 0xf714) = contacts;
    for (uint32_t k = 0; k < contacts && k < 0x400; ++k)
        for (uint32_t w = 0; w < 14; ++w)
            MEM32(NP_WORLD + 0x914 + 0x38 * k + 4 * w) = np_random();
    MEM32(NP_WORLD + 0xf718) = MCOL_GRID;
    MEM32(NP_WORLD + 0xf71c) = MCOL_TABLE;
    MEMF(NP_WORLD + 0x910) = np_float(0.1f, 2.0f);
    MEM32(NP_JOINT_TABLE) = 0;
    MEM32(NP_JOINT_TABLE + 8) = 0x00a00040u;
    for (uint32_t r = 0; r < 0x400; ++r)
        MEM32(NP_WORLD + 0xf720 + 0x44 * r) = NP_JOINT_TABLE;
    const uint32_t used = np_chance(80) ? np_random() % 0x20 : 0x3f0 + np_random() % 0x12;
    MEM32(NP_WORLD + 0x20720) = used;
    MEM32(NP_WORLD + 0x20724) = NP_WORLD;     /* the stand-ins take it for the world */
    memory[NP_WORLD + 0x20748] = (unsigned char)(np_random() & 0xff);
    if (edge ? (k / NP_EDGES) % 2 == 0 : np_chance(50))
        memory[NP_WORLD + 0x20748] |= 1;
    else
        memory[NP_WORLD + 0x20748] &= ~1;
    MEM32(NP_WORLD + 0x2074c) = np_chance(65) ? NP_CB_WORLD : 0;
    MEMF(NP_WORLD + 0x20750) = np_chance(30) ? -1.0f : np_float(0.0f, 0.2f);
    /* the world's vector of 0x24-byte records: with room, sometimes without */
    const uint32_t wused = np_random() % 3, wroom = np_chance(20) ? 0 : 1 + np_random() % 6;
    MEM32(NP_WORLD + 0x20754) = NP_WORLD_VECTOR;
    MEM32(NP_WORLD + 0x20758) = NP_WORLD_VECTOR + 0x24 * wused;
    MEM32(NP_WORLD + 0x2075c) = NP_WORLD_VECTOR + 0x24 * (wused + wroom);

    c->append = np_chance(25) ? 1 + np_random() % 2 : 0;
    MEM32(NP_LOG + 4 * NP_LOG_APPEND) = c->append;

    /* the registers and the stack: a private stack, every word filled with a valid index */
    c->entry_esp = NP_STACK_TOP - 0x40 + 4u * (uint32_t)(c->n % 4);
    g_esp = c->entry_esp;
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = NP_WORLD;
    g_eax = 0x13572468;
    g_ecx = 0x24681357;
    g_edx = 0x11223344;
    g_ebx = 0x55667788;
    g_ebp = 0x99aabbcc;
    g_esi = 0x12340000u + (uint32_t)c->n;
    g_edi = 0xddeeff00;
    g_flag_k = FK_CMP;
    g_flag_a = 3;
    g_flag_b = 5;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
    g_fp_top = c->n % 2;
    if (g_fp_top)
        g_st[0] = 1.25;
}

/* Everything the function and its callees can write, found by comparing the
 * guest memory as a whole. */
static unsigned char np_before[sizeof memory], np_expected[sizeof memory];
static uint32_t np_alloc_log_expected[2 * 64], np_alloc_cursor_expected;
static uint32_t np_word(const unsigned char *image, uint32_t address)
{
    uint32_t value;
    memcpy(&value, image + address, sizeof value);
    return value;
}
static unsigned np_stack_depth_max, np_class_depth[NP_CLASSES];

static void np_zero_popped(RecompCpu *cpu, unsigned ignore)
{
    memset(cpu->st_win, 0, (size_t)cpu->fp_sp * sizeof cpu->st_win[0]);
    memset(cpu->st_i64_win, 0, (size_t)cpu->fp_sp * sizeof cpu->st_i64_win[0]);
    if (ignore & NP_IGNORE_EAX) cpu->r_eax = 0;
    if (ignore & NP_IGNORE_ECX) cpu->r_ecx = 0;
    if (ignore & NP_IGNORE_EDX) cpu->r_edx = 0;
    if (ignore & NP_IGNORE_FLAGS)
        cpu->flag_k = cpu->flag_a = cpu->flag_b = cpu->flag_cf = 0;
}

static void np_fail(const NpCase *c, const char *what, uint32_t where, unsigned expected, unsigned got)
{
    fprintf(stderr, "narrowphase %s case %d (class %u): %s at 0x%x: lift %02x, other %02x\n",
            c->name, c->n, c->cls, what, where, expected, got);
    exit(EXIT_FAILURE);
}

/* Allocator state of the run, from compare.c. */
static void np_alloc_begin(unsigned blocks)
{
    alloc_mode = blocks;
    alloc_cursor = 0;
    alloc_base = NP_HEAP;
    alloc_stride = NP_HEAP_BLOCK;
    alloc_calls = 0;
    memset(alloc_log, 0, sizeof alloc_log);
}

static unsigned long long np_runs, np_contacts_total, np_calls[4], np_allocs, np_append_runs, np_free_runs;
static unsigned long long np_class_contacts[NP_CLASSES], np_class_runs[NP_CLASSES];

/* Run the lifted function from the state of `c`, then `second` from the same
 * state, and compare. The stack's sentinel is a word that is a valid index
 * (the box collider leaves the tag of its contacts unwritten and the joint
 * code takes the word as an index into the table of surfaces). */
static void np_run_with_pattern(NpCase *c, NpEntry *second, uint32_t pattern)
{
    np_build(c);
    for (uint32_t a = NP_STACK_LOW; a < c->entry_esp; a += 4)
        MEM32(a) = pattern;
    memcpy(np_before, memory, sizeof memory);
    const RecompCpu entry = g_cpu;

    np_alloc_begin(6);
    sub_005692B0();
    const RecompCpu expected = g_cpu;
    memcpy(np_expected, memory, sizeof memory);
    memcpy(np_alloc_log_expected, alloc_log, sizeof np_alloc_log_expected);
    np_alloc_cursor_expected = alloc_cursor;
    const uint32_t expected_calls = alloc_calls;

    /* how deep the frames went: the lowest word that is not the pattern */
    uint32_t lowest = c->entry_esp;
    for (uint32_t a = NP_STACK_LOW; a < c->entry_esp; a += 4)
        if (MEM32(a) != pattern) { lowest = a; break; }
    const unsigned depth = c->entry_esp - lowest;
    if (depth > np_stack_depth_max)
        np_stack_depth_max = depth;
    if (depth > np_class_depth[c->cls])
        np_class_depth[c->cls] = depth;
    if (lowest < NP_STACK_LOW + NP_STACK_MARGIN) {
        fprintf(stderr, "narrowphase %s case %d: the stack went down to 0x%x\n", c->name, c->n, lowest);
        exit(EXIT_FAILURE);
    }

    /* the counters of the coverage listing */
    ++np_runs;
    const uint32_t added = MEM32(NP_WORLD + 0xf714) - np_word(np_before, NP_WORLD + 0xf714);
    np_contacts_total += added;
    np_class_contacts[c->cls] += added;
    ++np_class_runs[c->cls];
    np_free_runs += MEM32(0x69d2fc) != np_word(np_before, 0x69d2fc);
    for (uint32_t e = 0; e < MEM32(NP_LOG) && e < NP_LOG_ENTRIES; ++e)
        ++np_calls[MEM32(NP_LOG + NP_LOG_FIRST + NP_LOG_ENTRY * e) & 3];
    np_allocs += expected_calls;
    for (uint32_t a = 0; a < expected_calls && a < 64; ++a) {
        const uint32_t size = alloc_log[a][1];
        if (getenv("NP_VERBOSE"))
            fprintf(stderr, "np alloc old 0x%x size %u\n", alloc_log[a][0], size);
    }
    np_append_runs += c->append != 0 && MEM32(NP_LOG) != 0;

    memcpy(memory, np_before, sizeof memory);
    g_cpu = entry;
    np_alloc_begin(6);
    second();
    RecompCpu got = g_cpu, lift = expected;
    np_zero_popped(&lift, c->ignore);
    np_zero_popped(&got, c->ignore);
    if (memcmp(&lift, &got, sizeof lift)) {
        const unsigned char *x = (const unsigned char *)&lift, *y = (const unsigned char *)&got;
        size_t at = 0;
        while (x[at] == y[at])
            ++at;
        fprintf(stderr, "narrowphase %s case %d: CPU differs at byte %zu (esp %x/%x ebx %x/%x esi %x/%x edi %x/%x ebp %x/%x "
                "eax %x/%x ecx %x/%x edx %x/%x fp_sp %u/%u)\n", c->name, c->n, at,
                lift.r_esp, got.r_esp, lift.r_ebx, got.r_ebx, lift.r_esi, got.r_esi, lift.r_edi, got.r_edi,
                lift.r_ebp, got.r_ebp, lift.r_eax, got.r_eax, lift.r_ecx, got.r_ecx, lift.r_edx, got.r_edx,
                (unsigned)lift.fp_sp, (unsigned)got.fp_sp);
        fprintf(stderr, "  offsets: esp %zu eax %zu flag_k %zu st_win %zu fp_sp %zu\n", offsetof(RecompCpu, r_esp),
                offsetof(RecompCpu, r_eax), offsetof(RecompCpu, flag_k), offsetof(RecompCpu, st_win), offsetof(RecompCpu, fp_sp));
        exit(EXIT_FAILURE);
    }
    if (alloc_calls != expected_calls || alloc_cursor != np_alloc_cursor_expected ||
        memcmp(alloc_log, np_alloc_log_expected, sizeof np_alloc_log_expected))
        np_fail(c, "allocator calls", alloc_calls, expected_calls, alloc_calls);
    /* the dead part of the stack, below the entry, is not compared */
    const size_t live = NP_STACK_LOW;
    for (size_t i = 0; i < sizeof memory; ++i) {
        if (i >= live && i < c->entry_esp)
            continue;
        if (memory[i] != np_expected[i])
            np_fail(c, "memory", (uint32_t)i, np_expected[i], memory[i]);
    }
    alloc_mode = 0;
}

/* The other tests share the guest memory and the CPU: leave both as they were. */
static unsigned char np_outer[sizeof memory];


static void np_run(NpCase *c, NpEntry *second)
{
    const RecompCpu cpu = g_cpu;
    memcpy(np_outer, memory, sizeof memory);
    np_run_with_pattern(c, second, 3);
    if (getenv("NP_PROBE")) {
        /* The same run with another word in the dead stack: where the results differ,
         * the function read a stack word it had not written. */
        static unsigned char first[sizeof memory];
        memcpy(first, np_expected, sizeof memory);
        const uint32_t esp = c->entry_esp;
        memcpy(memory, np_outer, sizeof memory);
        np_run_with_pattern(c, sub_005692B0, 5);
        for (size_t i = 0; i < sizeof memory; ++i)
            if (!(i >= NP_STACK_LOW && i < esp) && first[i] != np_expected[i]) {
                if (i >= NP_WORLD + 0x914 && i < NP_WORLD + 0xf714)
                    fprintf(stderr, "np probe contact+0x%x\n", (unsigned)((i - NP_WORLD - 0x914) % 0x38));
                else
                    fprintf(stderr, "np probe other 0x%zx\n", i);
            }
    }
    memcpy(memory, np_outer, sizeof memory);
    g_cpu = cpu;
}

/* The bytes the function and its callees wrote in any case, collected for
 * the notes (NP_VERBOSE): world offsets, body offsets, other globals. */
static unsigned char np_written[sizeof memory];

static void np_collect_writes(const NpCase *c)
{
    for (size_t i = 0; i < sizeof memory; ++i)
        if (np_before[i] != np_expected[i] && !(i >= NP_STACK_LOW && i < c->entry_esp))
            np_written[i] = 1;
}

static void np_report_writes(void)
{
    uint32_t start = 0, end = 0;
    for (uint32_t i = 0; i <= sizeof memory; ++i) {
        const bool set = i < sizeof memory && np_written[i];
        if (set && !end) start = i;
        if (set) end = i + 1;
        if (end && (!set && i > end + 3)) {
            if (start >= NP_WORLD && end <= NP_WORLD + NP_WORLD_SIZE)
                fprintf(stderr, "np wrote world+0x%05x..0x%05x\n", start - NP_WORLD, end - NP_WORLD);
            else if (start >= NP_BODIES && end <= NP_BODIES + NP_BODY_MAX * NP_BODY_STRIDE)
                fprintf(stderr, "np wrote body %u +0x%03x..0x%03x\n", (start - NP_BODIES) / NP_BODY_STRIDE,
                        (start - NP_BODIES) % NP_BODY_STRIDE, (end - NP_BODIES) % NP_BODY_STRIDE);
            else
                fprintf(stderr, "np wrote 0x%06x..0x%06x\n", start, end);
            end = 0;
        }
    }
}

static void compare_narrow(int n, const float left[16], const float right[16])
{
    (void)left;
    (void)right;
    if (n >= NP_CASES)
        return;
    static const char *const names[NP_CLASSES] = {
        "no pairs", "one pair", "many pairs", "mesh bodies", "everything"};
    NpCase c = {.name = names[n % NP_CLASSES], .n = n, .cls = (unsigned)(n % NP_CLASSES)};
    np_run(&c, sub_005692B0);
    np_collect_writes(&c);
    /* The readable narrowphase against the lift: the caller (0x0056C8C7) overwrites eax, ecx, edx and the flags.
     * On by default (NP_STRICT=0 turns it off); clean since the vertex reads stay out of the dead stack. */
    if (!getenv("NP_STRICT") || strcmp(getenv("NP_STRICT"), "0") != 0) {
        NpCase r = c;
        r.ignore = NP_IGNORE_EAX | NP_IGNORE_ECX | NP_IGNORE_EDX | NP_IGNORE_FLAGS;
        np_run(&r, __wrap_sub_005692B0);
    }
    ++comparisons;
    if (n == NP_CASES - 1) {
        /* The self-check's coverage: every part of the function ran, in every class
         * that is meant to reach it (the labels the lift never reaches are in
         * NOTES-NH.md). */
        bool ok = np_calls[1] && np_calls[2] && np_calls[3] && np_allocs && np_append_runs && np_free_runs;
        for (unsigned k = 0; k < NP_CLASSES; ++k)
            ok = ok && np_class_runs[k] && (k == 0 || np_class_contacts[k]);
        if (!ok) {
            fprintf(stderr, "narrowphase self-check: coverage incomplete (callbacks %llu/%llu/%llu, "
                    "allocations %llu, appended %llu, freed nodes %llu)\n", np_calls[1], np_calls[2],
                    np_calls[3], np_allocs, np_append_runs, np_free_runs);
            exit(EXIT_FAILURE);
        }
    }
    if (n == NP_CASES - 1 && getenv("NP_VERBOSE"))
    {
        np_report_writes();
        fprintf(stderr, "narrowphase: %llu runs, %llu contacts added, callbacks %llu/%llu/%llu, %llu allocations, "
                "deepest stack %u bytes (per class %u %u %u %u %u)\n", np_runs, np_contacts_total, np_calls[1], np_calls[2], np_calls[3],
                np_allocs, np_stack_depth_max,
                np_class_depth[0], np_class_depth[1], np_class_depth[2], np_class_depth[3], np_class_depth[4]);
    }
}

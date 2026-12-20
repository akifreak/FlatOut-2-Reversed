#include "physics/contacts.h"

/* Up to eight contact points and the kept indices in guest memory. */
enum { CULL = 0x30400, CULL_POINTS = CULL, CULL_KEPT = CULL + 0x40, CULL_END = CULL + 0x60 };

static uint32_t cull_state;

static uint32_t cull_next(void)
{
    cull_state = cull_state * 1664525u + 1013904223u;
    return cull_state >> 8;
}

static float cull_uniform(float lo, float hi)
{
    return lo + (hi - lo) * (float)cull_next() * 0x1p-24f;
}

static struct {
    int single, pair, unrolled, unrolled_rest, short_loop, one_kept, wrapped, far_side;
} cull_cover;

static void compare_contacts(int n_case, const float left[16], const float right[16])
{
    float *p = (float *)(memory + CULL_POINTS);
    int32_t *kept = (int32_t *)(memory + CULL_KEPT);

    cull_state = 0x566840u + (uint32_t)n_case * 2654435761u;
    reset_guest(left, right);

    /* A contact face's polygon: points in order around a center, as the
     * box-box clipping leaves them. */
    const int n = 1 + (int)(cull_next() % 8);
    const int m = (int)(cull_next() % (unsigned)(n + 1));
    const int i0 = (int)(cull_next() % (unsigned)n);
    const float cx = cull_uniform(-2, 2), cy = cull_uniform(-2, 2), start = cull_uniform(-3.2f, 3.2f);
    for (int i = 0; i < n; ++i) {
        const float angle = start + 6.2831853f * ((float)i + cull_uniform(-0.3f, 0.3f)) / (float)n;
        const float radius = cull_uniform(0.2f, 2);
        p[2 * i] = cx + radius * cosf(angle);
        p[2 * i + 1] = cy + radius * sinf(angle);
    }
    for (int i = n; i < 8; ++i)
        p[2 * i] = p[2 * i + 1] = cull_uniform(-100, 100);
    if (n_case % 7 == 3) {
        /* Anything finite, in any order. */
        for (int i = 0; i < 2 * n; ++i)
            p[i] = ldexpf(cull_uniform(-1, 1), (int)(cull_next() % 24) - 12);
    }
    int count = n, keep = m, first = i0;
    if (n_case % 11 == 5) {
        /* A symmetric triangle around the origin: from point 0 the opposite
         * direction lies exactly between the other two. */
        count = 3;
        keep = 2;
        first = 0;
        p[0] = 1;
        p[1] = 0;
        p[2] = p[4] = -0.5f;
        p[3] = 0.75f;
        p[5] = -0.75f;
        if (n_case % 22 == 16) {
            /* A hexagon turned by any angle, keeping 4: from vertex 0 the
             * targets at +90 and +270 degrees lie between two vertices, and
             * the angle sums carry bits beyond a float. Nudging one vertex by
             * a few ulps makes the two candidates closer than a float can tell. */
            count = 6;
            keep = 4;
            const float turn = cull_uniform(-3.1f, 3.1f);
            for (int i = 0; i < 6; ++i) {
                p[2 * i] = cosf(turn + 1.04719755f * (float)i);
                p[2 * i + 1] = sinf(turn + 1.04719755f * (float)i);
            }
            const int nudged = 1 + (int)(cull_next() % 5);
            for (int k = (int)(cull_next() % 7); k > 0; --k)
                p[2 * nudged + (k & 1)] = nextafterf(p[2 * nudged + (k & 1)], (cull_next() & 1) ? INFINITY : -INFINITY);
        }
    }
    for (int i = 0; i < 8; ++i)
        kept[i] = (int32_t)(0x77770000u + (uint32_t)i);

    g_eax = 0xabcdef01;
    g_ecx = 0x10203040;
    g_edx = CULL_POINTS;
    g_ebx = 0x13579bdf;
    g_esi = 0x2468ace0u + (uint32_t)n_case;
    g_edi = 0xfedcba98;
    g_ebp = 0x31415927u + (uint32_t)n_case;
    g_esp -= 16 + 4 * (n_case % 4);
    memset(memory + g_esp - 0x80, n_case & 255, 0x80);
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = (uint32_t)count;
    MEM32(g_esp + 8) = (uint32_t)keep;
    MEM32(g_esp + 12) = (uint32_t)first;
    MEM32(g_esp + 16) = CULL_KEPT;
    check_adapter("cull points", n_case, sub_00566840, __wrap_sub_00566840, CULL, CULL_END - CULL);

    /* The C alone. */
    int mine[8];
    for (int i = 0; i < 8; ++i)
        mine[i] = (int)(0x77770000u + (uint32_t)i);
    Fo2CullTerms t;
    fo2_cull_points(count, p, keep, first, mine, &t);
    if (memcmp(mine, kept, sizeof mine) != 0) {
        fprintf(stderr, "cull points case %d: kept indices differ\n", n_case);
        exit(EXIT_FAILURE);
    }
    ++comparisons;

    cull_cover.single += count == 1;
    cull_cover.pair += count == 2;
    cull_cover.unrolled += count == 5;
    cull_cover.unrolled_rest += count > 5;
    cull_cover.short_loop += count == 3 || count == 4;
    cull_cover.one_kept += count > 1 && keep <= 1;
    for (int j = 1; j < keep && count > 1; ++j) {
        cull_cover.wrapped += j * (6.2831855f / (float)keep) + t.angle[first] > 3.1415927f;
        cull_cover.far_side += fabsf(t.angle[mine[j]] - t.angle[first]) > 3.1415927f;
    }
    if (n_case == CASES - 1) {
        const int *counts = (const int *)&cull_cover;
        for (size_t i = 0; i < sizeof cull_cover / sizeof *counts; ++i) {
            if (counts[i] < 5) {
                fprintf(stderr, "cull coverage: counter %zu taken %d times\n", i, counts[i]);
                exit(EXIT_FAILURE);
            }
        }
    }
}

static void compare_clip(int n, const float left[16], const float right[16])
{
    reset_guest(left, right);
    cull_state = 0x566260u + (uint32_t)n * 2654435761u;
    float *half = (float *)(memory + LEFT), *quad = (float *)(memory + RIGHT);
    half[0] = half[1] = 1;
    const float x = cull_uniform(-2, 2), y = cull_uniform(-2, 2);
    const float a = cull_uniform(-2, 2), b = cull_uniform(-2, 2);
    for (int i = 0; i < 4; ++i) {
        const int u = i < 2 ? 1 : -1, v = i == 1 || i == 2 ? 1 : -1;
        quad[2*i] = x + a*u - b*v;
        quad[2*i+1] = y + b*u + a*v;
    }
    if (n % 3 == 0) {
        /* Include nonconvex input to exercise early eight-point exits. */
        for (int i = 0; i < 8; ++i)
            quad[i] = (float)(int)(cull_next() % 7) - 3;
    }
    float mine[16];
    memset(mine, n & 255, sizeof mine);
    memcpy(memory + OUT, mine, sizeof mine);
    g_esp -= 16;
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = LEFT;
    MEM32(g_esp + 8) = RIGHT;
    MEM32(g_esp + 12) = OUT;
    check_adapter("clip quad", n, sub_00566260, __wrap_sub_00566260, LEFT, OUT + 64 - LEFT);
    int count = fo2_clip_quad(half, quad, mine, NULL);
    if ((uint32_t)count != g_eax) abort();
    check_values("clip quad", n, OUT, mine, 16);
}

static void check_box_contacts(const char *name, int n, uint32_t address, const Fo2BoxContact *contacts,
                               int count)
{
    if ((unsigned)count != g_eax) {
        fprintf(stderr, "%s case %d: C %d, lift %u\n", name, n, count, g_eax);
        exit(EXIT_FAILURE);
    }
    for (int i = 0; i < count; ++i) {
        const unsigned char *expected = memory + address + 56*i;
        compare_bytes(name, n, "position", expected, contacts[i].position, 12);
        compare_bytes(name, n, "normal", expected + 12, contacts[i].normal, 12);
        compare_bytes(name, n, "depth", expected + 48, &contacts[i].depth, 4);
    }
    ++comparisons;
}

static void compare_contact_axis(int n, const float a[6], const float ta[16],
                                 const float b[6], const float tb[16])
{
    static int hits[19];
    /* Every limit from one to eight, with all eight vertices available. */
    const float cube[6] = {0, 0, 0, 1, 1, 1};
    const float c = sqrtf(.5f);
    const float base[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float rotated[16] = {c, c, 0, 0, -c, c, 0, 0, 0, 0, 1, 0, 0, 0, 1.5f, 1};
    if (n < 8) {
        a = b = cube;
        ta = base;
        tb = rotated;
    }
    reset_guest(ta, tb);
    g_esp += 4 * (n % 4);
    g_ebp = 0xbad0faceu;
    g_esi = 0x92345678u;
    g_edi = 0x89abcdefu;
    g_ebx = 0x76543210u;
    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    g_ecx = OUT;
    g_eax = OUT + 24;
    memcpy(memory + g_ecx, a, 24);
    memcpy(memory + g_eax, b, 24);
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = LEFT;
    MEM32(g_esp + 8) = RIGHT;
    enum { CONTACTS = OUT + 0x100 };
    memset(memory + CONTACTS, 0xa5, 8 * 56);
    MEM32(g_esp + 12) = CONTACTS;
    MEM32(g_esp + 16) = 1 + n % 8;
    observed_code = 0;
    check_adapter("box collider", n, sub_00566C40, __wrap_sub_00566C40, LEFT, CONTACTS + 8*56 - LEFT);
    const Fo2ContactAxis axis = fo2_box_contact_axis(a, ta, b, tb);
    if ((unsigned)axis.code != observed_code) {
        fprintf(stderr, "box contact axis case %d: C %d, lift %u\n", n, axis.code, observed_code);
        exit(EXIT_FAILURE);
    }
    ++hits[axis.code];
    if (n == CASES - 1) {
        for (int code = 0; code <= 18; ++code) {
            if (code != 7 && code != 11 && code != 15 && !hits[code]) {
                fprintf(stderr, "box contact axis code %d was never selected\n", code);
                exit(EXIT_FAILURE);
            }
        }
    }
    if (axis.code) {
        compare_bytes("box contact axis", n, "depth", &observed_depth, &axis.depth, sizeof observed_depth);
        compare_bytes("box contact axis", n, "normal", observed_normal,
                      axis.normal, sizeof axis.normal);
    }
    Fo2BoxContact contacts[8];
    const int count = fo2_box_contacts(a, ta, b, tb, 1 + n % 8, contacts);
    ++comparisons;
    check_box_contacts("box contacts", n, CONTACTS, contacts, count);
}

typedef struct {
    const float *ta, *tb;
    float a[3][6], b[3][6];
    Fo2BoxContact contacts[16];
} BoxPairCase;

static int compare_parts(void *context, int part_a, int part_b, int offset, int limit)
{
    BoxPairCase *pair = context;
    return fo2_box_contacts(pair->a[part_a], pair->ta, pair->b[part_b], pair->tb,
                            limit, pair->contacts + offset);
}

static void compare_box_pair(int n, const float a[6], const float ta[16],
                             const float b[6], const float tb[16])
{
    enum { BODY = 0x30400, STRIDE = 0x200, RESULT = BODY + 2*STRIDE };
    reset_guest(ta, tb);
    BoxPairCase pair = {.ta = ta, .tb = tb};
    const int limit = 1 << ((n / 4) % 4);
    for (int i = 0; i < 2; ++i) {
        const uint32_t body = BODY + STRIDE*i, shape = body + 0x100;
        memcpy(memory + body, i ? tb : ta, 64);
        MEM32(body + 0xb8) = 0x12340007u | (((n >> i) & 1) << 7);
        MEM32(body + 0xbc) = shape;
        MEM32(shape + 4) = shape + 0x40;
        float (*bounds)[6] = i ? pair.b : pair.a;
        for (int part = 0; part < 3; ++part) {
            memcpy(bounds[part], i ? b : a, sizeof bounds[part]);
            if (part) {
                const int axis = n % 3;
                bounds[part][axis+3] *= .5f;
                bounds[part][axis] += (part == 1 ? -1 : 1) * bounds[part][axis+3];
            }
        }
        memcpy(memory + shape + 8, bounds[0], 24);
        memcpy(memory + shape + 0x40, bounds + 1, 48);
    }
    memset(memory + RESULT, 0xa5, 16*56);
    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    g_esp += 4 * ((n / 16) % 4);
    g_esi = BODY;
    g_edi = BODY + STRIDE;
    g_ebp = 0x13572468u;
    g_ebx = 0x24681357u;
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = 0xcafeu;
    MEM32(g_esp + 8) = RESULT;
    MEM32(g_esp + 12) = limit;
    check_adapter("box pair", n, sub_005691C0, __wrap_sub_005691C0, BODY, RESULT + 16*56 - BODY);

    const int count = fo2_collide_box_pair(n & 1, n & 2, limit, compare_parts, &pair);
    check_box_contacts("box pair", n, RESULT, pair.contacts, count);
}

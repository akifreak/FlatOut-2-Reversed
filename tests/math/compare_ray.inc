#include "physics/ray.h"

/* The ray's inputs in guest memory: two cells, the cell size, the origin,
 * the direction and 1 / |direction|. */
enum { RAY = 0x30000, RAY_FIRST = RAY, RAY_LAST = RAY + 0x10, RAY_CELL = RAY + 0x20,
       RAY_ORIGIN = RAY + 0x30, RAY_DIRECTION = RAY + 0x40, RAY_INVERSE = RAY + 0x50, RAY_END = RAY + 0x60 };

static uint32_t ray_state;

static uint32_t ray_next(void)
{
    ray_state = ray_state * 1664525u + 1013904223u;
    return ray_state;
}

static float ray_uniform(float lo, float hi)
{
    return lo + (hi - lo) * (float)(ray_next() >> 8) * 0x1p-24f;
}

static float ray_any(void)
{
    const uint32_t s = ray_next();
    return ldexpf((float)((int)((s >> 5) & 0xffffff) - 0x800000) * 0x1p-23f, (int)(s >> 27) - 16);
}

static struct {
    int inside, away_x, away_y, away_z, z_hit, z_miss, x_entry, y_entry, side_miss, end_miss, tie;
} ray_cover;

static void compare_ray(int n, const float left[16], const float right[16])
{
    int32_t *first = (int32_t *)(memory + RAY_FIRST), *last = (int32_t *)(memory + RAY_LAST);
    float *cell = (float *)(memory + RAY_CELL), *origin = (float *)(memory + RAY_ORIGIN);
    float *direction = (float *)(memory + RAY_DIRECTION), *inverse = (float *)(memory + RAY_INVERSE);

    ray_state = 0x56AAD0u + (uint32_t)n * 2654435761u;
    reset_guest(left, right);

    /* A track's grid: cells of a few metres, a few hundred of them, a ray
     * from somewhere around it. */
    const int power_of_two = n % 3 == 0;
    for (int i = 0; i < 3; ++i) {
        cell[i] = power_of_two ? ldexpf(1, (int)((ray_next() >> 16) % 6)) : ray_uniform(0.5f, 40);
        first[i] = (int32_t)((ray_next() >> 16) % 200) - 100;
        last[i] = first[i] + (int32_t)((ray_next() >> 16) % 120);
        origin[i] = ray_uniform(-150, 150) * cell[i];
        direction[i] = ray_uniform(-1, 1);
    }
    if (n % 5 == 4) {
        /* Anything finite, and cells far out, where an int no longer fits a
         * float. */
        for (int i = 0; i < 3; ++i) {
            cell[i] = ray_any();
            first[i] = (int32_t)ray_next() >> ((ray_next() >> 16) % 8);
            last[i] = (int32_t)ray_next() >> ((ray_next() >> 16) % 8);
            origin[i] = ray_any();
            direction[i] = ray_any();
            /* Cells a few denormal steps wide, where halving rounds. */
            if (n % 10 == 9) {
                cell[i] = (float)((ray_next() >> 16) % 64 + 1) * 0x1p-149f;
                first[i] = (int32_t)((ray_next() >> 16) % 11) - 5;
                last[i] = first[i] + (int32_t)((ray_next() >> 16) % 6);
                origin[i] = (float)((int)((ray_next() >> 16) % 2001) - 1000) * 0x1p-149f;
            }
        }
    }
    if (n % 7 == 0)
        direction[(ray_next() >> 16) % 3] = n % 14 ? 0.0f : -0.0f;

    /* Hand-made edges on a grid of whole metres, where the sums are exact. */
    Fo2RayBoxTerms box;
    if (n % 4 == 1) {
        for (int i = 0; i < 3; ++i)
            cell[i] = 1;
        fo2_ray_hits_cell_box(first, last, cell, origin, direction, inverse, &box);
        switch (n % 16) {
        case 1: /* the origin exactly on a face */
            origin[n % 3] = box.half_size[n % 3] * (n % 32 == 1 ? 1 : -1) +
                            (n % 3 == 0 ? box.twice_center_x * 0.5f : n % 3 == 1 ? box.center_y : box.center_z);
            break;
        case 5: /* x and y give the same entry distance */
            origin[0] = box.twice_center_x * 0.5f + box.half_size[0] + 3;
            origin[1] = box.center_y + box.half_size[1] + 3;
            direction[0] = direction[1] = -0.5f;
            direction[2] = ray_uniform(-0.1f, 0.1f);
            origin[2] = box.center_z;
            break;
        case 9: case 13: {
            /* A box around zero, the ray entering after exactly 2 through the
             * x (case 9) or z slab, and the other of x and y leaving its slab
             * there by less than half a float step: only the double sum sees
             * the miss. */
            const int enter = n % 16 == 9 ? 0 : 2, side = n % 16 == 9 ? 1 : 0;
            for (int i = 0; i < 3; ++i) {
                first[i] = -49;
                last[i] = 49;
                origin[i] = 0;
                direction[i] = 0;
            }
            origin[enter] = 52;
            direction[enter] = -1;
            direction[side] = -ray_uniform(0.2f, 0.4f);
            origin[side] = nextafterf(-50 - 2 * direction[side], -INFINITY);
            break;
        }
        }
    }
    for (int i = 0; i < 3; ++i)
        inverse[i] = fabsf(direction[i]) > 1e-6f ? 1 / fabsf(direction[i]) : 1e9f;
    if (n % 5 == 4 && n % 2)
        inverse[(ray_next() >> 16) % 3] = ray_any();

    g_eax = RAY_CELL;
    g_ecx = RAY_LAST;
    g_edx = RAY_FIRST;
    g_ebx = 0x13579bdf;
    g_esi = 0x2468ace0u + n;
    g_edi = RAY_DIRECTION;
    g_ebp = 0x31415927u + n;
    g_esp -= 8 + 4 * (n % 4);
    memset(memory + g_esp - 0x80, n & 255, 0x80);
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = RAY_ORIGIN;
    MEM32(g_esp + 8) = RAY_INVERSE;
    check_adapter("ray box", n, sub_0056AAD0, __wrap_sub_0056AAD0, RAY, RAY_END - RAY);

    /* The C alone, against the lift's answer and frame. */
    const uint32_t f = g_esp - 4 - 0x34;
    const bool hit = fo2_ray_hits_cell_box(first, last, cell, origin, direction, inverse, &box);
    uint32_t bits;
    memcpy(&bits, &box.distance, 4);
    if (hit != (g_eax == 1) || bits != MEM32(f + 0x38) || (uint32_t)box.y_slab != g_edx) {
        fprintf(stderr, "ray box case %d: C %d, lift %u\n", n, hit, g_eax);
        exit(EXIT_FAILURE);
    }
    ++comparisons;

    const float *d = box.offset, *e = box.half_size;
    ray_cover.inside += hit && box.inside && !box.z_tested;
    ray_cover.away_x += fabsf(d[0]) > e[0] && (int32_t)(MEM32(RAY_DIRECTION) ^ MEM32(f + 0x1C)) >= 0;
    ray_cover.away_y += !hit && !box.z_tested && box.last == fabsf(d[1]) && fabsf(d[1]) > e[1];
    ray_cover.away_z += box.z_tested && box.last == fabsf(d[2]) && !hit;
    ray_cover.z_hit += box.z_tested && hit;
    ray_cover.z_miss += box.z_tested && box.last != fabsf(d[2]) && !hit;
    ray_cover.x_entry += hit && !box.y_slab && !box.inside && !box.z_tested;
    ray_cover.y_entry += hit && box.y_slab && !box.z_tested;
    ray_cover.side_miss += !hit && !box.z_tested && box.last == fabsf(d[2]) && box.distance > 0 &&
                           (box.y_slab ? fabs((double)box.distance * direction[0] + d[0]) > e[0]
                                       : fabs((double)box.distance * direction[1] + d[1]) > e[1]);
    ray_cover.end_miss += !hit && !box.z_tested && box.distance > 0 &&
                          !(box.y_slab ? fabs((double)box.distance * direction[0] + d[0]) > e[0]
                                       : fabs((double)box.distance * direction[1] + d[1]) > e[1]);
    ray_cover.tie += n % 16 == 5 && !box.y_slab && box.distance > 0;
    if (n == CASES - 1) {
        const int *counts = (const int *)&ray_cover;
        for (size_t i = 0; i < sizeof ray_cover / sizeof *counts; ++i) {
            if (counts[i] < 5) {
                fprintf(stderr, "ray coverage: branch %zu taken %d times\n", i, counts[i]);
                exit(EXIT_FAILURE);
            }
        }
    }
}

/* The cell box against an oriented box (0x562BB0). */
enum { CELLS = 0x30100, CELLS_FIRST = CELLS, CELLS_LAST = CELLS + 0x10, CELLS_SIZE = CELLS + 0x20,
       CELLS_FRAME = CELLS + 0x40, CELLS_REACH = CELLS + 0x80, CELLS_END = CELLS + 0xC0 };

static struct {
    int within, out_x, out_y, out_z, touching, nan;
} cells_cover;

static void compare_cell_box(int n, const float left[16], const float right[16])
{
    int32_t *first = (int32_t *)(memory + CELLS_FIRST), *last = (int32_t *)(memory + CELLS_LAST);
    float *cell = (float *)(memory + CELLS_SIZE), *frame = (float *)(memory + CELLS_FRAME);
    float *reach = (float *)(memory + CELLS_REACH);

    ray_state = 0x562BB0u + (uint32_t)n * 2654435761u;
    reset_guest(left, right);

    /* A car-sized box somewhere near a block of track cells, set up as the
     * callers do: the rotation with the doubled center, its absolute values
     * with the doubled half extents. */
    fo2_euler_to_matrix(frame, ray_uniform(-3.2f, 3.2f), ray_uniform(-3.2f, 3.2f), ray_uniform(-3.2f, 3.2f));
    for (int i = 0; i < 3; ++i) {
        cell[i] = n % 3 ? ray_uniform(0.5f, 40) : ldexpf(1, (int)((ray_next() >> 16) % 6));
        first[i] = (int32_t)((ray_next() >> 16) % 200) - 100;
        last[i] = first[i] + (int32_t)((ray_next() >> 16) % 8);
        const float center = ((float)first[i] + (float)last[i]) * cell[i];
        frame[12 + i] = center + ray_uniform(-1, 1) * ((float)(last[i] - first[i]) * cell[i] + 8);
    }
    for (int i = 0; i < 16; ++i)
        reach[i] = fabsf(frame[i]);
    for (int i = 0; i < 3; ++i)
        reach[12 + i] = ray_uniform(1, 5);
    switch (n % 8) {
    case 3: /* anything finite, cells far out where an int no longer fits a float */
        for (int i = 0; i < 3; ++i) {
            cell[i] = ray_any();
            first[i] = (int32_t)ray_next() >> ((ray_next() >> 16) % 8);
            last[i] = (int32_t)ray_next() >> ((ray_next() >> 16) % 8);
        }
        for (int i = 0; i < 16; ++i) {
            frame[i] = ray_any();
            reach[i] = ray_any();
        }
        break;
    case 5: { /* axis-aligned on whole metres: a margin of exactly zero */
        fo2_euler_to_matrix(frame, 0, 0, 0);
        fo2_euler_to_matrix(reach, 0, 0, 0);
        const int axis = (int)((ray_next() >> 16) % 3);
        for (int i = 0; i < 3; ++i) {
            cell[i] = 1;
            frame[12 + i] = (float)(first[i] + last[i]);
            reach[12 + i] = 2;
        }
        frame[12 + axis] += (float)(last[axis] - first[axis]) + 2;
        break;
    }
    case 1: /* the rotated x cancels: 2^53 + 1 - 2^53 depends on the order */
        for (int i = 0; i < 3; ++i) {
            cell[i] = 1;
            first[i] = -(int32_t)((ray_next() >> 16) % 50);
            last[i] = -first[i];
        }
        frame[0] = 0x1p26f;
        frame[4] = 1;
        frame[8] = -0x1p26f;
        frame[12] = 0x1p27f;
        frame[13] = 1;
        frame[14] = 0x1p27f;
        break;
    case 7: /* a NaN in the reach */
        reach[12 + (ray_next() >> 16) % 3] = NAN;
        break;
    }

    g_eax = CELLS_SIZE;
    g_ecx = 0x10203040;
    g_edx = CELLS_LAST;
    g_ebx = 0x13579bdf;
    g_esi = CELLS_FIRST;
    g_edi = 0x2468ace0u + n;
    g_ebp = 0x31415927u + n;
    g_esp -= 8 + 4 * (n % 4);
    memset(memory + g_esp - 0xA0, n & 255, 0xA0);
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = CELLS_FRAME;
    MEM32(g_esp + 8) = CELLS_REACH;
    check_adapter("cell box axes", n, sub_00562BB0, __wrap_sub_00562BB0, CELLS, CELLS_END - CELLS);

    Fo2CellBoxAxes t;
    const bool within = fo2_cell_box_within_axes(first, last, cell, frame, reach, &t);
    if (within != (g_eax == 1)) {
        fprintf(stderr, "cell box axes case %d: C %d, lift %u\n", n, within, g_eax);
        exit(EXIT_FAILURE);
    }
    ++comparisons;

    cells_cover.within += within;
    cells_cover.out_x += t.margin[0] < 0;
    cells_cover.out_y += !(t.margin[0] < 0) && t.margin[1] < 0;
    cells_cover.out_z += !(t.margin[0] < 0) && !(t.margin[1] < 0) && t.margin[2] < 0;
    cells_cover.touching += within && (t.margin[0] == 0 || t.margin[1] == 0 || t.margin[2] == 0);
    cells_cover.nan += within && (isnan(t.margin[0]) || isnan(t.margin[1]) || isnan(t.margin[2]));
    if (n == CASES - 1) {
        const int *counts = (const int *)&cells_cover;
        for (size_t i = 0; i < sizeof cells_cover / sizeof *counts; ++i) {
            if (counts[i] < 5) {
                fprintf(stderr, "cell box coverage: branch %zu taken %d times\n", i, counts[i]);
                exit(EXIT_FAILURE);
            }
        }
    }
}

/* A triangle against a box (0x562DA0). */
enum { TRI = 0x30200, TRI_MIN = TRI + 0x30, TRI_MAX = TRI + 0x40, TRI_HALF = TRI + 0x50,
       TRI_MATRIX = TRI + 0x60, TRI_END = TRI + 0xA0 };

static struct {
    int fail[6][2], touch, nan, equal;
} tri_cover;

static void compare_triangle_box(int n, const float left[16], const float right[16])
{
    float *tri = (float *)(memory + TRI), *lo = (float *)(memory + TRI_MIN);
    float *hi = (float *)(memory + TRI_MAX), *half = (float *)(memory + TRI_HALF);
    float *m = (float *)(memory + TRI_MATRIX);

    ray_state = 0x562DA0u + (uint32_t)n * 2654435761u;
    reset_guest(left, right);

    /* A car-sized box somewhere, its world bounds, the matrix into its frame
     * (the transposed rotation), and a track triangle close by. */
    float pose[16];
    fo2_euler_to_matrix(pose, ray_uniform(-3.2f, 3.2f), ray_uniform(-3.2f, 3.2f), ray_uniform(-3.2f, 3.2f));
    float center[3];
    for (int i = 0; i < 3; ++i) {
        center[i] = ray_uniform(-500, 500);
        half[i] = ray_uniform(0.5f, 3);
    }
    for (int i = 0; i < 3; ++i) {
        float r = 0;
        for (int k = 0; k < 3; ++k)
            r += fabsf(pose[4 * k + i]) * half[k];
        lo[i] = center[i] - r;
        hi[i] = center[i] + r;
    }
    memset(m, 0, 64);
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            m[4 * r + c] = pose[4 * c + r];
    for (int c = 0; c < 3; ++c)
        m[12 + c] = -(center[0] * m[c] + center[1] * m[4 + c] + center[2] * m[8 + c]);
    m[15] = 1;
    const float spread = n % 5 == 0 ? 2 : 8;
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < 3; ++i)
            tri[4 * k + i] = center[i] + ray_uniform(-spread, spread);
        tri[4 * k + 3] = ray_any();
    }

    switch (n % 8) {
    case 3: /* anything finite */
        for (int i = 0; i < 12; ++i)
            tri[i] = ray_any();
        for (int i = 0; i < 3; ++i) {
            lo[i] = ray_any();
            hi[i] = ray_any();
            half[i] = ray_any();
        }
        for (int i = 0; i < 16; ++i)
            m[i] = ray_any();
        break;
    case 5: /* a vertex exactly on a bound */
        tri[4 * ((ray_next() >> 16) % 3) + (ray_next() >> 16) % 3] =
            (ray_next() >> 16) % 2 ? lo[(ray_next() >> 16) % 3] : hi[(ray_next() >> 16) % 3];
        break;
    case 7: /* a NaN somewhere */
        if ((ray_next() >> 16) % 2)
            tri[(ray_next() >> 16) % 12] = NAN;
        else
            m[(ray_next() >> 16) % 16] = NAN;
        break;
    case 1:
        if (n % 32 == 1) {
            /* Every vertex at (2^28, 1, 2^28) and every column (2^26, 1,
             * -2^26): the products 2^54, 1 and -2^54 sum to 0 or 1 by order. */
            for (int i = 0; i < 3; ++i) {
                lo[i] = -1e30f;
                hi[i] = half[i] = 1e30f;
                m[i] = 0x1p26f;
                m[4 + i] = 1;
                m[8 + i] = -0x1p26f;
                m[12 + i] = 0;
            }
            for (int k = 0; k < 3; ++k) {
                tri[4 * k] = tri[4 * k + 2] = 0x1p28f;
                tri[4 * k + 1] = 1;
            }
        } else if (n % 32 == 9 || n % 32 == 25) {
            /* Every vertex at (2^29, 3, 10610063 * 2^8), every column (2^26,
             * 1, -13264529): the products 2^55, 3 and -(2^47 - 1) * 2^8 sum to
             * 256, 259 or 260 by order (2^47 - 1 = 2351 * 4513 * 13264529). */
            for (int i = 0; i < 3; ++i) {
                lo[i] = -1e30f;
                hi[i] = half[i] = 1e30f;
                m[i] = 0x1p26f;
                m[4 + i] = 1;
                m[8 + i] = -13264529.0f;
                m[12 + i] = 0;
            }
            for (int k = 0; k < 3; ++k) {
                tri[4 * k] = 0x1p29f;
                tri[4 * k + 1] = 3;
                tri[4 * k + 2] = 10610063.0f * 0x1p8f;
            }
        } else if (n % 32 == 17) {
            /* A box around the origin and a triangle of signed zeros and
             * small values: which zero is the extent shows in its sign. */
            memset(m, 0, 64);
            for (int i = 0; i < 3; ++i) {
                lo[i] = -1;
                hi[i] = half[i] = 1;
                m[5 * i] = 1;
            }
            for (int i = 0; i < 12; ++i)
                tri[i] = (ray_next() >> 16) % 3 ? ((ray_next() >> 16) % 2 ? 0.0f : -0.0f) : ray_uniform(-0.5f, 0.5f);
            /* A -0 translation keeps -0 sums; a box below z = 0 stops the
             * test at the z axis, so its extent stays in the frame. */
            for (int i = 0; i < 3; ++i)
                m[12 + i] = -0.0f;
            if (n % 64 == 17) {
                hi[2] = -0.5f;
                /* z: -0, a positive value, +0. The low is -0: FCMOVNB moves on
                 * +0 >= -0. */
                tri[2] = -0.0f;
                tri[6] = 0.25f;
                tri[10] = 0.0f;
            }
        }
        break;
    case 6: {
        /* The triangle lying exactly on the box's low face of one axis. */
        memset(m, 0, 64);
        const int axis = (int)((ray_next() >> 16) % 3);
        for (int i = 0; i < 3; ++i) {
            lo[i] = -1;
            hi[i] = half[i] = 1;
            m[5 * i] = 1;
        }
        for (int k = 0; k < 3; ++k)
            for (int i = 0; i < 3; ++i)
                tri[4 * k + i] = i == axis ? -1 : ray_uniform(-0.9f, 0.9f);
        break;
    }
    }

    g_eax = 0xabcdef01;
    g_ecx = TRI;
    g_edx = TRI_MATRIX;
    g_ebx = 0x13579bdf;
    g_esi = TRI_HALF;
    g_edi = TRI_MAX;
    g_ebp = 0x31415927u + n;
    g_esp -= 8 + 4 * (n % 4);
    memset(memory + g_esp - 0x80, n & 255, 0x80);
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = TRI_MIN;
    check_adapter("triangle box", n, sub_00562DA0, __wrap_sub_00562DA0, TRI, TRI_END - TRI);

    Fo2TriangleBoxTerms t;
    const bool touch = fo2_triangle_may_touch_box(tri, lo, hi, m, half, &t);
    if (touch != ((g_eax & 0xff) == 1)) {
        fprintf(stderr, "triangle box case %d: C %d, lift %u\n", n, touch, g_eax & 0xff);
        exit(EXIT_FAILURE);
    }
    ++comparisons;

    if (touch)
        ++tri_cover.touch;
    else
        ++tri_cover.fail[t.axes - 1][t.compared[1] == (t.axes <= 3 ? hi[t.axes - 1] : half[t.axes - 4]) ? 0 : 1];
    tri_cover.nan += isnan(t.compared[0]) || isnan(t.compared[1]);
    for (int i = 0; i < 3 && i < t.axes; ++i)
        tri_cover.equal += t.low[i] == hi[i] || t.high[i] == lo[i];
    if (n == CASES - 1) {
        const int *counts = (const int *)&tri_cover;
        for (size_t i = 0; i < sizeof tri_cover / sizeof *counts; ++i) {
            if (counts[i] < 5) {
                fprintf(stderr, "triangle box coverage: counter %zu taken %d times\n", i, counts[i]);
                exit(EXIT_FAILURE);
            }
        }
    }
}

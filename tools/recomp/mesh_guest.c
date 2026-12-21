#include "recomp_types.h"
#include "physics/mesh.h"

#include <math.h>

static uint32_t float_word(float value)
{
    uint32_t word;
    memcpy(&word, &value, sizeof word);
    return word;
}

static void save_floats(uint32_t address, const float *values, unsigned count)
{
    memcpy((void *)ADDR(address), values, sizeof *values * count);
}

/* 0x00570910 returns the depth on the shared x87 stack. The three vertices,
 * two box corners and the triangle-edge mask are cdecl arguments. */
void __wrap_sub_00570910(void)
{
    const uint32_t entry = g_esp, frame = entry - 0x8c;
    const uint32_t a = MEM32(entry + 4), b = MEM32(entry + 8), c = MEM32(entry + 12);
    const uint32_t lower = MEM32(entry + 16), upper = MEM32(entry + 20);
    const uint32_t mask = MEM32(entry + 24);
    const uint32_t vertices[] = {a, b, c};
    Fo2MeshDepthTerms terms;
    const double depth = fo2_triangle_box_depth((const float *)ADDR(a), (const float *)ADDR(b),
                                               (const float *)ADDR(c), (const float *)ADDR(lower),
                                               (const float *)ADDR(upper), mask, MEMF(0x67e148),
                                               &terms);

    MEM32(frame) = g_edi;
    MEM32(frame + 4) = g_esi;
    MEM32(frame + 8) = g_ebp;
    MEM32(frame + 12) = g_ebx;
    MEM32(frame + 0x10) = 3;
    MEMF(frame + 0x14) = terms.bounds_depth;
    MEMF(frame + 0x18) = terms.normal_length;
    MEMF(frame + 0x1c) = terms.plane_depth;
    MEM32(frame + 0x20) = 0;
    MEM32(frame + 0x24) = frame + 0x40 - lower;
    MEM32(frame + 0x28) = frame + 0x34 - lower;
    MEMF(frame + 0x2c) = terms.plane_margin_stored ? terms.plane_margin : terms.normal[2];
    MEM32(frame + 0x34) = lower;
    MEM32(frame + 0x38) = upper;
    MEMF(frame + 0x3c) = terms.triangle_min[2];
    save_floats(frame + 0x40, terms.normal, 3);

    fp_push_impl(g_st, &g_fp_top, depth);
    const uint32_t top_status = ((0u - (uint32_t)g_fp_top) & 7u) << 11;
    for (unsigned axis = 0; axis < 3; ++axis) {
        const unsigned u = axis == 0 ? 1 : 0, v = axis == 2 ? 1 : 2;
        MEM32(frame + 0x74 + 8*axis) = u;
        MEM32(frame + 0x78 + 8*axis) = v;
        for (unsigned i = 0; i < 3; ++i) {
            MEM32(frame + 0x4c + 8*i) = MEM32(vertices[i] + 4*u);
            MEM32(frame + 0x50 + 8*i) = MEM32(vertices[i] + 4*v);
        }
        MEM32(frame + 0x64) = MEM32(lower + 4*u);
        MEM32(frame + 0x68) = MEM32(lower + 4*v);
        MEM32(frame + 0x6c) = MEM32(upper + 4*u);
        MEM32(frame + 0x70) = MEM32(upper + 4*v);
        for (unsigned i = 0; i < 3; ++i) {
            g_eax = mask;
            g_edx = 1u << i;
            if (mask & g_edx)
                continue;
            const Fo2MeshEdgeAxis *edge = &terms.edge[axis][i];
            const uint32_t opposite = frame + 0x4c + 8*((i + 2) % 3);
            MEMF(frame + 0x34) = edge->direction[1];
            MEMF(frame + 0x38) = edge->direction[0];
            MEMF(frame + 0x30) = edge->length;
            MEM32(frame + 0x24) = opposite;
            g_eax = top_status | edge->status;
            g_edx = opposite;
            if (!edge->tested)
                continue;
            MEMF(frame + 0x28) = edge->direction[0];
            MEMF(frame + 0x2c) = edge->direction[1];
            save_floats(frame + 0x40, edge->box_max_corner, 2);
            MEMF(frame + 0x14) = edge->triangle[1];
            MEMF(frame + 0x18) = edge->triangle[0];
            MEMF(frame + 0x20) = edge->box_projection_min;
            MEMF(frame + 0x1c) = edge->depth;
            const uint32_t before_status = edge->eax_from_projection ?
                                           float_word(edge->box_projection_max) : opposite;
            g_eax |= before_status & 0xffff0000u;
            g_edx = (uint32_t)!!signbit(edge->direction[0]);
        }
    }
    g_ecx = 3;
    g_esp = entry + 4;
    g_flag_k = FK_ADD;
    g_flag_a = entry - 0x7c;
    g_flag_b = 0x7c;
    g_flag_cf = entry < g_flag_a;
}

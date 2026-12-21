#include "recomp_types.h"
#include "physics/mesh.h"

#include <math.h>

_Static_assert(sizeof(Fo2MeshClipVertex) == 16, "guest clipping vertex size");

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

static void clip_frame(uint32_t f, const Fo2MeshContactTerms *terms,
                       const uint32_t vertex[2], const uint32_t outcode[2])
{
    unsigned input = 0;
    for (unsigned side = 0; side < 6; ++side) {
        const Fo2MeshClipPass *pass = &terms->passes[side];
        const unsigned n = pass->input_count, axis = side % 3;
        if (side == 3) {
            MEM32(f + 0x1c) = vertex[input];
            MEM32(f + 0x4c) = outcode[input];
        }
        if (!n)
            continue;
        MEM32(f + 0x0c) = pass->outcode;
        MEM32(f + 0x18) = pass->output_count;
        MEM32(f + 0x40) = pass->output_count;
        const uint32_t end = vertex[input] + 16*n;
        if (side < 3) {
            MEM32(f + 0x10) = pass->last_crossed ? vertex[input] : pass->last_masked_code;
            MEM32(f + 0x14) = 0;
            MEM32(f + 0x34) = 0;
            MEM32(f + 0x4c) = n + 1;
            MEM32(f + 0x68) = end + 4*axis;
            MEM32(f + 0x6c) = end + 8;
            if (pass->crossed)
                MEMF(f + 0x8c) = pass->intersection[1];
        } else {
            MEM32(f + 0x10) = 0;
            MEM32(f + 0x44) = outcode[input] + 4*n;
            MEM32(f + 0x68) = end + 8;
            MEM32(f + 0x6c) = end + 4*axis;
            MEM32(f + 0x8c) = n + 1;
            if (pass->crossed)
                MEMF(f + 0x14) = pass->intersection[1];
        }
        if (pass->crossed)
            MEMF(f + 0x3c) = pass->intersection[2];
        MEM32(f + 0x38) = outcode[input];
        MEM32(f + 0x88) = vertex[input];
        input = 1-input;
        if (side >= 3) {
            MEM32(f + 0x4c) = outcode[input];
            MEM32(f + 0x1c) = vertex[input];
        }
    }
    MEM32(f + 0x34) = 3;
    MEM32(f + 0x48) = 0x40;
}

static float mesh_depth_call(uint32_t f, uint32_t bp, uint32_t polygon, unsigned count,
                             uint32_t half)
{
    save_floats(f + 0x50, (const float *)ADDR(half), 3);
    for (unsigned i = 0; i < 3; ++i)
        MEM32(f + 0x50 + 4*i) ^= 0x80000000u;
    memcpy((void *)ADDR(f + 0x70), (const void *)ADDR(half), 12);
    MEM32(f - 4) = MEM32(bp + 0x0c);
    MEM32(f - 8) = f + 0x70;
    MEM32(f - 12) = f + 0x50;
    MEM32(f - 16) = g_eax = f + 0x11c;
    MEM32(f - 20) = g_ecx = f + 0x134;
    MEM32(f - 24) = g_edx = f + 0x128;
    MEM32(f - 28) = RECOMP_RETADDR;

    g_ebp = bp;
    g_ebx = polygon + (count % 4 ? 16*count + 8 : 0);
    g_esi = half;
    g_edi = count & ~3u;
    g_esp = f - 28;
    __wrap_sub_00570910();
    const float depth = (float)fp_pop_impl(g_st, &g_fp_top);
    g_flag_k = FK_ADD;
    g_flag_a = f - 24;
    g_flag_b = 24;
    g_flag_cf = f < g_flag_a;
    return depth;
}

/* 0x00571080: EAX points to the three vertices (one 16-byte slot each).
 * The stack arguments include the contact destination, transforms, body
 * and half extents. The function returns zero or one contact in EAX. */
void __wrap_sub_00571080(void)
{
    const uint32_t entry = g_esp, bp = entry - 4, f = (bp & ~15u) - 0x3c0;
    const uint32_t triangle = g_eax, half = MEM32(bp + 0x20), body = MEM32(bp + 0x14);
    const uint32_t vertex[] = {f + 0x140, f + 0x280};
    const uint32_t code[] = {f + 0x240, f + 0x380};
    const uint32_t ebp = g_ebp, ebx = g_ebx, esi = g_esi, edi = g_edi;
    Fo2MeshClipBuffers buffers = {
        {(Fo2MeshClipVertex *)ADDR(vertex[0]), (Fo2MeshClipVertex *)ADDR(vertex[1])},
        {(uint32_t *)ADDR(code[0]), (uint32_t *)ADDR(code[1])}
    };
    Fo2MeshContactTerms terms;
    const Fo2MeshContactResult result = fo2_mesh_box_contact(
        (const float (*)[4])ADDR(triangle), (const float *)ADDR(MEM32(bp + 0x18)),
        (const float *)ADDR(MEM32(bp + 0x1c)), (const float *)ADDR(half),
        (const float *)ADDR(body + 0x30), (const float *)ADDR(body + 0xd0),
        (const float *)ADDR(body + 0xe0), &buffers, &terms);

    MEM32(bp) = ebp;
    MEM32(f) = edi;
    MEM32(f + 4) = esi;
    MEM32(f + 8) = ebx;
    memcpy((void *)ADDR(f + 0x90), (const void *)ADDR(triangle), 16);
    memcpy((void *)ADDR(f + 0xa0), (const void *)ADDR(triangle + 32), 16);
    memcpy((void *)ADDR(f + 0xb0), (const void *)ADDR(triangle + 16), 16);
    for (unsigned i = 0; i < 3; ++i)
        MEM32(f + 0x70 + 4*i) = MEM32(half + 4*i) ^ 0x80000000u;
    MEM32(f + 0x10) = f + 0x160;
    MEM32(f + 0x14) = f + 0xa0;
    MEM32(f + 0x1c) = vertex[0];
    MEM32(f + 0x38) = code[1];
    MEM32(f + 0x40) = 3;
    MEM32(f + 0x48) = 1;
    MEM32(f + 0x4c) = code[0];
    MEM32(f + 0x88) = vertex[1];
    /* The original local triangle is also saved for the depth call. Clipping
     * can overwrite its first buffer, so keep the initial copy in the terms. */
    save_floats(f + 0x128, terms.local_triangle[0], 3);
    save_floats(f + 0x134, terms.local_triangle[1], 3);
    save_floats(f + 0x11c, terms.local_triangle[2], 3);
    save_floats(f + 0x50, terms.normal, 3);
    save_floats(f + 0xd0, terms.support_corner, 3);
    g_ecx = MEM32(half + 8);
    g_edx = MEM32(f + 0xd4);
    if (result != FO2_MESH_PLANE_REJECT) {
        g_ecx = terms.initial_outcode;
        g_edx = terms.last_outcode;
        MEM32(f + 0x0c) = g_edx;
    }
    if (result >= FO2_MESH_EMPTY) {
        MEM32(f + 0x44) = 3;
        clip_frame(f, &terms, vertex, code);
        g_ecx = terms.clipped_outcode;
        g_edx = terms.clipped_count;
    }
    if (result >= FO2_MESH_MOVING_AWAY) {
        save_floats(f + 0xd0, terms.original_edge, 2);
        save_floats(f + 0x50, terms.original_normal, 3);
        save_floats(f + 0x20, terms.point_local, 3);
        MEM32(f + 0x2c) = 0;
        save_floats(f + 0xc0, terms.point_world, 3);
        save_floats(f + 0xe4, terms.point_world, 3);
        save_floats(f + 0xfc, terms.velocity, 3);
        save_floats(f + 0x70, terms.offset, 3);
        MEM32(f + 0x3c) = g_ecx = body + 0xe0;
        MEM32(f + 0x14) = g_edx = f + 0x70;
        MEM32(f + 0x10) = f + 0xfc;
    }

    if (result == FO2_MESH_CONTACT) {
        const uint32_t out = MEM32(bp + 8), tag = MEM32(bp + 0x10);
        save_floats(f + 0xf0, terms.unit_normal, 3);
        MEMF(f + 0x58) = terms.unit_normal[2];
        save_floats(f + 0x108, terms.point_local, 3);
        MEM32(f + 0x118) = tag;
        float depth;
        if (MEM32(bp + 0x24)) {
            depth = mesh_depth_call(f, bp, MEM32(f + 0x1c), terms.clipped_count, half);
        } else {
            const float dx = (float)((double)MEMF(half) - fabs(terms.point_local[0]));
            const float dy = (float)((double)MEMF(half + 4) - fabs(terms.point_local[1]));
            const float dz = (float)((double)MEMF(half + 8) - fabs(terms.point_local[2]));
            MEMF(f + 0x3c) = dx;
            MEMF(f + 0x14) = dy;
            MEMF(f + 0x10) = dz;
            const double yz = dz >= dy ? dy : dz;
            depth = yz >= dx ? dx : (float)yz;
            MEMF(f + 0x114) = depth;
            g_flag_k = FK_FCOM;
            g_flag_a = (uint32_t)FPU_CMP(yz, dx);
            g_flag_b = g_flag_cf = 0;
        }
        memcpy((void *)ADDR(out), (const void *)ADDR(f + 0xe4), 48);
        MEMF(out + 0x30) = depth;
        MEM32(out + 0x34) = tag;
        g_ecx = tag;
        g_edx = float_word(terms.point_local[2]);
        g_eax = 1;
    } else {
        g_eax = 0;
        g_flag_k = FK_TEST;
        g_flag_a = g_flag_b = g_flag_cf = 0;
    }
    g_ebp = ebp;
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 4;
}

/* 0x0056F7D0 asks the lifted 0x005B1940 for two vectors perpendicular to a
 * direction, which it reads from and writes to the caller's frame. */
extern void sub_005B1940(void);

static void plane_basis_hook(void *context, const float direction[3], float first[3], float second[3])
{
    const uint32_t f = *(const uint32_t *)context;
    save_floats(f + 0x18, direction, 3);
    g_ecx = f + 0x18;
    g_edx = f + 0x34;
    g_esi = f + 0x28;
    MEM32(f - 4) = RECOMP_RETADDR;
    g_esp = f - 4;
    sub_005B1940();
    g_esp = f;
    memcpy(first, (const void *)ADDR(f + 0x28), 12);
    memcpy(second, (const void *)ADDR(f + 0x34), 12);
}

/* 0x0056F7D0: EDI holds the contacts (0x38 bytes each); the arguments are the
 * destination, the limit and the count. EAX returns the number kept. */
void __wrap_sub_0056F7D0(void)
{
    enum { CONTACT = 0x38 };
    const uint32_t entry = g_esp, f = entry - 0x48;
    const uint32_t out = MEM32(entry + 4), limit = MEM32(entry + 8), count = MEM32(entry + 12);
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    uint32_t frame = f;
    Fo2MeshReduceTerms terms;
    const unsigned kept = fo2_mesh_reduce_contacts(
        (const Fo2MeshContact *)ADDR(edi), (Fo2MeshContact *)ADDR(out), limit, count,
        MEMF(0x67de60), plane_basis_hook, &frame, &terms);

    MEM32(f) = esi;
    MEM32(f + 4) = ebp;
    MEM32(f + 8) = ebx;
    MEMF(f + 0x0c) = terms.reduced ? terms.min_p : terms.deepest_depth;
    if (!terms.reduced) {
        MEMF(f + 0x1c) = terms.centroid_yz[0];
        MEMF(f + 0x20) = terms.centroid_yz[1];
        g_ecx = out;
        g_edx = MEM32(edi + CONTACT * terms.deepest + 0x30);
    } else {
        MEMF(f + 0x10) = terms.max_p;
        MEMF(f + 0x14) = terms.min_q;
        for (unsigned i = 0; i < 4; ++i)
            MEM32(f + 0x18 + 4*i) = terms.extreme[i];
        save_floats(f + 0x28, terms.basis[0], 3);
        save_floats(f + 0x34, terms.basis[1], 3);
        for (unsigned i = 0; i < kept; ++i)
            MEM32(f + 0x34 + 4*i) = terms.list[i];
        MEMF(f + 0x50) = terms.scratch;
        /* The copy loop takes four contacts per pass, then the rest one by one. */
        const unsigned passes = kept >= 4 ? (kept - 3 + 3) / 4 : 0;
        if (4*passes < kept) {
            g_ecx = MEM32(edi + CONTACT * terms.list[kept - 1] + 0x34);
            g_edx = out + 0x14 + CONTACT * kept;
        } else {
            g_ecx = out + 0x4c + 0xe0 * passes;
            g_edx = MEM32(edi + CONTACT * terms.list[4*passes - 1] + 0x34);
        }
    }
    g_eax = kept;
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 16;
    g_flag_k = FK_ADD;
    g_flag_a = f + 0x0c;
    g_flag_b = 0x3c;
    g_flag_cf = g_flag_a > UINT32_MAX - g_flag_b;
}

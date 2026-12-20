/* Box contact generation and its two polygon helpers. */
#include "recomp_types.h"
#include "physics/box_terms.h"

static void clip_frame(uint32_t e, uint32_t out, int count, const Fo2ClipTerms *t,
                       uint32_t edi_value, uint32_t esi_value, uint32_t ebp_value, uint32_t ebx_value)
{
    const uint32_t f = e - 0x58;
    MEM32(f) = edi_value;
    MEM32(f + 4) = esi_value;
    MEM32(f + 8) = ebp_value;
    MEM32(f + 12) = ebx_value;
    MEM32(f + 16) = (uint32_t)t->next_inside;
    for (int i = 0; i < 2 * t->scratch_count; ++i)
        MEMF(f + 24 + 4 * i) = t->scratch[i];
    MEMF(e + 8) = t->bound;
    if (t->side == 3) {
        MEM32(e + 12) = (uint32_t)t->remaining;
        g_edx = out + 8 * (uint32_t)count;
    } else if (t->side == 1) {
        g_edx = t->crossing ? MEM32(e + 8) : 1;
    } else {
        /* Eight points in the temporary buffer trigger an unrolled copy. */
        const uint32_t delta = f + 24 - out;
        MEM32(e + 4) = delta + 4;
        MEM32(e + 8) = delta + 16;
        MEM32(f + 16) = delta + 12;
        MEM32(f + 20) = delta + 24;
        g_edx = delta + 20;
    }
}

static void cull_frame(uint32_t e, int n, int m, const Fo2CullTerms *t,
                       uint32_t edi_value, uint32_t esi_value, uint32_t ebp_value, uint32_t ebx_value)
{
    const uint32_t f = e - 0x5C;
    MEM32(f + 0x00) = edi_value;
    MEM32(f + 0x04) = esi_value;
    MEM32(f + 0x08) = ebp_value;
    MEM32(f + 0x0C) = ebx_value;
    MEMF(f + 0x10) = t->centroid_x;
    if (n >= 3)
        MEMF(f + 0x14) = t->sum_y;
    MEM32(f + 0x18) = m > 1 ? (uint32_t)m : 1;
    for (int i = 0; i < n; ++i) {
        MEM32(f + 0x1C + 4 * i) = (uint32_t)t->available[i];
        MEMF(f + 0x3C + 4 * i) = t->angle[i];
    }
    if (t->has_last)
        MEMF(e + 4) = t->last;
}

/* 0x00566260. The second and third arguments double as scratch slots. */
void __wrap_sub_00566260(void)
{
    const uint32_t e = g_esp, out = MEM32(e + 12);
    Fo2ClipTerms t;
    const int count = fo2_clip_quad((const float *)ADDR(MEM32(e + 4)),
                                    (const float *)ADDR(MEM32(e + 8)), (float *)ADDR(out), &t);
    clip_frame(e, out, count, &t, g_edi, g_esi, g_ebp, g_ebx);
    g_eax = g_ecx = (uint32_t)count;
    g_flag_k = FK_ADD;
    g_flag_a = e - 0x48;
    g_flag_b = 0x48;
    g_flag_cf = g_flag_a + 0x48 < g_flag_a;
    g_esp = e + 4;
}

/* 0x00566840: the points in EDX; n, m, i0 and the output on the stack,
 * popped by the caller. The game reuses n's argument slot as scratch. */
void __wrap_sub_00566840(void)
{
    const uint32_t e = g_esp;
    const int n = (int)MEM32(e + 4), m = (int)MEM32(e + 8), i0 = (int)MEM32(e + 12);
    const uint32_t kept = MEM32(e + 16);
    Fo2CullTerms t;
    fo2_cull_points(n, (const float *)ADDR(g_edx), m, i0, (int *)ADDR(kept), &t);

    g_flag_k = FK_ADD;
    g_flag_a = e - 0x4C;
    g_flag_b = 0x4C;
    g_flag_cf = g_flag_a + 0x4C < g_flag_a;
    if (n == 1) {
        /* sub esp, 0x4c; push ebx; push ebp; then straight back. */
        MEM32(e - 0x50) = g_ebx;
        MEM32(e - 0x54) = g_ebp;
        g_eax = kept;
        g_esp = e + 4;
        return;
    }

    cull_frame(e, n, m, &t, g_edi, g_esi, g_ebp, g_ebx);
    g_eax = m > 1 ? (uint32_t)m : 1;
    g_ecx = (uint32_t)m;
    if (m > 1)
        g_edx = (uint32_t)t.chosen;
    g_esp = e + 4;
}

static void store_vector(uint32_t address, const float *v)
{
    for (int i = 0; i < 3; ++i)
        MEMF(address + 4*i) = v[i];
}

/* The first pass projects onto A's faces, the second onto B's. The same
 * radius slots are used for both, even when a test exits immediately. */
static void axis_frame(uint32_t f, uint32_t bp, uint32_t ta, uint32_t tb,
                       const Fo2BoxTerms *t)
{
    const Fo2AxisTerms *s = &t->axes;
    const int second = s->faces > 3;
    MEM32(f - 4) = ta;
    MEM32(f - 8) = tb;
    MEM32(f - 12) = RECOMP_RETADDR;
    MEM32(f - 16) = bp;
    MEM32(f - 20) = f + 0x190;
    MEM32(f - 24) = g_ebx;
    store_vector(f + 0x150, s->delta);
    store_vector(f + 0xa0, s->local[0]);
    if (second)
        store_vector(f + 0x120, s->local[1]);
    store_vector(f + 0xc0, s->radius);
    for (int i = 0; i < 3; ++i) {
        store_vector(f + 0x190 + 16*i, s->rotation + 4*i);
        MEM32(f + 0x19c + 16*i) = 0;
        store_vector(f + 0x1d0 + 16*i, s->magnitude + 4*i);
    }
    MEM32(f + 0x24) = f + (second ? 0x150 : 0x1d0);
    MEM32(f + 0x28) = f + (second ? 0x70 : 0x80);
    MEM32(f + 0x68) = f + (second ? 0x120 : 0xc0);
    MEMF(f + 0x18) = s->best;
    g_ecx = second ? (s->faces == 4 ? f + 0x150 : tb) : (s->faces == 1 ? f + 0x80 : ta);
    g_edx = second ? tb : f + 0x1d0;
    if (!s->edges)
        return;

    /* Only the first six pairs spill squares for later axes. */
    MEMF(f + 0x14) = s->gap;
    MEMF(f + 0x1c) = s->distance;
    MEMF(f + 0x20) = s->threshold;
    const int complete = s->edges - (t->axis.code == 0);
    const uint32_t squares[3] = {0x98, 0x9c, 0x68};
    for (int j = 0; j < 3; ++j) {
        const float *row = s->rotation + 4*j;
        if (complete > j) {
            MEMF(f + 0x24 + 4*j) = row[2]*row[2];
            MEMF(f + squares[j]) = row[1]*row[1];
        }
        if (complete > j + 3)
            MEMF(f + (j ? 0x20 + 4*j : 0x64)) = row[0]*row[0];
    }
    if (s->winner) {
        store_vector(f + 0x58, s->cross);
        MEMF(f + 0x3c) = s->length;
        /* EDX still holds the positive component of the cross product. */
        const int axis = (s->winner - 1) / 3;
        g_edx = MEM32(f + 0x58 + 4*((axis + 2) % 3));
    }
    if (t->axis.code) {
        store_vector(f + 0x30, t->axis.normal);
        MEMF(f + 0x64) = t->axis.depth;
    }
}

static void edge_frame(uint32_t f, const Fo2BoxTerms *t, const Fo2BoxContact *contact)
{
    const Fo2EdgeTerms *edge = &t->edge;
    store_vector(f + 0xe0, edge->first);
    store_vector(f + 0x100, edge->second);
    store_vector(f + 0x130, edge->sum);
    MEMF(f + 0x138) = contact->position[2];
    MEMF(f + 0x60) = contact->normal[2];
    MEMF(f + 0x2c) = edge->dot;
    if (edge->determinant > 1e-4f) {
        MEMF(f + 0x24) = edge->db;
        MEMF(f + 0x28) = edge->inverse;
        MEMF(f + 0x68) = edge->da;
    } else {
        MEM32(f + 0x24) = MEM32(f + 0x28) = f + 0x130;
        MEM32(f + 0x68) = f + 0x100;
    }
    g_ecx = MEM32(f + 0x138);
    g_edx = MEM32(f + 0x60);
    /* The determinant comparison sees three live x87 values. */
    const uint32_t status = edge->determinant < 1e-4f ? 1 : edge->determinant == 1e-4f ? 0x40 : 0;
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (status | (((5u - g_fp_top) & 7) << 3)) << 24;
    g_flag_b = 0x41000000u;
}

static void face_frame(uint32_t f, uint32_t bp, uint32_t incident, const Fo2FaceTerms *s,
                       int count, const Fo2BoxContact *contacts)
{
    const uint32_t iu = incident + 16*s->u, iv = incident + 16*s->v;
    store_vector(f + 0xb0, s->normal);
    store_vector(f + 0x170, s->alignment);
    store_vector(f + 0xe0, s->center);
    MEMF(f + 0x9c) = s->cx;
    MEMF(f + 0x98) = s->cy;
    MEM32(f + 0x24) = s->face;
    MEM32(f + 0x28) = s->count;
    MEMF(f + 0x1c) = s->projection[0];
    MEMF(f + 0x20) = s->projection[1];
    MEMF(f + 0x14) = s->projection[2];
    MEMF(f + 0x3c) = s->projection[3];
    for (int i = 0; i < 8; ++i)
        MEMF(f + 0x100 + 4*i) = s->quad[i];
    MEMF(f + 0x68) = s->half[0];
    MEMF(f + 0x6c) = s->half[1];
    MEM32(f - 16) = RECOMP_RETADDR;
    MEM32(f - 12) = f + 0x68;
    MEM32(f - 4) = f + 0x210;
    clip_frame(f - 16, f + 0x210, s->count, &s->clip, iv, iu, bp, 16*s->v);
    for (int i = 0; i < s->count || i < s->clip.output_count; ++i) {
        MEMF(f + 0x210 + 8*i) = s->clipped[2*i];
        MEMF(f + 0x214 + 8*i) = s->clipped[2*i+1];
    }
    if (!s->count) {
        MEM32(f + 0x64) = s->face == 2 ? 1 : 2;
        MEMF(f + 0x2c) = s->projection[3] * MEMF(f + 0x80 + 4*s->v);
        g_ecx = 0;
        return;
    }

    /* Eight vector constructors and destructors. Their only observable
     * writes are the saved registers and return addresses below the frame. */
    MEM32(f - 28) = iv;
    MEM32(f - 32) = RECOMP_RETADDR;
    MEM32(f + 0x64) = f + 0x70 + 4*s->face;
    if (s->count >= 4)
        MEM32(f + 0x68) = s->count - 3;
    MEM32(f + 0x2c) = s->count;
    MEMF(f + 0x18) = s->last_du;
    for (int i = 0; i < s->slots; ++i) {
        MEMF(f + 0x130 + 4*i) = s->depth[i];
        store_vector(f + 0x250 + 16*i, s->points[i]);
    }

    uint32_t saved_esi = iu;
    g_edx = s->count;
    if (count) {
        MEMF(f + 0x108) = contacts[count-1].position[2];
        if (count < s->valid) {
            /* The deepest-point scan unrolls four comparisons at a time. */
            if (s->valid >= 5)
                saved_esi = 3 + 4 * ((s->valid - 1) / 4);
            cull_frame(f - 20, s->valid, count, &s->cull, count, saved_esi, bp, s->valid);
            for (int i = 0; i < count; ++i)
                MEM32(f + 0xe0 + 4*i) = s->kept[i];
            saved_esi = count % 4 ? MEM32(f + 0x130 + 4*s->kept[count-1]) : (uint32_t)count - 3;
            g_edx = MEM32(f + 0x108);
        } else {
            saved_esi = count % 4 ? MEM32(f + 0x108) : (uint32_t)count - 3;
            g_edx = count;
        }
    }
    MEM32(f - 4) = 0x40cfd0;
    MEM32(f - 8) = RECOMP_RETADDR;
    MEM32(f - 12) = bp;
    MEM32(f - 16) = saved_esi;
    MEM32(f - 20) = count;
    MEM32(f - 24) = RECOMP_RETADDR;
    g_ecx = f + 0x250;
    g_cpu.icall_va = 0x0040cfd0;
    if (count) {
        g_flag_k = FK_DEC;
        g_flag_a = g_flag_b = 1;
    }
}

/* ECX and EAX point to local bounds. The two poses, contact buffer and
 * requested count are stack arguments. Contacts occupy 56 bytes each. */
void __wrap_sub_00566C40(void)
{
    const uint32_t e = g_esp, bp = e - 4, f = (bp & ~15u) - 0x2d0;
    const uint32_t ta = MEM32(e + 4), tb = MEM32(e + 8), out = MEM32(e + 12);
    const float *a = (const float *)ADDR(g_ecx), *b = (const float *)ADDR(g_eax);
    Fo2BoxTerms t;
    Fo2BoxContact contacts[8];
    const int count = fo2_box_contacts_with_terms(a, (const float *)ADDR(ta), b, (const float *)ADDR(tb),
                                                  (int)MEM32(e + 16), contacts, &t);
    MEM32(bp) = g_ebp;
    MEM32(f) = g_edi;
    MEM32(f + 4) = g_esi;
    MEM32(f + 8) = g_ebx;
    store_vector(f + 0x160, a);
    store_vector(f + 0x180, b);
    MEM32(f + 0x16c) = MEM32(f + 0x18c) = 0;
    const int swap = t.axis.code >= 4 && t.axis.code <= 6;
    store_vector(f + 0x40, t.axes.center[swap]);
    store_vector(f + 0xd0, t.axes.center[!swap]);
    store_vector(f + 0x70, (swap ? b : a) + 3);
    store_vector(f + 0x80, (swap ? a : b) + 3);
    MEM32(f + 0x7c) = MEM32(f + 0x8c) = 0;
    if (t.axis.code > 0 && t.axis.code <= 3)
        MEM32(f + 0xbc) = 0;
    if (swap)
        MEM32(f + 0x4c) = MEM32(f + 0xdc) = 0;

    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    axis_frame(f, bp, ta, tb, &t);
    if (t.axis.code >= 8)
        edge_frame(f, &t, contacts);
    else if (t.axis.code)
        face_frame(f, bp, swap ? ta : tb, &t.face, count, contacts);
    for (int i = 0; i < count; ++i) {
        store_vector(out + 56*i, contacts[i].position);
        store_vector(out + 56*i + 12, contacts[i].normal);
        MEMF(out + 56*i + 48) = contacts[i].depth;
    }
    g_eax = count;
    g_esp = e + 20;
}

static uint32_t box_bounds(uint32_t body, int part)
{
    const uint32_t shape = MEM32(body + 0xbc);
    return part ? MEM32(shape + 4) + 24*(part - 1) : shape + 8;
}

static int collide_parts(void *context, int part_a, int part_b, int offset, int limit)
{
    const uint32_t entry = *(const uint32_t *)context;
    if (part_a == 2 || part_b == 2)
        MEM32(entry + 12) = offset;
    g_ebx = limit;
    g_ebp = MEM32(entry + 8);
    g_ecx = box_bounds(g_esi, part_a);
    g_eax = box_bounds(g_edi, part_b);
    g_esp = entry - 28;
    MEM32(g_esp) = RECOMP_RETADDR;
    MEM32(g_esp + 4) = g_esi;
    MEM32(g_esp + 8) = g_edi;
    MEM32(g_esp + 12) = g_ebp + 56*offset;
    MEM32(g_esp + 16) = limit;
    __wrap_sub_00566C40();
    return (int)g_eax;
}

/* ESI and EDI are the bodies, whose first 64 bytes are the transforms.
 * The two-call path reuses the limit argument for the first count. */
void __wrap_sub_005691C0(void)
{
    uint32_t e = g_esp;
    MEM32(e - 4) = g_ebx;
    MEM32(e - 8) = g_ebp;
    const int split_a = MEM32(g_esi + 0xb8) & 0x80;
    const int split_b = MEM32(g_edi + 0xb8) & 0x80;
    const int count = fo2_collide_box_pair(split_a, split_b, (int)MEM32(e + 12), collide_parts, &e);
    if (split_a != split_b) {
        g_ecx = MEM32(e + 12);
        g_flag_k = FK_ADD;
        g_flag_a = g_eax;
        g_flag_b = g_ecx;
        g_flag_cf = 0;
    }
    g_eax = count;
    g_ebp = MEM32(e - 8);
    g_ebx = MEM32(e - 4);
    g_esp = e + 16;
}

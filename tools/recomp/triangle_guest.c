/* Guest calling conventions for the packed collision triangles.
 * All six unpackers are cdecl: out, packed, vertex base, block, count.
 * Besides the result they leave their saved registers below the stack
 * pointer and scratch values in the argument slots; reproduce both. */
#include "recomp_types.h"
#include "physics/triangles.h"

typedef struct {
    uint32_t entry, out, packed, vertex_base, block, count, end;
    const uint8_t *last; /* bytes of the last triangle */
} Call;

static Call unpack(Fo2TriangleUnpacker *unpacker, uint32_t step, uint32_t first)
{
    Call c = {.entry = g_esp};
    c.out = MEM32(c.entry + 4);
    c.packed = MEM32(c.entry + 8);
    c.vertex_base = MEM32(c.entry + 12);
    c.block = MEM32(c.entry + 16);
    c.count = MEM32(c.entry + 20);
    Fo2Triangle *out = (Fo2Triangle *)ADDR(c.out);
    const Fo2Triangle *end = unpacker(out, (const uint8_t *)ADDR(c.packed), c.vertex_base,
                                      c.block, c.count);
    c.end = c.out + (uint32_t)(end - out) * sizeof *out;
    const uint32_t n = (uint32_t)(end - out);
    /* The wide formats' first triangle has a size of its own. */
    const uint32_t last = n <= 1 ? c.packed
                        : first ? c.packed + first + (n - 2) * step : c.packed + (n - 1) * step;
    c.last = (const uint8_t *)ADDR(last);
    return c;
}

static void returned(const Call *c)
{
    g_eax = c->end;
    g_esp = c->entry + 4;
}

/* The loop ends with ADD EAX, 16 and DEC on a counter of one. */
static void loop_flags(uint32_t end)
{
    g_flag_k = FK_DEC;
    g_flag_a = g_flag_b = 1;
    g_flag_cf = end < end - 16;
}

/* Wide formats: SUB ESP, 8 and four saved registers, ADD ESP, 8 at the end. */
static void wide(Fo2TriangleUnpacker *unpacker, uint32_t step, int own_value)
{
    const Call c = unpack(unpacker, step, 6);
    const uint32_t e = c.entry;
    const uint8_t *first = (const uint8_t *)ADDR(c.packed), *p = c.last;
    MEM32(e - 12) = g_ebx;
    MEM32(e - 16) = g_ebp;
    MEM32(e - 20) = g_esi;
    MEM32(e - 24) = g_edi;
    if (own_value) {
        MEM32(e - 8) = first[1];
        MEM32(e - 4) = first[4];
        MEM32(e + 8) = first[2];
    } else {
        MEM32(e - 8) = first[4];
        MEM32(e - 4) = c.block >> 7 & 63;
        MEM32(e + 8) = first[1];
        MEM32(e + 16) = first[2];
    }
    g_ecx = c.packed + 6;
    g_edx = c.count;
    if (c.count > 1) {
        g_ecx += (c.count - 1) * step;
        g_edx = 0;
        MEM32(e + 16) = 0;
        if (own_value) {
            MEM32(e + 4) = p[3];
            MEM32(e + 8) = p[1];
            MEM32(e + 20) = p[2];
            MEM32(e - 4) = p[5];
            MEM32(e - 8) = p[7];
        } else {
            MEM32(e + 4) = p[5];
            MEM32(e + 8) = p[1];
            MEM32(e + 20) = p[4];
            MEM32(e - 8) = p[6];
        }
    }
    g_flag_k = FK_ADD;
    g_flag_a = e - 8;
    g_flag_b = 8;
    g_flag_cf = e < e - 8;
    returned(&c);
}

void __wrap_sub_0056CE10(void) { wide(fo2_triangles_wide_each, 9, 1); }
void __wrap_sub_0056CFA0(void) { wide(fo2_triangles_wide, 8, 0); }

/* An empty block returns OUT after TEST on the count. */
static void empty(const Call *c, uint32_t saved)
{
    MEM32(c->entry - 4) = saved;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = 0;
    g_flag_cf = 0;
}

void __wrap_sub_0056D120(void)
{
    const Call c = unpack(fo2_triangles_byte_each, 5, 0);
    const uint32_t e = c.entry;
    if (!c.count) {
        empty(&c, g_esi);
        g_ecx = c.vertex_base;
    } else {
        MEM32(e - 4) = g_esi;
        MEM32(e - 8) = g_ebx;
        MEM32(e - 12) = g_ebp;
        MEM32(e - 16) = g_edi;
        MEM32(e + 4) = c.last[1];
        MEM32(e + 12) = c.last[4];
        MEM32(e + 16) = 0;
        g_ecx = c.packed + 5 * c.count;
        g_edx = 0;
        loop_flags(c.end);
    }
    returned(&c);
}

/* Formats 3 to 5 store the block's value over the vertex base argument. */
static void compact(Fo2TriangleUnpacker *unpacker, uint32_t step, uint32_t first_saved)
{
    const Call c = unpack(unpacker, step, 0);
    const uint32_t e = c.entry;
    MEM32(e + 12) = c.block >> 7 & 63;
    if (!c.count) {
        empty(&c, first_saved);
        g_ecx = c.block >> 13;
        g_edx = c.vertex_base;
        returned(&c);
        return;
    }
    const Fo2Triangle *t = (const Fo2Triangle *)ADDR(c.end) - 1;
    MEM32(e - 4) = first_saved;
    MEM32(e - 8) = g_ebx;
    if (unpacker == fo2_triangles_byte) {
        MEM32(e - 12) = g_ebp;
        MEM32(e - 16) = g_esi;
        MEM32(e + 4) = c.last[3];
    } else {
        MEM32(e - 12) = g_esi;
        MEM32(e - 16) = g_edi;
        if (unpacker == fo2_triangles_11bit) {
            MEM32(e + 4) = c.last[1];
            MEM32(e + 20) = c.last[4];
        }
    }
    MEM32(e + 16) = 0;
    g_ecx = 0;
    g_edx = t->vertices[2];
    loop_flags(c.end);
    returned(&c);
}

void __wrap_sub_0056D1C0(void) { compact(fo2_triangles_byte, 4, g_edi); }
void __wrap_sub_0056D250(void) { compact(fo2_triangles_11bit, 5, g_ebp); }
void __wrap_sub_0056D330(void) { compact(fo2_triangles_5bit, 3, g_ebp); }

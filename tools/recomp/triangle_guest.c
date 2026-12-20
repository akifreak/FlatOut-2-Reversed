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

static const struct {
    uint32_t first, step; /* bytes of the first and of every further triangle */
} sizes[6] = {{6, 9}, {6, 8}, {5, 5}, {4, 4}, {5, 5}, {3, 3}};

/* Read a call frame whose triangles are already unpacked. */
static Call frame(unsigned format, uint32_t entry)
{
    Call c = {.entry = entry};
    c.out = MEM32(entry + 4);
    c.packed = MEM32(entry + 8);
    c.vertex_base = MEM32(entry + 12);
    c.block = MEM32(entry + 16);
    c.count = MEM32(entry + 20);
    const uint32_t n = c.count ? c.count : format < 2;
    c.end = c.out + n * sizeof(Fo2Triangle);
    const uint32_t last = n <= 1 ? c.packed : c.packed + sizes[format].first + (n - 2) * sizes[format].step;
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
static void wide(const Call *c, int own_value)
{
    const uint32_t e = c->entry, step = sizes[!own_value].step;
    const uint8_t *first = (const uint8_t *)ADDR(c->packed), *p = c->last;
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
        MEM32(e - 4) = c->block >> 7 & 63;
        MEM32(e + 8) = first[1];
        MEM32(e + 16) = first[2];
    }
    g_ecx = c->packed + 6;
    g_edx = c->count;
    if (c->count > 1) {
        g_ecx += (c->count - 1) * step;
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
    returned(c);
}

/* An empty block returns OUT after TEST on the count. */
static void empty(const Call *c, uint32_t saved)
{
    MEM32(c->entry - 4) = saved;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = 0;
    g_flag_cf = 0;
}

static void byte_each(const Call *c)
{
    const uint32_t e = c->entry;
    if (!c->count) {
        empty(c, g_esi);
        g_ecx = c->vertex_base;
    } else {
        MEM32(e - 4) = g_esi;
        MEM32(e - 8) = g_ebx;
        MEM32(e - 12) = g_ebp;
        MEM32(e - 16) = g_edi;
        MEM32(e + 4) = c->last[1];
        MEM32(e + 12) = c->last[4];
        MEM32(e + 16) = 0;
        g_ecx = c->packed + 5 * c->count;
        g_edx = 0;
        loop_flags(c->end);
    }
    returned(c);
}

/* Formats 3 to 5 store the block's value over the vertex base argument. */
static void compact(const Call *c, unsigned format)
{
    const uint32_t e = c->entry, first_saved = format == 3 ? g_edi : g_ebp;
    MEM32(e + 12) = c->block >> 7 & 63;
    if (!c->count) {
        empty(c, first_saved);
        g_ecx = c->block >> 13;
        g_edx = c->vertex_base;
        returned(c);
        return;
    }
    const Fo2Triangle *t = (const Fo2Triangle *)ADDR(c->end) - 1;
    MEM32(e - 4) = first_saved;
    MEM32(e - 8) = g_ebx;
    if (format == 3) {
        MEM32(e - 12) = g_ebp;
        MEM32(e - 16) = g_esi;
        MEM32(e + 4) = c->last[3];
    } else {
        MEM32(e - 12) = g_esi;
        MEM32(e - 16) = g_edi;
        if (format == 4) {
            MEM32(e + 4) = c->last[1];
            MEM32(e + 20) = c->last[4];
        }
    }
    MEM32(e + 16) = 0;
    g_ecx = 0;
    g_edx = t->vertices[2];
    loop_flags(c->end);
    returned(c);
}

/* Leave registers, flags and stack as the unpacker does, for triangles
 * already in place. The unpacker's frame starts at `entry`. */
static void unpacker_effects(unsigned format, uint32_t entry)
{
    const Call c = frame(format, entry);
    if (format < 2)
        wide(&c, format == 0);
    else if (format == 2)
        byte_each(&c);
    else
        compact(&c, format);
}

static void unpack(unsigned format)
{
    const uint32_t e = g_esp;
    fo2_triangle_formats[format]((Fo2Triangle *)ADDR(MEM32(e + 4)), (const uint8_t *)ADDR(MEM32(e + 8)),
                                 MEM32(e + 12), MEM32(e + 16), MEM32(e + 20));
    unpacker_effects(format, e);
}

void __wrap_sub_0056CE10(void) { unpack(0); }
void __wrap_sub_0056CFA0(void) { unpack(1); }
void __wrap_sub_0056D120(void) { unpack(2); }
void __wrap_sub_0056D1C0(void) { unpack(3); }
void __wrap_sub_0056D250(void) { unpack(4); }
void __wrap_sub_0056D330(void) { unpack(5); }

/* One call of an unpacker through the table at 0x69BD28, from a frame whose
 * five arguments sit right above the return address at `entry`. */
typedef struct {
    uint32_t out, word0, word1, count, packed, vertex_base;
} Unpack;

#ifndef RECOMP_TLS_STRUCT
#error "The indirect call records its target in g_cpu.icall_va."
#endif

static uint32_t call_unpacker(const Unpack *u, uint32_t entry)
{
    const unsigned format = u->word0 >> 6 & 7;
    g_cpu.icall_va = MEM32(0x69bd28 + 4 * format);
    const uint32_t src = u->packed + (u->word0 >> 9);
    MEM32(entry + 20) = u->count;
    MEM32(entry + 16) = u->word1;
    MEM32(entry + 12) = u->vertex_base;
    MEM32(entry + 8) = src;
    MEM32(entry + 4) = u->out;
    MEM32(entry) = RECOMP_RETADDR;
    g_edx = src;
    unpacker_effects(format, entry);
    return g_eax;
}

static uint32_t cut(uint32_t word1, uint32_t limit)
{
    const uint32_t count = word1 & 127;
    return count > limit ? limit : count;
}

void __wrap_sub_0056D490(void)
{
    const uint32_t e = g_esp, out = MEM32(e + 4), limit = g_ebx;
    const uint32_t ebp = g_ebp, esi = g_esi;
    const Fo2TriangleBlock *block = (const Fo2TriangleBlock *)ADDR(g_ecx);
    const Unpack u = {out, block->format_offset, block->block, cut(block->block, limit),
                      MEM32(g_edi + 0x38), MEM32(g_edi + 0x3c)};
    const uint32_t written = fo2_unpack_triangle_block((Fo2Triangle *)ADDR(out), block,
                                                       (const uint8_t *)ADDR(u.packed), u.vertex_base, limit);
    MEM32(e - 4) = ebp;
    MEM32(e - 8) = esi;
    g_eax = u.word0 >> 6 & 7;
    g_ecx = u.vertex_base;
    g_ebp = out;
    g_esi = u.word1;
    call_unpacker(&u, e - 32);
    g_ebp = ebp;
    g_esi = esi;
    /* SAR EAX, 4 on a multiple of 16: no carry. */
    g_eax = written;
    g_flag_k = FK_EFLAGS;
    g_flag_a = recomp_flags_pack(written, 0, 0, 0);
    g_flag_b = 0;
    g_flag_cf = 0;
    g_esp = e + 8;
}

void __wrap_sub_0056D3D0(void)
{
    const uint32_t e = g_esp, mesh = g_ecx;
    const uint32_t out = MEM32(e + 4), blocks = MEM32(e + 8), count = MEM32(e + 12);
    uint32_t limit = MEM32(e + 16);
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    const uint32_t packed = MEM32(mesh + 0x38);
    MEM32(e - 4) = out;
    MEM32(e - 8) = packed;
    MEM32(e - 12) = ebx;
    MEM32(e - 16) = ebp;
    MEM32(e - 20) = esi;
    MEM32(e + 4) = 0;
    MEM32(e + 8) = limit;
    if (count) {
        const uint32_t vertex_base = MEM32(mesh + 0x3c);
        fo2_unpack_triangle_blocks((Fo2Triangle *)ADDR(out), (const Fo2TriangleBlock *)ADDR(blocks), count,
                                   (const uint8_t *)ADDR(packed), vertex_base, limit);
        MEM32(e - 24) = edi;
        MEM32(e + 16) = vertex_base;
        /* Replay each call: an earlier one can reach deeper into the stack. */
        uint32_t end = out;
        for (uint32_t i = 0;; ++i) {
            const uint32_t pair = blocks + 8 * i;
            const Unpack u = {end, MEM32(pair), MEM32(pair + 4), cut(MEM32(pair + 4), limit),
                              packed, vertex_base};
            g_ebx = pair + 4;
            g_ebp = end;
            g_esi = u.count;
            g_edi = packed + (MEM32(pair + 8) >> 9);
            g_eax = vertex_base;
            g_ecx = u.word0 >> 6 & 7;
            end = call_unpacker(&u, e - 48);
            limit -= u.count;
            MEM32(e + 8) = limit;
            if (!limit)
                break;
            MEM32(e + 4) = i + 1;
            if (i + 1 >= count) {
                g_ecx = count;
                break;
            }
        }
        g_eax = (end - out) >> 4;
    } else {
        g_eax = 0;
    }
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_edx = out;
    g_flag_k = FK_ADD;
    g_flag_a = e - 8;
    g_flag_b = 8;
    g_flag_cf = e < e - 8;
    g_esp = e + 20;
}

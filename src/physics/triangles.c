#include "physics/triangles.h"

#include <stddef.h>

_Static_assert(sizeof(Fo2Triangle) == 16, "unpacked triangle");
_Static_assert(offsetof(Fo2Triangle, vertices) == 4, "vertex addresses");

/* Vertex addresses wrap like the guest's 32-bit LEA. */
static uint32_t vertex(uint32_t base, uint32_t index)
{
    return base + 2u * index;
}

static uint8_t block_value(uint32_t block)
{
    return block >> 7 & 63;
}

static uint32_t block_vertices(uint32_t vertex_base, uint32_t block)
{
    return vertex(vertex_base, block >> 13);
}

/* The wide formats start with a six-byte triangle whose first vertex is the
 * block's own. Its other indices take 19 and 21 bits. */
static void unpack_wide_first(Fo2Triangle *t, const uint8_t *p, uint32_t vertex_base,
                              uint32_t block)
{
    t->unknown_00 = block_value(block);
    t->unknown_01 = p[0] & 63;
    t->unknown_02 = p[0] >> 6;
    t->vertices[0] = block_vertices(vertex_base, block);
    t->vertices[1] = vertex(vertex_base, (uint32_t)(p[3] & 7) << 16 | p[2] << 8 | p[1]);
    t->vertices[2] = vertex(vertex_base, (uint32_t)p[5] << 13 | p[4] << 5 | p[3] >> 3);
}

/* 0x0056CE10, format 0. Nine bytes per further triangle: byte 1 carries
 * the triangle's own unknown_00, then three 19-bit vertex indices. */
Fo2Triangle *fo2_triangles_wide_each(Fo2Triangle *out, const uint8_t *packed,
                                     uint32_t vertex_base, uint32_t block, uint32_t count)
{
    unpack_wide_first(out++, packed, vertex_base, block);
    packed += 6;
    for (uint32_t i = 1; i < count; ++i, ++out, packed += 9) {
        const uint8_t *p = packed;
        out->unknown_00 = p[1] & 63;
        out->unknown_01 = p[0] & 63;
        out->unknown_02 = p[0] >> 6;
        out->vertices[0] = vertex(vertex_base,
                                  (uint32_t)(p[4] & 3) << 17 | p[3] << 9 | p[2] << 1 | p[1] >> 7);
        out->vertices[1] = vertex(vertex_base, (uint32_t)(p[6] & 31) << 14 | p[5] << 6 | p[4] >> 2);
        out->vertices[2] = vertex(vertex_base, (uint32_t)p[8] << 11 | p[7] << 3 | p[6] >> 5);
    }
    return out;
}

/* 0x0056CFA0, format 1. Eight bytes per further triangle, all of them
 * with the block's unknown_00; bit 7 of byte 0 belongs to the first index. */
Fo2Triangle *fo2_triangles_wide(Fo2Triangle *out, const uint8_t *packed,
                                uint32_t vertex_base, uint32_t block, uint32_t count)
{
    unpack_wide_first(out++, packed, vertex_base, block);
    packed += 6;
    for (uint32_t i = 1; i < count; ++i, ++out, packed += 8) {
        const uint8_t *p = packed;
        out->unknown_00 = block_value(block);
        out->unknown_01 = p[0] & 63;
        out->unknown_02 = p[0] >> 6 & 1;
        out->vertices[0] = vertex(vertex_base,
                                  (uint32_t)(p[3] & 3) << 17 | p[2] << 9 | p[1] << 1 | p[0] >> 7);
        out->vertices[1] = vertex(vertex_base, (uint32_t)(p[5] & 31) << 14 | p[4] << 6 | p[3] >> 2);
        out->vertices[2] = vertex(vertex_base, (uint32_t)p[7] << 11 | p[6] << 3 | p[5] >> 5);
    }
    return out;
}

/* 0x0056D120, format 2. Five bytes per triangle: its own unknown_00 and
 * three byte indices after the block's first vertex. */
Fo2Triangle *fo2_triangles_byte_each(Fo2Triangle *out, const uint8_t *packed,
                                     uint32_t vertex_base, uint32_t block, uint32_t count)
{
    const uint32_t base = block_vertices(vertex_base, block);
    for (uint32_t i = 0; i < count; ++i, ++out, packed += 5) {
        const uint8_t *p = packed;
        out->unknown_00 = p[1] & 63;
        out->unknown_01 = p[0] & 63;
        out->unknown_02 = p[0] >> 6;
        for (int k = 0; k < 3; ++k)
            out->vertices[k] = vertex(base, p[2 + k]);
    }
    return out;
}

/* 0x0056D1C0, format 3. Four bytes per triangle, byte indices. */
Fo2Triangle *fo2_triangles_byte(Fo2Triangle *out, const uint8_t *packed,
                                uint32_t vertex_base, uint32_t block, uint32_t count)
{
    const uint32_t base = block_vertices(vertex_base, block);
    for (uint32_t i = 0; i < count; ++i, ++out, packed += 4) {
        const uint8_t *p = packed;
        out->unknown_00 = block_value(block);
        out->unknown_01 = p[0] & 63;
        out->unknown_02 = p[0] >> 6;
        for (int k = 0; k < 3; ++k)
            out->vertices[k] = vertex(base, p[1 + k]);
    }
    return out;
}

/* 0x0056D250, format 4. Five bytes per triangle: one bit for unknown_02
 * and three 11-bit indices from bit 7 of byte 0 on. */
Fo2Triangle *fo2_triangles_11bit(Fo2Triangle *out, const uint8_t *packed,
                                 uint32_t vertex_base, uint32_t block, uint32_t count)
{
    const uint32_t base = block_vertices(vertex_base, block);
    for (uint32_t i = 0; i < count; ++i, ++out, packed += 5) {
        const uint8_t *p = packed;
        out->unknown_00 = block_value(block);
        out->unknown_01 = p[0] & 63;
        out->unknown_02 = p[0] >> 6 & 1;
        out->vertices[0] = vertex(base, (uint32_t)(p[2] & 3) << 9 | p[1] << 1 | p[0] >> 7);
        out->vertices[1] = vertex(base, (uint32_t)(p[3] & 31) << 6 | p[2] >> 2);
        out->vertices[2] = vertex(base, (uint32_t)p[4] << 3 | p[3] >> 5);
    }
    return out;
}

/* 0x0056D330, format 5. Three bytes per triangle: indices of 5, 5 and 6 bits. */
Fo2Triangle *fo2_triangles_5bit(Fo2Triangle *out, const uint8_t *packed,
                                uint32_t vertex_base, uint32_t block, uint32_t count)
{
    const uint32_t base = block_vertices(vertex_base, block);
    for (uint32_t i = 0; i < count; ++i, ++out, packed += 3) {
        const uint8_t *p = packed;
        out->unknown_00 = block_value(block);
        out->unknown_01 = p[0] & 63;
        out->unknown_02 = p[0] >> 6;
        out->vertices[0] = vertex(base, p[1] & 31u);
        out->vertices[1] = vertex(base, (uint32_t)(p[2] & 3) << 3 | p[1] >> 5);
        out->vertices[2] = vertex(base, p[2] >> 2);
    }
    return out;
}

Fo2TriangleUnpacker *const fo2_triangle_formats[6] = {
    fo2_triangles_wide_each, fo2_triangles_wide, fo2_triangles_byte_each,
    fo2_triangles_byte, fo2_triangles_11bit, fo2_triangles_5bit,
};

/* The block's own count, cut to what the caller still takes. */
static uint32_t block_count(const Fo2TriangleBlock *block, uint32_t limit)
{
    const uint32_t count = block->block & 127;
    return count > limit ? limit : count;
}

static Fo2Triangle *unpack_block(Fo2Triangle *out, const Fo2TriangleBlock *block,
                                 const uint8_t *packed, uint32_t vertex_base, uint32_t count)
{
    return fo2_triangle_formats[block->format_offset >> 6 & 7](
        out, packed + (block->format_offset >> 9), vertex_base, block->block, count);
}

/* 0x0056D490. Mesh in EDI (packed bytes at +0x38, vertex base at +0x3C),
 * the block in ECX, the limit in EBX. */
uint32_t fo2_unpack_triangle_block(Fo2Triangle *out, const Fo2TriangleBlock *block,
                                   const uint8_t *packed, uint32_t vertex_base, uint32_t limit)
{
    return (uint32_t)(unpack_block(out, block, packed, vertex_base, block_count(block, limit)) - out);
}

/* 0x0056D3D0. A wide block whose count is cut to zero still writes one
 * triangle, but takes nothing from the limit. */
uint32_t fo2_unpack_triangle_blocks(Fo2Triangle *out, const Fo2TriangleBlock *blocks, uint32_t count,
                                    const uint8_t *packed, uint32_t vertex_base, uint32_t limit)
{
    Fo2Triangle *end = out;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t taken = block_count(&blocks[i], limit);
        end = unpack_block(end, &blocks[i], packed, vertex_base, taken);
        limit -= taken;
        if (!limit)
            break;
    }
    return (uint32_t)(end - out);
}

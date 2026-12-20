#ifndef FO2_PHYSICS_TRIANGLES_H
#define FO2_PHYSICS_TRIANGLES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One triangle of a packed collision mesh after unpacking. The three
 * vertex fields are guest addresses: vertex base + 2 * index. The meaning
 * of the first three bytes is not known yet; the fourth is never written. */
typedef struct {
    uint8_t unknown_00; /* six bits, per triangle or for the whole block */
    uint8_t unknown_01; /* six bits */
    uint8_t unknown_02; /* two bits, one bit in some formats */
    uint8_t unknown_03;
    uint32_t vertices[3];
} Fo2Triangle;

/* A block of triangles is described by two 32-bit words. The first holds
 * the format (bits 6-8) and the offset of the packed bytes (bits 9-31).
 * The second, passed here as `block`, holds the triangle count (bits 0-6),
 * the block's value for unknown_00 (bits 7-12) and its first vertex
 * index (bits 13-31).
 * Every unpacker writes `count` triangles to `out` and returns the end.
 * The two wide formats always unpack at least one triangle. */
typedef Fo2Triangle *Fo2TriangleUnpacker(Fo2Triangle *out, const uint8_t *packed,
                                         uint32_t vertex_base, uint32_t block, uint32_t count);

Fo2TriangleUnpacker fo2_triangles_wide_each, fo2_triangles_wide,
                    fo2_triangles_byte_each, fo2_triangles_byte,
                    fo2_triangles_11bit, fo2_triangles_5bit;

/* The game's table at 0x0069BD28, indexed by the format.
 * Entries 6 and 7 of the game's table are not code. */
extern Fo2TriangleUnpacker *const fo2_triangle_formats[6];

/* The two words of a block, as stored in the mesh. */
typedef struct {
    uint32_t format_offset; /* format in bits 6-8, offset of the packed bytes from bit 9 */
    uint32_t block;
} Fo2TriangleBlock;

/* Unpack one block, at most `limit` triangles of it, and return how many
 * records were written. The format must be one of the six above. */
uint32_t fo2_unpack_triangle_block(Fo2Triangle *out, const Fo2TriangleBlock *block,
                                   const uint8_t *packed, uint32_t vertex_base, uint32_t limit);

/* Unpack `count` blocks in order until `limit` triangles are taken. */
uint32_t fo2_unpack_triangle_blocks(Fo2Triangle *out, const Fo2TriangleBlock *blocks, uint32_t count,
                                    const uint8_t *packed, uint32_t vertex_base, uint32_t limit);

#ifdef __cplusplus
}
#endif

#endif

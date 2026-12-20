#include "physics/triangles.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void expect(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "test_triangles: %s\n", what);
        exit(EXIT_FAILURE);
    }
}

static void expect_triangle(const Fo2Triangle *t, int a, int b, int c, uint32_t v0, uint32_t v1,
                            uint32_t v2, const char *what)
{
    expect(t->unknown_00 == a && t->unknown_01 == b && t->unknown_02 == c, what);
    expect(t->vertices[0] == v0 && t->vertices[1] == v1 && t->vertices[2] == v2, what);
    expect(t->unknown_03 == 0xee, "fourth byte stays untouched");
}

int main(void)
{
    Fo2Triangle out[8];
    /* Block: value 5 in bits 7-12, first vertex 3 in bits 13-31. */
    const uint32_t block = 3u << 13 | 5u << 7 | 2;
    const uint32_t base = 0x1000;

    /* Format 3: byte 0 = 0b10'000111, three byte indices after vertex 3. */
    memset(out, 0xee, sizeof out);
    const uint8_t bytes[] = {0x87, 1, 2, 4, 0x41, 0, 0, 255};
    expect(fo2_triangles_byte(out, bytes, base, block, 2) == out + 2, "format 3 end");
    expect_triangle(&out[0], 5, 7, 2, base + 8, base + 10, base + 14, "format 3 first");
    expect_triangle(&out[1], 5, 1, 1, base + 6, base + 6, base + 6 + 510, "format 3 second");

    /* Format 2 takes unknown_00 from byte 1 of each triangle. */
    memset(out, 0xee, sizeof out);
    const uint8_t own[] = {0x3f, 0xc9, 0, 1, 2};
    fo2_triangles_byte_each(out, own, base, block, 1);
    expect_triangle(&out[0], 9, 63, 0, base + 6, base + 8, base + 10, "format 2");

    /* Format 5: 5 + 5 + 6 bits after byte 0. Indices 31, 9, 63. */
    memset(out, 0xee, sizeof out);
    const uint8_t small[] = {0x40, 0x3f, 0xfd};
    fo2_triangles_5bit(out, small, base, block, 1);
    expect_triangle(&out[0], 5, 0, 1, base + 6 + 62, base + 6 + 18, base + 6 + 126, "format 5");

    /* Format 4: 11-bit indices 2047, 1, 1024. */
    memset(out, 0xee, sizeof out);
    const uint8_t mid[] = {0xc0, 0xff, 0x07, 0x00, 0x80};
    fo2_triangles_11bit(out, mid, base, block, 1);
    expect_triangle(&out[0], 5, 0, 1, base + 6 + 4094, base + 6 + 2, base + 6 + 2048, "format 4");

    /* Empty compact blocks write nothing; wide blocks always write one. */
    memset(out, 0xee, sizeof out);
    expect(fo2_triangles_11bit(out, mid, base, block, 0) == out, "empty block");
    const uint8_t wide[] = {0x01, 0x02, 0x00, 0x09, 0x03, 0x00};
    expect(fo2_triangles_wide(out, wide, base, block, 0) == out + 1, "wide block of zero");
    /* Index 1: (9 & 7) << 16 | 0 << 8 | 2. Index 2: 3 << 5 | 9 >> 3. */
    expect_triangle(&out[0], 5, 1, 0, base + 6, base + 2 * 0x10002, base + 2 * 97, "format 1");

    /* Vertex addresses wrap at 32 bits like the guest's LEA. */
    fo2_triangles_byte(out, bytes, 0xfffffff0u, block, 1);
    expect(out[0].vertices[0] == 0xfffffff0u + 8, "wrapped address");

    /* Blocks: format 3 at offset 0 with 2 triangles, format 5 at offset 8
     * with 5. A limit of 4 takes both of the first and 2 of the second. */
    uint8_t mesh[32] = {0x87, 1, 2, 4, 0x41, 0, 0, 255, 0x40, 0x3f, 0xfd, 0x40, 0x3f, 0xfd};
    const Fo2TriangleBlock blocks[] = {
        {3u << 6, 2u | 5u << 7}, {8u << 9 | 5u << 6, 5u | 5u << 7 | 3u << 13},
    };
    memset(out, 0xee, sizeof out);
    expect(fo2_unpack_triangle_blocks(out, blocks, 2, mesh, base, 4) == 4, "limit across blocks");
    expect_triangle(&out[0], 5, 7, 2, base + 2, base + 4, base + 8, "first block");
    expect_triangle(&out[3], 5, 0, 1, base + 6 + 62, base + 6 + 18, base + 6 + 126, "second block");
    expect(fo2_unpack_triangle_block(out, &blocks[1], mesh, base, 9) == 5, "one block");
    expect(fo2_unpack_triangle_blocks(out, blocks, 2, mesh, base, 0) == 0, "no limit");

    /* The table follows the format numbers. */
    expect(fo2_triangle_formats[0] == fo2_triangles_wide_each &&
           fo2_triangle_formats[5] == fo2_triangles_5bit, "format table");
    return 0;
}

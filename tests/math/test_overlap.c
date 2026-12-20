#include "physics/overlap.h"

#include <assert.h>
#include <math.h>
#include <string.h>

static const float identity[16] = {
    1, 0, 0, 0,
    0, 1, 0, 0,
    0, 0, 1, 0,
    0, 0, 0, 1
};

static void check_pair(const float a[6], const float pose[16], const float b[6], bool expected)
{
    assert(fo2_oriented_boxes_overlap(a, pose, b, identity) == expected);
    assert(fo2_oriented_boxes_overlap(b, identity, a, pose) == expected);
}

static void test_faces(void)
{
    const float cube[6] = {0, 0, 0, 1, 1, 1};
    float shifted[6] = {0, 0, 0, 1, 1, 1};
    check_pair(cube, identity, shifted, true);
    for (int i = 0; i < 3; ++i) {
        shifted[i] = 2.0f;
        check_pair(cube, identity, shifted, true);
        shifted[i] = nextafterf(2.0f, 3.0f);
        check_pair(cube, identity, shifted, true); /* within expansion */
        shifted[i] = 2.00001f;
        check_pair(cube, identity, shifted, false);
        shifted[i] = 0;
    }

    /* A's local X offset becomes world Y under a quarter turn. */
    const float quarter[16] = {
         0, 1, 0, 0,
        -1, 0, 0, 0,
         0, 0, 1, 0,
         0,-4, 0, 1
    };
    const float point[6] = {4, 0, 0, 0, 0, 0};
    check_pair(point, quarter, cube, true);
    check_pair(point, identity, cube, false);
}

static void test_skew_edges(void)
{
    /* Two long thin boxes. The offset (0, 0.5, -0.5) separates the
     * long edges along their cross product while all six face tests pass.
     * Cycle the coordinates to exercise all nine edge pairs. */
    const float rows[3][3] = {{1,2,2}, {2,1,-2}, {-2,2,-1}};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            float pose[16];
            memcpy(pose, identity, sizeof pose);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    pose[4*((r+i)%3) + (c+j)%3] = rows[r][c] / 3.0f;
            float a[6] = {0,0,0, 0.1f,0.1f,0.1f};
            float b[6] = {0,0,0, 0.1f,0.1f,0.1f};
            a[3+i] = b[3+j] = 3;
            check_pair(a, pose, b, true);
            pose[12 + (j+1)%3] = 0.5f;
            pose[12 + (j+2)%3] = -0.5f;
            check_pair(a, pose, b, false);
        }
    }
}

/* Cells 0..2 of 2 m on each axis span 0..4 m: doubled center 4, size 4.
 * A box of half size 1 (doubled 2), not rotated. */
static void test_cell_box(void)
{
    static const int32_t first[3] = {0, 0, 0}, last[3] = {2, 2, 2};
    static const float cell[3] = {2, 2, 2};
    float frame[16], reach[16];
    memcpy(frame, identity, sizeof frame);
    memcpy(reach, identity, sizeof reach);
    reach[12] = reach[13] = reach[14] = 2;
    Fo2CellBoxAxes t;

    /* Centered on the block: offset 0, reach 4 + 2 on every axis. */
    frame[12] = frame[13] = frame[14] = 4;
    assert(fo2_cell_box_within_axes(first, last, cell, frame, reach, &t));
    assert(t.twice_center[0] == 4 && t.size[1] == 4 && t.reach[2] == 6 && t.margin[0] == 6);

    /* Touching: a doubled offset of exactly 6 still counts. */
    frame[12] = 10;
    assert(fo2_cell_box_within_axes(first, last, cell, frame, reach, &t) && t.margin[0] == 0);
    frame[12] = 10.5f;
    assert(!fo2_cell_box_within_axes(first, last, cell, frame, reach, &t));

    /* Turned 90 degrees about y: the offset along x shows up on z. */
    memset(frame, 0, sizeof frame);
    frame[2] = 1;
    frame[5] = 1;
    frame[8] = -1;
    frame[12] = 11;
    frame[13] = frame[14] = 4;
    assert(!fo2_cell_box_within_axes(first, last, cell, frame, reach, &t));
    assert(t.rotated[2] == 7 && t.margin[2] == -1);
}

/* A box of half size 1 at (10, 0, 0), not rotated: world bounds 9..11 and
 * -1..1, and the matrix into its frame moves by -10 along x. */
static void test_triangle_box(void)
{
    const float lo[3] = {9, -1, -1}, hi[3] = {11, 1, 1}, half[3] = {1, 1, 1};
    float to_box[16];
    memcpy(to_box, identity, sizeof to_box);
    to_box[12] = -10;
    Fo2TriangleBoxTerms t;

    /* A triangle through the box. */
    const float through[12] = {9.5f, -5, 0, 0, 10.5f, 5, 0, 0, 10, 0, 3, 0};
    assert(fo2_triangle_may_touch_box(through, lo, hi, to_box, half, &t));
    assert(t.axes == 6 && t.low[0] == 9.5f && t.high[1] == 5);
    assert(t.in_box[0][0] == -0.5f && t.low[3] == -0.5f && t.high[3] == 0.5f);

    /* Beside the box on x: the world bounds already fail. */
    const float beside[12] = {12, 0, 0, 0, 13, 1, 0, 0, 12, 0, 1, 0};
    assert(!fo2_triangle_may_touch_box(beside, lo, hi, to_box, half, &t) && t.axes == 1);

    /* Touching a face counts. */
    const float touching[12] = {11, 0, 0, 0, 12, 1, 0, 0, 12, 0, 1, 0};
    assert(fo2_triangle_may_touch_box(touching, lo, hi, to_box, half, &t));

    /* A triangle across the corner region: its bounds overlap the box on
     * every axis, yet it misses. Without the triangle's own axes the test
     * still says it may touch. */
    const float corner[12] = {10.9f, 2, 0, 0, 13, -0.5f, 0, 0, 12, 1.5f, 0, 0};
    assert(fo2_triangle_may_touch_box(corner, lo, hi, to_box, half, &t));
}

int main(void)
{
    test_triangle_box();
    test_faces();
    test_skew_edges();
    test_cell_box();
    return 0;
}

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

int main(void)
{
    test_faces();
    test_skew_edges();
    return 0;
}

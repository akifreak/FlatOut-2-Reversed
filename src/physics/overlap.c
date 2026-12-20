#include "physics/overlap.h"

#include "math/transform.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

/* The game rounds both projections to floats and then compares their bits
 * as signed integers. Only the center distance has its sign bit cleared. */
static bool separated(Fo2BoxProjections *projections, float distance, float radius)
{
    projections->distance[projections->tested++ % 3] = distance;
    projections->radius = radius;
    int32_t d, r;
    memcpy(&d, &distance, sizeof d);
    memcpy(&r, &radius, sizeof r);
    return (d & INT32_MAX) > r;
}

/* 0x0056D830. Separating axis test in B's frame. The rows of the relative
 * transform are A's axes expressed in B's coordinates. */
bool fo2_oriented_boxes_overlap(const float a[6], const float transform_a[16],
                                const float b[6], const float transform_b[16])
{
    float relative[16];
    fo2_relative_transform(relative, transform_a, transform_b);
    Fo2BoxProjections projections;
    return fo2_test_box_axes(a, b, relative, &projections);
}

bool fo2_test_box_axes(const float a[6], const float b[6], const float relative[16],
                       Fo2BoxProjections *projections)
{
    projections->tested = 0;
    const float *half_a = a + 3, *half_b = b + 3;
    double rotation[3][3], magnitude[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            rotation[i][j] = relative[4*i + j];
            /* The small expansion stabilizes nearly parallel axes. */
            projections->magnitude[i][j] = (float)(fabs(rotation[i][j]) + 1e-6f);
            magnitude[i][j] = projections->magnitude[i][j];
        }
    }

    /* B's face normals. Retain the rounded displacement for the other tests. */
    float *delta = projections->delta;
    for (int j = 0; j < 3; ++j) {
        delta[j] = (float)(rotation[0][j] * a[0] + rotation[2][j] * a[2] +
                           rotation[1][j] * a[1] + relative[12+j] - b[j]);
        const double radius = magnitude[0][j] * half_a[0] + magnitude[2][j] * half_a[2] +
                              magnitude[1][j] * half_a[1] + half_b[j];
        if (separated(projections, delta[j], (float)radius))
            return false;
    }

    /* A's face normals. */
    for (int i = 0; i < 3; ++i) {
        const double distance = rotation[i][2] * delta[2] + rotation[i][1] * delta[1] +
                                rotation[i][0] * delta[0];
        const double radius = magnitude[i][1] * half_b[1] + magnitude[i][2] * half_b[2] +
                              magnitude[i][0] * half_b[0] + half_a[i];
        if (separated(projections, (float)distance, (float)radius))
            return false;
    }

    /* Nine edge pairs. The axis A[i] cross B[j] is perpendicular to both
     * edges, so only two half extents per box contribute to the radius. */
    static const int other[3][2] = {{1,2}, {0,2}, {0,1}};
    for (int j = 0; j < 3; ++j) {
        const int u = (j + 1) % 3, v = (j + 2) % 3;
        for (int i = 0; i < 3; ++i) {
            const int p = other[i][0], q = other[i][1];
            const double distance = rotation[i][u] * delta[v] - rotation[i][v] * delta[u];
            const double ap = magnitude[q][j] * half_a[p];
            const double aq = magnitude[p][j] * half_a[q];
            const double bu = magnitude[i][v] * half_b[u];
            const double bv = magnitude[i][u] * half_b[v];
            /* The three unrolled groups use different addition orders. */
            const double radius = j == 0 ? ap + bu + aq + bv :
                                  j == 1 ? ap + aq + bv + bu :
                                           ap + aq + bu + bv;
            if (separated(projections, (float)distance, (float)radius))
                return false;
        }
    }
    return true;
}

/* Row vector times the 3x3 part, summed in the x87's order. */
static void turn(float out[3], const float v[3], const float m[16])
{
    for (int j = 0; j < 3; ++j)
        out[j] = (float)((double)v[0] * m[j] + (double)v[1] * m[4 + j] + (double)v[2] * m[8 + j]);
}

bool fo2_cell_box_within_axes(const int32_t first[3], const int32_t last[3], const float cell_size[3],
                              const float frame[16], const float reach_frame[16],
                              Fo2CellBoxAxes *axes)
{
    Fo2CellBoxAxes t;
    const float *s = cell_size;

    /* The corners in metres. The x87 keeps the first corner's x and y and
     * the last corner's x in double. */
    const double a0 = (double)first[0] * s[0], a1 = (double)first[1] * s[1];
    const float a2 = (float)((double)first[2] * s[2]);
    const double b0 = (double)last[0] * s[0];
    const float b1 = (float)((double)last[1] * s[1]), b2 = (float)((double)last[2] * s[2]);
    t.twice_center[0] = (float)(b0 + a0);
    t.twice_center[1] = (float)(b1 + a1);
    t.twice_center[2] = (float)((double)b2 + a2);
    t.size[0] = (float)(b0 - a0);
    t.size[1] = (float)(b1 - a1);
    t.size[2] = (float)((double)b2 - a2);
    for (int i = 0; i < 3; ++i)
        t.offset[i] = frame[12 + i] - t.twice_center[i];

    turn(t.rotated, t.offset, frame);
    for (int j = 0; j < 3; ++j)
        t.reach[j] = (float)((double)t.size[0] * reach_frame[j] + (double)t.size[1] * reach_frame[4 + j] +
                             (double)t.size[2] * reach_frame[8 + j] + reach_frame[12 + j]);

    /* Only the first margin is compared before it is rounded; rounding
     * keeps the sign, so the floats decide the same way. */
    for (int i = 0; i < 3; ++i)
        t.margin[i] = t.reach[i] - fabsf(t.rotated[i]);
    if (axes)
        *axes = t;
    return !(t.margin[0] < 0) && !(t.margin[1] < 0) && !(t.margin[2] < 0);
}

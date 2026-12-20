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

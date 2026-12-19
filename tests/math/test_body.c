#include "physics/body.h"

#include <assert.h>
#include <math.h>
#include <string.h>

/* A quarter turn around Z followed by a translation. */
static const float body_a[16] = {
     0, 1, 0, 0,
    -1, 0, 0, 0,
     0, 0, 1, 0,
    10, 4, 2, 1
};
static const float body_b[16] = {
    1, 0, 0, 0,
    0, 1, 0, 0,
    0, 0, 1, 0,
    5, 6, 7, 1
};

static void test_anchors(void)
{
    const float point[3] = {13, 9, 8};
    float anchors[8] = {0, 0, 0, 17, 0, 0, 0, 19};
    fo2_joint_local_anchors(anchors, body_a, body_b, point);
    const float expected[8] = {5, -3, 6, 17, 8, 3, 1, 19};
    assert(memcmp(anchors, expected, sizeof anchors) == 0);

    fo2_joint_local_anchors(anchors, NULL, body_b, point);
    assert(memcmp(anchors, expected, sizeof anchors) == 0);

    /* With overlapping input, the world anchor still uses the original point. */
    memcpy(anchors, point, sizeof point);
    fo2_joint_local_anchors(anchors, body_a, NULL, anchors);
    assert(memcmp(anchors, expected, 4 * sizeof(float)) == 0);
    assert(memcmp(anchors + 4, point, sizeof point) == 0 && anchors[7] == 0);
}

static void test_axes(void)
{
    const float axis[3] = {3, 4, 0};
    float a[3], b[3];
    fo2_joint_local_axes(a, b, body_a, body_b, axis);
    assert(a[0] == 0.8f && a[1] == -0.6f && a[2] == 0);
    assert(b[0] == 0.6f && b[1] == 0.8f && b[2] == 0);
    fo2_joint_local_axes(NULL, b, body_a, NULL, axis);
    assert(memcmp(b, axis, sizeof axis) == 0);
    fo2_joint_local_axes(b, NULL, body_a, NULL, axis);
    assert(memcmp(b, a, sizeof a) == 0);
}

static void test_angles(void)
{
    const float positive[3] = {0, 0, 1}, negative[3] = {0, 0, -1};
    const float quarter[4] = {0, 0, 1, 1};
    const double pi = acos(-1.0);
    const double turn = 0x1.921fb6p+2f;
    assert(fabs(fo2_joint_axis_angle(quarter, positive) + pi/2) < 1e-14);
    assert(fabs(fo2_joint_axis_angle(quarter, negative) - (turn - 1.5*pi)) < 1e-14);

    /* An exact half turn stays on the negative side of the wrap. */
    assert(fo2_joint_axis_angle((float[]){0,0,1,0}, positive) == -pi);
    assert(signbit(fo2_joint_axis_angle((float[]){0,0,0,1}, positive)));
}

int main(void)
{
    test_anchors();
    test_axes();
    test_angles();
    return 0;
}

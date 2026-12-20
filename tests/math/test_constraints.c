#include "physics/constraints.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>

static void check_plane(const float normal[3])
{
    float p[3], q[3];
    fo2_plane_space(p, q, normal);
    float length = 0, dot = 0;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        length += p[i] * p[i];
        dot += p[i] * normal[i];
        assert(fabsf(q[i] - (normal[j]*p[k] - normal[k]*p[j])) < 1e-6f);
    }
    assert(fabsf(dot) < 1e-6f);
    assert(fabsf(length - 1.0f) < 1e-5f);
}

static void check_row_count(void)
{
    Fo2Hinge hinge = {0};
    fo2_hinge_init(&hinge, 0);
    hinge.pose.axis_a[2] = 1;
    hinge.pose.relative_rotation[3] = 1;
    hinge.motor.lower = -1;
    hinge.motor.upper = 1;
    const float identity[4] = {0, 0, 0, 1};
    Fo2RowCount rows = fo2_hinge_row_count(&hinge, identity, identity);
    assert(rows.total == 5 && rows.unbounded == 5 && hinge.angle == 0);

    /* A quarter turn relative to the world engages the upper stop. */
    const float s = 0x1.6a09e6p-1f;
    const Fo2HingeMeasurement measurement = fo2_measure_hinge(&hinge, (float[]){0,0,s,s}, NULL);
    rows = measurement.rows;
    assert(hinge.angle == (float)measurement.angle);
    assert(measurement.delta[2] == -s && measurement.delta[3] == s);
    assert(fabsf(hinge.angle - 1.5707963f) < 1e-6f);
    assert(hinge.motor.active_limit == FO2_LIMIT_UPPER && rows.total == 6);

    hinge.motor.max_force = 3;
    rows = fo2_hinge_row_count(&hinge, identity, NULL);
    assert(hinge.motor.active_limit == FO2_LIMIT_FREE && rows.total == 6);
}

static void check_rows(void)
{
    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    Fo2Hinge hinge = {0};
    fo2_hinge_init(&hinge, 0);
    hinge.pose.anchors[0] = 1;
    hinge.pose.anchors[5] = 2;
    hinge.pose.axis_a[2] = 1;
    hinge.pose.axis_b[0] = 1;
    hinge.motor.max_force = 3;
    hinge.motor.target_velocity = 2;

    Fo2ConstraintRow first[6] = {0}, second[6] = {0};
    float rhs[6] = {0}, cfm[6] = {0}, lo[6] = {0}, hi[6] = {0};
    Fo2JointRows rows = {
        .fps = 60, .first = first, .second = second,
        .rhs = rhs, .cfm = cfm, .lo = lo, .hi = hi
    };
    Fo2MotorBody a = {0}, b = {0};
    fo2_hinge_constraints(&rows, &hinge, identity, identity, &a, &b);

    /* Offset from (1,0,0) to (0,2,0), corrected by 35% per step. */
    assert(rhs[0] == -21 && rhs[1] == 42 && rhs[2] == 0);
    assert(first[1].linear[1] == 1 && second[1].linear[1] == -1);
    assert(first[1].angular[2] == 1 && second[0].angular[2] == 2);

    /* Z cross X points along Y. The first transverse row points along -Y. */
    assert(rows.erp == 0.2f && fabsf(rhs[3] + 12) < 1e-4f && rhs[4] == 0);
    assert(first[3].angular[1] == -second[3].angular[1]);
    assert(first[5].angular[2] == 1 && second[5].angular[2] == -1);
    assert(rhs[5] == 2 && lo[5] == -3 && hi[5] == 3);
}

int main(void)
{
    check_plane((float[]){0, 0.6f, 0.8f});
    check_plane((float[]){0.8f, 0.6f, 0});
    check_row_count();
    check_rows();
    return 0;
}

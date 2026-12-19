#include "physics/hinge.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>

static void check_limits(void)
{
    Fo2Hinge hinge = {.pose.axis_a = {0, 0, 1, 0}};
    fo2_hinge_init(&hinge, 0x123400);
    assert(hinge.joint.type == 2 && hinge.pose.axis_a[2] == 1);
    for (int i = 0; i < 2; ++i) {
        assert(hinge.joint.links[i].joint_address == 0x123400);
        assert(hinge.joint.links[i].body_address == 0);
    }

    Fo2LimitMotor *motor = &hinge.motor;
    assert(motor->lower == -INFINITY && motor->upper == INFINITY);
    assert(!fo2_limit_motor_test(motor, 100));
    motor->lower = -1;
    motor->upper = 1;
    assert(fo2_limit_motor_test(motor, -1.5f));
    assert(motor->active_limit == FO2_LIMIT_LOWER && motor->error == -0.5f);
    assert(!fo2_limit_motor_test(motor, 0));
    assert(motor->active_limit == FO2_LIMIT_FREE && motor->error == -0.5f);
    assert(fo2_limit_motor_test(motor, 1));
    assert(motor->active_limit == FO2_LIMIT_UPPER && motor->error == 0);
    motor->lower = 1;
    assert(fo2_limit_motor_test(motor, 1));
    assert(motor->active_limit == FO2_LIMIT_LOWER);
}

static void check_pose(void)
{
    /* A is rotated 90 degrees about Z and translated. B is unrotated. */
    const float a[16] = {0,1,0,0, -1,0,0,0, 0,0,1,0, 1,2,3,1};
    const float b[16] = {1,0,0,0,  0,1,0,0, 0,0,1,0, 0,0,0,1};
    Fo2HingePose pose = {.axis_a = {0,0,0,7}, .axis_b = {0,0,0,8}};
    fo2_hinge_set_anchor(&pose, a, b, (float[]){2,4,6});
    assert(pose.anchors[0] == 2 && pose.anchors[1] == -1 && pose.anchors[2] == 3);
    assert(pose.anchors[4] == 2 && pose.anchors[5] == 4 && pose.anchors[6] == 6);
    fo2_hinge_set_axis(&pose, a, b, (float[]){3,4,0});
    assert(pose.axis_a[0] == 0.8f && pose.axis_a[1] == -0.6f && pose.axis_a[3] == 7);
    assert(pose.axis_b[0] == 0.6f && pose.axis_b[1] == 0.8f && pose.axis_b[3] == 8);
    fo2_hinge_set_axis(&pose, a, NULL, (float[]){0,0,4});
    assert(pose.axis_b[2] == 1 && pose.axis_b[3] == 0);

    /* Two half turns distinguish conjugate(A) * B from B * conjugate(A). */
    const float qx[4] = {1,0,0,0}, qy[4] = {0,1,0,0};
    fo2_hinge_store_relative_rotation(&pose, qx, qy);
    assert(pose.relative_rotation[2] == -1 && pose.relative_rotation[3] == 0);
    fo2_hinge_store_relative_rotation(&pose, qx, NULL);
    assert(pose.relative_rotation[0] == -1 && pose.relative_rotation[2] == 0);
    fo2_hinge_store_relative_rotation(&pose, NULL, qy);
    assert(pose.relative_rotation[0] == -1);
}

int main(void)
{
    check_limits();
    check_pose();
    return 0;
}

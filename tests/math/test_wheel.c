#include "vehicle/wheel.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

static void check_rotation(void)
{
    Fo2Wheel wheel = {.tilt_factor = 1.0f};
    float local[16] = {0};
    local[12] = 4;
    local[13] = -3;
    local[14] = 2;
    local[15] = 1;
    wheel.spin_angle = 0x1.921fb6p+0f;
    fo2_wheel_update_rotation(&wheel, local);
    assert(local[0] == 1 && fabsf(local[5]) < 1e-6f);
    assert(local[6] == 1 && local[9] == -1);
    assert(local[12] == 4 && local[13] == -3 && local[14] == 2 && local[15] == 1);

    /* A missing render node still leaves the two rotations available. */
    const Fo2WheelRotation matrices = fo2_wheel_update_rotation(&wheel, NULL);
    assert(matrices.tilt[0] == 1 && matrices.spin[6] == 1);
    float before[16];
    memcpy(before, local, sizeof before);
    wheel.detached = 1;
    wheel.spin_angle = 0;
    fo2_wheel_update_rotation(&wheel, local);
    assert(memcmp(before, local, sizeof before) == 0);
}

int main(void)
{
    Fo2Wheel wheel = {0};
    fo2_wheel_setup(&wheel, 16, 2, 0.5f);
    assert(wheel.mass == 16 && wheel.body.mass == 16);
    assert(wheel.body.inverse_mass == 0.0625f && wheel.inverse_moment_of_inertia == 0.5f);
    assert(wheel.inverse_radius == 2 && wheel.inertia.diagonal[0] == 0.15625f);

    wheel.body.force[0] = 23;
    wheel.body.force[1] = 10;
    wheel.body.force[2] = -7;
    fo2_wheel_apply_gravity(&wheel);
    assert(wheel.body.force[0] == 23 && wheel.body.force[2] == -7);
    assert(wheel.body.force[1] == 10 - 16 * 9.81f);

    wheel.spin_angle = 2;
    wheel.angular_speed = 3;
    fo2_wheel_reset(&wheel);
    assert(wheel.spin_angle == 0 && wheel.angular_speed == 0);
    assert(wheel.mass == 16 && wheel.radius == 0.5f);
    check_rotation();
    return 0;
}

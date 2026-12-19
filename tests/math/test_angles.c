#include "math/matrix.h"
#include "math/transform.h"

#include <assert.h>
#include <math.h>

static void check_matrix(const float actual[16], const float expected[16])
{
    for (int i = 0; i < 16; ++i)
        assert(fabsf(actual[i] - expected[i]) < 1e-6f);
}

static void test_axis_angle(void)
{
    /* A third turn around the space diagonal sends X to Z, Y to X and Z to Y. */
    const float a = 1.0f / sqrtf(3.0f);
    float out[16];
    fo2_axis_angle_to_matrix(out, (float[]){a, a, a}, 2.0943951f);
    check_matrix(out, (float[]){0,0,1,0, 1,0,0,0, 0,1,0,0, 0,0,0,1});

    /* Passing a nonunit axis exposes accidental normalization. */
    fo2_axis_angle_to_matrix(out, (float[]){0, 0, 2}, 1.5707963f);
    check_matrix(out, (float[]){0,-2,0,0, 2,0,0,0, 0,0,4,0, 0,0,0,1});
}

static void test_relative_transform(void)
{
    /* A reference frame rotated 90 degrees about Z and translated.
     * The world displacement (-3,2,4) becomes (2,3,4) in this frame. */
    const float frame[16] = {0,1,0,0, -1,0,0,0, 0,0,1,0, 10,20,30,1};
    const float world[16] = {-1,0,0,0, 0,-1,0,0, 0,0,1,0, 7,22,34,1};
    float out[16];
    fo2_relative_transform(out, world, frame);
    check_matrix(out, (float[]){0,1,0,0, -1,0,0,0, 0,0,1,0, 2,3,4,1});
    fo2_multiply_affine_in_place(out, frame);
    check_matrix(out, world);
}

static void test_products(void)
{
    /* The full product uses the perspective column. The in-place affine
     * product leaves it untouched and applies translation only to row 3. */
    float left[16] = {1,0,0,2, 0,1,0,3, 0,0,1,4, 1,2,3,5};
    const float right[16] = {1,0,0,1, 0,1,0,0, 0,0,1,0, 10,0,0,1};
    float out[16];
    fo2_multiply_matrix(out, left, right);
    check_matrix(out, (float[]){21,0,0,3, 30,1,0,3, 40,0,1,4, 51,2,3,6});
    fo2_multiply_affine_in_place(left, right);
    check_matrix(left, (float[]){1,0,0,2, 0,1,0,3, 0,0,1,4, 11,2,3,5});
}

int main(void)
{
    test_axis_angle();
    test_relative_transform();
    test_products();
    return 0;
}

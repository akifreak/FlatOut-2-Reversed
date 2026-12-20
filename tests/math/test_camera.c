#include "camera/path.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>

static void point(float out[3], const float (*keys)[3], uint32_t count, uint32_t index, float t)
{
    fo2_path_point(out, keys, count, index, t);
}

static void assert_near(const float a[3], float x, float y, float z)
{
    assert(fabsf(a[0] - x) < 1e-5f && fabsf(a[1] - y) < 1e-5f && fabsf(a[2] - z) < 1e-5f);
}

/* The curve passes through its keys. */
static void test_interpolates_keys(void)
{
    const float keys[4][3] = {{0, 0, 0}, {1, 2, 0}, {3, 2, -1}, {4, 0, 5}};
    float out[3];
    for (uint32_t i = 0; i + 1 < 4; ++i) {
        point(out, keys, 4, i, 0);
        assert_near(out, keys[i][0], keys[i][1], keys[i][2]);
        point(out, keys, 4, i, 1);
        assert_near(out, keys[i + 1][0], keys[i + 1][1], keys[i + 1][2]);
    }
}

/* Evenly spaced keys on a line give uniform motion, also in the end
 * segments, where the missing neighbours are mirrored. */
static void test_straight_line(void)
{
    const float keys[3][3] = {{0, 0, 0}, {2, -2, 4}, {4, -4, 8}};
    float out[3];
    point(out, keys, 3, 0, 0.25f);
    assert_near(out, 0.5f, -0.5f, 1);
    point(out, keys, 3, 1, 0.75f);
    assert_near(out, 3.5f, -3.5f, 7);
}

/* The last key, or the only one, is returned as it is. */
static void test_last_key(void)
{
    const float keys[2][3] = {{1, 2, 3}, {-4, 5.5f, 0.125f}};
    float out[3];
    point(out, keys, 2, 1, 0.5f);
    assert(out[0] == -4 && out[1] == 5.5f && out[2] == 0.125f);
    point(out, keys, 1, 0, 0.5f);
    assert(out[0] == 1 && out[1] == 2 && out[2] == 3);
}

/* Half way through a segment with neighbours on both sides the standard
 * Catmull-Rom weights are -1/16, 9/16, 9/16, -1/16. */
static void test_midpoint(void)
{
    const float keys[4][3] = {{0, 16, 0}, {0, 0, 0}, {16, 0, 0}, {16, 16, 0}};
    float out[3];
    const Fo2PathTerms terms = fo2_path_point(out, keys, 4, 1, 0.5f);
    assert(terms.segment.has_before && terms.segment.has_next && terms.segment.has_after);
    assert_near(out, 8, -2, 0);
}

/* Field of view: degrees in, radians out, constant keys stay constant. */
static void test_fov(void)
{
    const float flat[3] = {60, 60, 60};
    for (uint32_t i = 0; i < 3; ++i)
        assert(fabs(fo2_path_fov(flat, 3, i, 0.3f, NULL) - 1.0471975511965976) < 1e-6);
    const float rising[2] = {45, 90};
    Fo2PathFovTerms terms;
    assert(fabs(fo2_path_fov(rising, 2, 0, 0.5f, &terms) - 1.1780972450961724) < 1e-6);
    assert(!terms.has_before && terms.has_next && !terms.has_after);
    assert(fo2_path_fov(rising, 2, 1, 0.5f, NULL) == (double)90 * (float)(3.14159265358979323846 / 180));
}

/* With the identity as frame the in-frame curve is the plain one; a
 * translation moves every key, so it moves the curve too. */
static void test_frames(void)
{
    const float keys[3][3] = {{0, 1, 2}, {4, -1, 3}, {5, 5, -5}};
    float frame[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float plain[3], moved[3], sum[3];
    for (uint32_t i = 0; i < 3; ++i) {
        fo2_path_point(plain, keys, 3, i, 0.375f);
        fo2_path_point_in_frame(moved, keys, 3, i, 0.375f, frame);
        assert(plain[0] == moved[0] && plain[1] == moved[1] && plain[2] == moved[2]);
    }
    frame[12] = 10;
    frame[13] = -20;
    frame[14] = 0.5f;
    fo2_path_point(plain, keys, 3, 1, 0.375f);
    fo2_path_point_in_frame(moved, keys, 3, 1, 0.375f, frame);
    assert_near(moved, plain[0] + 10, plain[1] - 20, plain[2] + 0.5f);

    /* A quarter turn about Z: X becomes Y, Y becomes -X. */
    const float turn[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1};
    fo2_path_key_in_frame(moved, keys[1], turn);
    assert_near(moved, 2, 6, 6);
    const float origin[3] = {1, 1, 1};
    fo2_path_offset_key_in_frame(moved, sum, keys[1], origin, turn);
    assert(sum[0] == 5 && sum[1] == 0 && sum[2] == 4);
    assert_near(moved, 1, 7, 7);
}

int main(void)
{
    test_frames();
    test_fov();
    test_interpolates_keys();
    test_straight_line();
    test_last_key();
    test_midpoint();
    return 0;
}

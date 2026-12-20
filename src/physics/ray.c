#include "physics/ray.h"

#include <math.h>
#include <string.h>

/* Do the ray's direction and the origin's offset from the box share a sign?
 * Then the ray moves away from that slab. */
static bool same_sign(float a, float b)
{
    uint32_t x, y;
    memcpy(&x, &a, sizeof x);
    memcpy(&y, &b, sizeof y);
    return (int32_t)(x ^ y) >= 0;
}

/* The slab test of Kay and Kajiya, as in Woo's "Fast Ray-Box Intersection":
 * the slab farthest from the origin decides where the ray enters the box,
 * then the entry point must lie within the other two slabs. */
bool fo2_ray_hits_cell_box(const int32_t first[3], const int32_t last[3], const float cell_size[3],
                           const float origin[3], const float direction[3],
                           const float inverse_abs_direction[3], Fo2RayBoxTerms *terms)
{
    Fo2RayBoxTerms t;
    const float *s = cell_size, *inv = inverse_abs_direction, *dir = direction;

    /* The box from (first - 1) to (last + 1) cells. The x87 keeps the low
     * corner's x and y and several sums in double; the C does the same. */
    const double low0 = (double)(first[0] - 1), low1 = (double)(first[1] - 1);
    const float low2 = (float)(first[2] - 1);
    const float high[3] = {(float)(last[0] + 1), (float)(last[1] + 1), (float)(last[2] + 1)};
    const float low_x = (float)(s[0] * low0);
    const double low_y = s[1] * low1, low_z = (double)s[2] * low2;
    const double high_x = (double)s[0] * high[0], high_y = (double)s[1] * high[1];
    const float high_z = (float)((double)s[2] * high[2]);

    t.twice_center_x = (float)(high_x + low_x);
    const double center_x = t.twice_center_x * 0.5;
    t.center_y = (float)((float)(high_y + low_y) * 0.5);
    t.center_z = (float)((float)(high_z + low_z) * 0.5);
    t.half_size[0] = (float)((float)(high_x - low_x) * 0.5);
    t.half_size[1] = (float)((float)(high_y - low_y) * 0.5);
    t.half_size[2] = (float)((high_z - low_z) * 0.5);
    t.offset[0] = (float)(origin[0] - center_x);
    t.offset[1] = origin[1] - t.center_y;
    t.offset[2] = origin[2] - t.center_z;
    const float *d = t.offset, *e = t.half_size;

    t.distance = 0;
    t.inside = 1;
    t.y_slab = 0;
    t.z_tested = 0;
    bool hit = false;

    /* The x slab: outside it, the ray must point towards it. */
    t.last = fabsf(d[0]);
    if (t.last > e[0]) {
        t.inside = 0;
        if (same_sign(dir[0], d[0]))
            goto done;
        t.distance = (float)(((double)t.last - e[0]) * inv[0]);
    }

    /* The y slab: the later entry wins. */
    t.last = fabsf(d[1]);
    if (t.last > e[1]) {
        t.inside = 0;
        if (same_sign(dir[1], d[1]))
            goto done;
        const double entry = ((double)t.last - e[1]) * inv[1];
        if (entry > t.distance) {
            t.distance = (float)entry;
            t.y_slab = 1;
        }
    }

    t.last = fabsf(d[2]);
    if (t.last > e[2]) {
        t.z_tested = 1;
        if (same_sign(dir[2], d[2]))
            goto done;
        const double entry = ((double)t.last - e[2]) * inv[2];
        t.last = (float)entry;
        if (entry > t.distance) {
            /* The ray enters through the z slab: check x and y there. */
            hit = !(fabs((double)t.last * dir[0] + d[0]) > e[0]) &&
                  !(fabs((double)t.last * dir[1] + d[1]) > e[1]);
            goto done;
        }
    } else if (t.inside) {
        hit = true;
        goto done;
    }

    /* The ray enters through the x or y slab: check the other one and z. */
    if (t.y_slab ? fabs((double)t.distance * dir[0] + d[0]) > e[0]
                 : fabs((double)t.distance * dir[1] + d[1]) > e[1])
        goto done;
    hit = !(fabs((double)t.distance * dir[2] + d[2]) > e[2]);

done:
    if (terms)
        *terms = t;
    return hit;
}

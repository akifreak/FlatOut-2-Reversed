#include "physics/ray.h"

#include <assert.h>
#include <math.h>

static bool cast(const float origin[3], const float direction[3], Fo2RayBoxTerms *terms)
{
    /* Cells 0..3 of 2 m: the box spans -2..8 on every axis. */
    static const int32_t first[3] = {0, 0, 0}, last[3] = {3, 3, 3};
    static const float cell[3] = {2, 2, 2};
    float inverse[3];
    for (int i = 0; i < 3; ++i)
        inverse[i] = fabsf(direction[i]) > 1e-6f ? 1 / fabsf(direction[i]) : 1e9f;
    return fo2_ray_hits_cell_box(first, last, cell, origin, direction, inverse, terms);
}

int main(void)
{
    Fo2RayBoxTerms t;

    /* The box: center 3, half size 5. */
    assert(cast((const float[]){3, 3, 3}, (const float[]){1, 0, 0}, &t));
    assert(t.twice_center_x == 6 && t.center_y == 3 && t.half_size[2] == 5);
    assert(t.inside && t.distance == 0);

    /* From the left along +x: enters after 10 m through the x slab. */
    assert(cast((const float[]){-12, 3, 3}, (const float[]){1, 0, 0}, &t));
    assert(!t.inside && t.distance == 10 && !t.y_slab);

    /* The same ray pointing away misses. */
    assert(!cast((const float[]){-12, 3, 3}, (const float[]){-1, 0, 0}, &t));

    /* Diagonal from below: the y slab is farther and decides the entry. */
    assert(cast((const float[]){0, -6, 3}, (const float[]){0.6f, 0.8f, 0}, &t));
    assert(t.y_slab && t.distance == 5);

    /* Passing beside the box: inside the y slab at entry, outside z. */
    assert(!cast((const float[]){-12, 3, 20}, (const float[]){1, 0, 0}, &t));

    /* From above along -z, entering through the z slab. */
    assert(cast((const float[]){3, 3, 30}, (const float[]){0.1f, 0, -1}, &t));
    assert(t.z_tested && t.last == 22);
    assert(!cast((const float[]){3, 3, 30}, (const float[]){0.5f, 0, -1}, &t));
    return 0;
}

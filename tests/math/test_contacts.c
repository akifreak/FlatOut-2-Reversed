#include "physics/contacts.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>

int main(void)
{
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const float box[6] = {0, 0, 0, 1, 1, 1};
    float other[6] = {0, -1.5f, 0, 1, 1, 1};
    Fo2ContactAxis axis = fo2_box_contact_axis(box, identity, other, identity);
    assert(axis.code == 2 && axis.depth == .5f && axis.normal[1] == -1);
    other[1] = 2;
    axis = fo2_box_contact_axis(box, identity, other, identity);
    assert(axis.code == 2 && axis.depth == 0 && axis.normal[1] == 1);
    other[1] = nextafterf(2, INFINITY);
    assert(fo2_box_contact_axis(box, identity, other, identity).code == 0);

    const float half[2] = {1, 1};
    float out[16];
    /* Four passes rotate the starting vertex four times. */
    const float inner[8] = {0, 0, .5f, 0, .5f, .5f, 0, .5f};
    assert(fo2_clip_quad(half, inner, out, NULL) == 4);
    for (int i = 0; i < 8; ++i)
        assert(out[i] == inner[i]);

    const float tangent[8] = {1, 0, 2, 0, 2, 1, 1, 1};
    assert(fo2_clip_quad(half, tangent, out, NULL) == 0);

    const float diamond[8] = {0, 1.5f, 1.5f, 0, 0, -1.5f, -1.5f, 0};
    assert(fo2_clip_quad(half, diamond, out, NULL) == 8);
    for (int i = 0; i < 16; i += 2) {
        const float x = fabsf(out[i]), y = fabsf(out[i + 1]);
        assert((x == 1 && y == .5f) || (x == .5f && y == 1));
    }

    Fo2CullTerms t;
    int kept[8];

    /* A single point is kept as index 0. */
    const float one[2] = {5, 5};
    fo2_cull_points(1, one, 1, 0, kept, &t);
    assert(kept[0] == 0);

    /* A square around (1, 1): the centroid lies in the middle, and keeping
     * two from corner 0 takes the opposite corner. */
    const float square[8] = {2, 2, 0, 2, 0, 0, 2, 0};
    fo2_cull_points(4, square, 2, 0, kept, &t);
    assert(t.centroid_x == 1);
    assert(kept[0] == 0 && kept[1] == 2);
    assert(fabsf(t.angle[0] - 0.785398f) < 1e-5f && !t.available[0] && !t.available[2]);

    /* Keeping all four walks around the square in order. */
    fo2_cull_points(4, square, 4, 1, kept, &t);
    assert(kept[0] == 1 && kept[1] == 2 && kept[2] == 3 && kept[3] == 0);

    /* Eight points around a circle, keep four: every second one. */
    float circle[16];
    for (int i = 0; i < 8; ++i) {
        circle[2 * i] = 3 + cosf(0.1f + 0.785398f * (float)i);
        circle[2 * i + 1] = -1 + sinf(0.1f + 0.785398f * (float)i);
    }
    fo2_cull_points(8, circle, 4, 3, kept, &t);
    assert(kept[0] == 3 && kept[1] == 5 && kept[2] == 7 && kept[3] == 1);
    assert(fabsf(t.centroid_x - 3) < 1e-5f);

    /* Two points: the midpoint is the centroid. */
    const float pair[4] = {0, 0, 4, 2};
    fo2_cull_points(2, pair, 2, 1, kept, &t);
    assert(t.centroid_x == 2 && kept[0] == 1 && kept[1] == 0);
    return 0;
}

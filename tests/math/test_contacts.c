#include "physics/contacts.h"

#include <assert.h>
#include <math.h>

int main(void)
{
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

#ifndef FO2_PHYSICS_OVERLAP_H
#define FO2_PHYSICS_OVERLAP_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The separating-axis test can stop at any face or edge pair. Keep the
 * last projection on each axis and the radius that decided the result. */
typedef struct {
    float magnitude[3][3], delta[3], distance[3], radius;
    int tested;
} Fo2BoxProjections;

bool fo2_test_box_axes(const float a[6], const float b[6], const float relative[16],
                       Fo2BoxProjections *projections);

/* Bounds hold a local center followed by nonnegative half extents (XYZ).
 * Transforms are rigid, row-major, with translation at indices 12..14.
 * Touching boxes count as overlapping. */
bool fo2_oriented_boxes_overlap(const float a[6], const float transform_a[16],
                                const float b[6], const float transform_b[16]);

#ifdef __cplusplus
}
#endif

#endif

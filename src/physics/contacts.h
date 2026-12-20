#ifndef FO2_PHYSICS_CONTACTS_H
#define FO2_PHYSICS_CONTACTS_H

#ifdef __cplusplus
extern "C" {
#endif

enum { FO2_CULL_MAX_POINTS = 8 };

/* First stage of 0x00566C40. Each box holds a local center and half
 * extents. A zero code means separation, 1..6 select a face, and
 * 8 + 4*i + j selects edge axes i of A and j of B. */
typedef struct {
    int code;
    float normal[3], depth;
} Fo2ContactAxis;

Fo2ContactAxis fo2_box_contact_axis(const float a[6], const float ta[16],
                                    const float b[6], const float tb[16]);

typedef struct {
    float position[3], normal[3], depth;
} Fo2BoxContact;

/* 0x00566C40. Generate contacts in the order used by the game.
 * The caller requests at least one contact. */
int fo2_box_contacts(const float a[6], const float ta[16], const float b[6], const float tb[16],
                     int limit, Fo2BoxContact out[8]);

/* Part zero selects the whole box, parts one and two select the two
 * consecutive local bounds. Append at offset and return the count added. */
typedef int Fo2BoxPairTest(void *context, int part_a, int part_b, int offset, int limit);

/* 0x005691C0. Only a pair with exactly one split shape uses the parts. */
int fo2_collide_box_pair(int split_a, int split_b, int limit, Fo2BoxPairTest *test, void *context);

/* Intermediate writes needed by the guest adapter. */
typedef struct {
    float scratch[16];
    int scratch_count, output_count;
    int side, next_inside, remaining, crossing;
    float bound;
} Fo2ClipTerms;

/* 0x00566260. Clip four ordered xy pairs to a centered rectangle.
 * out holds up to eight pairs. Only the returned prefix is valid. */
int fo2_clip_quad(const float half[2], const float quad[8], float out[16], Fo2ClipTerms *terms);

/* Values the game leaves in its stack frame. */
typedef struct {
    float centroid_x;    /* the centroid's x; its y stays in an x87 register */
    float sum_y;         /* the area-weighted y sum before the last edge (n >= 3) */
    float angle[FO2_CULL_MAX_POINTS]; /* each point's angle around the centroid */
    int available[FO2_CULL_MAX_POINTS];
    float last;          /* the last value stored through the scratch slot */
    int has_last;
    int chosen;          /* the last index chosen, -1 when none was searched */
} Fo2CullTerms;

/* 0x00566840: ODE's cullPoints from the box-box collider. Of n contact points
 * (x, y pairs in the plane of the contact face, 1 <= n <= 8) keep m: point
 * i0 first, then the points whose angles around the polygon's centroid lie
 * closest to i0's angle plus whole steps of 2 pi / m. The indices go to
 * kept[0..m-1]. Unlike ODE, a single point is answered with index 0 at
 * once, and of two equally close points the later one wins. */
void fo2_cull_points(int n, const float *points, int m, int i0, int *kept, Fo2CullTerms *terms);

#ifdef __cplusplus
}
#endif

#endif

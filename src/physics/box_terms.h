#ifndef FO2_PHYSICS_BOX_TERMS_H
#define FO2_PHYSICS_BOX_TERMS_H

#include "physics/contacts.h"

/* Intermediates left in the collider's guest stack frame. The adapter
 * uses the tested counts to leave untouched slots alone on early exits. */
typedef struct {
    float center[2][3], delta[3], local[2][3], radius[3], rotation[16], magnitude[12];
    int faces, edges, winner;
    float best, threshold, distance, gap, cross[3], length;
} Fo2AxisTerms;

typedef struct {
    float dot, inverse, da, db, first[3], second[3], sum[3];
    double determinant;
} Fo2EdgeTerms;

typedef struct {
    int face, u, v, count, valid, slots;
    float normal[3], alignment[3], center[3], cx, cy, quad[8], half[2];
    float projection[4], last_du, points[8][3], depth[8], clipped[16];
    int kept[8];
    Fo2ClipTerms clip;
    Fo2CullTerms cull;
} Fo2FaceTerms;

typedef struct {
    Fo2AxisTerms axes;
    Fo2ContactAxis axis;
    union {
        Fo2EdgeTerms edge;
        Fo2FaceTerms face;
    };
} Fo2BoxTerms;

int fo2_box_contacts_with_terms(const float a[6], const float ta[16], const float b[6],
                                const float tb[16], int limit, Fo2BoxContact out[8], Fo2BoxTerms *t);

#endif

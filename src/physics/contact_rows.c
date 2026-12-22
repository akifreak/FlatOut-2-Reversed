#include "physics/contact_rows.h"

#include <math.h>

/* The x87 keeps the sums in double precision and rounds when it stores. A
 * product of two floats is exact in a double. */
static float cross_component(float p, float q, float r, float s)
{
    return (float)((double)p * q - (double)r * s);
}

/* offset x direction, as the original writes it. */
static void cross(float out[3], const float offset[3], const float direction[3])
{
    out[0] = cross_component(offset[1], direction[2], offset[2], direction[1]);
    out[1] = cross_component(offset[2], direction[0], offset[0], direction[2]);
    out[2] = cross_component(offset[0], direction[1], offset[1], direction[0]);
}

static void offset_from(float out[3], const float point[3], const float position[3])
{
    for (int i = 0; i < 3; ++i)
        out[i] = (float)((double)point[i] - position[i]);
}

/* The speed of the contact point along a row, the angular terms first. */
static double row_speed(const float *linear, const float *angular, const Fo2ContactRowBody *body,
                        bool second)
{
    double sum = (double)angular[2] * body->spin[2];
    sum += (double)angular[1] * body->spin[1];
    sum += (double)body->velocity[2] * linear[2];
    sum += (double)body->velocity[1] * linear[1];
    if (!second) {
        sum += (double)angular[0] * body->spin[0];
        sum += (double)body->velocity[0] * linear[0];
    } else {
        sum += (double)linear[0] * body->velocity[0];
        sum += (double)angular[0] * body->spin[0];
    }
    return sum;
}

void fo2_contact_rows(const Fo2ContactRowJoint *joint, const Fo2ContactRowBody *a,
                      const Fo2ContactRowBody *b, const Fo2MeshContact *contact,
                      Fo2ContactRowSet *set, Fo2MeshPlaneBasis basis, void *context,
                      Fo2ContactRowTerms *terms)
{
    Fo2ConstraintRow *const first = set->rows.first, *const second = set->rows.second;
    const float *const normal = contact->normal;

    offset_from(terms->offset_a, contact->position, a->position);
    for (int i = 0; i < 3; ++i)
        first[0].linear[i] = normal[i];
    cross(first[0].angular, terms->offset_a, normal);
    if (b) {
        offset_from(terms->offset_b, contact->position, b->position);
        for (int i = 0; i < 3; ++i)
            second[0].linear[i] = -normal[i];
        cross(second[0].angular, terms->offset_b, second[0].linear);
    }

    /* The depth, kept in 0 to 0.5. A NaN passes through. */
    float depth = contact->depth;
    if (0.0f > depth)
        depth = 0.0f;
    else if (0.5f < depth)
        depth = 0.5f;
    const double gain = (double)set->rows.erp * set->rows.fps;
    float *const rhs = set->rows.rhs;
    *rhs = (float)((double)depth * gain);
    if (joint->flags & FO2_CONTACT_SOFT)
        *set->rows.cfm = 1e-5f;  /* 0x3727C5AC */

    if (joint->flags & FO2_CONTACT_BOUNCE) {
        double speed = row_speed(first[0].linear, first[0].angular, a, false);
        if (b)
            speed += row_speed(second[0].linear, second[0].angular, b, true);
        if (speed < -0.05f) {
            const double target = -(speed * joint->bounce);
            if (target > *rhs)
                *rhs = (float)target;
        }
    }

    set->rows.lo[0] = 0.0f;
    set->rows.hi[0] = INFINITY;
    if (!(joint->flags & FO2_CONTACT_FRICTION))
        return;

    float tangent[2][3];
    basis(context, normal, tangent[0], tangent[1]);
    for (int r = 1; r <= 2; ++r) {
        for (int i = 0; i < 3; ++i)
            first[r].linear[i] = tangent[r - 1][i];
        cross(first[r].angular, terms->offset_a, tangent[r - 1]);
    }
    if (b) {
        for (int r = 1; r <= 2; ++r) {
            for (int i = 0; i < 3; ++i)
                second[r].linear[i] = -tangent[r - 1][i];
            cross(second[r].angular, terms->offset_b, second[r].linear);
        }
    }
    for (int r = 1; r <= 2; ++r) {
        set->rows.lo[r] = -joint->friction;
        set->rows.hi[r] = joint->friction;
        set->findex[r] = 0;
    }
}

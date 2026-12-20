#include "vehicle/nodes.h"
#include "math/transform.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(Fo2SceneNode, transform) == 0x40, "node transform");
_Static_assert(offsetof(Fo2Vehicle, body) == 0x1B0, "vehicle body");
_Static_assert(offsetof(Fo2Vehicle, body.velocity) == 0x280, "vehicle velocity");
_Static_assert(offsetof(Fo2Vehicle, wheels) == 0xA00, "vehicle wheels");
_Static_assert(offsetof(Fo2Vehicle, wheel_nodes) == 0x1988, "vehicle wheel nodes");
_Static_assert(offsetof(Fo2Vehicle, link_ratios) == 0x19D0, "vehicle link ratios");
_Static_assert(offsetof(Fo2Vehicle, axle_center_ratio) == 0x1A50, "vehicle axle ratio");
_Static_assert(offsetof(Fo2Vehicle, spinner) == 0x1BB0, "vehicle spinner index");
_Static_assert(offsetof(Fo2Vehicle, center_of_mass_ready) == 0x2928, "vehicle center flag");
_Static_assert(offsetof(Fo2Vehicle, center_of_mass) == 0x292C, "vehicle center of mass");

static double height(const float transform[16])
{
    return transform[13];
}

/* An axle frame between wheels a and b: X along the line between them,
 * Z forward, Y = Z x X. Only the basis and the height change. Returns the
 * x distance, which the game stores as a float. */
static float tilt_axle(float m[16], const float a[16], const float b[16])
{
    m[9] = 0;
    m[10] = 1;
    m[8] = 0;
    m[13] = (float)((height(b) + height(a)) * 0.5f);
    const float dx = (float)((double)b[12] - a[12]);
    const double dy = height(b) - height(a);
    const double inverse = 1.0f / sqrt(dy * dy + (double)dx * dx);
    m[0] = (float)(dx * inverse);
    m[1] = (float)(dy * inverse);
    m[2] = (float)(inverse * 0.0f);
    m[4] = (float)((double)m[9] * m[2] - (double)m[10] * m[1]);
    m[5] = (float)((double)m[10] * m[0] - (double)m[8] * m[2]);
    m[6] = (float)((double)m[8] * m[1] - (double)m[9] * m[0]);
    return dx;
}

Fo2VehicleNodeTerms fo2_vehicle_update_nodes(Fo2Vehicle *vehicle, const Fo2VehicleNodes *nodes,
                                             uint32_t timer)
{
    Fo2VehicleNodeTerms terms = {.spinner_cos = 0};
    vehicle->center_of_mass_ready = 1;
    fo2_transform_point(vehicle->center_of_mass, vehicle->body.transform, nodes->center_of_mass);

    for (int k = 0; k < 4; ++k) {
        const float *wheel = vehicle->wheels[k].transform;
        Fo2SceneNode *node = nodes->wheel[k];
        if (node) {
            memcpy(node->transform, wheel, sizeof node->transform);
            const Fo2SceneNode *link = nodes->link[k];
            Fo2NodeRatio *ratio = &vehicle->link_ratios[k];
            if (link)
                ratio->value = (float)(((height(link->transform) - height(node->transform))
                                        - ratio->offset) / ratio->divisor);
        }
        const Fo2SceneNode *arm = nodes->arm[k];
        if (arm)
            vehicle->arm_ratios[k].value =
                (float)((height(wheel) - height(arm->transform)) / arm->unknown_14);
    }

    const Fo2Wheel *w = vehicle->wheels;
    if (nodes->axle[0])
        terms.axle_dx[0] = tilt_axle(nodes->axle[0]->transform, w[0].transform, w[1].transform);
    if (nodes->axle[1])
        terms.axle_dx[1] = tilt_axle(nodes->axle[1]->transform, w[3].transform, w[2].transform);
    const Fo2SceneNode *center = nodes->axle_center;
    if (center)
        vehicle->axle_center_ratio.value =
            (float)(((height(w[3].transform) + height(w[2].transform)) * 0.5f
                     - height(center->transform)) / center->unknown_14);

    /* One turn about Z every 255 frames (0.0246399436 rad per frame). */
    if (nodes->spinner) {
        const double angle = (double)(int32_t)(timer & 0xff) * 0.0246399436f;
        const double s = sin(angle), c = cos(angle);
        float *m = nodes->spinner->transform;
        terms.spinner_cos = (float)c;
        terms.spinner_sin = (float)s;
        const float basis[12] = {terms.spinner_cos, terms.spinner_sin, 0, 0,
                                 -terms.spinner_sin, terms.spinner_cos, 0, 0,
                                 0, 0, 1, 0};
        memcpy(m, basis, sizeof basis);
    }
    return terms;
}

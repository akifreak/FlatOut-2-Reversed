#include "player/motion.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(Fo2Player, vehicle_address) == 0x33C, "player vehicle");
_Static_assert(offsetof(Fo2Player, type) == 0x36C, "player type");
_Static_assert(offsetof(Fo2Player, motion) == 0x428, "player motion");
_Static_assert(sizeof(Fo2PlayerMotion) == 0x58, "player motion size");
_Static_assert(offsetof(Fo2GameSettings, game_mode) == 0x464, "game mode");
_Static_assert(offsetof(Fo2GameSettings, career_odometer) == 0x1404, "career odometer");

/* Distance driven since the last update, counted on the ground plane. The
 * stored height is always zero, so dy only matters on the first frame. */
static double distance_from(const float old[3], const float *pose)
{
    if (old[0] == 0 && old[1] == 0 && old[2] == 0)
        return 0;
    const double dx = (double)pose[12] - old[0];
    const double dy = -(double)old[1];
    const double dz = (double)pose[14] - old[2];
    return sqrt(dz * dz + dy * dy + dx * dx);
}

Fo2PlayerMotionTerms fo2_player_update_motion(Fo2Player *player, const Fo2Vehicle *vehicle,
                                              Fo2GameSettings *settings)
{
    Fo2PlayerMotionTerms terms = {.steering_normalized = 0};
    Fo2PlayerMotion *m = &player->motion;
    const float *pose = vehicle->body.transform;

    const float old[3] = {m->position[0], m->position[1], m->position[2]};
    m->position[0] = pose[12];
    m->position[2] = pose[14];
    m->position[1] = 0;
    if (player->type == FO2_PLAYER_LOCAL && settings && settings->game_mode == FO2_GAME_MODE_CAREER)
        settings->career_odometer = (float)(distance_from(old, pose) + settings->career_odometer);

    /* The heading: the car's Z axis without its height. When the car points
     * nearly straight up or down, the Y axis stands in, turned to face the
     * same way. The x87 scales x by the exact reciprocal, z by its float. */
    float hx = pose[8], hz = pose[10];
    if (fabsf(pose[9]) >= 0.99f) {
        hx = signbit(pose[9]) ? pose[4] : -pose[4];
        hz = signbit(pose[9]) ? pose[6] : -pose[6];
    }
    const double inverse = 1.0 / sqrt((double)hz * hz + (double)hx * hx);
    const float inverse_f = (float)inverse;
    m->heading[0] = (float)(hx * inverse);
    m->heading[1] = (float)(inverse_f * (double)0.0f);
    m->heading[2] = (float)((double)inverse_f * hz);
    m->right[0] = m->heading[2];
    m->right[1] = 0;
    m->right[2] = (float)-(hx * inverse);

    /* The acceleration: 75 times the change of velocity plus a quarter of
     * the last value, then remember the velocity. */
    const float *v = vehicle->body.velocity;
    const float dz = (float)((double)v[2] - m->previous_velocity[2]);
    const float ax = (float)(((double)v[0] - m->previous_velocity[0]) * 75.0f);
    const double ay = ((double)v[1] - m->previous_velocity[1]) * 75.0f;
    const double az = (double)dz * 75.0f;
    for (int i = 0; i < 3; ++i)
        m->acceleration[i] = (float)(m->acceleration[i] * (double)0.25f);
    m->acceleration[0] = (float)((double)ax + m->acceleration[0]);
    m->acceleration[1] = (float)(ay + m->acceleration[1]);
    m->acceleration[2] = (float)(az + m->acceleration[2]);
    memcpy(m->previous_velocity, v, sizeof m->previous_velocity);

    /* The direction of travel above 1 m/s, else the heading. */
    const double speed = sqrt((double)v[2] * v[2] + (double)v[0] * v[0] + 0.0f);
    m->ground_speed = (float)speed;
    if (speed > 1) {
        float *t = m->travel_direction;
        t[0] = v[0];
        t[1] = 0;
        t[2] = v[2];
        const double scale = 1.0 / sqrt((double)t[0] * t[0] + (double)t[1] * t[1] + (double)t[2] * t[2]);
        for (int i = 0; i < 3; ++i)
            t[i] = (float)(scale * t[i]);
    } else {
        memcpy(m->travel_direction, m->heading, sizeof m->heading);
    }

    /* The steering: both front wheels' headings, summed, in the world. */
    const float *w0 = vehicle->wheels[0].transform, *w1 = vehicle->wheels[1].transform;
    terms.wheel_heading_sum[0] = (float)((double)w1[8] + w0[8]);
    terms.wheel_heading_sum[1] = (float)((double)w1[10] + w0[10]);
    const float sum[3] = {terms.wheel_heading_sum[0], 0, terms.wheel_heading_sum[1]};
    for (int i = 0; i < 3; ++i)
        terms.steering[i] = (float)((double)sum[0] * pose[i] + (double)sum[1] * pose[4 + i] +
                                    (double)sum[2] * pose[8 + i]);
    const float *s = terms.steering;
    const double length2 = (double)s[2] * s[2] + (double)s[0] * s[0];
    if (length2 > 1e-5f) {
        const double scale = 1.0 / sqrt(length2);
        terms.steering_normalized = 1;
        m->steering_direction[0] = (float)(s[0] * scale);
        m->steering_direction[1] = (float)(scale * 0.0f);
        terms.steering_z = (float)(s[2] * scale);
        m->steering_direction[2] = terms.steering_z;
    } else {
        memcpy(m->steering_direction, m->heading, sizeof m->heading);
    }
    return terms;
}

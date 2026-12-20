#include "player/motion.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void identity(float m[16])
{
    memset(m, 0, 16 * sizeof *m);
    m[0] = m[5] = m[10] = m[15] = 1;
}

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-5f;
}

int main(void)
{
    Fo2Player *player = calloc(1, sizeof *player);
    Fo2Vehicle *vehicle = calloc(1, sizeof *vehicle);
    Fo2GameSettings *settings = calloc(1, sizeof *settings);
    float *pose = vehicle->body.transform, *v = vehicle->body.velocity;
    const Fo2PlayerMotion *m = &player->motion;

    /* A car at (3, 2, 4) facing +z, standing, wheels straight ahead. */
    identity(pose);
    pose[12] = 3;
    pose[13] = 2;
    pose[14] = 4;
    identity(vehicle->wheels[0].transform);
    identity(vehicle->wheels[1].transform);
    player->type = FO2_PLAYER_LOCAL;
    settings->game_mode = FO2_GAME_MODE_CAREER;
    Fo2PlayerMotionTerms t = fo2_player_update_motion(player, vehicle, settings);
    assert(m->position[0] == 3 && m->position[1] == 0 && m->position[2] == 4);
    assert(m->heading[0] == 0 && m->heading[2] == 1);
    assert(m->right[0] == 1 && m->right[2] == 0);
    /* Standing: the travel direction is the heading. The first frame
     * counts no distance. */
    assert(m->ground_speed == 0 && m->travel_direction[2] == 1);
    assert(settings->career_odometer == 0);
    assert(t.steering_normalized && m->steering_direction[2] == 1);

    /* Driving 10 m/s along +x moves 3-4-5 metres: the odometer counts them,
     * the travel direction follows the velocity, and the acceleration is
     * 75 times the change. */
    pose[12] = 6;
    pose[14] = 8;
    v[0] = 10;
    fo2_player_update_motion(player, vehicle, settings);
    assert(near(settings->career_odometer, 5));
    assert(m->ground_speed == 10 && m->travel_direction[0] == 1);
    assert(m->acceleration[0] == 750);
    /* The next frame keeps a quarter of it. */
    fo2_player_update_motion(player, vehicle, settings);
    assert(m->acceleration[0] == 187.5f);

    /* Another player, or no settings, leaves the odometer alone. */
    player->type = 0;
    pose[12] = 100;
    fo2_player_update_motion(player, vehicle, settings);
    assert(near(settings->career_odometer, 5));
    player->type = FO2_PLAYER_LOCAL;
    pose[12] = 200;
    fo2_player_update_motion(player, vehicle, NULL);
    assert(near(settings->career_odometer, 5));

    /* Nose straight up: the car's up axis, turned around, is the heading. */
    memset(pose, 0, 12 * sizeof *pose);
    pose[0] = 1;
    pose[6] = -1; /* up axis points to -z */
    pose[9] = 1;  /* forward axis points up */
    fo2_player_update_motion(player, vehicle, settings);
    assert(m->heading[0] == 0 && m->heading[2] == 1);

    /* Front wheels steered 90 degrees to the right in a car facing +z. */
    identity(pose);
    for (int k = 0; k < 2; ++k) {
        vehicle->wheels[k].transform[8] = 1;
        vehicle->wheels[k].transform[10] = 0;
    }
    t = fo2_player_update_motion(player, vehicle, settings);
    assert(t.wheel_heading_sum[0] == 2 && t.steering[0] == 2);
    assert(m->steering_direction[0] == 1 && m->steering_direction[2] == 0);

    /* Wheels pointing opposite ways cancel: the heading stands in. */
    vehicle->wheels[1].transform[8] = -1;
    t = fo2_player_update_motion(player, vehicle, settings);
    assert(!t.steering_normalized && m->steering_direction[2] == 1);

    free(settings);
    free(vehicle);
    free(player);
    return 0;
}

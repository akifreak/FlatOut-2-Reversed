#include "player/motion.h"

/* The game settings and the player in one compared region; the vehicle is
 * only read. */
enum { PLAYER_SETTINGS = 0x21000, PLAYER_BASE = 0x22500, PLAYER_END = 0x22A00, PLAYER_VEHICLE = 0x23000,
       PLAYER_SETTINGS_POINTER = 0x8E8410 };

static uint32_t player_state;

static uint32_t player_next(void)
{
    player_state = player_state * 1664525u + 1013904223u;
    return player_state;
}

static float player_uniform(float lo, float hi)
{
    return lo + (hi - lo) * (float)(player_next() >> 8) * 0x1p-24f;
}

static void player_fill(uint32_t from, uint32_t to)
{
    for (uint32_t i = from; i < to; i += 4) {
        const uint32_t s = player_next();
        MEMF(i) = ldexpf((float)((int)((s >> 5) & 0xffffff) - 0x800000) * 0x1p-23f,
                         (int)(s >> 29) - 3);
    }
}

static struct {
    int odometer, standing, nose, travel, slow, steering, straight_wheels;
} player_cover;

static void compare_player(int n, const float left[16], const float right[16])
{
    _Static_assert(PLAYER_SETTINGS + sizeof(Fo2GameSettings) <= PLAYER_BASE, "settings overlap the player");
    _Static_assert(PLAYER_BASE + sizeof(Fo2Player) <= PLAYER_END, "player overlaps its end");
    static unsigned char copy[PLAYER_END - PLAYER_SETTINGS];
    Fo2Player *player = (Fo2Player *)(memory + PLAYER_BASE);
    Fo2Vehicle *vehicle = (Fo2Vehicle *)(memory + PLAYER_VEHICLE);
    Fo2GameSettings *settings = (Fo2GameSettings *)(memory + PLAYER_SETTINGS);

    player_state = 0x46B8C0u + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    player_fill(PLAYER_BASE + 0x428, PLAYER_BASE + 0x480);
    player_fill(PLAYER_VEHICLE + 0x1B0, PLAYER_VEHICLE + 0x320);
    player_fill(PLAYER_VEHICLE + 0xA00, PLAYER_VEHICLE + 0x1140);
    settings->career_odometer = player_uniform(0, 1e6f);
    player->vehicle_address = PLAYER_VEHICLE;
    player->type = n % 3 ? FO2_PLAYER_LOCAL : (int32_t)(player_next() >> 30);
    settings->game_mode = n % 4 ? FO2_GAME_MODE_CAREER : (int32_t)(player_next() >> 30);
    MEM32(PLAYER_SETTINGS_POINTER) = PLAYER_SETTINGS;

    if (n % 2 == 0) {
        /* A car on the road: a rotation, a position, a speed, steered wheels. */
        float *pose = vehicle->body.transform;
        fo2_euler_to_matrix(pose, player_uniform(-0.4f, 0.4f), player_uniform(-3.2f, 3.2f),
                            player_uniform(-0.4f, 0.4f));
        if (n % 10 == 0)
            fo2_euler_to_matrix(pose, player_uniform(1.43f, 1.71f) * (n % 20 ? 1 : -1),
                                player_uniform(-3.2f, 3.2f), 0);
        pose[12] = player_uniform(-800, 800);
        pose[13] = player_uniform(-50, 50);
        pose[14] = player_uniform(-800, 800);
        const float speed = n % 6 == 0 ? player_uniform(0, 1.2f) : player_uniform(0, 60);
        const float angle = player_uniform(-3.2f, 3.2f);
        vehicle->body.velocity[0] = speed * sinf(angle);
        vehicle->body.velocity[1] = player_uniform(-3, 3);
        vehicle->body.velocity[2] = speed * cosf(angle);
        const float steer = player_uniform(-0.6f, 0.6f);
        for (int k = 0; k < 2; ++k) {
            fo2_euler_to_matrix(vehicle->wheels[k].transform, 0, steer, 0);
            if (n % 14 == 0 && k == 1) {
                vehicle->wheels[1].transform[8] = -vehicle->wheels[0].transform[8];
                vehicle->wheels[1].transform[10] = -vehicle->wheels[0].transform[10];
            }
        }
        float *old = player->motion.position;
        old[0] = pose[12] + player_uniform(-1, 1);
        old[1] = 0;
        old[2] = pose[14] + player_uniform(-1, 1);
        if (n % 8 == 0)
            old[0] = old[1] = old[2] = 0;

        /* Hand-made edges: each comparison exactly on its limit. */
        switch (n % 30) {
        case 2: /* the nose at exactly 0.99 */
            pose[9] = n % 60 == 2 ? 0.99f : -0.99f;
            break;
        case 4: /* exactly 1 m/s */
            vehicle->body.velocity[0] = n % 60 == 4 ? 1 : -1;
            vehicle->body.velocity[2] = 0;
            break;
        case 6: /* a steering length squared between 1e-5f and 1e-5 */
            fo2_euler_to_matrix(pose, 0, 0, 0);
            for (int k = 0; k < 2; ++k) {
                vehicle->wheels[k].transform[8] = 0x1.9e7c6ep-10f;
                vehicle->wheels[k].transform[10] = 0;
            }
            break;
        case 12: /* no horizontal heading at all: the scale is infinite */
            pose[8] = pose[10] = 0;
            pose[9] = 0.5f;
            break;
        case 8: case 14: case 16: case 20: case 22:
            /* An odometer as small as the distance: rounding the distance
             * first would show. */
            settings->career_odometer = player_uniform(0, 2);
            break;
        }
    }

    g_eax = 0xabcdef01;
    g_ecx = 0x10203040;
    g_edx = 0x55555555;
    g_ebx = 0x13579bdf;
    g_esi = PLAYER_BASE;
    g_edi = 0xfedcba98;
    g_ebp = 0x31415927u + n;
    g_esp += 4 * (n % 4);
    memset(memory + g_esp - 0x80, n & 255, 0x80);
    memcpy(copy, memory + PLAYER_SETTINGS, sizeof copy);
    const uint32_t pointer = MEM32(PLAYER_SETTINGS_POINTER);
    check_adapter("player motion", n, sub_0046B8C0, __wrap_sub_0046B8C0, PLAYER_SETTINGS,
                  PLAYER_END - PLAYER_SETTINGS);

    /* The standalone C on a copy of the settings and the player. */
    Fo2Player *mine = (Fo2Player *)(copy + (PLAYER_BASE - PLAYER_SETTINGS));
    Fo2GameSettings *mine_settings = pointer == PLAYER_SETTINGS ? (Fo2GameSettings *)copy : NULL;
    const float before = mine_settings ? mine_settings->career_odometer : 0;
    const Fo2PlayerMotionTerms terms = fo2_player_update_motion(mine, vehicle, mine_settings);
    for (size_t i = 0; i < sizeof copy; ++i) {
        if (copy[i] != memory[PLAYER_SETTINGS + i]) {
            fprintf(stderr, "player motion case %d, +0x%zx: C %02x, lift %02x\n", n, i, copy[i],
                    memory[PLAYER_SETTINGS + i]);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;

    player_cover.odometer += mine_settings && mine_settings->career_odometer != before;
    player_cover.standing += mine_settings && mine->type == FO2_PLAYER_LOCAL &&
        mine_settings->game_mode == FO2_GAME_MODE_CAREER && mine_settings->career_odometer == before;
    player_cover.nose += fabsf(vehicle->body.transform[9]) >= 0.99f;
    player_cover.travel += mine->motion.ground_speed > 1;
    player_cover.slow += mine->motion.ground_speed <= 1;
    player_cover.steering += terms.steering_normalized;
    player_cover.straight_wheels += !terms.steering_normalized;
    if (n == CASES - 1) {
        const int *counts = (const int *)&player_cover;
        for (size_t i = 0; i < sizeof player_cover / sizeof *counts; ++i) {
            if (counts[i] < 5) {
                fprintf(stderr, "player coverage: branch %zu taken %d times\n", i, counts[i]);
                exit(EXIT_FAILURE);
            }
        }
    }
}

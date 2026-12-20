/* Guest ABI for the player's motion update (0x0046B8C0): the player in ESI,
 * no arguments, called by the race loop for every player and frame. */
#include "recomp_types.h"
#include "player/motion.h"

#include <stddef.h>

enum { GAME_SETTINGS = 0x008E8410, PROFILE = 0xFE0 };

void __wrap_sub_0046B8C0(void)
{
    const uint32_t e = g_esp;
    Fo2Player *player = (Fo2Player *)ADDR(g_esi);
    const uint32_t vehicle = player->vehicle_address, pose = vehicle + offsetof(Fo2Vehicle, body);
    const uint32_t settings = MEM32(GAME_SETTINGS);

    /* The game tests the profile's address inside the settings, not the
     * settings pointer itself. */
    const Fo2PlayerMotionTerms t = fo2_player_update_motion(
        player, (const Fo2Vehicle *)ADDR(vehicle),
        settings + PROFILE ? (Fo2GameSettings *)ADDR(settings) : NULL);

    /* sub esp, 0x24; push ebx (popped halfway). f is the bottom of the frame. */
    const uint32_t f = e - 0x24;
    MEM32(f - 4) = g_ebx;
    MEM32(f + 0x00) = f + 0x18;
    MEM32(f + 0x04) = f + 0x0C;
    MEM32(f + 0x08) = pose;
    MEMF(f + 0x0C) = t.steering[0];
    MEMF(f + 0x10) = t.steering[1];
    MEMF(f + 0x14) = t.steering_normalized ? t.steering_z : t.steering[2];
    MEMF(f + 0x18) = t.wheel_heading_sum[0];
    MEM32(f + 0x1C) = 0;
    MEMF(f + 0x20) = t.wheel_heading_sum[1];

    const Fo2PlayerMotion *m = &player->motion;
    if (t.steering_normalized) {
        memcpy(&g_eax, &t.steering_z, 4);
        g_ecx = f + 0x18;
        g_edx = pose;
    } else {
        memcpy(&g_eax, &m->heading[2], 4);
        memcpy(&g_ecx, &m->heading[0], 4);
        memcpy(&g_edx, &m->heading[1], 4);
    }
    g_flag_k = FK_ADD;
    g_flag_a = f;
    g_flag_b = 0x24;
    g_flag_cf = f + 0x24 < f;
    g_esp = e + 4;
}

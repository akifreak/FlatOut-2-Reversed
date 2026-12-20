#ifndef FO2_PLAYER_MOTION_H
#define FO2_PLAYER_MOTION_H

#include "vehicle/nodes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where a player's car is and how it moves, flattened onto the ground plane.
 * Which parts of the game read which field is still open. */
typedef struct {
    float position[3];           /* 0x428: the car's position with y = 0 */
    float heading[3];            /* 0x434: the car's forward direction, horizontal */
    float right[3];              /* 0x440: (heading z, 0, -heading x) */
    float travel_direction[3];   /* 0x44C: where the car moves, or the heading below 1 m/s */
    float steering_direction[3]; /* 0x458: the front wheels' heading, horizontal */
    float previous_velocity[3];  /* 0x464 */
    float acceleration[3];       /* 0x470: smoothed change of velocity */
    float ground_speed;          /* 0x47C: horizontal speed */
} Fo2PlayerMotion;

enum { FO2_PLAYER_LOCAL = 1 };

/* The fields of the player that 0x0046B8C0 uses. Guest pointers are 32-bit. */
typedef struct {
    uint8_t unknown_000[0x33c];
    uint32_t vehicle_address; /* 0x33C */
    uint8_t unknown_340[0x2c];
    int32_t type;             /* 0x36C: FO2_PLAYER_LOCAL for the player at this machine */
    uint8_t unknown_370[0xb8];
    Fo2PlayerMotion motion;   /* 0x428 */
} Fo2Player;

enum { FO2_GAME_MODE_CAREER = 1 };

/* The game settings behind the pointer at 0x008E8410, as far as used here. */
typedef struct {
    uint8_t unknown_0000[0x464];
    int32_t game_mode;        /* 0x464 */
    uint8_t unknown_0468[0xf9c];
    float career_odometer;    /* 0x1404: the profile's distance driven in the career */
} Fo2GameSettings;

/* Intermediate values the game leaves in its stack frame. */
typedef struct {
    float wheel_heading_sum[2]; /* x and z of both front wheels' headings, vehicle space */
    float steering[3];          /* that sum in the world, before it is normalized */
    float steering_z;           /* its normalized z, when it was long enough */
    int steering_normalized;
} Fo2PlayerMotionTerms;

/* 0x0046B8C0 (Player_UpdatePositionAndVelocity): update the motion from
 * the vehicle once per frame. A local player in a career adds the distance
 * to the odometer; pass NULL settings to skip that. */
Fo2PlayerMotionTerms fo2_player_update_motion(Fo2Player *player, const Fo2Vehicle *vehicle,
                                              Fo2GameSettings *settings);

#ifdef __cplusplus
}
#endif

#endif

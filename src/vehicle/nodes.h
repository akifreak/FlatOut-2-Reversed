#ifndef FO2_VEHICLE_NODES_H
#define FO2_VEHICLE_NODES_H

#include "vehicle/wheel.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The start of a scene node: its local transform (row-major, row vectors)
 * sits at +0x40, so its height in the parent is transform[13] (+0x74). */
typedef struct {
    uint8_t unknown_00[0x14];
    float unknown_14; /* divides an arm's height below its wheel */
    uint8_t unknown_18[0x28];
    float transform[16];
} Fo2SceneNode;

/* A value the vehicle derives from the height of one of its nodes. */
typedef struct {
    float divisor, offset, unknown_08, value;
} Fo2NodeRatio;

/* The fields of the vehicle that 0x0043D200 reads and writes. Node fields
 * hold 32-bit guest pointers, zero where the car model has no such node. */
typedef struct {
    uint8_t unknown_0000[0x1b0];
    float world[16];                /* 0x01B0 */
    uint8_t unknown_01f0[0x7c];
    uint32_t anchor_record;         /* 0x026C: a record with a point at +8 */
    uint8_t unknown_0270[0x790];
    Fo2Wheel wheels[4];             /* 0x0A00 */
    uint8_t unknown_1880[0x108];
    uint32_t wheel_nodes[4];        /* 0x1988 */
    uint32_t axle_center_node;      /* 0x1998 */
    uint32_t axle_nodes[2];         /* 0x199C: front (wheels 0, 1), rear (3, 2) */
    uint32_t arm_nodes[4];          /* 0x19A4 */
    uint32_t link_nodes[4];         /* 0x19B4 */
    uint8_t unknown_19c4[0x0c];
    Fo2NodeRatio link_ratios[4];    /* 0x19D0 */
    Fo2NodeRatio arm_ratios[4];     /* 0x1A10 */
    Fo2NodeRatio axle_center_ratio; /* 0x1A50 */
    uint8_t unknown_1a60[0x150];
    int32_t spinner;                /* 0x1BB0: index into the part nodes at 0x1BB8, or -1 */
    uint8_t unknown_1bb4[0xd74];
    uint8_t anchor_ready;           /* 0x2928 */
    uint8_t unknown_2929[3];
    float anchor[3];                /* 0x292C: the record's point in world space */
} Fo2Vehicle;

/* The vehicle's nodes as native pointers, NULL where a field is zero. */
typedef struct {
    Fo2SceneNode *wheel[4], *axle_center, *axle[2], *arm[4], *link[4], *spinner;
    const float *anchor; /* the point in vehicle space */
} Fo2VehicleNodes;

/* Intermediate values the game keeps in its stack frame. */
typedef struct {
    float axle_dx[2]; /* x distance between the two wheels of each axle */
    float spinner_cos, spinner_sin;
} Fo2VehicleNodeTerms;

/* 0x0043D200: after the physics step, move the car model's nodes. Each
 * wheel node takes its wheel's pose; the arm and link ratios record how
 * high each wheel sits; the axle nodes tilt with the height difference of
 * their wheels; a spinning part turns with the frame counter `timer`. */
Fo2VehicleNodeTerms fo2_vehicle_update_nodes(Fo2Vehicle *vehicle, const Fo2VehicleNodes *nodes,
                                             uint32_t timer);

#ifdef __cplusplus
}
#endif

#endif

#include "vehicle/nodes.h"

/* A vehicle, its scene nodes and inertia record in one compared region, and
 * a PlayerHost for the frame counter. */
enum { CAR = 0x14000, CAR_NODES = CAR + 0x2A00, CAR_NODE_SIZE = 0x80, CAR_ANCHOR = CAR + 0x3300,
       CAR_END = CAR + 0x3340, CAR_HOST = 0x18000 };

static void compare_vehicle(int n, const float left[16], const float right[16])
{
    (void)left;
    (void)right;
    _Static_assert(CAR + sizeof(Fo2Vehicle) <= CAR_NODES, "vehicle overlaps its nodes");
    _Static_assert(CAR_NODES + 16 * CAR_NODE_SIZE <= CAR_ANCHOR, "nodes overlap the anchor");
    uint32_t state = 0x43D200u + (uint32_t)n * 2654435761u;
    for (uint32_t i = CAR; i < CAR_END; i += 4) {
        state = state * 1664525u + 1013904223u;
        /* The low bits of this generator repeat every 8 steps, and the wheels
         * lie 232 steps apart: take the exponent from the high bits. */
        MEMF(i) = ldexpf((float)((int)((state >> 5) & 0xffffff) - 0x800000) * 0x1p-23f,
                         (int)(state >> 29) - 2);
    }
    /* Each node field is present with probability 3/4; node i lives at
     * CAR_NODES + i * CAR_NODE_SIZE. */
    Fo2Vehicle *car = (Fo2Vehicle *)(memory + CAR);
    uint32_t *fields[15];
    for (int k = 0; k < 4; ++k) {
        fields[k] = &car->wheel_nodes[k];
        fields[7 + k] = &car->arm_nodes[k];
        fields[11 + k] = &car->link_nodes[k];
    }
    fields[4] = &car->axle_center_node;
    fields[5] = &car->axle_nodes[0];
    fields[6] = &car->axle_nodes[1];
    for (int i = 0; i < 15; ++i) {
        state = state * 1664525u + 1013904223u;
        *fields[i] = (state >> 30) ? CAR_NODES + (uint32_t)i * CAR_NODE_SIZE : 0;
    }
    /* Now and then both wheels of an axle at the same place. */
    if (n % 37 == 0) {
        memcpy(car->wheels[1].transform + 12, car->wheels[0].transform + 12, 8);
        memcpy(car->wheels[2].transform + 12, car->wheels[3].transform + 12, 8);
    }
    car->body.inertia_address = CAR_ANCHOR - 8;
    car->spinner = n % 5 - 1; /* -1 (none) to 3 */
    for (int i = 0; i < 4; ++i)
        MEM32(CAR + 0x1BB8 + 4 * i) = i == 2 ? 0 : CAR_NODES + 15 * CAR_NODE_SIZE;
    MEM32(0x696DC8) = CAR_HOST;
    MEM32(CAR_HOST + 0x2087C) = (uint32_t)n * 0x01010007u;

    reset_guest(left, right);
    g_eax = 0xabcdef01;
    g_ecx = 0x10203040;
    g_edx = 0x55555555;
    g_ebx = 0x13579bdf;
    g_esi = 0x2468ace0;
    g_edi = 0xfedcba98;
    g_ebp = 0x31415927u + n;
    g_esp += 4 * (n % 4);
    memset(memory + g_esp - 0x80, n & 255, 0x80);
    MEM32(g_esp + 4) = CAR;
    unsigned char before[CAR_END - CAR];
    memcpy(before, memory + CAR, sizeof before);
    check_adapter("vehicle nodes", n, sub_0043D200, __wrap_sub_0043D200, CAR, CAR_END - CAR);

    /* The standalone C on a copy of the vehicle, nodes and record. */
    static unsigned char copy[CAR_END - CAR];
    memcpy(copy, before, sizeof copy);
    Fo2Vehicle *mine = (Fo2Vehicle *)copy;
    Fo2VehicleNodes nodes = {.center_of_mass = (const float *)(copy + CAR_ANCHOR - CAR)};
    for (int i = 0; i < 15; ++i) {
        const uint32_t address = *(uint32_t *)(copy + ((unsigned char *)fields[i] - (memory + CAR)));
        Fo2SceneNode *node = address ? (Fo2SceneNode *)(copy + (address - CAR)) : NULL;
        if (i < 4) nodes.wheel[i] = node;
        else if (i == 4) nodes.axle_center = node;
        else if (i < 7) nodes.axle[i - 5] = node;
        else if (i < 11) nodes.arm[i - 7] = node;
        else nodes.link[i - 11] = node;
    }
    if (mine->spinner != -1 && mine->spinner != 2)
        nodes.spinner = (Fo2SceneNode *)(copy + (CAR_NODES - CAR) + 15 * CAR_NODE_SIZE);
    fo2_vehicle_update_nodes(mine, &nodes, MEM32(CAR_HOST + 0x2087C));
    for (size_t i = 0; i < sizeof copy; ++i) {
        if (copy[i] != memory[CAR + i]) {
            fprintf(stderr, "vehicle nodes case %d, +0x%zx: C %02x, lift %02x\n",
                    n, i, copy[i], memory[CAR + i]);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

/* Guest ABI for the vehicle's scene node update (0x0043D200): stdcall with
 * the vehicle as its only argument, called once per vehicle and frame. */
#include "recomp_types.h"
#include "vehicle/nodes.h"

#include <stddef.h>

/* The frame counter that turns the spinning part: PlayerHost + 0x2087C. */
enum { PLAYER_HOST = 0x00696DC8, PLAYER_HOST_TIMER = 0x2087C, PART_NODES = 0x1BB8 };

static Fo2SceneNode *node_at(uint32_t address)
{
    return address ? (Fo2SceneNode *)ADDR(address) : NULL;
}

static uint32_t bits(float value)
{
    uint32_t word;
    memcpy(&word, &value, sizeof word);
    return word;
}

void __wrap_sub_0043D200(void)
{
    const uint32_t e = g_esp, address = MEM32(e + 4);
    Fo2Vehicle *vehicle = (Fo2Vehicle *)ADDR(address);
    const uint32_t center = vehicle->body.inertia_address + offsetof(Fo2BodyInertia, center);
    Fo2VehicleNodes nodes = {.center_of_mass = (const float *)ADDR(center)};
    for (int k = 0; k < 4; ++k) {
        nodes.wheel[k] = node_at(vehicle->wheel_nodes[k]);
        nodes.arm[k] = node_at(vehicle->arm_nodes[k]);
        nodes.link[k] = node_at(vehicle->link_nodes[k]);
    }
    nodes.axle_center = node_at(vehicle->axle_center_node);
    nodes.axle[0] = node_at(vehicle->axle_nodes[0]);
    nodes.axle[1] = node_at(vehicle->axle_nodes[1]);
    const int32_t spinner = vehicle->spinner;
    const uint32_t spinner_node = spinner == -1 ? 0 : MEM32(address + PART_NODES + 4 * spinner);
    nodes.spinner = node_at(spinner_node);
    const uint32_t timer = MEM32(MEM32(PLAYER_HOST) + PLAYER_HOST_TIMER) & 0xff;

    /* ECX ends with the last link pointer loaded after a wheel node copy,
     * unless an axle node or the spinner sets it later. */
    uint32_t ecx = center;
    for (int k = 0; k < 4; ++k)
        if (nodes.wheel[k])
            ecx = vehicle->link_nodes[k];
    const Fo2VehicleNodeTerms terms = fo2_vehicle_update_nodes(vehicle, &nodes, timer);

    /* push ebp; and esp, -16; sub esp, 0x54; push ebx, esi, edi */
    const uint32_t a = (e - 4) & ~15u;
    MEM32(e - 4) = g_ebp;
    MEM32(a - 0x58) = g_ebx;
    MEM32(a - 0x5c) = g_esi;
    MEM32(a - 0x60) = g_edi;
    MEM32(a - 0x4c) = address + offsetof(Fo2Vehicle, center_of_mass);
    MEM32(a - 0x48) = address + offsetof(Fo2Vehicle, body.transform);
    MEM32(a - 0x44) = center;
    for (int i = 0; i < 2; ++i) {
        const uint32_t axle = vehicle->axle_nodes[i];
        if (!axle)
            continue;
        const uint32_t m = axle + offsetof(Fo2SceneNode, transform);
        MEM32(a - 0x4c) = ecx = m + 0x20;
        MEM32(a - 0x48) = m;
        MEM32(a - 0x44) = m + 0x10;
    }

    g_edx = 0;
    if (spinner == -1) {
        g_eax = 0xffffffffu;
        g_flag_k = FK_CMP;
        g_flag_a = g_flag_b = 0xffffffffu;
        g_flag_cf = 0;
    } else if (!spinner_node) {
        g_eax = (uint32_t)spinner;
        g_flag_k = FK_CMP;
        g_flag_a = g_flag_b = 0;
        g_flag_cf = 0;
    } else {
        MEM32(a - 0x38) = MEM32(a - 0x34) = MEM32(a - 0x28) = MEM32(a - 0x24) = 0;
        MEM32(a - 0x20) = MEM32(a - 0x1c) = MEM32(a - 0x14) = 0;
        MEMF(a - 0x18) = 1;
        MEMF(a - 0x44) = terms.spinner_cos;
        MEM32(a - 0x30) = bits(-terms.spinner_sin);
        g_eax = 0;
        ecx = 0x3f800000u;
        g_flag_k = FK_TEST;
        g_flag_a = g_flag_b = timer;
        g_flag_cf = 0;
    }
    g_ecx = ecx;
    g_esp = e + 8;
}

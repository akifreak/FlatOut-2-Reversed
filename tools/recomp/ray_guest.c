/* Guest ABI for the ray-versus-grid-box test (0x0056AAD0): the first cell in
 * EDX, the last in ECX, the cell size in EAX, the direction in EDI; the
 * origin and 1 / |direction| on the stack, popped by the caller. */
#include "recomp_types.h"
#include "physics/ray.h"

void __wrap_sub_0056AAD0(void)
{
    const uint32_t e = g_esp;
    const uint32_t cell_size = g_eax;
    Fo2RayBoxTerms t;
    const bool hit = fo2_ray_hits_cell_box(
        (const int32_t *)ADDR(g_edx), (const int32_t *)ADDR(g_ecx), (const float *)ADDR(cell_size),
        (const float *)ADDR(MEM32(e + 4)), (const float *)ADDR(g_edi),
        (const float *)ADDR(MEM32(e + 8)), &t);

    /* sub esp, 0x28; push ebx, ebp, esi. f is the bottom of the frame; the
     * game reuses the origin's argument slot for the entry distance. */
    const uint32_t f = e - 0x34;
    MEM32(f + 0x00) = g_esi;
    MEM32(f + 0x04) = g_ebp;
    MEM32(f + 0x08) = g_ebx;
    MEMF(f + 0x0C) = t.last;
    for (int i = 0; i < 3; ++i) {
        MEMF(f + 0x10 + 4 * i) = t.half_size[i];
        MEMF(f + 0x1C + 4 * i) = t.offset[i];
    }
    MEMF(f + 0x28) = t.twice_center_x;
    MEMF(f + 0x2C) = t.center_y;
    MEMF(f + 0x30) = t.center_z;
    MEMF(f + 0x38) = t.distance;

    /* ECX ends as the z slab's sign test, or as the cell height's bits with
     * the inside flag in CL. */
    if (t.z_tested) {
        uint32_t direction_z, offset_z;
        memcpy(&direction_z, (const void *)ADDR(g_edi + 8), 4);
        memcpy(&offset_z, &t.offset[2], 4);
        g_ecx = direction_z ^ offset_z;
    } else {
        g_ecx = (MEM32(cell_size + 4) & ~0xffu) | (uint32_t)t.inside;
    }
    g_edx = (uint32_t)t.y_slab;
    g_eax = hit;
    g_flag_k = FK_ADD;
    g_flag_a = e - 0x28;
    g_flag_b = 0x28;
    g_flag_cf = g_flag_a + 0x28 < g_flag_a;
    g_esp = e + 4;
}

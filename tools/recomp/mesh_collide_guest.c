/* 0x00570040, the query of a collision mesh for the contacts of a box. The
 * game's frame is 0x1fd4 bytes and holds every intermediate result. The
 * adapter keeps those in the frame structure of the readable code, below the
 * original frame, so that the callees see their arguments in guest memory.
 * What the original leaves in its frame is dead on return, so the adapter
 * does not copy it. It leaves the saved registers, the saved ebp and the
 * updated contact pointer in the argument slot, as the original does.
 *
 * The callees are the lifted functions, or their readable versions where the
 * link wraps them. Ecx, edx and the flags are dead on return: the only
 * caller (0x00569F24) overwrites each before it reads it. */
#include "recomp_types.h"
#include "physics/mesh_collide.h"

#include <stddef.h>
#include <string.h>

extern void sub_0056D6D0(void);
extern void sub_00562BB0(void);
extern void sub_0056D3D0(void);
extern void sub_00571080(void);
extern void sub_0056F7D0(void);

typedef struct {
    uint32_t frame; /* the guest address of the frame structure */
    uint32_t sp;    /* scratch where the arguments are composed */
    uint32_t saved; /* where the original's frame ends: its saved registers lie here */
} Callee;

static unsigned char *guest_base(void)
{
    return (unsigned char *)ADDR(0);
}


static uint32_t member(const Callee *callee, size_t offset)
{
    return callee->frame + (uint32_t)offset;
}

/* Each callee runs where the original calls it: its arguments end at the
 * frame's saved registers. What a callee reads of its own stale frame is then
 * the same. */
static uint32_t slot(const Callee *callee, unsigned arguments)
{
    return callee->saved - 4 - 4 * arguments;
}

static void invoke(const Callee *callee, unsigned arguments, void (*function)(void))
{
    const uint32_t caller = g_cur_func, sp = slot(callee, arguments);
    for (unsigned i = 0; i < arguments; ++i)
        MEM32(sp + 4 + 4 * i) = MEM32(callee->sp + 4 + 4 * i);
    MEM32(sp) = RECOMP_RETADDR;
    g_esp = sp;
    function();
    g_cur_func = caller;
}

static void hook_transform_bounds(void *context, Fo2MeshQueryFrame *frame, uint32_t transform,
                                  uint32_t center, uint32_t half)
{
    const Callee *callee = context;
    MEM32(callee->sp + 4) = transform;
    MEM32(callee->sp + 8) = center;
    MEM32(callee->sp + 12) = half;
    g_ecx = member(callee, offsetof(Fo2MeshQueryFrame, bounds));
    (void)frame;
    invoke(callee, 3, sub_0056D6D0);
}

/* The first and last cell in esi and edx, the cell size in eax. The frame and
 * the reach are on the stack, popped by the caller. */
static bool hook_cell_box(void *context, Fo2MeshQueryFrame *frame)
{
    const Callee *callee = context;
    /* The original never writes the fourth word of the first three rows of the
     * reach; the cell test can read what the frame held there. */
    for (unsigned row = 0; row < 3; ++row)
        frame->reach[4 * row + 3] = MEMF(callee->saved + 0x1ac + 0x10 * row);
    MEM32(callee->sp + 4) = member(callee, offsetof(Fo2MeshQueryFrame, frame));
    MEM32(callee->sp + 8) = member(callee, offsetof(Fo2MeshQueryFrame, reach));
    g_esi = member(callee, offsetof(Fo2MeshQueryFrame, low));
    g_edx = member(callee, offsetof(Fo2MeshQueryFrame, high));
    g_eax = member(callee, offsetof(Fo2MeshQueryFrame, cell_size));
    invoke(callee, 2, sub_00562BB0);
    return g_eax != 0;
}

static uint32_t hook_unpack(void *context, Fo2MeshQueryFrame *frame, uint32_t grid, uint32_t count)
{
    const Callee *callee = context;
    MEM32(callee->sp + 4) = member(callee, offsetof(Fo2MeshQueryFrame, triangles));
    MEM32(callee->sp + 8) = member(callee, offsetof(Fo2MeshQueryFrame, leaves));
    MEM32(callee->sp + 12) = count;
    MEM32(callee->sp + 16) = FO2_MESH_QUERY_TRIANGLES;
    /* The original keeps the block pairs at +0x7e0 of its frame, below the
     * space it later hands 0x0056F7D0 for the contacts it keeps. */
    memcpy((void *)ADDR(callee->saved + 0x7e0), frame->leaves, 8 * (size_t)(count + 1));
    g_ecx = grid;
    invoke(callee, 4, sub_0056D3D0);
    return g_eax;
}

/* The triangle in eax; the rest on the stack, popped by the caller. */
static uint32_t hook_contact(void *context, Fo2MeshQueryFrame *frame, const Fo2MeshQuery *query,
                             const Fo2Triangle *record, uint32_t out)
{
    const Callee *callee = context;
    MEM32(callee->sp + 4) = out;
    MEM32(callee->sp + 8) = record->unknown_01;
    MEM32(callee->sp + 12) = record->unknown_00;
    MEM32(callee->sp + 16) = query->body;
    MEM32(callee->sp + 20) = member(callee, offsetof(Fo2MeshQueryFrame, world_to_box));
    MEM32(callee->sp + 24) = member(callee, offsetof(Fo2MeshQueryFrame, box_to_world));
    MEM32(callee->sp + 28) = member(callee, offsetof(Fo2MeshQueryFrame, half));
    MEM32(callee->sp + 32) = query->depth_from_box;
    g_eax = member(callee, offsetof(Fo2MeshQueryFrame, triangle));
    (void)frame;
    invoke(callee, 8, sub_00571080);
    return g_eax;
}

/* The contacts to reduce in edi; the buffer for the kept ones, the limit and
 * the count on the stack. */
static uint32_t hook_reduce(void *context, Fo2MeshQueryFrame *frame, uint32_t contacts,
                            uint32_t limit, uint32_t count)
{
    const Callee *callee = context;
    /* The reducer leaves some bytes of the records it keeps as they were. In
     * the original those lie at +0x620 of the frame, where earlier writes
     * (above) and stale stack bytes are. */
    memcpy(frame->kept, (const void *)ADDR(callee->saved + 0x620), sizeof frame->kept);
    MEM32(callee->sp + 4) = member(callee, offsetof(Fo2MeshQueryFrame, kept));
    MEM32(callee->sp + 8) = limit;
    MEM32(callee->sp + 12) = count;
    g_edi = contacts;
    g_ebx = count;
    invoke(callee, 3, sub_0056F7D0);
    return g_eax;
}

void __wrap_sub_00570040(void)
{
    const uint32_t entry = g_esp, bp = entry - 4;
    const uint32_t ebp = g_ebp, ebx = g_ebx, esi = g_esi, edi = g_edi;
    /* push ebp; and esp, -16; sub esp, 0x1fd4; push ebx, esi, edi. */
    const uint32_t top = bp & ~15u, saved = top - 0x1fd4 - 12;
    /* Below the callees' stacks, which end at most 0x2000 bytes under the frame. */
    const uint32_t frame_address = (saved - 0x2000 - (uint32_t)sizeof(Fo2MeshQueryFrame)) & ~15u;
    Callee callee = {frame_address, frame_address - 0x40, saved};
    const Fo2MeshQuery query = {MEM32(entry + 8), MEM32(entry + 12), MEM32(entry + 16),
                                MEM32(entry + 20), MEM32(entry + 24), MEM32(entry + 28)};
    const Fo2MeshQueryHooks hooks = {&callee, hook_transform_bounds, hook_cell_box, hook_unpack,
                                     hook_contact, hook_reduce};
    Fo2MeshQueryFrame *frame = (Fo2MeshQueryFrame *)ADDR(frame_address);

    const Fo2MeshQueryResult result = fo2_mesh_query(guest_base(), &query, frame, &hooks);

    MEM32(bp) = ebp;
    MEM32(saved + 8) = ebx;
    MEM32(saved + 4) = esi;
    MEM32(saved) = edi;
    MEM32(entry + 16) = result.contacts_end;
    g_eax = result.count;
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_ebp = ebp;
    g_esp = entry + 0x20;
}

/* 0x005692B0, the narrowphase (ret 4, the world on the stack). The readable
 * code works in the original's frame, which this adapter places where the
 * original has it: below the saved ebp, aligned to 16, 0x324 bytes under the
 * entry, then three saved registers. The callees see their arguments pushed as
 * the original pushes them. The lifted callees (0x00436A30, 0x006035E0) and
 * the indirect calls stay lifted. On return the saved registers and ebp are
 * restored and the arguments popped; eax, ecx, edx, the flags and the x87
 * scratch are what the caller does not read (0x0056C8C7). */
#include "recomp_types.h"
#include "physics/narrowphase.h"

extern void __wrap_sub_005691C0(void);
extern void __wrap_sub_0056A6B0(void);
extern void __wrap_sub_0056F770(void);
extern void __wrap_sub_0056A850(void);
extern void __wrap_sub_00564AA0(void);
extern void __wrap_sub_00565DC0(void);
extern void __wrap_sub_00570040(void);

typedef struct {
    uint32_t top;   /* the frame */
    uint32_t ebp, ebx, esi, edi;
    Fo2NarrowRegs regs;
} NarrowFrame;

/* A direct call of the original (0x00436A30, 0x006035E0) does not touch
 * icall_va; an indirect one records its target. */
static void call_guest(uint32_t address, int indirect)
{
    if (indirect)
        g_cpu.icall_va = address;
    recomp_func_t function = recomp_lookup_manual(address);
    if (!function)
        function = recomp_lookup(address);
    if (!function)
        function = recomp_lookup_import(address);
    if (function)
        function();
    else
        g_eax = 0;
}

static void enter(const NarrowFrame *f, uint32_t pushed)
{
    g_ebx = f->regs.ebx;
    g_esi = f->regs.esi;
    g_edi = f->regs.edi;
    g_esp = f->top - 4 * pushed - 4;
    MEM32(g_esp) = RECOMP_RETADDR;
}

static int hook_collide_pair(void *context, uint32_t world, uint32_t first, uint32_t second,
                             uint32_t contacts, int limit)
{
    const NarrowFrame *f = context;
    (void)first;
    (void)second;
    MEM32(f->top - 4) = (uint32_t)limit;
    MEM32(f->top - 8) = contacts;
    MEM32(f->top - 12) = world;
    enter(f, 3);
    __wrap_sub_005691C0();
    return (int)g_eax;
}

static void hook_inherit(void *context, uint32_t body, uint32_t other)
{
    const NarrowFrame *f = context;
    g_eax = body;
    g_ecx = other;
    enter(f, 0);
    __wrap_sub_0056A6B0();
}

static void hook_release_group(void *context, uint32_t group)
{
    const NarrowFrame *f = context;
    g_eax = group;
    enter(f, 0);
    __wrap_sub_0056F770();
}

static void hook_body_callback(void *context, uint32_t function, uint32_t step, uint32_t argument)
{
    const NarrowFrame *f = context;
    MEM32(f->top - 4) = argument;
    MEM32(f->top - 8) = step;
    enter(f, 2);
    call_guest(function, 1);
}

static void hook_add_joint(void *context, uint32_t world, uint32_t body, uint32_t other,
                           uint32_t contact, uint32_t flags)
{
    const NarrowFrame *f = context;
    (void)other;
    MEM32(f->top - 4) = flags;
    MEM32(f->top - 8) = contact;
    MEM32(f->top - 12) = body;
    MEM32(f->top - 16) = world;
    enter(f, 4);
    __wrap_sub_0056A850();
}

static void hook_copy_record(void *context, uint32_t to, uint32_t from)
{
    const NarrowFrame *f = context;
    g_eax = to;
    g_ecx = from;
    enter(f, 0);
    call_guest(0x00436A30u, 0);
}

static void hook_event(void *context, uint32_t function, uint32_t event)
{
    const NarrowFrame *f = context;
    MEM32(f->top - 4) = event;
    enter(f, 1);
    call_guest(function, 1);
}

static uint32_t hook_resize(void *context, uint32_t block, uint32_t bytes)
{
    const NarrowFrame *f = context;
    MEM32(f->top - 4) = bytes;
    MEM32(f->top - 8) = block;
    enter(f, 2);
    call_guest(0x006035E0u, 0);
    return g_eax;
}

static void hook_detach(void *context, uint32_t body)
{
    const NarrowFrame *f = context;
    g_eax = body;
    enter(f, 0);
    __wrap_sub_00564AA0();
}

static void hook_release_body(void *context, uint32_t body)
{
    const NarrowFrame *f = context;
    g_eax = body;
    enter(f, 0);
    __wrap_sub_00565DC0();
}

static int hook_mesh(void *context, uint32_t grid, uint32_t body, uint32_t contacts, uint32_t table,
                     int limit, int flag)
{
    const NarrowFrame *f = context;
    MEM32(f->top - 4) = (uint32_t)flag;
    MEM32(f->top - 8) = (uint32_t)limit;
    MEM32(f->top - 12) = table;
    MEM32(f->top - 16) = contacts;
    MEM32(f->top - 20) = body;
    MEM32(f->top - 24) = grid;
    MEM32(f->top - 28) = f->top + 0xC;
    enter(f, 7);
    __wrap_sub_00570040();
    return (int)g_eax;
}

void __wrap_sub_005692B0(void)
{
    const uint32_t entry = g_esp, ebp = g_ebp, ebx = g_ebx, esi = g_esi, edi = g_edi;
    const uint32_t world = MEM32(entry + 4);
    const uint32_t top = (((entry - 4) & ~15u) - 0x324u) - 12u;
    NarrowFrame frame = {top, ebp, ebx, esi, edi, {ebx, esi, edi}};
    const Fo2NarrowHooks hooks = {
        &frame, &frame.regs, hook_collide_pair, hook_inherit, hook_release_group, hook_body_callback,
        hook_add_joint, hook_copy_record, hook_event, hook_resize, hook_detach,
        hook_release_body, hook_mesh
    };
    MEM32(entry - 4) = ebp;
    MEM32(top + 8) = ebx;
    MEM32(top + 4) = esi;
    MEM32(top) = edi;
    g_ebp = entry - 4;
    fo2_narrowphase((unsigned char *)ADDR(0), world, top, &hooks);
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_ebp = ebp;
    g_esp = entry + 8;
}

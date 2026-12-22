/* 0x0056C850, the world step (ret 8: the world and the time step on the stack).
 *
 * The lifted function starts with a hook of the runtime (the race physics step:
 * it stamps the time and, with FO2_PHYSICS_HALF, asks to skip every other
 * step and rewrites the time step at [esp+8]). The adapter makes the same
 * call first, so that the hook keeps working when the lifted function is
 * replaced; a skipped step returns at once, as the lifted one does.
 *
 * Everything the step calls is called as the lifted code calls it, through
 * the game's dispatch (the readable versions are what the dispatch reaches
 * in the game), with the arguments where the original has them: the frame of
 * the lifted function is 0x814 bytes below the entry plus four saved registers,
 * and the callees' frames follow it. Their frames matter because a callee
 * leaves words of its own frame that a later callee reads (the narrowphase's
 * contacts). The readable code keeps the list of bodies of an island on its own
 * stack, which no callee reads.
 *
 * eax, ecx, edx and the flags are what the last operation of the lifted
 * function left (its only caller, 0x00472847, overwrites them before it reads
 * them); the adapter does not reproduce them. */
#include "recomp_types.h"
#include "physics/world_step.h"

extern void recomp_hook(uint32_t va);
extern uint32_t g_recomp_skip_function;

typedef struct {
    uint32_t top;   /* the lifted function's esp after its four pushes */
} StepFrame;

static void call_guest(uint32_t address)
{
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

/* Place the return address under `pushed` words of arguments and call. */
static void call_at(const StepFrame *f, uint32_t pushed, uint32_t address)
{
    g_esp = f->top - 4 * pushed - 4;
    MEM32(g_esp) = RECOMP_RETADDR;
    call_guest(address);
    g_esp = f->top;
}

static void step_scan(void *context, uint32_t world)
{
    const StepFrame *f = context;
    MEM32(f->top - 4) = world;
    call_at(f, 1, 0x00565F10u);
}

static void step_rebuild(void *context, uint32_t body)
{
    const StepFrame *f = context;
    g_ebx = body;
    call_at(f, 0, 0x00564A20u);
}

static void step_callback(void *context, uint32_t function, uint32_t step, uint32_t argument)
{
    const StepFrame *f = context;
    g_eax = function;
    g_ecx = argument;
    MEM32(f->top - 4) = argument;
    MEM32(f->top - 8) = step;
    call_at(f, 2, function);
}

static void step_narrowphase(void *context, uint32_t world)
{
    const StepFrame *f = context;
    MEM32(f->top - 4) = world;
    call_at(f, 1, 0x005692B0u);
}

static uint32_t step_resize(void *context, uint32_t block, uint32_t bytes)
{
    const StepFrame *f = context;
    MEM32(f->top - 4) = bytes;
    MEM32(f->top - 8) = block;
    call_at(f, 2, 0x006035E0u);
    return g_eax;
}

static void step_solve(void *context, uint32_t world, uint32_t bodies, uint32_t joints)
{
    const StepFrame *f = context;
    MEM32(f->top - 4) = world;
    g_edx = bodies;
    g_ecx = joints;
    call_at(f, 1, 0x00573780u);
}

static void step_update_sweep(void *context, uint32_t world, uint32_t sentinel)
{
    const StepFrame *f = context;
    MEM32(f->top - 4) = sentinel;
    MEM32(f->top - 8) = world;
    call_at(f, 2, 0x0056EA50u);
}

static void step_release(void *context, uint32_t world, uint32_t body)
{
    const StepFrame *f = context;
    g_eax = body;
    g_edi = world;
    call_at(f, 0, 0x00565DC0u);
}

void __wrap_sub_0056C850(void)
{
    recomp_hook(0x0056C850u);
    const uint32_t entry = g_esp;
    if (g_recomp_skip_function) {
        g_recomp_skip_function = 0;
        g_esp = entry + 12;
        return;
    }
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    const uint32_t world = MEM32(entry + 4), step = MEM32(entry + 8);
    StepFrame frame = {entry - 0x814u - 16u};
    const Fo2WorldStepHooks hooks = {
        &frame, step_scan, step_rebuild, step_callback, step_narrowphase, step_resize, step_solve,
        step_update_sweep, step_release
    };
    g_edi = world;
    fo2_world_step((unsigned char *)ADDR(0), world, step, &hooks);
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 12;
}

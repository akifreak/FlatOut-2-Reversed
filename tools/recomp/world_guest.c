/* The world's handling of a body's place in the sweep. The world (the grid
 * of the sweep, with a vector of queued bodies at +0x8D0) arrives in a
 * register that differs between the three routines. */
#include "recomp_types.h"
#include "physics/world.h"

extern void sub_0054C7A0(void);
extern void sub_0054D260(void);
extern void __wrap_sub_0056E540(void);
extern void __wrap_sub_0056E8A0(void);
extern void __wrap_sub_005643B0(void);

static void test_flag(uint32_t value)
{
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = value;
    g_flag_cf = 0;
}

static void test_high(uint32_t value, uint32_t mask)
{
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (uint32_t)HI8(value) << 24;
    g_flag_b = mask << 24;
    g_flag_cf = 0;
}

/* Append the body in esi to the vector at edi + 0x8D0, growing it through the
 * lifted routine when it is full. The return address slot is at sp. */
static void queue_body(uint32_t sp, uint32_t flags)
{
    g_ecx = MEM32(g_edi + 0x8d4);
    g_eax = flags | FO2_BODY_QUEUED;
    test_flag(g_eax);
    g_flag_k = FK_ADD;
    g_flag_a = g_edi;
    g_flag_b = 0x8d0;
    g_flag_cf = g_edi + 0x8d0 < g_edi;
    g_edi += 0x8d0;
    MEM32(g_esi + 0xb8) = g_eax;
    g_eax = MEM32(g_edi + 8);
    g_flag_k = FK_CMP;
    g_flag_a = g_eax;
    g_flag_b = g_ecx;
    g_flag_cf = g_eax < g_ecx;
    if (g_eax == g_ecx) {
        MEM32(sp) = RECOMP_RETADDR;
        g_esp = sp;
        sub_0054C7A0();
    }
    g_eax = MEM32(g_edi + 4);
    MEM32(g_eax) = g_esi;
    g_flag_k = FK_ADD;
    g_flag_a = g_eax;
    g_flag_b = 4;
    g_flag_cf = g_eax + 4 < g_eax;
    g_eax += 4;
    MEM32(g_edi + 4) = g_eax;
}

/* After the sweep call: queue the body when it has an attachment. */
static void finish_body(uint32_t sp)
{
    g_eax = MEM32(g_esi + 0x150);
    test_flag(g_eax);
    if (!g_eax)
        return;
    uint32_t flags = g_eax = MEM32(g_esi + 0xb8);
    test_high(g_eax, 0x10);
    if (flags & FO2_BODY_QUEUED)
        return;
    queue_body(sp, flags);
}

void __wrap_sub_00565C40(void)
{
    const uint32_t top = g_esp, edi = g_edi, world = g_eax;
    MEM32(top - 4) = edi;
    g_edi = world;
    uint32_t flags = g_eax = MEM32(g_esi + 0xb8);
    test_high(flags, 2);
    if (fo2_body_enter_sweep(&flags)) {
        g_eax = flags;
        test_flag(g_eax);
        MEM32(g_esi + 0xb8) = flags;
        g_eax = g_esi;
        MEM32(top - 8) = RECOMP_RETADDR;
        g_esp = top - 8;
        __wrap_sub_0056E540();
        finish_body(top - 8);
    }
    g_edi = edi;
    g_esp = top + 4;
}

void __wrap_sub_00565E30(void)
{
    const uint32_t top = g_esp, esi = g_esi, edi = g_edi;
    MEM32(top - 4) = esi;
    g_esi = g_eax;
    uint32_t flags = g_eax = MEM32(g_esi + 0xb8);
    test_high(flags, 2);
    MEM32(top - 8) = edi;
    g_edi = g_ecx;
    if (flags & FO2_BODY_IN_SWEEP) {
        g_flag_k = FK_NARROW(FK_TEST, 24);
        g_flag_a = (uint32_t)LO8(flags) << 24;
        g_flag_b = 0x30u << 24;
        if (fo2_body_leave_motion(&flags)) {
            g_flag_k = FK_TEST;
            g_flag_a = g_eax;
            g_flag_b = 0xFFFFFFCFu;
            g_eax = flags;
            MEM32(g_esi + 0xb8) = flags;
            MEM32(top - 12) = RECOMP_RETADDR;
            g_esp = top - 12;
            __wrap_sub_0056E8A0();
            finish_body(top - 12);
        }
    }
    g_edi = edi;
    g_esi = esi;
    g_esp = top + 4;
}

void __wrap_sub_00565DC0(void)
{
    const uint32_t top = g_esp, body = g_eax, esi = g_esi;
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (uint32_t)MEM8(body + 0xb8) << 24;
    g_flag_b = 1u << 24;
    g_flag_cf = 0;
    if (MEM8(body + 0xb8) & FO2_BODY_ACTIVE) {
        g_ecx = MEM32(body + 0x15c);
        test_flag(g_ecx);
        if (!g_ecx)
            MEM32(body + 0x12c) = 0;
        MEM32(top - 4) = esi;
        MEM32(top - 8) = RECOMP_RETADDR;
        g_esp = top - 8;
        __wrap_sub_005643B0();
        g_edx = MEM32(body + 0xb8);
        g_ecx = MEM32(body + 0x160);
        g_esi = MEM32(g_ecx + 4);
        g_flag_k = FK_TEST;
        g_flag_a = g_edx;
        g_flag_b = FO2_BODY_RELEASE_MASK;
        g_flag_cf = 0;
        MEM32(body + 0xb8) = fo2_body_release_flags(g_edx);
        g_edx = MEM32(g_ecx);
        MEM32(g_edx + 4) = g_esi;
        MEM32(g_esi) = g_edx;
        g_edx = MEM32(0x69d2fc);
        MEM32(g_ecx) = g_edx;
        MEM32(0x69d2fc) = g_ecx;
        g_flag_k = FK_DEC;
        g_flag_a = MEM32(g_edi + 0x8e8);
        g_flag_b = 1;
        MEM32(g_edi + 0x8e8) = g_flag_a - 1;
        MEM32(body + 0x160) = 0;
        g_esi = esi;
    }
    g_esp = top + 4;
}

/* Body in ebx and world in ecx. The shared pool of list nodes is at 0x69D2FC;
 * an empty pool grows through the generic refill, like the sweep's pairs. */
void __wrap_sub_00565D50(void)
{
    enum { POOL = 0x69d2fc };
    const uint32_t top = g_esp, ebp = g_ebp, edi = g_edi, esi = g_esi, body = g_ebx;
    uint32_t flags = g_eax = MEM32(body + 0xb8);
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (uint32_t)LO8(flags) << 24;
    g_flag_b = 1u << 24;
    g_flag_cf = 0;
    if (!fo2_body_join_flags(&flags)) {
        g_esp = top + 4;
        return;
    }
    MEM32(top - 4) = ebp;
    MEM32(top - 8) = edi;
    g_eax = flags;
    test_flag(g_eax);
    MEM32(body + 0xb8) = flags;
    g_eax = MEM32(POOL);
    g_edi = g_ecx;
    g_ebp = MEM32(g_edi + 0x8dc);
    g_flag_k = FK_ADD;
    g_flag_a = g_edi;
    g_flag_b = 0x8dc;
    g_flag_cf = g_edi + 0x8dc < g_edi;
    g_edi += 0x8dc;
    test_flag(g_eax);
    if (!g_eax) {
        MEM32(top - 12) = esi;
        g_esi = POOL;
        MEM32(top - 16) = RECOMP_RETADDR;
        g_esp = top - 16;
        sub_0054D260();
        g_eax = MEM32(POOL);
        test_flag(g_eax);
        g_esi = esi;
    }
    if (g_eax) {
        g_ecx = MEM32(g_eax);
        MEM32(POOL) = g_ecx;
    }
    g_edx = MEM32(g_edi);
    const Fo2BodyLink link = fo2_world_link_body((unsigned char *)ADDR(0), g_edi, g_eax, body);
    g_ecx = link.count;
    g_flag_k = FK_INC;
    g_flag_a = link.count - 1u;
    g_flag_b = 1;
    MEM32(body + 0x160) = g_eax;
    g_edi = edi;
    g_ebp = ebp;
    g_esp = top + 4;
}

static unsigned char *guest_base(void)
{
    return (unsigned char *)ADDR(0);
}

/* The group header in eax and the body in ecx. */
void __wrap_sub_0056F750(void)
{
    const uint32_t group = g_eax, body = g_ecx;
    g_flag_k = FK_INC;
    g_flag_a = MEM32(group);
    g_flag_b = 1;
    g_edx = MEM32(group + 4);
    fo2_group_push(guest_base(), group, body);
    g_esp += 4;
}

/* The group header in eax. */
void __wrap_sub_0056F770(void)
{
    const uint32_t first = MEM32(g_eax + 4);
    g_edx = 0;
    if (first) {
        MEM32(g_esp - 4) = g_esi;
        g_ecx = 0xFFFFFFBFu;
        fo2_group_release(guest_base(), g_eax);
    }
    g_eax = 0;
    g_flag_k = FK_CMP;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 4;
}

/* The group header in ecx. */
void __wrap_sub_0056F7A0(void)
{
    fo2_group_adopt(guest_base(), g_ecx);
    g_eax = 0;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 4;
}

/* The object in ecx and the record on the stack. */
void __wrap_sub_0056F2B0(void)
{
    const uint8_t object_byte = MEM8(g_ecx + 8);
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (uint32_t)object_byte << 24;
    g_flag_b = 1u << 24;
    g_flag_cf = 0;
    g_ecx = MEM32(g_esp + 4);
    fo2_pair_mode((uint32_t *)ADDR(g_ecx), object_byte);
    g_eax = MEM32(g_ecx);
    g_esp += 8;
}

extern void __wrap_sub_0056D830(void);

/* The scan keeps 0x6020 bytes on the stack and pushes four registers, so the
 * nested calls run below the frame at fixed depths from the entry. */
typedef struct {
    uint32_t entry, world;
} ScanFrame;

static bool scan_overlap(void *context, uint32_t body, uint32_t other)
{
    const ScanFrame *frame = context;
    const uint32_t sp = frame->entry - 0x6038;
    g_eax = other;
    g_esi = MEM32(other + 0xbc) + 8;
    g_edi = MEM32(body + 0xbc) + 8;
    MEM32(sp + 4) = body;
    MEM32(sp) = RECOMP_RETADDR;
    g_esp = sp;
    __wrap_sub_0056D830();
    return (uint8_t)g_eax != 0;
}

static void scan_push_contact(void *context, uint32_t record, uint32_t other)
{
    const ScanFrame *frame = context;
    const uint32_t vector = frame->world + 0x904;
    g_ebx = record;
    g_ebp = other;
    g_esi = MEM32(other + 0xbc) + 8;
    if (MEM32(vector + 8) == MEM32(vector + 4)) {
        const uint32_t sp = frame->entry - 0x6034;
        g_edi = vector;
        MEM32(sp) = RECOMP_RETADDR;
        g_esp = sp;
        sub_0054C7A0();
    }
    const uint32_t end = MEM32(vector + 4);
    MEM32(end) = record;
    MEM32(vector + 4) = end + 4;
}

static void scan_join(void *context, uint32_t body)
{
    const ScanFrame *frame = context;
    const uint32_t sp = frame->entry - 0x6030;
    g_ebx = body;
    g_ecx = frame->world;
    MEM32(sp) = RECOMP_RETADDR;
    g_esp = sp;
    __wrap_sub_00565D50();
}

/* The world on the stack. The four saved registers come back unchanged; EAX,
 * ECX and EDX hold what the last of the final loops left in them. */
void __wrap_sub_00565F10(void)
{
    static uint32_t marked[FO2_CONTACT_MARK_CAPACITY], joined[FO2_CONTACT_JOIN_CAPACITY];
    const uint32_t entry = g_esp, world = MEM32(entry + 4);
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    ScanFrame frame = {entry, world};
    const Fo2ContactHooks hooks = {scan_overlap, scan_push_contact, scan_join, &frame};
    const Fo2ContactScan scan = fo2_world_scan_contacts(guest_base(), world, &hooks, marked, joined);
    if (scan.joined) {
        g_eax = scan.joined;
    } else {
        g_eax = 0;
        g_ecx = scan.marked ? 0 : world + 0x8dc;
        g_edx = scan.marked ? scan.first_marked : 0;
    }
    /* The flags come from add esp, 0x6020 that frees the frame. */
    g_flag_k = FK_ADD;
    g_flag_a = entry - 0x6020;
    g_flag_b = 0x6020;
    g_flag_cf = g_flag_a + g_flag_b < g_flag_a;
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 8;
}

/* The vector in esi and the count in eax. A vector with less room than
 * count * 36 bytes is reallocated through the game's allocator, which takes the
 * old block and the size. */
extern void sub_006035E0(void);

typedef struct {
    uint32_t top, ebx;
} ReserveFrame;

static uint32_t reserve_reallocate(void *context, uint32_t old_block, uint32_t bytes)
{
    const ReserveFrame *frame = context;
    const uint32_t top = frame->top;
    MEM32(top - 8) = frame->ebx;
    MEM32(top - 12) = bytes;
    MEM32(top - 16) = old_block;
    MEM32(top - 20) = RECOMP_RETADDR;
    g_esp = top - 20;
    sub_006035E0();
    return g_eax;
}

void __wrap_sub_00566220(void)
{
    const uint32_t top = g_esp;
    const uint32_t vector = g_esi, edi = g_edi, ebx = g_ebx, count = g_eax;
    ReserveFrame frame = {top, ebx};
    MEM32(top - 4) = edi;
    g_ecx = MEM32(vector + 8);
    g_edi = count * 36u;
    const uint32_t old_block = MEM32(vector);
    g_eax = old_block;
    g_ecx -= old_block;
    g_ebx = MEM32(vector + 4) - old_block;
    const Fo2VectorReserve r = fo2_vector_reserve_records(guest_base(), vector, count,
                                                          reserve_reallocate, &frame);
    if (r.grown) {
        g_edx = r.new_begin + r.used;
        g_eax = r.new_begin + r.bytes;
        g_flag_k = FK_ADD;
        g_flag_a = r.new_begin;
        g_flag_b = r.bytes;
        g_flag_cf = g_eax < r.new_begin;
    } else {
        g_flag_k = FK_CMP;
        g_flag_a = r.room;
        g_flag_b = r.bytes;
        g_flag_cf = r.room < r.bytes;
    }
    g_ebx = ebx;
    g_edi = edi;
    g_esp = top + 4;
}

/* The world in ebx. The callback of each body is called as the game does, with
 * the registers of the loop. */
typedef struct {
    uint32_t top;
} QueueFrame;

static void queue_call(uint32_t address)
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

static void queue_callback(void *context, uint32_t body, uint32_t step, uint32_t argument,
                           uint32_t cursor, uint32_t end)
{
    const uint32_t top = ((const QueueFrame *)context)->top;
    g_esi = body;
    g_eax = argument;
    g_ecx = step;
    g_edi = cursor;
    g_ebp = end;
    MEM32(top - 16) = argument;
    MEM32(top - 20) = step;
    MEM32(top - 24) = RECOMP_RETADDR;
    g_esp = top - 24;
    queue_call(MEM32(body + 0x150));
    const uint32_t flags = MEM32(body + 0xb8);
    g_edx = flags & ~(uint32_t)FO2_BODY_QUEUED;
    g_edi = cursor + 4;
    g_flag_k = FK_CMP;
    g_flag_a = g_edi;
    g_flag_b = end;
    g_flag_cf = g_edi < end;
    g_esp = top - 12;
}

void __wrap_sub_00565EA0(void)
{
    const uint32_t top = g_esp, world = g_ebx, ebp = g_ebp, edi = g_edi, esi = g_esi;
    QueueFrame frame = {top};
    const uint32_t begin = MEM32(world + 0x8d0), end = MEM32(world + 0x8d4);
    MEM32(top - 4) = ebp;
    MEM32(top - 8) = edi;
    if (begin != end)
        MEM32(top - 12) = esi;
    else {
        g_flag_k = FK_CMP;
        g_flag_a = begin;
        g_flag_b = end;
        g_flag_cf = begin < end;
    }
    fo2_world_run_queue(guest_base(), world, queue_callback, &frame);
    g_edx = begin;
    g_edi = edi;
    g_ebp = ebp;
    g_esi = esi;
    g_esp = top + 4;
}

/* The body in eax and the world in ecx. */
extern void sub_005FFC40(void);
extern void __wrap_sub_00565DC0(void);
extern void __wrap_sub_0056E7F0(void);

typedef struct {
    uint32_t top, world, end;
} RemoveFrame;

static void remove_release(void *context, uint32_t body)
{
    const RemoveFrame *frame = context;
    g_eax = body;
    MEM32(frame->top - 12) = RECOMP_RETADDR;
    g_esp = frame->top - 12;
    __wrap_sub_00565DC0();
}

static void remove_leave_sweep(void *context, uint32_t body)
{
    const RemoveFrame *frame = context;
    g_eax = frame->world;
    MEM32(frame->top - 12) = body + 0x40;
    MEM32(frame->top - 16) = RECOMP_RETADDR;
    g_esp = frame->top - 16;
    __wrap_sub_0056E7F0();
}

static void remove_move(void *context, uint32_t destination, uint32_t source, uint32_t bytes)
{
    const RemoveFrame *frame = context;
    g_esi = MEM32(frame->world + 0x8d4);
    g_ecx = bytes;
    g_edx = source;
    g_eax = destination;
    MEM32(frame->top - 12) = bytes;
    MEM32(frame->top - 16) = source;
    MEM32(frame->top - 20) = destination;
    MEM32(frame->top - 24) = RECOMP_RETADDR;
    g_esp = frame->top - 24;
    sub_005FFC40();
}

void __wrap_sub_00565CB0(void)
{
    const uint32_t top = g_esp, body = g_eax, world = g_ecx, esi = g_esi, edi = g_edi;
    RemoveFrame frame = {top, world, 0};
    const Fo2RemoveHooks hooks = {remove_release, remove_leave_sweep, remove_move, &frame};
    MEM32(top - 4) = esi;
    g_esi = body;
    g_eax = MEM32(body + 0xb8);
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (uint32_t)HI8(g_eax) << 24;
    g_flag_b = 2u << 24;
    g_flag_cf = 0;
    MEM32(top - 8) = edi;
    g_edi = world;
    const Fo2BodyRemoval r = fo2_world_remove_body(guest_base(), world, body, &hooks);
    if (r.in_sweep && !r.moved) {
        g_edx = r.flags;
        g_eax = r.flags;
        g_flag_k = FK_NARROW(FK_TEST, 24);
        g_flag_a = (uint32_t)HI8(g_eax) << 24;
        g_flag_b = 0x10u << 24;
        g_flag_cf = 0;
    }
    if (r.queued) {
        if (!r.moved) {
            g_eax = r.position;
            g_ecx = r.slots;
            g_edx = r.flags;
        }
        g_flag_k = FK_ADD;
        g_flag_a = r.old_end;
        g_flag_b = 0xFFFFFFFCu;
        g_flag_cf = r.old_end + 0xFFFFFFFCu < r.old_end;
    }
    g_esi = esi;
    g_edi = edi;
    g_esp = top + 4;
}

/* The world in edi. The sweep (0x0056E180) and the four blocks are called with the
 * stack as the game has it: nothing is popped between the calls to the allocator. */
extern void __wrap_sub_0056E180(void);

typedef struct {
    uint32_t top, world, calls;
} CreateFrame;

static void create_init_sweep(void *context, uint32_t world)
{
    const CreateFrame *frame = context;
    g_eax = world;
    MEM32(frame->top - 12) = RECOMP_RETADDR;
    g_esp = frame->top - 12;
    __wrap_sub_0056E180();
    g_ebx = 0;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
}

static uint32_t create_allocate(void *context, uint32_t bytes)
{
    CreateFrame *frame = context;
    const uint32_t sp = frame->top - 12 - 8 * frame->calls++;
    MEM32(sp) = bytes;
    MEM32(sp - 4) = 0;
    MEM32(sp - 8) = RECOMP_RETADDR;
    g_esp = sp - 8;
    sub_006035E0();
    return g_eax;
}

static void create_reserve(void *context, uint32_t vector, uint32_t count)
{
    const CreateFrame *frame = context;
    g_eax = count;
    g_esi = vector;
    MEM32(frame->top - 12) = RECOMP_RETADDR;
    g_esp = frame->top - 12;
    __wrap_sub_00566220();
}

void __wrap_sub_00565A10(void)
{
    const uint32_t top = g_esp, world = g_edi, ebx = g_ebx, esi = g_esi;
    CreateFrame frame = {top, world, 0};
    const Fo2WorldHooks hooks = {create_init_sweep, create_allocate, create_reserve, &frame};
    MEM32(top - 4) = ebx;
    MEM32(top - 8) = esi;
    fo2_world_create(guest_base(), world, &hooks);
    g_eax = world;
    g_ebx = ebx;
    g_esi = esi;
    g_esp = top + 4;
}

/* The world in esi. */
extern void sub_006023ED(void);
extern void sub_0054D440(void);
extern void __wrap_sub_005661F0(void);

typedef struct {
    uint32_t top, world, frees;
} DestroyFrame;

static void destroy_release(void *context, uint32_t block)
{
    DestroyFrame *frame = context;
    /* The three blocks of the contacts are freed one after the other, their
     * arguments left on the stack until all three are done. */
    const unsigned call = frame->frees++;
    const uint32_t at = frame->top - 4 * (call >= 1 && call <= 3 ? call : 1);
    if (call == 2)
        g_ecx = block;
    else if (call == 3)
        g_edx = block;
    else
        g_eax = block;
    MEM32(at) = block;
    MEM32(at - 4) = RECOMP_RETADDR;
    g_esp = at - 4;
    sub_006023ED();
    if (call == 3)
        g_esp = frame->top;
}

static void destroy_clear(void *context, uint32_t sentinel)
{
    const DestroyFrame *frame = context;
    g_edx = sentinel;
    MEM32(frame->top - 4) = RECOMP_RETADDR;
    g_esp = frame->top - 4;
    __wrap_sub_005661F0();
}

static void destroy_pool(void *context, uint32_t pool)
{
    const DestroyFrame *frame = context;
    MEM32(frame->top - 4) = g_ebx;
    g_ebx = pool;
    MEM32(frame->top - 8) = RECOMP_RETADDR;
    g_esp = frame->top - 8;
    sub_0054D440();
}

void __wrap_sub_00565B90(void)
{
    const uint32_t top = g_esp, world = g_esi, ebx = g_ebx;
    DestroyFrame frame = {top, world, 0};
    const Fo2WorldDestroyHooks hooks = {destroy_release, destroy_clear, destroy_pool, &frame};
    fo2_world_destroy(guest_base(), world, &hooks);
    g_ebx = ebx;
    g_esp = top + 4;
}

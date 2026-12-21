/* The solver passes pointers to 32-bit cursors. Keep the native pointers
 * local and publish only guest addresses, including stack temporaries. */
#include "recomp_types.h"
#include "physics/solver.h"

static void return_after_add(uint32_t bytes)
{
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - bytes;
    g_flag_b = bytes;
    g_flag_cf = g_esp < bytes;
    g_esp += 4;
}

void __wrap_sub_00572CE0(void)
{
    g_eax = MEM32(g_esp + 4);
    g_ecx = MEM32(g_esp + 8);
    g_edx = g_esp - 12;
    const Fo2AngularMomentum momentum = fo2_subtract_gyroscopic_torque(
        (float *)ADDR(g_eax), (const float *)ADDR(g_ecx),
        (const float *)ADDR(MEM32(g_esp + 12)));
    MEM32(g_esp - 16) = g_edx;
    memcpy((void *)ADDR(g_edx), momentum.vector, sizeof momentum.vector);
    return_after_add(16);
}

static void advance_cursors(uint32_t dst, uint32_t src, uint32_t count)
{
    const uint32_t bytes = count * sizeof(Fo2ConstraintRow);
    g_eax = MEM32(dst) + bytes;
    g_ecx = MEM32(src) + bytes;
    MEM32(src) = g_ecx;
    MEM32(dst) = g_eax;
}

void __wrap_sub_00572DA0(void)
{
    const int count = (int)g_eax;
    MEM32(g_esp - 12) = g_ebp;
    if (count > 0) {
        MEM32(g_esp - 16) = g_ebx;
        g_edx = MEM32(g_esp + 8);
        Fo2ConstraintRow *dst = (Fo2ConstraintRow *)ADDR(MEM32(g_edi));
        const Fo2ConstraintRow *src = (const Fo2ConstraintRow *)ADDR(MEM32(g_esi));
        fo2_apply_inverse_mass(&dst, &src, count, *(float *)ADDR(g_esp + 4),
                               (const float *)ADDR(g_edx));
        advance_cursors(g_edi, g_esi, count);
        MEM32(g_esp - 8) = g_eax - 16;
        MEM32(g_esp - 4) = g_ecx - 16;
    } else {
        --g_eax;
    }
    return_after_add(8);
}

void __wrap_sub_00572E60(void)
{
    const uint32_t frame = ((g_esp - 4) & ~15u) - 0x60;
    MEM32(g_esp - 4) = g_ebp;
    MEM32(frame + 8) = g_ebx;
    MEM32(frame + 4) = g_esi;
    MEM32(frame) = g_edi;
    const int count = (int)g_eax;
    const uint32_t out = MEM32(g_esp + 4), in = MEM32(g_esp + 8);
    Fo2ConstraintRow *dst = count > 0 ? (Fo2ConstraintRow *)ADDR(MEM32(out)) : NULL;
    const Fo2ConstraintRow *src = count > 0 ? (const Fo2ConstraintRow *)ADDR(MEM32(in)) : NULL;
    const Fo2ScaledMass scaled = fo2_apply_scaled_inverse_mass(
        &dst, &src, count, *(float *)ADDR(g_esp + 12),
        (const float *)ADDR(g_edx), *(float *)ADDR(g_esp + 16));
    memcpy((void *)ADDR(frame + 0x20), scaled.inertia, sizeof scaled.inertia);
    memcpy((void *)ADDR(g_esp + 12), &scaled.inverse_mass, sizeof(float));

    /* The final DEC is the loop countdown, or the initial count check. */
    g_flag_k = FK_DEC;
    g_flag_b = 1;
    g_flag_cf = 0;
    if (count > 0) {
        advance_cursors(out, in, count);
        g_edx = frame + 0x20;
        MEM32(frame + 0x14) = g_eax - 16;
        MEM32(frame + 0x18) = g_edx;
        MEM32(frame + 0x1c) = g_ecx - 16;
        g_flag_a = 1;
    } else {
        g_flag_a = g_eax;
        --g_eax;
        g_ecx = 0;
    }
    g_esp += 4;
}

/* Epilogue ADD ESP, 8 just before RET at the original esp - 8. */
static void add_esp_8(uint32_t entry)
{
    g_flag_k = FK_ADD;
    g_flag_a = entry - 8;
    g_flag_b = 8;
    g_flag_cf = entry - 8 > (uint32_t)-9;
}

/* 0x005720A0 and 0x00572250 share their loop and register use. */
static void matrix_effects(uint32_t e)
{
    const uint32_t matrix = MEM32(e + 4), right = MEM32(e + 8);
    const int count = (int)MEM32(e + 12);
    MEM32(e - 12) = g_ebx;
    MEM32(e - 16) = g_edi;
    g_edx = matrix;
    if (count > 0) {
        MEM32(e - 20) = g_ebp;
        MEM32(e - 24) = g_esi;
        MEM32(e - 4) = count - 1;
        MEM32(e - 8) = 0;
        MEM32(e + 4) = g_edx = matrix + 0x24 * count;
        MEM32(e + 8) = g_eax = right + 0x20 * count;
        g_ecx += 8 + 0x20 * count;
    }
    add_esp_8(e);
    g_esp = e + 4;
}

static void matrix_call(void (*fn)(Fo2SolverMatrixRow *, const Fo2ConstraintRow *,
                                   const Fo2ConstraintRow *, int))
{
    const uint32_t e = g_esp;
    fn((Fo2SolverMatrixRow *)ADDR(MEM32(e + 4)), (const Fo2ConstraintRow *)ADDR(g_ecx),
       (const Fo2ConstraintRow *)ADDR(MEM32(e + 8)), (int)MEM32(e + 12));
    matrix_effects(e);
}

void __wrap_sub_005720A0(void) { matrix_call(fo2_set_constraint_matrix); }
void __wrap_sub_00572250(void) { matrix_call(fo2_add_constraint_matrix); }

/* Both right-hand sides run a loop unrolled by four, then single rows. */
typedef struct {
    uint32_t blocks, done; /* blocks of four, rows in them */
} Unrolled;

static Unrolled unrolled(int count)
{
    const uint32_t blocks = count >= 4 ? (((uint32_t)count - 4) >> 2) + 1 : 0;
    return (Unrolled){blocks, 4 * blocks};
}

/* The last flags of 0x00572420: DEC on the single-row counter after
 * ADD EDX, 4, or the CMP that found no single rows left. */
static void rhs_flags(int count, Unrolled u, uint32_t edx)
{
    if (count > 0 && (int)u.done < count) {
        g_flag_k = FK_DEC;
        g_flag_a = g_flag_b = 1;
        g_flag_cf = edx < 4;
    } else {
        g_flag_k = FK_CMP;
        g_flag_a = u.done;
        g_flag_b = (uint32_t)count;
        g_flag_cf = u.done < (uint32_t)count;
    }
}

void __wrap_sub_00572420(void)
{
    const uint32_t e = g_esp, out = MEM32(e + 4), bias = MEM32(e + 8);
    const int count = (int)MEM32(e + 16);
    float scale;
    memcpy(&scale, (void *)ADDR(e + 12), sizeof scale);
    fo2_constraint_rhs((float *)ADDR(out), (const float *)ADDR(bias), scale, count,
                       (const Fo2ConstraintRow *)ADDR(g_eax), (const Fo2ConstraintRow *)ADDR(g_ecx));
    const Unrolled u = unrolled(count);
    MEM32(e - 4) = g_ecx;
    MEM32(e - 8) = g_ebx;
    MEM32(e - 12) = g_ebp;
    MEM32(e - 16) = g_esi;
    MEM32(e - 20) = g_edi;
    if (u.blocks) {
        MEM32(e - 4) = g_ecx = u.done;
        g_edx = out + 4 + 4 * u.done;
    }
    if (count > 0) {
        g_eax += 0x20 * count;
        if ((int)u.done < count)
            g_edx = out + 4 * count;
    }
    rhs_flags(count, u, g_edx);
    g_esp = e + 4;
}

void __wrap_sub_005725B0(void)
{
    const uint32_t e = g_esp, out = MEM32(e + 4), rows_a = MEM32(e + 8), bias = MEM32(e + 12);
    const int count = (int)MEM32(e + 20);
    float scale;
    memcpy(&scale, (void *)ADDR(e + 16), sizeof scale);
    fo2_constraint_rhs_pair((float *)ADDR(out), (const Fo2ConstraintRow *)ADDR(rows_a),
                            (const float *)ADDR(bias), scale, count,
                            (const Fo2ConstraintRow *)ADDR(g_eax), (const Fo2ConstraintRow *)ADDR(g_edx));
    const Unrolled u = unrolled(count);
    MEM32(e - 12) = g_ebx;
    MEM32(e - 16) = g_ebp;
    MEM32(e - 20) = g_esi;
    MEM32(e - 24) = g_edi;
    g_ecx = rows_a;
    if (u.blocks) {
        MEM32(e - 4) = 4 * u.blocks;
        MEM32(e - 8) = bias - out;
    }
    if (count > 0) {
        g_ecx += 0x20 * count;
        g_edx += 0x20 * count;
    }
    add_esp_8(e);
    g_esp = e + 4;
}

/* cdecl with EDI = count. The frame is aligned to 16 bytes below the saved
 * EBP; its float locals hold sums, scaled results and copied body values. */
void __wrap_sub_00572850(void)
{
    const uint32_t e = g_esp, body = MEM32(e + 4);
    const int count = (int)g_edi;
    const uint32_t lambda = MEM32(e + 16);
    float scale;
    memcpy(&scale, (void *)ADDR(e + 20), sizeof scale);
    Fo2RigidBody *b = (Fo2RigidBody *)ADDR(body);
    const uint32_t force_y = MEM32(body + 0xf4);
    const Fo2ConstraintRow *applied = (const Fo2ConstraintRow *)ADDR(MEM32(e + 8));
    const float block_x = fo2_apply_constraint_impulse(
        b, (Fo2ConstraintRow *)ADDR(MEM32(e + 8)), (const Fo2ConstraintRow *)ADDR(MEM32(e + 12)),
        (const float *)ADDR(lambda), scale, count);

    const uint32_t s = (((e - 4) & ~15u) - 0x48) - 8;
    MEM32(e - 4) = g_ebp;
    MEM32(s + 4) = g_ebx;
    MEM32(s) = g_esi;
    const Unrolled u = unrolled(count);
    if (u.blocks) {
        MEM32(s + 0x14) = MEM32(lambda + 4 * (u.done - 1));
        memcpy((void *)ADDR(s + 0x40), &block_x, sizeof block_x);
    }
    memcpy((void *)ADDR(s + 0x18), b->torque, sizeof b->torque);
    MEM32(s + 0x28) = force_y;
    memcpy((void *)ADDR(s + 0x2c), &b->force[2], sizeof(float));
    memcpy((void *)ADDR(s + 0x30), applied->angular, sizeof applied->angular);
    memcpy((void *)ADDR(s + 0x44), &applied->linear[1], 2 * sizeof(float));

    g_eax = body;
    g_edx = MEM32(body + 0x104);
    g_ecx = MEM32(body + 0x108);
    g_flag_k = FK_CMP;
    g_flag_a = count > 0 ? (uint32_t)count : 0;
    g_flag_b = (uint32_t)count;
    g_flag_cf = g_flag_a < g_flag_b;
    g_esp = e + 4;
}

extern void __wrap_sub_0052AC80(void);

/* 0x00572C10 takes the inertia diagonal in eax, the basis in esi, the diagonal
 * of the inverse in edi and the first destination in ecx. The second is its
 * argument. Each product reads the scaled rows that the routine leaves
 * in its aligned frame. */
void __wrap_sub_00572C10(void)
{
    const uint32_t top = g_esp, ebp = g_ebp;
    const uint32_t frame = ((top - 4) & ~15u) - 0x40;
    const uint32_t diagonal = g_eax, basis = g_esi, inverse = g_edi, second = MEM32(top + 4);
    const uint32_t first = g_ecx;
    MEM32(top - 4) = ebp;
    g_ebp = top - 4;
    for (unsigned pass = 0; pass < 2; ++pass) {
        fo2_scale_basis_rows((float *)ADDR(frame), (const float *)ADDR(basis),
                             (const float *)ADDR(pass ? inverse : diagonal));
        g_ecx = pass ? second : first;
        MEM32(frame - 4) = frame;
        MEM32(frame - 8) = basis;
        MEM32(frame - 12) = RECOMP_RETADDR;
        g_esp = frame - 12;
        __wrap_sub_0052AC80();
    }
    g_ebp = ebp;
    g_esp = top + 4;
}

/* 0x00573780 keeps its frame on a 16-byte boundary below the saved EBX. The
 * bodies' inverse inertias wait on the stack in an array, and the lifted
 * solver of the joints (0x00572FB0) is called as it is. */
static unsigned char *guest_base(void)
{
    return (unsigned char *)ADDR(0);
}

extern void sub_006042B0(void);
extern void sub_00572FB0(void);
extern void __wrap_sub_00564640(void);

typedef struct {
    uint32_t entry, frame, array, world, bodies, joints;
    int32_t body_count, joint_count;
    uint32_t esi, edi;
} StepFrame;

static void step_prepare(void *context, uint32_t index, uint32_t body, const float scaled[8],
                         uint32_t slot)
{
    const StepFrame *f = context;
    const uint32_t a = f->frame, q = f->array;
    MEM32(a - 0x10) = MEM32(body + 0x10c);
    memcpy((void *)ADDR(a - 0x60), scaled, 4 * sizeof scaled[0]);
    memcpy((void *)ADDR(a - 0x30), scaled + 4, 4 * sizeof scaled[0]);
    g_esi = body;
    g_edi = a - 0x30;
    g_eax = a - 0x60;
    g_ecx = a - 0xa0;
    g_ebp = a;
    MEM32(q - 4) = slot;
    MEM32(q - 8) = RECOMP_RETADDR;
    g_esp = q - 8;
    __wrap_sub_00572C10();
    MEM32(q - 8) = a - 0xa0;
    MEM32(q - 12) = body + 0xe0;
    MEM32(q - 16) = body + 0x100;
    MEM32(q - 20) = RECOMP_RETADDR;
    g_esp = q - 20;
    __wrap_sub_00572CE0();
    g_esp = q;
    MEM32(a - 0x14) = index + 1;
    MEM32(a - 0x18) = f->bodies + 4 * (index + 1);
    MEM32(a - 4) = slot + 0x40;
}

static void step_joint(void *context, uint32_t cursor, uint32_t joint, const uint32_t bodies[2],
                       const uint32_t slots[2])
{
    const StepFrame *f = context;
    const uint32_t a = f->frame, q = f->array;
    g_eax = joint;
    g_edx = cursor;
    g_ebp = a;
    g_esi = (uint32_t)f->body_count;
    g_edi = (uint32_t)f->joint_count - (cursor - f->joints) / 4;
    MEM32(a - 4) = cursor + 4;
    if (bodies) {
        MEM32(a - 0x3c) = bodies[0];
        MEM32(a - 0x38) = bodies[1];
        MEM32(a - 0x44) = slots[0];
        MEM32(a - 0x40) = slots[1];
        g_ecx = a - 0x3c;
        g_edx = f->world;
        MEM32(q - 4) = a - 0x44;
        MEM32(q - 8) = a - 0x3c;
        MEM32(q - 12) = joint;
        MEM32(q - 16) = f->world;
        MEM32(q - 20) = RECOMP_RETADDR;
        g_esp = q - 20;
        sub_00572FB0();
        g_esp = q;
    }
}

static void step_advance(void *context, uint32_t body, uint32_t slot)
{
    const StepFrame *f = context;
    const uint32_t a = f->frame, q = f->array;
    const uint32_t index = (slot - q) / 0x40;
    g_esi = body;
    g_edi = f->bodies + 4 * index;
    g_ebp = a;
    MEM32(q - 4) = slot;
    MEM32(q - 8) = MEM32(f->world + 0x20730);
    MEM32(q - 12) = RECOMP_RETADDR;
    g_esp = q - 12;
    __wrap_sub_00564640();
    g_esp = q;
    MEM32(a - 8) = slot + 0x40;
    MEM32(a - 0xc) = (uint32_t)f->body_count - index - 1;
}

/* The world on the stack, the vector of bodies in EDX and that of joints in ECX. */
void __wrap_sub_00573780(void)
{
    const uint32_t entry = g_esp, world = MEM32(entry + 4);
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    const uint32_t bodies = MEM32(g_edx), joints = MEM32(g_ecx);
    const int32_t body_count = (int32_t)(MEM32(g_edx + 4) - bodies) >> 2;
    const int32_t joint_count = (int32_t)(MEM32(g_ecx + 4) - joints) >> 2;
    const uint32_t a = (entry - 12) & ~15u;
    MEM32(entry - 4) = ebx;
    MEM32(a) = ebp;
    MEM32(a + 4) = MEM32(entry);
    MEM32(a - 0xac) = esi;
    MEM32(a - 0xb0) = edi;
    MEM32(a - 0xc) = bodies;
    MEM32(a - 0x40) = joints;
    MEM32(a - 0x34) = (uint32_t)body_count;
    MEM32(a - 0x38) = (uint32_t)joint_count;
    g_ebx = entry - 4;
    g_ebp = a;
    g_esi = (uint32_t)body_count;
    g_edi = (uint32_t)joint_count;
    g_eax = (((uint32_t)body_count << 6) + 3) & ~3u;
    MEM32(a - 0xb4) = RECOMP_RETADDR;
    g_esp = a - 0xb4;
    sub_006042B0();
    const uint32_t array = g_esp;
    g_eax = array;
    MEM32(a - 8) = array;
    MEM32(a - 0x14) = 0;
    if (body_count > 0) {
        MEM32(a - 4) = array;
        MEM32(a - 0x18) = bodies;
    }
    StepFrame frame = {entry, a, array, world, bodies, joints, body_count, joint_count, esi, edi};
    const Fo2StepHooks hooks = {step_prepare, step_joint, step_advance, &frame};
    fo2_solver_step(guest_base(), world, bodies, body_count, joints, joint_count, array, &hooks);
    if (body_count > 0) {
        g_eax = 0;
        g_ecx = array + 0x40u * (uint32_t)body_count;
        g_flag_k = FK_DEC;
        g_flag_a = 1;
        g_flag_b = 1;
    } else {
        if (joint_count > 0)
            g_ecx = joints + 4u * (uint32_t)joint_count;
        g_flag_k = FK_TEST;
        g_flag_a = g_flag_b = (uint32_t)body_count;
        g_flag_cf = 0;
    }
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 8;
}

/* 0x00572FB0 solves the constraint of one joint. Its frame holds a block of
 * 0x5A0 bytes behind the locals; the joint's two virtual methods, the solver
 * of the system at 0x00574A50 and the unlinking at 0x00564A60 are called as
 * the game does, with the same registers and stack. */
extern void sub_00574A50(void);
extern void __wrap_sub_00572850(void);
extern void __wrap_sub_00564A60(void);

typedef struct {
    uint32_t scratch, joint, info;
    uint32_t second_edx;
} JointCall;

static void call_guest_function(uint32_t address)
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

static void joint_describe(void *context, uint32_t joint, uint32_t info)
{
    JointCall *call = context;
    const uint32_t q = call->scratch;
    MEM32(q - 4) = info;
    MEM32(q - 8) = RECOMP_RETADDR;
    g_esp = q - 8;
    g_ecx = joint;
    g_eax = MEM32(joint);
    g_esi = joint;
    g_edi = q;
    call_guest_function(MEM32(g_eax));
    g_esp = q;
}

static void joint_fill(void *context, uint32_t joint, uint32_t params)
{
    JointCall *call = context;
    const uint32_t q = call->scratch;
    MEM32(q - 4) = params;
    MEM32(q - 8) = RECOMP_RETADDR;
    g_esp = q - 8;
    g_ecx = joint;
    g_edx = MEM32(joint);
    g_eax = params;
    g_esi = MEM32(call->info);
    g_edi = q;
    call_guest_function(MEM32(g_edx + 4));
    g_esp = q;
}

static void joint_solve(void *context, const uint32_t arguments[11])
{
    JointCall *call = context;
    const uint32_t q = call->scratch;
    for (unsigned i = 0; i < 11; ++i)
        MEM32(q - 44 + 4 * i) = arguments[i];
    MEM32(q - 48) = RECOMP_RETADDR;
    g_esp = q - 48;
    g_esi = MEM32(call->info);
    g_edi = arguments[4];
    sub_00574A50();
    g_esp = q;
}

static void joint_impulse(void *context, uint32_t body, uint32_t applied, uint32_t rows,
                          uint32_t lambda, float scale, int32_t count, bool second)
{
    JointCall *call = context;
    const uint32_t q = call->scratch;
    memcpy((void *)ADDR(q - 4), &scale, sizeof scale);
    MEM32(q - 8) = lambda;
    MEM32(q - 12) = rows;
    MEM32(q - 16) = applied;
    MEM32(q - 20) = body;
    MEM32(q - 24) = RECOMP_RETADDR;
    g_esp = q - 24;
    g_esi = (uint32_t)count;
    g_edi = (uint32_t)count;
    __wrap_sub_00572850();
    g_esp = q;
    if (second)
        call->second_edx = g_edx;
}

static void joint_unlink(void *context, uint32_t body, uint32_t link)
{
    JointCall *call = context;
    const uint32_t q = call->scratch;
    g_ecx = body;
    g_edx = link;
    g_esi = call->joint;
    MEM32(q - 4) = RECOMP_RETADDR;
    g_esp = q - 4;
    __wrap_sub_00564A60();
    g_esp = q;
}

static void flags_test(uint32_t a, uint32_t b)
{
    g_flag_k = FK_TEST;
    g_flag_a = a;
    g_flag_b = b;
    g_flag_cf = 0;
}

static void flags_test_byte(uint32_t value, uint32_t mask)
{
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (value & 0xff) << 24;
    g_flag_b = mask << 24;
    g_flag_cf = 0;
}

static void flags_add(uint32_t a, uint32_t b)
{
    g_flag_k = FK_ADD;
    g_flag_a = a;
    g_flag_b = b;
    g_flag_cf = a + b < a;
}

/* fnstsw ax after a comparison: the condition bits and the top of the stack. */
static void status_word(int compare)
{
    const uint32_t code = compare == 2 ? 0x4500u : compare < 0 ? 0x0100u : compare == 0 ? 0x4000u : 0;
    g_eax = (g_eax & 0xffff0000u) | code | (((0u - (uint32_t)g_fp_top) & 7u) << 11);
    flags_test_byte(g_eax >> 8, 0x41);
}

/* The joint, the bodies' addresses and the slots of their inverse inertia on
 * the stack, behind the world. */
void __wrap_sub_00572FB0(void)
{
    const uint32_t entry = g_esp, world = MEM32(entry + 4), joint = MEM32(entry + 8),
                   bodies = MEM32(entry + 12), slots = MEM32(entry + 16);
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    const uint32_t a = (entry - 12) & ~15u;
    MEM32(entry - 4) = ebx;
    MEM32(a) = ebp;
    MEM32(a + 4) = MEM32(entry);
    MEM32(a - 0xcc) = esi;
    MEM32(a - 0xd0) = edi;
    g_ebx = entry - 4;
    g_ebp = a;
    g_eax = 0x5a0;
    MEM32(a - 0xd4) = RECOMP_RETADDR;
    g_esp = a - 0xd4;
    sub_006042B0();
    const uint32_t q = g_esp;
    const uint32_t jflags = MEM32(joint + 8);

    JointCall call = {q, joint, a - 0x50, 0};
    const Fo2JointFrame frame = {q, a - 0x90, a - 0xbc, a - 0x50};
    const Fo2JointHooks hooks = {joint_describe, joint_fill, joint_solve, joint_impulse,
                                 joint_unlink, &call};
    const Fo2JointOutcome outcome =
        fo2_joint_solve(guest_base(), world, joint, bodies, slots, frame, &hooks);
    const uint32_t hook_eax = g_eax, hook_edx = g_edx;
    const int32_t rows = (int32_t)MEM32(a - 0x50);
    const uint32_t nub = MEM32(a - 0x4c);
    const uint32_t first = MEM32(bodies), second = MEM32(bodies + 4);
    const uint32_t sides = second ? 2u : 1u;
    const uint32_t rows_size = 32u * (uint32_t)rows;

    /* The locals as the routine leaves them. */
    MEM32(a - 0x04) = MEM32(world + 0x20728);
    MEM32(a - 0x08) = outcome.local;
    MEM32(a - 0x0c) = q + 0x340 + rows_size * sides;
    MEM32(a - 0x10) = (second ? second : first) + 0x100;
    MEM32(a - 0x14) = MEM32(slots + (second ? 4 : 0));
    MEM32(a - 0x18) = q + rows_size * sides;
    MEM32(a - 0x1c) = q + 0x2c0 + (second ? 0x30 : 0x10);
    MEM32(a - 0x20) = q + 0x180;
    MEM32(a - 0x24) = outcome.limit;
    MEM32(a - 0x28) = q + 0x340;
    MEM32(a - 0x2c) = q + 0x240;
    MEM32(a - 0x30) = q + 0x260;
    MEM32(a - 0x34) = jflags;
    MEM32(a - 0x38) = q + 0x320;
    MEM32(a - 0x3c) = q + 0x2a0;
    MEM32(a - 0x40) = q + 0x280;
    MEM32(a - 0x44) = jflags & 0x10;
    MEM32(a - 0x48) = q + 0x300;
    MEM32(a - 0xc0) = MEM32(0x698c14);
    MEM32(a - 0xc4) = nub;

    /* The registers: the state at the impulse of the first body ... */
    const uint32_t top = q - 0x14;
    g_ecx = bodies;
    g_eax = first;
    g_edx = outcome.first_flags;
    flags_add(top, 0x14);
    flags_test(g_edx, 0x40000);
    if (g_edx & 0x40000)
        g_edx = world;
    flags_test(second, second);
    if (second) {
        flags_test_byte(jflags, 0x20);
        g_eax = outcome.second_flags;
        flags_add(top, 0x14);
        flags_test(g_eax, 0x40000);
        if (g_eax & 0x40000)
            g_ecx = world;
        g_edx = call.second_edx;
    }
    /* ... and the comparison with the limits. */
    const uint32_t limit = outcome.limit;
    g_ecx = limit;
    flags_test(limit, limit);
    if (limit) {
        const uint32_t kind = outcome.limit_flags;
        g_edx = kind;
        unsigned next = 0;
        bool broke = false, finished = false;
        flags_test_byte(kind, 4);
        if (kind & 4) {
            status_word(outcome.compares[next++]);
            broke = outcome.compares[next - 1] == 1;
            if (!broke) {
                flags_test(second, second);
                if (second) {
                    status_word(outcome.compares[next++]);
                    broke = outcome.compares[next - 1] == 1;
                }
            }
        }
        if (!broke) {
            flags_test_byte(kind, 8);
            if (!(kind & 8)) {
                finished = true;
            } else {
                status_word(outcome.compares[next++]);
                broke = outcome.compares[next - 1] == 1;
                if (!broke) {
                    flags_test(second, second);
                    if (!second) {
                        finished = true;
                    } else {
                        status_word(outcome.compares[next++]);
                        broke = outcome.compares[next - 1] == 1;
                        finished = !broke;
                    }
                }
            }
        }
        if (!finished && broke) {
            const uint32_t now = kind | 1u;
            flags_test(now, now);
            flags_test_byte(now, 2);
            if (now & 2) {
                /* The registers of the last unlinking are still in place. */
                g_eax = hook_eax;
                g_edx = hook_edx;
                flags_test(second, second);
            } else {
                g_eax = now;
            }
            g_ecx = limit;
            flags_test_byte(MEM32(limit), 0x10);
            if (MEM32(limit) & 0x10) {
                const uint32_t marked = outcome.first_flags | 2u;
                g_ecx = 2;
                g_eax = first;
                g_edx = marked;
                flags_test(marked, marked);
                flags_test(second, second);
                if (second) {
                    const uint32_t both = outcome.second_flags | 2u;
                    flags_test(both, both);
                }
            }
        }
    }
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 20;
}

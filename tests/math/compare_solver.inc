/* The solver's matrix, right-hand sides and impulse, called as 0x00572FB0
 * does: up to eight rows, more than one block of four and some single rows. */
enum {
    SOLVER_ROWS_A = 0x13000, SOLVER_ROWS_B = 0x13100, SOLVER_VELOCITY = 0x13200,
    SOLVER_BIAS = 0x13240, SOLVER_LAMBDA = 0x13260, SOLVER_MATRIX = 0x13280,
    SOLVER_RHS = 0x13380, SOLVER_APPLIED = 0x133a0, SOLVER_BODY = 0x13400,
    SOLVER_END = SOLVER_BODY + 0x170, SOLVER_MAX = 8,
};

static uint32_t solver_random(void)
{
    static uint32_t state = 0x572FB0;
    state = state * 1664525u + 1013904223u;
    return state ^ state >> 15;
}

/* Finite floats over a wide range of exponents, with signed zeros. */
static float solver_float(void)
{
    const uint32_t r = solver_random();
    if (r % 61 == 0) return r & 64 ? -0.0f : 0.0f;
    const float fraction = (float)((int)(solver_random() & 0xffffff) - 0x800000) * 0x1p-23f;
    return ldexpf(fraction, (int)(r >> 24) % 40 - 20);
}

static void solver_fill(uint32_t address, size_t floats)
{
    for (size_t i = 0; i < floats; ++i) {
        const float value = solver_float();
        memcpy(memory + address + 4 * i, &value, sizeof value);
    }
}

static void solver_registers(int n)
{
    g_eax = 0x13572468;
    g_ecx = 0x24681357;
    g_edx = 0x11223344;
    g_ebx = 0x55667788;
    g_ebp = 0x99aabbcc;
    g_esi = 0x12340000u + n;
    g_edi = 0xddeeff00;
    g_flag_k = FK_CMP;
    g_flag_a = 3;
    g_flag_b = 5;
    g_flag_cf = 1;
    /* 0x00572850 aligns its own frame. */
    g_esp = STACK + (n % 4) * 4;
    memset(memory + STACK - 0x100, n & 255, 0x140);
}

static void solver_expect(const char *name, int n, const void *expected, uint32_t address, size_t size)
{
    if (memcmp(expected, memory + address, size)) {
        fprintf(stderr, "%s case %d: C and lift differ\n", name, n);
        exit(EXIT_FAILURE);
    }
    ++comparisons;
}

static void compare_solver(int n, const float left[16], const float right[16])
{
    static unsigned char start[SOLVER_END - SOLVER_ROWS_A];
    _Alignas(16) unsigned char expected[SOLVER_END - SOLVER_ROWS_A];
    const int count = n % 23 == 0 ? -(int)(solver_random() % 3) : (int)(solver_random() % (SOLVER_MAX + 1));
    float scale = solver_float();
    if (n % 7 == 0) scale = 1.0f;

    reset_guest(left, right);
    solver_fill(SOLVER_ROWS_A, (SOLVER_END - SOLVER_ROWS_A) / 4);
    memcpy(start, memory + SOLVER_ROWS_A, sizeof start);
#define HOST(address) ((void *)(expected + ((address) - SOLVER_ROWS_A)))
    const uint32_t size = SOLVER_END - SOLVER_ROWS_A;

    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
        void (*c)(Fo2SolverMatrixRow *, const Fo2ConstraintRow *, const Fo2ConstraintRow *, int);
    } matrices[] = {
        {"set constraint matrix", sub_005720A0, __wrap_sub_005720A0, fo2_set_constraint_matrix},
        {"add constraint matrix", sub_00572250, __wrap_sub_00572250, fo2_add_constraint_matrix},
    };
    for (int i = 0; i < 2; ++i) {
        memcpy(memory + SOLVER_ROWS_A, start, sizeof start);
        memcpy(expected, start, sizeof start);
        solver_registers(n);
        g_ecx = SOLVER_ROWS_B;
        MEM32(g_esp + 4) = SOLVER_MATRIX;
        MEM32(g_esp + 8) = SOLVER_ROWS_A;
        MEM32(g_esp + 12) = (uint32_t)count;
        check_adapter(matrices[i].name, n, matrices[i].lift, matrices[i].adapter, SOLVER_ROWS_A, size);
        matrices[i].c(HOST(SOLVER_MATRIX), HOST(SOLVER_ROWS_B), HOST(SOLVER_ROWS_A), count);
        solver_expect(matrices[i].name, n, expected, SOLVER_ROWS_A, size);
    }

    memcpy(memory + SOLVER_ROWS_A, start, sizeof start);
    memcpy(expected, start, sizeof start);
    solver_registers(n);
    g_eax = SOLVER_ROWS_A;
    g_ecx = SOLVER_VELOCITY;
    MEM32(g_esp + 4) = SOLVER_RHS;
    MEM32(g_esp + 8) = SOLVER_BIAS;
    memcpy(memory + g_esp + 12, &scale, sizeof scale);
    MEM32(g_esp + 16) = (uint32_t)count;
    check_adapter("constraint rhs", n, sub_00572420, __wrap_sub_00572420, SOLVER_ROWS_A, size);
    fo2_constraint_rhs(HOST(SOLVER_RHS), HOST(SOLVER_BIAS), scale, count, HOST(SOLVER_ROWS_A),
                       HOST(SOLVER_VELOCITY));
    solver_expect("constraint rhs", n, expected, SOLVER_ROWS_A, size);

    memcpy(memory + SOLVER_ROWS_A, start, sizeof start);
    memcpy(expected, start, sizeof start);
    solver_registers(n);
    g_eax = SOLVER_VELOCITY;
    g_edx = SOLVER_ROWS_B;
    MEM32(g_esp + 4) = SOLVER_RHS;
    MEM32(g_esp + 8) = SOLVER_ROWS_A;
    MEM32(g_esp + 12) = SOLVER_BIAS;
    memcpy(memory + g_esp + 16, &scale, sizeof scale);
    MEM32(g_esp + 20) = (uint32_t)count;
    check_adapter("constraint rhs pair", n, sub_005725B0, __wrap_sub_005725B0, SOLVER_ROWS_A, size);
    fo2_constraint_rhs_pair(HOST(SOLVER_RHS), HOST(SOLVER_ROWS_A), HOST(SOLVER_BIAS), scale, count,
                            HOST(SOLVER_VELOCITY), HOST(SOLVER_ROWS_B));
    solver_expect("constraint rhs pair", n, expected, SOLVER_ROWS_A, size);

    memcpy(memory + SOLVER_ROWS_A, start, sizeof start);
    memcpy(expected, start, sizeof start);
    solver_registers(n);
    g_edi = (uint32_t)count;
    MEM32(g_esp + 4) = SOLVER_BODY;
    MEM32(g_esp + 8) = SOLVER_APPLIED;
    MEM32(g_esp + 12) = SOLVER_ROWS_A;
    MEM32(g_esp + 16) = SOLVER_LAMBDA;
    memcpy(memory + g_esp + 20, &scale, sizeof scale);
    check_adapter("constraint impulse", n, sub_00572850, __wrap_sub_00572850, SOLVER_ROWS_A, size);
    fo2_apply_constraint_impulse(HOST(SOLVER_BODY), HOST(SOLVER_APPLIED), HOST(SOLVER_ROWS_A),
                                 HOST(SOLVER_LAMBDA), scale, count);
    solver_expect("constraint impulse", n, expected, SOLVER_ROWS_A, size);
#undef HOST
}

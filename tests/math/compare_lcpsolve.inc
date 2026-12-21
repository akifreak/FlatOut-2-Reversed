/* The LCP solver (0x00574A50, ODE's dSolveLCP) against the lift. The routines it
 * calls (sub_005B21D0, sub_005B2010, sub_005B1EA0, sub_005B1F40, sub_00573F50,
 * sub_00573B80, sub_00573C90, sub_00573EB0 and sub_00574030) are lifted game
 * code that the adapter reaches through hooks, and they in turn call
 * sub_005739C0, sub_00575420 and the CRT's move sub_005FFC40. Every helper here
 * carries the prefix lcps_, since all these files share one translation unit. */

enum {
    LCPS_BASE = 0x250000,
    LCPS_OBJECT = LCPS_BASE,             /* world + 0x870: 0x60 bytes */
    LCPS_A = LCPS_BASE + 0x100,          /* 8 rows of 8 floats */
    LCPS_X = LCPS_BASE + 0x200,          /* the arrays are 8 floats each */
    LCPS_B = LCPS_BASE + 0x240,
    LCPS_W = LCPS_BASE + 0x280,
    LCPS_LO = LCPS_BASE + 0x2c0,
    LCPS_HI = LCPS_BASE + 0x300,
    LCPS_FINDEX = LCPS_BASE + 0x340,
    LCPS_WORK = LCPS_BASE + 0x400,       /* 0x248 bytes of arrays of 8 words */
    LCPS_SIZE = 0x680,
    LCPS_ROWS = 8
};

static uint32_t lcps_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

/* A float of either sign with a full mantissa and an exponent from -4 to 3. */
static double lcps_value(uint32_t *state)
{
    const double mantissa = 1.0 + (double)(lcps_random(state) & 0x7fffff) / 8388608.0;
    const double v = ldexp(mantissa, (int)(lcps_random(state) % 8) - 4);
    return lcps_random(state) & 1 ? v : -v;
}

static void lcps_put(uint32_t address, float value)
{
    memcpy(memory + address, &value, sizeof value);
}

static float lcps_get(uint32_t address)
{
    float value;
    memcpy(&value, memory + address, sizeof value);
    return value;
}

/* A problem of the solver, in float, as the game would hand it over. */
typedef struct {
    int n, nub;
    float a[LCPS_ROWS][LCPS_ROWS];
    float b[LCPS_ROWS], lo[LCPS_ROWS], hi[LCPS_ROWS];
    int32_t findex[LCPS_ROWS];
} LcpsSystem;

/* A = J M^-1 J^T + cfm I for two bodies: the rows of J have a linear and an
 * angular part for each (12 columns). M^-1 is block diagonal with positive
 * inverse masses and symmetric positive definite inverse inertias. kind 1
 * makes some rows copies of others (dependent rows), kind 2 nearly parallel
 * ones, kind 3 scales rows by large and small factors. */
static void lcps_matrix(uint32_t *state, LcpsSystem *s, double cfm, int kind)
{
    double j[LCPS_ROWS][12], minv[12][12];
    memset(minv, 0, sizeof minv);
    for (int body = 0; body < 2; ++body) {
        const double inverse_mass = 0.05 + fabs(lcps_value(state)) / 4.0;
        for (int k = 0; k < 3; ++k)
            minv[6 * body + k][6 * body + k] = inverse_mass;
        double q[3][3];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                q[r][c] = lcps_value(state) / 4.0;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                double sum = r == c ? 0.1 : 0.0;
                for (int k = 0; k < 3; ++k)
                    sum += q[r][k] * q[c][k];
                minv[6 * body + 3 + r][6 * body + 3 + c] = sum;
            }
    }
    for (int r = 0; r < LCPS_ROWS; ++r)
        for (int c = 0; c < 12; ++c)
            j[r][c] = lcps_value(state);
    for (int r = 1; r < s->n; ++r) {
        const uint32_t pick = lcps_random(state) % 4;
        if (kind == 1 && pick == 0) {
            memcpy(j[r], j[lcps_random(state) % (uint32_t)r], sizeof j[r]);
        } else if (kind == 2 && pick < 2) {
            const uint32_t from = lcps_random(state) % (uint32_t)r;
            for (int c = 0; c < 12; ++c)
                j[r][c] = j[from][c] * (1.0 + ldexp(lcps_value(state), -12));
        } else if (kind == 3) {
            const double scale = ldexp(1.0, (int)(lcps_random(state) % 33) - 16);
            for (int c = 0; c < 12; ++c)
                j[r][c] *= scale;
        }
    }
    for (int r = 0; r < s->n; ++r)
        for (int c = 0; c <= r; ++c) {
            double sum = r == c ? cfm : 0.0;
            for (int k = 0; k < 12; ++k)
                for (int m = 0; m < 12; ++m)
                    sum += j[r][k] * minv[k][m] * j[c][m];
            s->a[r][c] = (float)sum;
        }
    /* The upper triangle is not read by the solver. Fill it with other numbers. */
    for (int r = 0; r < LCPS_ROWS; ++r)
        for (int c = r + 1; c < LCPS_ROWS; ++c)
            s->a[r][c] = (float)lcps_value(state);
    for (int r = s->n; r < LCPS_ROWS; ++r)
        for (int c = 0; c <= r; ++c)
            s->a[r][c] = (float)lcps_value(state);
}

/* The shapes the solver gets from the game and a few others. shape 0: random
 * bounds, 1: a contact (a normal row and two friction rows), 2: a hinge (five
 * unbounded rows and a limit row), 3: friction rows after random rows, 4: no
 * bounded rows at all, 5: rows with lo = hi = 0 among others. */
static void lcps_system(uint32_t *state, LcpsSystem *s, int n, int shape, int kind)
{
    memset(s, 0, sizeof *s);
    s->n = n;
    const float infinity = INFINITY;
    for (int i = 0; i < LCPS_ROWS; ++i) {
        s->findex[i] = -1;
        s->lo[i] = (float)lcps_value(state);
        s->hi[i] = (float)lcps_value(state);
        s->b[i] = (float)(lcps_value(state) * (lcps_random(state) % 8 ? 1.0 : 0.0));
    }
    /* Independent rows may have no softness at all. Rows that depend on each other
     * need one that the rounding of the matrix stays below. */
    double cfm = ldexp(1.0, -(int)(lcps_random(state) % 14) - 6);
    if (lcps_random(state) % 4 == 0)
        cfm = 0.0;
    if (kind != 0)
        cfm = ldexp(1.0, -(int)(lcps_random(state) % 5) - 8);
    lcps_matrix(state, s, cfm, kind);
    s->nub = 0;
    for (int i = 0; i < n; ++i) {
        const float lo = -fabsf(s->lo[i]), hi = fabsf(s->hi[i]);
        switch (lcps_random(state) % 6) {
        case 0: s->lo[i] = -infinity; s->hi[i] = hi; break;
        case 1: s->lo[i] = lo; s->hi[i] = infinity; break;
        case 2: s->lo[i] = 0.0f; s->hi[i] = infinity; break;
        case 3: s->lo[i] = -infinity; s->hi[i] = infinity; break;
        default: s->lo[i] = lo; s->hi[i] = hi; break;
        }
    }
    switch (shape) {
    case 1:
        s->nub = 0;
        for (int i = 0; i < n; ++i) {
            if (i == 0) {
                s->lo[i] = 0.0f;
                s->hi[i] = infinity;
            } else {
                const float mu = (float)(0.25 + fabs(lcps_value(state)));
                s->lo[i] = -mu;
                s->hi[i] = mu;
                s->findex[i] = 0;
            }
        }
        break;
    case 2:
        s->nub = n < 5 ? n : 5;
        for (int i = 0; i < n; ++i) {
            if (i < 5) {
                s->lo[i] = -infinity;
                s->hi[i] = infinity;
            } else {
                s->lo[i] = lcps_random(state) & 1 ? 0.0f : -fabsf(s->lo[i]);
                s->hi[i] = lcps_random(state) & 1 ? infinity : fabsf(s->hi[i]);
            }
        }
        break;
    case 3: {
        s->nub = (int)(lcps_random(state) % (uint32_t)(n + 1));
        for (int i = 0; i < n; ++i)
            if (i < s->nub) {
                s->lo[i] = -infinity;
                s->hi[i] = infinity;
            }
        int first = n > 1 ? 1 + (int)(lcps_random(state) % (uint32_t)(n - 1)) : n;
        for (int i = first; i < n; ++i)
            if (i > s->nub || lcps_random(state) & 1) {
                s->findex[i] = (int32_t)(lcps_random(state) % (uint32_t)i);
                const float mu = (float)(0.25 + fabs(lcps_value(state)));
                s->lo[i] = -mu;
                s->hi[i] = mu;
            }
        break;
    }
    case 4:
        s->nub = n;
        for (int i = 0; i < n; ++i) {
            s->lo[i] = -infinity;
            s->hi[i] = infinity;
        }
        break;
    case 5:
        s->nub = (int)(lcps_random(state) % (uint32_t)(n + 1));
        for (int i = 0; i < n; ++i) {
            if (i < s->nub) {
                s->lo[i] = -infinity;
                s->hi[i] = infinity;
            } else if (lcps_random(state) % 3 == 0) {
                s->lo[i] = 0.0f;
                s->hi[i] = lcps_random(state) & 1 ? 0.0f : -0.0f;
            }
        }
        break;
    default:
        s->nub = (int)(lcps_random(state) % 3 ? lcps_random(state) % (uint32_t)(n + 1) : 0);
        for (int i = 0; i < n; ++i)
            if (i < s->nub) {
                s->lo[i] = -infinity;
                s->hi[i] = infinity;
            } else if (lcps_random(state) % 5 == 0) {
                s->lo[i] = lcps_random(state) & 1 ? 0.0f : -0.0f;
                s->hi[i] = infinity;
            }
        break;
    }
}

static void lcps_install(uint32_t *state, const LcpsSystem *s)
{
    /* Everything the solver may read or leave is first filled with numbers. */
    for (uint32_t i = 0; i < LCPS_SIZE; i += 4)
        lcps_put(LCPS_BASE + i, (float)lcps_value(state));
    for (int r = 0; r < LCPS_ROWS; ++r)
        for (int c = 0; c < LCPS_ROWS; ++c)
            lcps_put(LCPS_A + 32 * (uint32_t)r + 4 * (uint32_t)c, s->a[r][c]);
    for (int i = 0; i < LCPS_ROWS; ++i) {
        lcps_put(LCPS_B + 4 * (uint32_t)i, s->b[i]);
        lcps_put(LCPS_LO + 4 * (uint32_t)i, s->lo[i]);
        lcps_put(LCPS_HI + 4 * (uint32_t)i, s->hi[i]);
        MEM32(LCPS_FINDEX + 4 * (uint32_t)i) = (uint32_t)s->findex[i];
    }
}

/* The solver dispatches on what limits a step through a table in the code
 * section (0x00575404, six entries), which the harness does not load. */
static void lcps_tables(void)
{
    static const uint32_t cases[6] = {0x0057523b, 0x0057524e, 0x0057526a, 0x00575286, 0x0057529d, 0x005752b5};
    for (unsigned i = 0; i < 6; ++i)
        MEM32(0x00575404 + 4 * i) = cases[i];
}

static void lcps_call(const LcpsSystem *s)
{
    lcps_tables();
    g_esp = STACK;
    MEM32(STACK + 4) = LCPS_OBJECT;
    MEM32(STACK + 8) = (uint32_t)s->n;
    MEM32(STACK + 12) = (uint32_t)s->nub;
    MEM32(STACK + 16) = LCPS_A;
    MEM32(STACK + 20) = LCPS_X;
    MEM32(STACK + 24) = LCPS_B;
    MEM32(STACK + 28) = LCPS_W;
    MEM32(STACK + 32) = LCPS_LO;
    MEM32(STACK + 36) = LCPS_HI;
    MEM32(STACK + 40) = LCPS_FINDEX;
    MEM32(STACK + 44) = LCPS_WORK;
}

static void lcps_registers(void)
{
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = 0x2468ace0;
    g_edx = 0x0badf00d;
    g_eax = 0x0defaced;
    g_flag_k = FK_ADD;
    g_flag_a = 0x1111;
    g_flag_b = 0x2222;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
}

/* The saved region of check_adapter, below the stack pointer and the 64 bytes
 * above it, is filled completely: every slot the solver leaves shows. */
static void lcps_fill_stack(uint32_t *state)
{
    for (unsigned i = 0; i < STACK_BELOW + 64; ++i)
        memory[STACK - STACK_BELOW + i] = (unsigned char)lcps_random(state);
}

/* The lifted solver recorded the arguments it was called with (check.py puts
 * the observer at its entry); they must be the words the case put on the stack. */
static void lcps_check_arguments(int n, const uint32_t expected[11])
{
    if (observed_solver_calls != 1 || memcmp(observed_solver_args[0], expected, 44)) {
        fprintf(stderr, "lcp solve case %d: the lifted solver saw other arguments (%u calls)\n", n,
                observed_solver_calls);
        exit(EXIT_FAILURE);
    }
}

/* 0x00574A50: every size from 0 to 8 (n % 9) in every shape and every kind of
 * matrix. */
static bool lcps_finite(uint32_t array)
{
    for (uint32_t i = 0; i < 8; ++i)
        if (!isfinite(lcps_get(array + 4 * i)))
            return false;
    return true;
}

/* Two NaNs of different signs make the sign of a result depend on the order the
 * compiler picks for the operands, so a system whose answer is not finite is not
 * a case: the lift runs it once, and another system takes its place. */
static void lcps_prepare(uint32_t *state, LcpsSystem *s, int n, const float left[16], const float right[16])
{
    static unsigned char probe_memory[LCPS_SIZE], probe_stack[STACK_BELOW + 64];
    for (int attempt = 0;; ++attempt) {
        lcps_system(state, s, n % 9, (n / 9) % 6, (n / 54) % 4);
        reset_guest(left, right);
        lcps_install(state, s);
        lcps_fill_stack(state);
        lcps_call(s);
        lcps_registers();
        memcpy(probe_memory, memory + LCPS_BASE, sizeof probe_memory);
        memcpy(probe_stack, memory + STACK - STACK_BELOW, sizeof probe_stack);
        const RecompCpu entry = g_cpu;
        sub_00574A50();
        const bool finite = lcps_finite(LCPS_X) && lcps_finite(LCPS_W);
        g_cpu = entry;
        memcpy(memory + LCPS_BASE, probe_memory, sizeof probe_memory);
        memcpy(memory + STACK - STACK_BELOW, probe_stack, sizeof probe_stack);
        if (finite)
            return;
        if (attempt == 50) {
            fprintf(stderr, "lcp solve case %d: no system with a finite answer\n", n);
            exit(EXIT_FAILURE);
        }
    }
}

static void compare_lcpsolve(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x7a3c19 + (uint32_t)n * 2654435761u;
    LcpsSystem s;
    lcps_prepare(&state, &s, n, left, right);
    uint32_t arguments[11];
    memcpy(arguments, memory + STACK + 4, sizeof arguments);
    observed_solver_calls = 0;
    check_adapter("lcp solve", n, sub_00574A50, __wrap_sub_00574A50, LCPS_BASE, LCPS_SIZE);
    lcps_check_arguments(n, arguments);
}

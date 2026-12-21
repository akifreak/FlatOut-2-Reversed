static void mesh_compare_cpu(const char *name, int n, const RecompCpu *expected, bool depth)
{
    /* The lift models none of the six sticky x87 exception flags. The only
     * caller, sub_00571080, overwrites EAX before reading it. When the last
     * edge was masked out, EAX is the edge mask and must match unmasked. */
    const uint32_t mesh_fnstsw_sticky_mask = 0x3f;
    RecompCpu lift = *expected, adapter = g_cpu;
    if (depth && !(MEM32(STACK + 24) & 4)) {
        lift.r_eax &= ~mesh_fnstsw_sticky_mask;
        adapter.r_eax &= ~mesh_fnstsw_sticky_mask;
    }

    /* Popped x87 temporaries in the lift's backing window are no longer
     * registers. Compare everything from ST(0) onwards, with the same TOP. */
    memset(lift.st_win, 0, (size_t)lift.fp_sp * sizeof lift.st_win[0]);
    memset(lift.st_i64_win, 0, (size_t)lift.fp_sp * sizeof lift.st_i64_win[0]);
    memset(adapter.st_win, 0, (size_t)adapter.fp_sp * sizeof adapter.st_win[0]);
    memset(adapter.st_i64_win, 0, (size_t)adapter.fp_sp * sizeof adapter.st_i64_win[0]);
    compare_bytes(name, n, "CPU", &lift, &adapter, sizeof lift);
}

static void compare_mesh_depth(int n, const float left[16], const float right[16])
{
    reset_guest(left, right);
    float vertices[3][3], upper[3], lower[3];
    for (unsigned i = 0; i < 3; ++i) {
        lower[i] = -1.0f - fabsf(right[i]);
        upper[i] = 1.0f + fabsf(right[i + 3]);
        for (unsigned v = 0; v < 3; ++v)
            vertices[v][i] = left[3*v + i];
    }
    memcpy(memory + LEFT, vertices, sizeof vertices);
    memcpy(memory + RIGHT, lower, sizeof lower);
    memcpy(memory + OUT, upper, sizeof upper);
    memset(memory + STACK - 0x8c, n & 255, 0x8c);
    MEM32(STACK + 4) = LEFT;
    MEM32(STACK + 8) = LEFT + 12;
    MEM32(STACK + 12) = LEFT + 24;
    MEM32(STACK + 16) = RIGHT;
    MEM32(STACK + 20) = OUT;
    MEM32(STACK + 24) = (uint32_t)(n % 8);
    g_ebp = 0xdead0000u + (uint32_t)n;
    g_ebx = 0xfedcba98;
    g_esi = 0x76543210;
    g_edi = 0x13572468;
    g_fpu_cw = 0x27f;
    g_fp_top = n % 2;
    if (g_fp_top)
        g_st[0] = 1.25;
    check_adapter("triangle-box depth", n, sub_00570910, __wrap_sub_00570910,
                  LEFT, OUT + 12 - LEFT);
}

static void compare_mesh_contact(int n, const float left[16], const float right[16])
{
    enum { BODY = OUT + 0x100, HALF = OUT + 0x200, BOX_TO_WORLD = RIGHT + 0x40 };
    reset_guest(left, right);
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float to_world[16], to_box[16];
    memcpy(to_world, identity, sizeof to_world);
    memcpy(to_box, identity, sizeof to_box);
    float triangle[3][4] = {{-.5f, -.5f, 0.25f, 0},
                            { .5f, -.5f, 0.25f, 0},
                            {0, .5f, 0.25f, 0}};
    if (n > 3) {
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned j = 0; j < 3; ++j)
                triangle[i][j] += (float)fmod((double)left[4*i+j], 4.0);
    }
    if (n == 2)
        triangle[2][0] = 4;
    if (n == 3)
        triangle[0][2] = triangle[1][2] = triangle[2][2] = 4;
    if (n % 4 == 3 && n > 3) {
        const double angle = (n % 63) * 0.1;
        const float c = (float)cos(angle), s = (float)sin(angle);
        to_world[0] = to_world[5] = to_box[0] = to_box[5] = c;
        to_world[1] = to_box[4] = s;
        to_world[4] = to_box[1] = -s;
        to_world[12] = 1.125f;
        to_world[13] = -0.75f;
        to_box[12] = (float)(-(double)c * to_world[12] - (double)s * to_world[13]);
        to_box[13] = (float)((double)s * to_world[12] - (double)c * to_world[13]);
    }

    memcpy(memory + LEFT, triangle, sizeof triangle);
    memcpy(memory + RIGHT, to_box, sizeof to_box);
    memcpy(memory + BOX_TO_WORLD, to_world, sizeof to_world);
    memset(memory + BODY, 0, 0x100);
    memset(memory + OUT, 0x6a, 56);
    memcpy(memory + BODY + 0x30, to_world + 12, 12);
    MEMF(BODY + 0xd8) = n % 4 ? -1.0f : 1.0f;
    MEMF(BODY + 0xe4) = n % 3 ? 0.25f : -0.5f;
    MEMF(HALF) = MEMF(HALF + 4) = MEMF(HALF + 8) = 1.0f;
    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    const uint32_t entry = g_esp = STACK + 4u*(unsigned)(n % 4);
    MEM32(entry + 4) = OUT;
    MEM32(entry + 8) = (uint32_t)(n % 8);
    MEM32(entry + 12) = 0x35;
    MEM32(entry + 16) = BODY;
    MEM32(entry + 20) = RIGHT;
    MEM32(entry + 24) = BOX_TO_WORLD;
    MEM32(entry + 28) = HALF;
    MEM32(entry + 32) = (uint32_t)(n % 2);
    g_eax = LEFT;
    g_ebp = 0xcafe1234;
    g_ebx = 0xdeadbeef;
    g_esi = 0x12345678;
    g_edi = 0x43218765;
    g_fpu_cw = 0x27f;
    check_adapter("mesh contact", n, sub_00571080, __wrap_sub_00571080, LEFT, HALF + 12 - LEFT);
}

/* 0x0056F7D0 reduces a contact list. Its only lifted callee, sub_005B1940
 * (two vectors perpendicular to a direction), is called through the adapter's
 * hook, so the comparison does not depend on a readable version of it. */
static uint32_t mesh_reduce_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

static float mesh_reduce_unit(uint32_t *state)
{
    return (float)((int)(mesh_reduce_random(state) & 0xffff) - 0x8000) / 32768.0f;
}

static void compare_mesh_reduce(int n, const float left[16], const float right[16])
{
    enum { CONTACTS = 0x3000, KEPT = 0x3800, CONTACT_SIZE = 0x38 };
    reset_guest(left, right);
    memset(memory + CONTACTS, 0xa5, 0x1000);
    uint32_t state = 0x9e3779b9u * (uint32_t)(n + 1);
    const unsigned count = (unsigned)(n % 14);
    const unsigned limit = (n & 4) ? 5u + ((unsigned)n >> 3) % 4 : ((unsigned)n >> 3) % 5;
    const unsigned mode = (unsigned)(n / 14) % 6;
    /* Contacts as the mesh code makes them: a position on the surface, a
     * unit normal that mostly agrees between contacts, a depth, a tag. */
    float axis[3] = {0.0f, 0.0f, 1.0f};
    if (mode == 1) { axis[0] = 1.0f; axis[2] = 0.0f; }
    if (mode == 2) { axis[0] = axis[1] = axis[2] = 0.57735f; }
    for (unsigned i = 0; i < count; ++i) {
        float c[14];
        for (unsigned k = 0; k < 14; ++k)
            c[k] = mesh_reduce_unit(&state);
        for (unsigned k = 0; k < 3; ++k) {
            c[k] *= 3.0f;
            c[3 + k] = axis[k] + 0.1f * c[3 + k];
            if (mode == 3 && (i & 1))
                c[3 + k] = -c[3 + k];
            if (mode == 4)
                c[3 + k] = (i & 1) ? -axis[k] : axis[k];  /* cancels for an even count */
            if (mode == 5 && n % 3 == 0)
                c[k] = left[(i + k) & 15];
        }
        if (n % 5 == 0)
            c[12] = (float)(int)(c[12] * 4.0f) / 4.0f;
        if (n % 7 == 0 && i > 0)
            memcpy(c, memory + CONTACTS + 0, 12);
        memcpy(memory + CONTACTS + i * CONTACT_SIZE, c, 13 * sizeof(float));
        MEM32(CONTACTS + i * CONTACT_SIZE + 0x34) = mesh_reduce_random(&state) * 2654435761u;
    }
    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    const uint32_t entry = g_esp = STACK + 4u*(unsigned)(n % 4);
    MEM32(entry + 4) = KEPT;
    MEM32(entry + 8) = limit;
    MEM32(entry + 12) = count;
    g_edi = CONTACTS;
    g_eax = 0x13572468;
    g_ecx = 0x24681357;
    g_edx = 0x35792468;
    g_ebx = 0xfedcba98;
    g_ebp = 0xdead0000u + (uint32_t)n;
    g_esi = 0x76543210;
    g_fpu_cw = 0x27f;
    g_fp_top = n % 2;
    if (g_fp_top)
        g_st[0] = 1.25;
    check_adapter("mesh reduce", n, sub_0056F7D0, __wrap_sub_0056F7D0, CONTACTS, 0x1000);
}

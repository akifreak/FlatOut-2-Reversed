static void mesh_compare_depth_cpu(const char *name, int n, const RecompCpu *expected)
{
    /* The lift models none of the six sticky x87 exception flags. The only
     * caller, sub_00571080, overwrites EAX before reading it. When the last
     * edge was masked out, EAX is the edge mask and must match unmasked. */
    const uint32_t mesh_fnstsw_sticky_mask = 0x3f;
    RecompCpu lift = *expected, adapter = g_cpu;
    if (!(MEM32(STACK + 24) & 4)) {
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

# Round 4, CR: 0x0056F2D0 (`fo2_contact_rows`)

Slot 1 of the contact joint's table (`0x0067BC0C`; slot 0 = `0x0056F2B0` the row count, slot 2 = `0x00565220`
the initialiser). The builder `0x00572FB0` calls it with `call [edx+4]` (`0x00573141`), ecx = joint, the block of
eleven words (`info`) on the stack (`ret 4`). Done, bit-exact against the lift (10,000 cases, `contact rows`).
Routed like `0x0056F2B0`: the name is in `readable_targets.sh`, the dispatch table reaches `__wrap_sub_0056F2D0`.

**Joint fields read.** `+8` byte flags (bit 0 friction rows, bit 1 bounce, bit 3 softness), `+0x18` / `+0x28`
bodies (second may be 0), `+0x38` contact (the 0x38-byte `Fo2MeshContact`: position, normal at +0xC, depth +0x30),
`+0x3C` bounce factor, `+0x40` friction bound. (`src/README.md` calls `+0x3C` friction and `+0x40` "another word"; this
routine uses `+0x3C` only to scale the approach speed and `+0x40` as the bound of rows 1 and 2, so the names in the
pool section probably need swapping.) Body fields: position `+0x30`, linear velocity `+0xD0`, angular velocity `+0xE0`.

**Rows** (`info`: fps +0, erp +4, linear A +8, angular A +0xC, linear B +0x10, angular B +0x14, rhs +0x18,
softness +0x1C, lo +0x20, hi +0x24, friction index +0x28; rows are 32 bytes apart; the angular pointer is the linear
one + 16 as in `fo2_joint_solve`, which the adapter relies on).
- Row 0 A: linear = n, angular = d x n with d = contact - position of A (double subtraction, rounded to float; cross
  products as double differences of exact float products, rounded once). Row 0 B: linear = -n, angular = d2 x (-n).
- rhs[0] = float(clamp(depth, 0, 0.5) * (erp * fps)); NaN depth stays NaN. Bit 3: softness[0] = 1e-5.
- Bit 1: speed = J.v of A (+ J.v of B, summed separately, then added) in double, in a fixed order (see the code).
  If speed < -0.05 (ordered), target = -(speed * `+0x3C`); rhs[0] = float(target) when target > rhs[0] (ordered).
- lo[0] = 0, hi[0] = +inf (`0x00698C14`). Bit 0 adds rows 1 and 2 from the two tangents of the normal that `0x005B1940`
  returns (first at frame +0x3C, second at +0x30): linear = tangent (B: negated), angular as above; lo = -mu, hi = mu,
  friction index 0 (for rows 1 and 2).
- Constants: 0.0 (`0x67DB6C`), 0.5 (`0x67DB78`), -0.05 (`0x67DCF0`), +inf (`0x698C14`), 1e-5 as the literal word `0x3727C5AC`.

**Callee.** `0x005B1940` (lifted) through `Fo2MeshPlaneBasis`; the adapter's hook sets ecx/edx/esi, the return slot at
frame-4 and calls the lift. It writes only the two output vectors and 8 bytes below the call.

**Adapter.** Frame 0x38 bytes under four saved registers (edi, esi, ebp, ebx at +0..+0xC). The original leaves in
frame +0x10, +0x14 and +0x4C (the argument slot) guest addresses depending on the path (see the adapter), d at +0x24,
d2 at +0x18, tangents at +0x30/+0x3C. Registers at the end: no friction: eax = hi, ecx = word at `0x698C14`, edx = lo;
friction: eax = hi, ecx = lo, edx = frame +0x30 (no B) or linear B + 0x40. Flags `add esp, 0x38`. The x87 window below
the stack pointer is not compared (same as the mesh functions), via `mesh_compare_cpu`.

**Not modelled.** NaN operands in the sums (operand order differs between x87 and SSE), rows that alias each other or
the bodies, an angular pointer other than linear + 16.

**Rows for `src/README.md`:** `0x0056F2D0` | `fo2_contact_rows` (physics/contact_rows.c).

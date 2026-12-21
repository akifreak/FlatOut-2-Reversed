## The direction of a step of the LCP solver (`0x00574030`)

Prose for the section "The helpers of the LCP solver" in `src/README.md`.

`0x00574030` is what ODE 0.5's `dSolveLCP` does after it has picked an index i to move
(`dLCP::solve1` followed by `pN_equals_ANC_times_qC`, `pN_plusequals_ANi` and `AiC_times_qC`),
in one routine. The object is in `eax`; the stack holds the array `a` for the unknowns, the
index i and the direction `dir` (`ret 0xc`). Its parts:

1. The row of A for i in the order of C is copied to Dell (the first nub entries as they are, then
   `A[i][C[j]]`) and solved with L: `0x005B1EA0(L, Dell, nC)`.
2. `ell[j] = tmp[j] = d[j] * Dell[j]` (the product in double, rounded once to float). Then
   `0x005B1F40` solves tmp with L^T (L in `ecx`, tmp and nC on the stack).
3. `a[C[j]] = tmp[j]`, negated when `dir > 0`.
4. The slack changes. For each bounded index nC + j: `out[nC + j] = A[nC + j][0..nC) . q` plus
   (`dir > 0`) or minus (`dir <= 0`) `A[i][nC + j]`; for i itself `out[i] = A[i][0..nC) . q`
   plus or minus `A[i][i]`. `q` (offset `0x38`) is a float array that the caller keeps in the order of
   C; this routine only reads it. The dot products add pairs of products to the running sum
   (the first product alone when nC is odd), in double, and round the sum to float before the
   plus or minus.

nC of 0, 1 and 2 are separate special cases that skip the two substitutions (for 1 and 2 the
solves are written out, with L[1][0] for 2). The loops over the bounded indices take four at a time with
a remainder loop; the C code does one index at a time, the result is the same per index.

Two things in the game that look like slips and are reproduced:

- For nC = 2 the loops over the bounded indices start at row 1 of A, not row 2, so they use
  `A[1 + j]` where `A[2 + j]` would be expected; for `dir > 0` they leave out the second
  term of the sum as well (`A[1 + j][0] * q[0]` only). Row 1 is right for nC = 1, so this looks
  like the code for 1 copied into 2. `out[i]` has both terms.
- For nC = 2 the second entry of tmp is `e1 - e1 * L[1][0]`, not `e0 - e1 * L[1][0]`
  (e0 and e1 are the scaled entries of ell): the first entry is `e0` and is not corrected by the second.

Both are checked by the lift (changing either fails the comparison within a few cases).

The adapter calls the lifted substitutions through hooks (`Fo2LcpStepHooks`), so the comparison
does not depend on how they are rewritten. It leaves the frame of the game's version: the 0x38
bytes of locals hold the offsets between the arrays and the loop counters, and the three argument
slots are counters too (`a` and `dir` are overwritten in most paths). The deepest stack the
call reaches with the lifted substitutions is 104 bytes below the entry, well inside the 1,200
bytes `check_adapter()` compares.

Test gaps: the order in which the double sums are formed cannot be told apart through the final
rounding to float (the mutation `sum + (p + r)` for `(sum + p) + r` passes), so the C code
follows the game's order without a test that proves it; nothing in a comparison with the lift
can show the difference unless the sums cancel almost completely. Fixtures have rows of up to
8 floats, nC 0 to 7, nN so that nC + nN < n <= 8, nub from 0 to nC, C permuted behind the nub
entries, SPD A with the exact factor of A(C, C), directions 1, 7, 0, -1, -3. Arrays hold garbage where the
function writes, so every unread and unwritten byte is checked as well.

Rows for `src/README.md`:

| File | Count | Range | Content |
| [lcp.c](physics/lcp.c) | 6 | `0x005739C0`–`0x00574030` | Swap, add, remove indices, and the direction of a step, in the sets of the LCP solver |

| Address | Function |
| `0x00574030` | `fo2_lcp_direction` (with `fo2_lcp_dot`, the game's sum of products, for the adapter) |

| `0x00574030` | `fo2_lcp_direction` | The step for index i in direction dir: solves the row of A for i with L, scales by d, solves with L^T, writes the unknowns `a[C[j]]` (negated for `dir > 0`) and the change of the slack for the bounded indices and for i. |

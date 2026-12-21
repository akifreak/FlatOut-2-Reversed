# Notes for src/README.md: the helpers of the LCP solver (src/physics/lcp.c)

Prose for the integrator to move into `src/README.md`.

## What they are

`0x00574A50` is the LCP solver that `fo2_joint_solve` calls with the system of a joint (it stays lifted). It is a
port of ODE 0.5's `dLCP`: an object with the matrix A (rows of 8 floats, so 9 floats between two diagonal entries),
the unknowns, the bounds and one permutation of the indices. The first `nC` indices are clamped (set C), the next `nN`
are at a bound (set N). The clamped rows are factored as L D L^T, with `d` holding the reciprocals of D. The five
routines at `0x005739C0`–`0x00573F50` are the bookkeeping of that object, and all take it in different places:
the object is on the stack in 0x005739C0 and 0x00573B80, in `esi` in 0x00573C90 and 0x00573EB0, in `ecx` in 0x00573F50.

| Address | C function | What it does |
| --- | --- | --- |
| `0x005739C0` | `fo2_lcp_swap` | Swaps two indices in the whole problem: A (one row, one column, two diagonal entries), x, b, w, lo, hi, findex, p and the state bytes. |
| `0x00573B80` | `fo2_lcp_add_to_c` | Moves index i into C after the row was prepared: row nC of L is ell, d[nC] = 1 / (A[i][i] - ell . Dell). |
| `0x00573C90` | `fo2_lcp_move_to_c` | The same for an index of N, with the preparation inside; nN shrinks. |
| `0x00573EB0` | `fo2_lcp_move_to_n` | Removes index i from C (the row leaves the factor through the lifted `0x00575420`) and moves it to N. |
| `0x00573F50` | `fo2_lcp_solve_row` | Gathers the row of A for index i in the order of C into Dell, solves with L (lifted `0x005B1EA0`) and sets ell = Dell * d. |

## What is odd

- **The swap has a special case below 3.** When both indices are under 3, the game swaps the entries of a fixed
  3x3 corner and ignores the rows from 3 on. The general case swaps the row of the first index against the row of
  the second up to the first's diagonal, the column of the first against the row of the second between them, the two
  diagonal entries, and the columns of both below the second.
- **The sums are in double.** x87 keeps the sum of `Dell[j] * ell[j]` in a register; the one-term and two-term cases
  have their own code but compute the same thing as the loop. In `0x00573C90` the sum does not use the rounded
  float `ell[j]` but the double product `d[j] * Dell[j]`, which is why it differs from `0x00573F50` followed by
  `0x00573B80` in the last bit. `1 / (A[i][i] - sum)` is one double division rounded once to float.
- **The stack slot of an argument is a variable.** `0x005739C0` uses the slot of its argument as a counter and as
  the temporary of its swaps, and in one branch it overwrites the saved `ecx` with a pointer, so `ecx` leaves the
  function changed. The adapter leaves the same values.
- **The FPU never leaks.** The lift keeps these functions' x87 stacks local (the `NFS_LW` scheme), so the shared
  window sees nothing of them; the adapters only have to reproduce flags and registers.
- **Lifted callees.** The solve (`0x005B1EA0`), the row removal (`0x00575420`) and the move of memory (`0x005FFC40`)
  stay lifted. The C functions reach them, and the swap, through hooks, so that the adapter can set the registers
  and the stack the game has at each call (they show in the callees' saved registers).

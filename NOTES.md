## The LDLT routines of the LCP solver

(prose for src/README.md; the integrator moves it)

`0x005B1EA0`, `0x005B1F40` and `0x005B2010` in [ldlt.c](physics/ldlt.c) are ODE's `dSolveL1`, `dSolveL1T` and `dSolveLDLT` for the matrices of the LCP solver. The matrix L is a unit lower triangle in rows of 8 floats; the stride is fixed in the code, it is not an argument, and the diagonal of L is never read. `d` holds the reciprocals of the diagonal of D. The game uses n <= 6; the rows beyond that would still be read with the same stride, and the comparison covers n = 0 to 8.

| Address | C function | What it does |
| --- | --- | --- |
| `0x005B1EA0` | `fo2_ldlt_solve_l1` | Solves L x = b in place, forward. `b[0]` stays, n < 2 does nothing (n may be negative). |
| `0x005B1F40` | `fo2_ldlt_solve_l1t` | Solves L^T x = b in place, backward. The matrix is in `ecx`, not on the stack. |
| `0x005B2010` | `fo2_ldlt_solve` | L^-1, then each entry times `d`, then L^-T. A negative n would run the scaling loop for 2^32 steps. |

### What is odd

- **The sums are in double.** The unrolling by four changes the code, not the arithmetic: every entry is `b[i] - sum` with the sum accumulated in order from 0 as double products of two floats (exact) and rounded to float once, when stored. The comparison therefore uses entries of 1 and -1 against terms of 2^30 and 2^-8, since random values hide the order of the sum behind the rounding to float.
- **0x005B1F40 uses the slots of its arguments as variables.** It overwrites the slot of `b` with a pointer to the last entry and the slot of `n` with a pointer into L, which it moves by one entry per column. The adapter leaves the same values, and also `ecx`, `edx` (zero once a column had a block of four) and the flags.

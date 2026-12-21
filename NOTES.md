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

### The factorization

`0x005B21D0` (`fo2_ldlt_factor`, ODE's `dFactorLDLT`) factors the symmetric matrix `a` (rows of 8 floats, the lower triangle is read) in place: the strictly lower triangle becomes L, the diagonal of `a` stays, and `d[i]` is the reciprocal of D[i]. The rows go two at a time; for an odd n the last row is alone. n < 1 does nothing.

- **The head of every row is not solved by the loop.** Two routines at `0x005B20E0` (a row pair) and `0x005B2080` (one row) solve the first columns of the rows against the leading corner of L: column 1 for rows 2 and 3, columns 1 to 3 for rows 4 and 5, with the entries of the corner written out. For rows 6 and above they still stop after column 1. The result is wrong for n > 6, the game's matrices have six rows at most, and the C functions reproduce the stop (the comparison covers n up to 8). They stay lifted in the game; the C file has its own copies as helpers, and the comparison reaches them through `0x005B21D0`.
- **The float stores are where the game spills.** Each pair of rows is scaled column by column: `p1 = float(d[j] * a[i][j])`, `p2` the same for row i + 1, both stored back as the entries of L. The sums `z11`, `z21`, `z22` of the 2 x 2 block use these rounded values, but they are rounded to float at different columns: in a block of four columns `z22` after columns 0, 2 and 3, `z11` after columns 1 and 2, and `z21` after columns 2 and 3; the remainder columns keep `z11` and `z21` in double and round `z22` every time. The single last row does not round the products at all in its sums (`z += (a * d) * a` in double), but stores them as floats.
- **The stack keeps the floats.** The temporaries sit in the 0x1c bytes below the saved registers and stay there after the return. The adapter leaves the same words (the C function records them in a trace), also those the two head solves leave in their frames below.
- **Registers.** The game leaves `eax` = n and `ecx` = a, `edx` at `d + 4 * (n - 2)` for even n; for odd n the single row's loop leaves `eax` at its diagonal, `ecx` at 0 and `edx` as `d` minus the row (a difference of pointers).

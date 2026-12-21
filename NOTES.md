## Depth of a triangle against a box

`0x00570910` in [mesh.c](physics/mesh.c) takes three vertices in the box's frame,
the lower and upper box corners, and a mask of the triangle's edges. It projects
the triangle and the box onto the three box axes, the triangle's normal and the
cross products of a triangle edge and a box axis. Each axis gives the smaller
of the two overlaps between the intervals. The function returns the smallest
signed depth in `ST(0)`. Masked edges and cross products below the squared-length
threshold are skipped. The projection axes need not be unit vectors: the
function divides their overlaps by their lengths before comparing depths.

### What is odd

The x87 keeps some projections in double while their opposite endpoints are
already rounded to float. The rewrite preserves those stores and the order of
the comparisons. The comparison covers all eight edge masks, including
degenerate finite triangles, and checks the guest stack and the live x87 state.

The only caller, `0x00571080`, reads the depth from `ST(0)` and overwrites `EAX`
at `0x00571FF6` before reading it. When `EAX` holds `fnstsw ax`'s result, the
comparison masks only the six sticky exception bits in the status word.
In a probe the EXE returned `EAX = 0x00303920`, the lift returned `0x00303900`,
and both returned depth `1.75`. The difference is the x87 precision exception bit
(`0x20`); the lift does not model sticky exception flags. The adapter returns
the lift's exception-free status. When the last edge is masked out, `EAX` holds
the edge mask instead and the comparison checks all its bits.

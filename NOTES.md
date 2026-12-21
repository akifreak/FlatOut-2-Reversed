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

## One contact from a track triangle

The mesh query at `0x00570040` calls `0x00571080` at `0x0057087C` for each candidate triangle it tests.
`fo2_mesh_box_contact` transforms the triangle into the box's frame, rejects
triangles on a plane outside the box or with all three vertices beyond a common
face, and clips the remaining polygon against +X, +Y, +Z, −X, −Y and −Z. A face
is skipped when no vertex is outside it. Each clipping pass walks the edges in
order from its first vertex to the next and can emit the intersection, the next
vertex, or both. The contact is the arithmetic mean of the surviving vertices.

The game moves that point back into world space and adds the body's linear
velocity to the cross product of its angular velocity and the offset from its
center. If that velocity does not point into the face there is no contact.
Otherwise the routine writes one 56-byte record with the point, unit triangle
normal, point velocity, point in the box's frame, depth and the caller's tag
in both tag slots. The depth is either the smallest distance from the local
point to a box face, or the signed overlap depth from `0x00570910`, depending
on the caller's mode argument.

The polygon average uses different float stores for X, Y and Z in its unrolled
four-vertex loop. The comparison exercises clipped and unclipped contacts,
box and motion rejections, both depth modes, rotated and translated boxes,
and all four incoming stack alignments. It compares all 56 bytes of the
contact, the registers and flags, and the original stack writes, including
the two polygon buffers and the nested depth call.

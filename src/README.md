# Readable game code

This directory holds 143 FlatOut 2 functions rebuilt by hand in C11: the 3D math under
[math/](math/), the rigid-body physics under [physics/](physics/), the wheel, its tire and the car model under
[vehicle/](vehicle/) and the camera paths under [camera/](camera/). For the same inputs, every function returns a bit-exact copy of
the result of the generated code in `build/gen/`. The tests check this. All 143 functions
replace their generated twin in the game.
The generated code serves as the reference
and can be overwritten by any new run of `lift.sh`.

## A first example

In [matrix.c](math/matrix.c), `fo2_rotation_z` builds a rotation about the Z axis.
The first three rows hold the rotated axes, the fourth the position of the
origin. A quarter turn maps the positive X direction to the positive
Y direction. [test_matrix.c](../tests/math/test_matrix.c) checks
this with concrete numbers.

This is how to set an orientation and then fill in a position.

```c
#include "math/euler.h"

void set_pose(float pose[16], float x, float y, float z, float angle_y)
{
    fo2_euler_to_matrix(pose, 0.0f, angle_y, 0.0f);
    pose[12] = x;
    pose[13] = y;
    pose[14] = z;
}
```

The order matters. The Euler function sets the position to zero.
[fo2_quat_to_matrix](math/quaternion.c), on the other hand, leaves the three position
values in the target untouched. Anyone who uses this function for a new matrix must
initialize the position themselves.

The matrices are stored row by row. A point is multiplied from the left as a row
vector. With `left * right`, `left` therefore applies first, then `right`.
All angles are in radians. The data in memory is `float`.
The recomp often computes in `double` internally. Explicit conversions to `float`
reproduce the places where the game stores intermediate results in memory.

## Mapping to the game

The addresses refer to the 32-bit EXE used by the project. In `build/gen/`, for
example, the function at `0x0052A170` is called `sub_0052A170`. Every C function
names its address in the comment above it.

| File | Functions | Addresses | Purpose |
| --- | --- | --- | --- |
| [matrix.c](math/matrix.c) | 6 | `0x0052A250`–`0x0052A920` | Rotations about X, Y, Z and an arbitrary axis, 4×4 products |
| [euler.c](math/euler.c) | 1 | `0x0052A6D0` | Rotate about X, Y and Z in turn (`WheelMatrix`) |
| [quaternion.c](math/quaternion.c) | 3 | `0x0052A170`–`0x0052AE30` | Quaternion ↔ matrix, quaternion from axis and angle |
| [interpolation.c](math/interpolation.c) | 1 | `0x0052AEA0` | Blend between two orientations (slerp) |
| [transform.c](math/transform.c) | 3 | `0x0052A850`–`0x0052AA70` | Combine transforms, relative pose of two objects |
| [basis.c](math/basis.c) | 4 | `0x0052AB10`–`0x0052AC80` | Products of the 3×3 rotation parts only, also transposed |
| [conversion.c](math/conversion.c) | 4 | `0x00529F30`–`0x0052A4B0` | Inversion, orthonormalization, buffered products |
| [dynamics.c](physics/dynamics.c) | 6 | `0x00564240`–`0x0056AA90` | Rigid body setup, group IDs, inertia and integration |
| [joint_list.c](physics/joint_list.c) | 4 | `0x00564A20`–`0x00564AA0`, `0x005661F0` | Maintain a body's joint list and recycle nodes |
| [body.c](physics/body.c) | 3 | `0x00564ED0`–`0x005650C0` | Joint anchors and axes in body coordinates |
| [contacts.c](physics/contacts.c) | 4 | `0x00566260`–`0x005691C0` | Select box pairs, generate edge or face contacts, clip and select points |
| [contact_rows.c](physics/contact_rows.c) | 1 | `0x0056F2D0` | The rows of a contact joint for the constraint builder |
| [narrowphase.c](physics/narrowphase.c) | 5 | `0x005692B0` | The narrowphase of the world step: pair limit, per-contact kernel, body bookkeeping, mesh pass |
| [world_step.c](physics/world_step.c) | 2 | `0x0056C850` | The world step: contact scan, body callbacks, narrowphase, islands, sweep, queue, resting bodies |
| [collide.c](physics/collide.c) | 3 | `0x0056A6B0`–`0x0056AA50` | The narrowphase's helpers: the impact's source, the pool of contact joints, the vector of contact records |
| [hinge.c](physics/hinge.c) | 7 | `0x00565220`–`0x0056DDD0` | Hinge joint and its limit motor |
| [constraints.c](physics/constraints.c) | 4 | `0x00564B40`–`0x005657C0` | Rows for the equation solver |
| [motor.c](physics/motor.c) | 1 | `0x0056DE30` | A joint's motor and stops in the solver |
| [overlap.c](physics/overlap.c) | 3 | `0x00562BB0`–`0x0056D830` | Do two rotated boxes overlap? Grid cells or a triangle against a rotated box |
| [ray.c](physics/ray.c) | 1 | `0x0056AAD0` | Does a ray hit the box around a range of grid cells? |
| [triangles.c](physics/triangles.c) | 8 | `0x0056CE10`–`0x0056D490` | Unpack the packed triangles of a collision mesh |
| [sweep.c](physics/sweep.c) | 18 | `0x0056D6D0`–`0x0056F1F0` | Sorted endpoints and overlapping box pairs |
| [world.c](physics/world.c) | 15 | `0x00565A10`–`0x00566220` | The world's construction and destruction, the queue of bodies, a body entering the sweep, moving in it or leaving |
| [solver.c](physics/solver.c) | 11 | `0x005720A0`–`0x00573780` | The solver's system of equations and its helper calculations |
| [lcp.c](physics/lcp.c) | 7 | `0x005739C0`–`0x00574A50` | Swap, add, remove indices, the direction of a step, and the solver itself |
| [ldlt.c](physics/ldlt.c) | 5 | `0x005B1EA0`–`0x005B21D0`, `0x00575420` | The LDLT factor of the LCP solver: the three solves, the factorization, the removal of a row |
| [mesh_collide.c](physics/mesh_collide.c) | 1 | `0x00570040` | The query of a collision mesh for the contacts of a box |
| [mesh.c](physics/mesh.c) | 3 | `0x00570910`–`0x0056F7D0` | Signed triangle–box overlap depth, contact generation for track triangles, and the reduction of a contact list |
| [wheel.c](vehicle/wheel.c) | 4 | `0x0044D940`–`0x0044DFA0` | Wheel: setup, reset, rotation, gravity |
| [tire.c](vehicle/tire.c) | 2 | `0x0044E0F0`–`0x0044F080` | Tire forces from slip and load, the wheel's spin |
| [nodes.c](vehicle/nodes.c) | 1 | `0x0043D200` | Move the car model's nodes after the physics step |
| [motion.c](player/motion.c) | 1 | `0x0046B8C0` | A player's position, heading, travel and steering direction on the ground |
| [path.c](camera/path.c) | 7 | `0x004CF710`–`0x004D0ED0` | Camera paths: position, target and field of view along keyframes |

[handling.h](vehicle/handling.h) also describes the vehicle values the game reads
from the handling files. Fields whose meaning is still unclear are named
`unknown_` followed by their offset from the start of the struct.

## Linked into the game

Linux and Windows link in the 143 functions from
[readable_targets.sh](../tools/recomp/readable_targets.sh). The adapters in
[rotation_guest.c](../tools/recomp/rotation_guest.c),
[matrix_guest.c](../tools/recomp/matrix_guest.c),
[physics_guest.c](../tools/recomp/physics_guest.c),
[pose_guest.c](../tools/recomp/pose_guest.c),
[solver_guest.c](../tools/recomp/solver_guest.c),
[lcp_guest.c](../tools/recomp/lcp_guest.c),
[ldlt_guest.c](../tools/recomp/ldlt_guest.c),
[mesh_guest.c](../tools/recomp/mesh_guest.c),
[collide_guest.c](../tools/recomp/collide_guest.c),
[contact_rows_guest.c](../tools/recomp/contact_rows_guest.c),
[narrowphase_guest.c](../tools/recomp/narrowphase_guest.c),
[world_step_guest.c](../tools/recomp/world_step_guest.c),
[mesh_collide_guest.c](../tools/recomp/mesh_collide_guest.c),
[sweep_guest.c](../tools/recomp/sweep_guest.c),
[contacts_guest.c](../tools/recomp/contacts_guest.c),
[triangle_guest.c](../tools/recomp/triangle_guest.c),
[constraint_guest.c](../tools/recomp/constraint_guest.c),
[vehicle_guest.c](../tools/recomp/vehicle_guest.c),
[tire_guest.c](../tools/recomp/tire_guest.c),
[player_guest.c](../tools/recomp/player_guest.c),
[ray_guest.c](../tools/recomp/ray_guest.c) and
[camera_guest.c](../tools/recomp/camera_guest.c) take over the game's registers,
call the C function and restore the expected state on return.

The linker's `--wrap` only redirects external references. Calls within the same
C file could otherwise stay with the generated code. That is why
[readable_guest.py](../tools/recomp/readable_guest.py) removes the replaced definitions
from working copies under `guest-obj/readable/` before compiling. The tests
keep using the complete files from `build/gen/`.

| Address | C function |
| --- | --- |
| `0x0044D940`, `0x0044DB20` | `fo2_wheel_setup`, `fo2_wheel_update_rotation` |
| `0x0044DBF0`, `0x0044DFA0` | `fo2_wheel_reset`, `fo2_wheel_apply_gravity` |
| `0x0044E0F0`, `0x0044F080` | `fo2_tire_update`, `fo2_wheel_integrate_spin` |
| `0x0043D200` | `fo2_vehicle_update_nodes` |
| `0x004CF710`, `0x004D0950` | `fo2_path_point_in_frame` |
| `0x004CFC90`, `0x004D0630` | `fo2_path_point` |
| `0x004D0070` | `fo2_path_offset_key_in_frame` |
| `0x004D04E0` | `fo2_path_key_in_frame` |
| `0x004D0ED0` | `fo2_path_fov` |
| `0x00529F30` | `fo2_multiply_matrix_buffered` |
| `0x0052A170` | `fo2_quat_to_matrix` |
| `0x0052A250` | `fo2_multiply_matrix_in_place` |
| `0x0052A300`, `0x0052A330` | `fo2_invert_affine_in_place`, `fo2_invert_affine` |
| `0x0052A4B0` | `fo2_orthonormalize_matrix` |
| `0x0052A5E0`, `0x0052A630`, `0x0052A680` | `fo2_rotation_x`, `_y`, `_z` |
| `0x0052A6D0` | `fo2_euler_to_matrix` |
| `0x0052A790` | `fo2_axis_angle_to_matrix` |
| `0x0052A850` | `fo2_relative_transform` |
| `0x0052A920` | `fo2_multiply_matrix` |
| `0x0052A9E0`, `0x0052AA70` | `fo2_multiply_affine_in_place`, `fo2_multiply_affine` |
| `0x0052AB10`, `0x0052AB80` | `fo2_multiply_basis_in_place`, `fo2_multiply_basis` |
| `0x0052AC00`, `0x0052AC80` | `fo2_multiply_basis_transpose_right`, `fo2_multiply_basis_transpose_left` |
| `0x0052AD00`, `0x0052AE30` | `fo2_matrix_to_quat`, `fo2_axis_angle_to_quat` |
| `0x0052AEA0` | `fo2_quat_slerp_with_asin` |
| `0x00564240` | `fo2_body_init` |
| `0x005643B0` | `fo2_body_reset_motion` |
| `0x00564410`, `0x00564640` | `fo2_body_prepare_step`, `fo2_body_integrate_limits` |
| `0x00564A20`, `0x00564A60` | `fo2_body_rebuild_joint_chain`, `fo2_body_remove_joint_link` |
| `0x00564AA0` | `fo2_body_detach_contacts` |
| `0x00564B40` | `fo2_plane_space` |
| `0x00564CC0` | `fo2_anchor_constraints` |
| `0x00564ED0` | `fo2_joint_axis_angle` |
| `0x00564F40`, `0x005650C0` | `fo2_joint_local_anchors`, `fo2_joint_local_axes` |
| `0x00565220` | `fo2_joint_init` |
| `0x00565250` | `fo2_hinge_init` |
| `0x00565270`, `0x00565280` | `fo2_hinge_set_anchor`, `fo2_hinge_set_axis` |
| `0x005653F0` | `fo2_hinge_store_relative_rotation` |
| `0x00565530` | `fo2_measure_hinge` |
| `0x005657C0` | `fo2_hinge_align_rows` and the adapters for anchor, plane and motor |
| `0x00565C20` | `fo2_next_body_group` |
| `0x00566220` | `fo2_vector_reserve_records` |
| `0x00565EA0` | `fo2_world_run_queue` |
| `0x00565CB0` | `fo2_world_remove_body` |
| `0x00565A10` | `fo2_world_create` |
| `0x00565B90` | `fo2_world_destroy` |
| `0x00565F10` | `fo2_world_scan_contacts` |
| `0x0056F2B0` | `fo2_pair_mode` |
| `0x0056F2D0` | `fo2_contact_rows` |
| `0x005692B0` | `fo2_narrowphase` |
| `0x0056C850` | `fo2_world_step` |
| `0x00570910` | `fo2_triangle_box_depth` |
| `0x00571080` | `fo2_mesh_box_contact` |
| `0x0056F7D0` | `fo2_mesh_reduce_contacts` |
| `0x00570040` | `fo2_mesh_query` |
| `0x0056F750`, `0x0056F770`, `0x0056F7A0` | `fo2_group_push`, `fo2_group_release`, `fo2_group_adopt` |
| `0x00565C40`, `0x00565E30` | `fo2_body_enter_sweep`, `fo2_body_leave_motion`, `fo2_body_enqueue` |
| `0x00565D50` | `fo2_body_join_flags`, `fo2_world_link_body` |
| `0x00565DC0` | `fo2_body_release_flags` |
| `0x005661F0` | `fo2_clear_node_list` |
| `0x00566260`, `0x00566840` | `fo2_clip_quad`, `fo2_cull_points` |
| `0x00566C40` | `fo2_box_contacts` |
| `0x005691C0` | `fo2_collide_box_pair` |
| `0x0056A6B0` | `fo2_body_inherit_impact_source` |
| `0x0056A850` | `fo2_add_contact_joint` |
| `0x0056AA50` | `fo2_record_vector_growth` |
| `0x0056AA90` | `fo2_body_set_inertia` |
| `0x0056CE10`, `0x0056CFA0` | `fo2_triangles_wide_each`, `fo2_triangles_wide` |
| `0x0056D120`, `0x0056D1C0` | `fo2_triangles_byte_each`, `fo2_triangles_byte` |
| `0x0056D250`, `0x0056D330` | `fo2_triangles_11bit`, `fo2_triangles_5bit` |
| `0x0056D3D0`, `0x0056D490` | `fo2_unpack_triangle_blocks`, `fo2_unpack_triangle_block` |
| `0x0056D6D0` | `fo2_transform_bounds` |
| `0x0056D830` | `fo2_test_box_axes` |
| `0x0056DD90` | `fo2_limit_motor_init` |
| `0x0056DDD0` | `fo2_limit_motor_test` |
| `0x0056DE30` | `fo2_build_motor_row` |
| `0x0056E180`, `0x0056E210` | `fo2_sweep_init_rounded`, `fo2_sweep_reset_rounded` |
| `0x0056E2F0` | `fo2_sweep_region`, `sweep_collect` |
| `0x0056E480`, `0x0056E4E0` | `sweep_find`, `fo2_sweep_marker_index` |
| `0x0056E7F0` | `sweep_remove` on both axes and `fo2_sweep_clear_pairs` |
| `0x0056E540`, `0x0056E8A0` | glue only, see "Adding a box" |
| `0x0056EA50` | batch update of a body list: `fo2_sweep_store_bounds`, `fo2_sweep_bound_steps` |
| `0x0056E590` | `fo2_sweep_place_box`, `fo2_sweep_scan_node` |
| `0x0056E8F0` | `fo2_sweep_set_bounds` and the order of its four moves |
| `0x0056EC90`, `0x0056EE30` | `fo2_sweep_move_lower`, `fo2_sweep_move_upper` |
| `0x0056EFB0`, `0x0056F060` | `sweep_insert`, `sweep_remove` |
| `0x0056F090` | `fo2_sweep_add_pair` |
| `0x0056F1F0` | `fo2_sweep_remove_pair` |
| `0x005720A0`, `0x00572250` | `fo2_set_constraint_matrix`, `fo2_add_constraint_matrix` |
| `0x00572420`, `0x005725B0` | `fo2_constraint_rhs`, `fo2_constraint_rhs_pair` |
| `0x00572850` | `fo2_apply_constraint_impulse` |
| `0x00572C10` | `fo2_scale_basis_rows`, `fo2_world_inertia` |
| `0x00572CE0` | `fo2_subtract_gyroscopic_torque` |
| `0x00572DA0`, `0x00572E60` | `fo2_apply_inverse_mass`, `fo2_apply_scaled_inverse_mass` |
| `0x00572FB0` | `fo2_joint_solve` |
| `0x005739C0` | `fo2_lcp_swap` |
| `0x00573B80`, `0x00573C90` | `fo2_lcp_add_to_c`, `fo2_lcp_move_to_c` |
| `0x00573EB0`, `0x00573F50` | `fo2_lcp_move_to_n`, `fo2_lcp_solve_row` |
| `0x00574030` | `fo2_lcp_direction` |
| `0x00574A50` | `fo2_lcp_solve` |
| `0x00575420` | `fo2_ldlt_remove_row` |
| `0x005B1EA0`, `0x005B1F40` | `fo2_ldlt_solve_l1`, `fo2_ldlt_solve_l1t` |
| `0x005B2010`, `0x005B21D0` | `fo2_ldlt_solve`, `fo2_ldlt_factor` |
| `0x00573780` | `fo2_solver_step` |

## The track triangles

Collision against the track and static objects reads triangles from a packed
mesh. Each block of triangles is stored in one of six formats.
[triangles.c](physics/triangles.c) unpacks them into 16-byte records: three
small attribute values and three vertices. A vertex is an address, namely
the vertex base plus twice its index. Formats 0 and 1 store
19-bit indices. Formats 2 to 5 count from the block's first vertex
and get by with 8, 11 or 5 to 6 bits, that is 3 to 5 bytes per triangle.
A block consists of two words: the format and location of the packed bytes, then
the count, attribute value and first vertex. `fo2_unpack_triangle_blocks` unpacks a
sequence of blocks until a maximum number of triangles is reached.
What the three attribute values mean is still open. That is why they are named
`unknown_00` to `unknown_02`. In a test race the collision queries call the six
unpackers about 4 million times in total.

A ray cast against the mesh (`0x0056BA60`) first asks [ray.c](physics/ray.c) whether the ray reaches
the box around the grid's cells at all, widened by one cell on every side (`0x0056AAD0`). It is the
slab test of Kay and Kajiya in Woo's form: for each axis the origin lies within the slab or outside
it, and from outside the ray must point towards it. The slab farthest away decides where the ray
enters, and the entry point must lie within the other two. The caller passes 1 / |direction| and
puts 10^9 in place of axes the ray barely moves along. An origin inside the box counts as a hit. In
a test race the function ran 38,316 times in 1,431 frames, all of them from one ray cast per frame
at `0x004D8080`. What that cast is for is still open.

Two larger queries against the grid (`0x005630D0` and `0x00570040`) test boxes of cells against an
oriented box with `fo2_cell_box_within_axes` (`0x00562BB0`, in [overlap.c](physics/overlap.c)): the three
face axes of the oriented box in a separating-axis test. The callers pass the box's rotation with its
doubled center and the absolute values of that rotation with its doubled half extents. The function
adds the cells' corners rather than halving them, so both sides are doubled. In a test race it ran
155,575 times in 1,431 frames.

For single triangles the first of the two queries asks `fo2_triangle_may_touch_box` (`0x00562DA0`): first
the triangle's bounds against the box's world bounds, then its vertices in the box's frame against the half
extents. It skips the triangle's normal and edges, so it can let through a triangle that passes beside a
corner; it only filters.

## Open Dynamics Engine as a reference

Parts of FlatOut 2's physics closely follow the Open Dynamics Engine (ODE). The links below use
ODE 0.5.0 as a historical reference. The exact version and how much of the engine Bugbear used
remain unknown. The game still supplies the reference results for the tests.

The hinge motor in [motor.c](physics/motor.c) (`0x0056DE30`) follows the rotational path of
[`dxJointLimitMotor::addLimot`](https://github.com/odedevs/ode/blob/0.5.0/ode/src/joint.cpp#L466-L620).
At a stop, the constraint row handles the limit and a powered motor applies torque directly.
Both implementations scale that torque only when driving away from the stop and disable the
motor when the two stops coincide.

## Contact points

[`fo2_collide_box_pair`](physics/contacts.c) checks bit `0x80` at offset `+0xB8` of each body.
When the bits agree, the game tests the two whole boxes once. When exactly one bit is set,
it tests that body's two parts separately against the other box, appending the second list of
contacts after the first. A request for eight contacts allows four per part. Requests for one,
two or four apply to each part independently, so a request for two can return four contacts.

The box collider (`0x00566C40`) follows the same broad sequence as
[ODE's `dBoxBox`](https://github.com/odedevs/ode/blob/0.5.0/ode/src/collision_std.cpp#L660-L1012).
Both use codes 1–6 for the face axes. For edge axes with zero-based indices i and j, ODE uses
`7 + 3*i + j` and the game uses `8 + 4*i + j`. At `0x0056801E` the game recovers the indices
with `(code - 8) >> 2` and `code & 3`.

[`fo2_box_contact_axis`](physics/contacts.c) reconstructs the first stage of this collider.
It tests the six faces first. A positive gap separates the boxes. Otherwise the game multiplies
the best signed gap by `0.99f` at `0x00567330` before testing the nine edge pairs. This favors a
face when the penetration depths are close. Once an edge wins, its normalized gap becomes the
threshold for the remaining pairs. The resulting world normal points from A toward B.

The comparison observes a test copy of the lifted collider at `0x00567D20` to check the axis code,
normal and depth before contact generation. It covers separation and all 15 winning axes.
[The guest adapter](../tools/recomp/contacts_guest.c) writes only the position, normal and
depth in each 56-byte contact record. The comparison also checks the untouched bytes, the
aligned stack frame and the scratch space of the nested clipping and culling calls.

For edge contacts, `edge_contact` picks the support corners, finds the closest points
on the two edge lines and returns their midpoint. At `0x0056806F` the game compares the
determinant with `1e-4f`. At or below that threshold it keeps the support corners.
The output normal points toward A, opposite to the axis used to choose the corners.
The tests compare the position, normal and depth with the complete lifted call.

`fo2_box_contacts` reconstructs the complete list. For a face contact the box that supplied
the winning axis becomes the reference box. The game projects the opposing face into its plane,
clips the polygon, then inverts that projection to recover the points in 3D. Points with negative
penetration drop out. When the remaining count exceeds the limit, the deepest point anchors the
angular selection. The tests compare the count and every ordered position, normal and depth.

The call at `0x005686C7` clips the projected quad to a rectangle
(`fo2_clip_quad` in [contacts.c](physics/contacts.c)). Compare
[ODE's `intersectRectQuad`](https://github.com/odedevs/ode/blob/0.5.0/ode/src/collision_std.cpp#L523-L575).
The game clips against +x, −x, +y and −y in that order. Each pass starts with the edge
from the last vertex to the first. A vertex on the boundary counts as outside, but a crossing
can put it back in the polygon. The order matters because the caller uses vertex indices.

The call at `0x00568F59` leads to [contacts.c](physics/contacts.c) (`0x00566840`), which implements
[ODE's `cullPoints` algorithm](https://github.com/odedevs/ode/blob/0.5.0/ode/src/collision_std.cpp#L585-L642).
When two boxes touch in more points than the caller wants, it keeps point i0 and then, step by step around
the polygon's centroid, the points whose angles lie closest to i0's angle plus whole multiples of 2π / m.
The game returns index 0 immediately for a single point and picks the later candidate on an exact
tie (`<=` where ODE uses `<`). The search starts with positive infinity (`0x7F800000` at
`0x00698C14`) where ODE uses `1e9`. This common floating-point value alone cannot identify
the source of the code. The compiler unrolled the centroid's loop four times and keeps other sums in x87 registers in each step, which
the C follows. In the test race the box-box collider (`0x00566C40`) ran 808 times and never needed it.

## Helpers of the narrowphase

The narrowphase (`0x005692B0`) calls three small routines that [collide.c](physics/collide.c)
rebuilds. The narrowphase itself stays lifted.

### What a body hands on (`0x0056A6B0`)

`fo2_body_inherit_impact_source` runs when one body hits another. A body keeps the body that hit
it last at `+0x12C`. The hit body takes over the other's `+0x12C`, and so does every body of its
group (header at `+0xB0`, chain at `+0xB4`). A body with bit `0x800` of `+0xB8` set and a nonzero
word at `+0x128` has an impact it has not reported. The routine clears the bit and calls the
function pointer at `+0x15C` of the new source with the body and the word at `+0x144` of the
source. A body without a source still loses the bit and tells nobody. The purpose of the fields
is read from their use here and in the queue of `0x00565EA0`: `+0x15C` is a callback like `+0x150`
and the source seems to be another rigid body (the car that did the hitting).

### The pool of contact joints (`0x0056A850`)

`fo2_add_contact_joint` takes the next of 0x400 records of 0x44 bytes from `+0xF720` of the
world and bumps the count at `+0x20720`. It does nothing when the pool is full. The record is
initialised through the method at `+8` of the table in its first word (the one indirect call),
and joins the joint list of each body: a node of four words (unused, other body, next, previous)
at `+0x24` for the first body and at `+0x14` for the second, the list head at `+0xFC` of the
body. The arguments are the world, the first body and the geometry on the stack (`ret 0x10`, the
flags last) and the second body in `edi`. Without a second body the contact is with the track.

The record then gets its contact parameters. For the track the friction (`+0x3C`) is the table
entry of the geometry's surface (the word at `+0x34`, five words per entry at the pointer at
`+0xF71C` of the world) times the friction of the body (`+0x118`), and `+0x40` is another word
of the entry, scaled by 1.25 when bit 3 of the flags is set. For two bodies the routine
compares their classes, bits `0x200000` and `0x800000` of `+0xB8`:
- the same class: the friction is the mean of the two, `+0x40` is 0.7;
- both soft (`0x200000`): `+0x10` is the world's value at `+0x910`, and bit `0x10` or `0x20`
  of the record's flags says which body has `0x800000`; friction 0.75;
- only one soft body: when the other body has `+0x13C` zero and the product of the soft one's
  `+0x10C` and the other's `+0xDC` is below 50, the soft one's `+0x168` goes to `+0x10` and
  bit `0x10` (first body) or `0x20` (second body) is set; otherwise `+0x10` is 1.0. Friction 0.75.

### What is odd

The test of the product against 50 uses the x87 compare and `jp`, so only an ordered less-than
passes; a NaN keeps the default. In the `0x800000` case the first body is tested for `0x200000`
and the second one is assumed to be the soft one without a check.

### Growing the vector of records (`0x0056AA50`)

The vector (begin, end, end of room) holds 36-byte contact records. It divides the used bytes by
36 with a multiplication by `0x38E38E39` and asks the reservation (`0x00566220`) for one and a
half times that count, or two when there are none or one. The caller calls it when the end equals the
end of the room and then appends a record.

## Overlapping box pairs

Each box in the sweep has two endpoints on X and two on Z. At offsets `0x58` and `0x5C`
it also holds a list head and a count of possible partners. The list is ordered by the
other box's address. One 28-byte record belongs to both boxes. It has a free-list pointer
and two 12-byte links. Bit zero of the partner address identifies the link, so either
box can locate the record and the opposite link without scanning a second list.

Removing a pair (`0x0056F1F0`) searches the shorter list and stops once addresses pass
the target. Removing an entire box (`0x0056E7F0`) first unlinks its four endpoints,
then walks its pairs once. Only the surviving partners' lists need repairs. Both routines
return records to the pool at grid offset `0x858`. The comparison tests cover all 1,024
possible pair combinations among five boxes.

Adding a pair (`0x0056F090`) is the reverse. The game searches the list of the box with fewer
pairs, the first one on a tie, for the other box. A pair that is listed already changes nothing.
Otherwise it takes a record from the pool, links it into that list and then into the other box's
list, which it does not search for a duplicate. When the pool is empty the game calls its generic
pool refill (`0x0054D260`) and does not check the result. The C function takes the refill as a callback,
the adapter runs the lifted refill with the registers and stack of the original call. The comparison
adds every ordered pair of the five boxes to all 1,024 graphs, with and without a spare record.

## Moving an endpoint

When a box moves, each of its endpoints slides along the sorted list of its axis. The lower endpoint
(`0x0056EC90`) tags itself with 1 and the upper one (`0x0056EE30`) with 2 in the low bits of the box
address. A lower endpoint that moves down past another box's upper endpoint starts an overlap on this axis,
and one that moves up past it ends it. An upper endpoint does the same with the lower ones. A
new pair also needs the other axis (X or Z) not to be apart, the two boxes not to share a nonzero
group at `+0x68`, and one box's category at `+0x60` to meet the other's mask at `+0x64`. Ending
a pair skips the check of the other axis. The game then calls the pair routines of the last
section, which find nothing to do when the pair is not listed. The comparison moves every endpoint of
five boxes up, down and in place in all 1,024 pair graphs. Each call leaves values in registers and on the stack
that depend on the path, down to the category value that the lower routine writes over its saved
ecx. The C functions return what the game leaves, and the adapters replay it.

A box takes new bounds in `0x0056E8F0` (center XYZ, then half extents XYZ, in meters, times 1024 and rounded
by the current mode of the x87). It moves the X endpoints, then the Z ones, and for each axis the side that
leads depends on the center: lower endpoint first when the center went down, upper first otherwise, so
the box never shrinks past itself. The comparison replays all of it, down to the copy of the old
bounds that the game leaves on its stack and the arguments of the four nested calls.

Adding a box (`0x0056E590`) fills in the same fields from the bounds, finds a search marker for each
of its four endpoints and inserts them, X before Z. It then looks for partners: behind its lower endpoint
on each axis, every endpoint up to 8 meters (`0x2000` units) past its upper one is a candidate. The
scan skips its own upper endpoint and the search markers, which carry no box. A box is a partner when it
overlaps in X and Z (both gaps, less one, negative), when the two are not in the same nonzero group and
when one's category meets the other's mask, and then `0x0056F090` pairs them. The stack of the game
reuses its argument slot as scratch twice, for the box's center Z and for each scan's limit, and the
adapter copies that. The comparison builds a sweep of four boxes with the lifted game and inserts the fifth
with and without the adapter; every kind of candidate occurs.

Two small routines call these for a physics body (`0x0056E540` inserts it, `0x0056E8A0` updates it). The body's
first 64 bytes are its transform and the sweep's first 64 bytes are the sweep's own. The routine multiplies
the two, applies the product to the center and half extents that the body's geometry (at `+0xBC`) holds,
and hands the bounds to the box at `+0x40`. They have no logic of their own, so they are adapters only,
and they replay the aligned frame of the original.

The batch update (`0x0056EA50`) takes a list of bodies and the grid. It reserves two words per body on the
stack (the function aligns its frame to 16 bytes and calls the stack probe `0x006042B0` for the block),
stores new bounds for every body from its transform, as above, while it keeps the old center X and Z in that block,
and then walks the list again to move the endpoints of each body in the order `fo2_sweep_bound_steps` gives.
Bounds are all stored before any endpoint moves, so a pair is judged against the new bounds of both boxes.

## A body in the world

The world object is the sweep's grid; behind it, at `+0x8D0`, sits a vector of body pointers and at `+0x8E8` a
count. A body's word at `+0xB8` holds its state: `0x200` once it is in the sweep, `0x30` while its bounds
are out of date, `0x1000` when it waits in the vector, and `0x1` while it takes part at all.
`0x00565C40` inserts a body that is not in the sweep and marks it moved; `0x00565E30` updates one that is moved and
clears the mark. Both then append the body to the vector once, when something is attached at `+0x150`, and grow
the vector by `0x0054C7A0` when it is full. `0x00565D50` is what puts a body in the world in the first place:
it sets the state bit `0x1`, takes a node from the shared pool at `0x0069D2FC` (the generic refill `0x0054D260` grows an
empty pool), links the node at the end of the circular list at `+0x8DC` and stores the node at `+0x160` of the body. `0x00565DC0` takes a body out of the world: it resets the motion,
clears the state bits `0x1`, `0x40` and `0x20000`, returns the node at `+0x160` to the pool of list nodes
and decrements the count. The three adapters use lifted routines only for the growth of the vector, and the
comparison covers a full vector.

## The queue of bodies

The world keeps a vector of body pointers at `+0x8D0` (begin, end, end of the allocation). A body with something at
`+0x150` waits there with the state bit `0x1000` until the world runs the queue. `0x00565EA0` runs it: it reads the end once, and
for every body calls the function stored at `+0x150` of the body with two arguments, the time step of the world (`+0x20724`) and the word at
`+0x144` of the body. The callee leaves the cleaning of the arguments to the caller. After the call the body loses the bit `0x1000`;
when all have run, the end of the queue moves back to the beginning. `0x00565CB0` takes a body out of the world: only a body
in the sweep (bit `0x200`) does anything. It releases the body (`0x00565DC0`), removes the body's box at `+0x40` from the sweep
(`0x0056E7F0`) and clears the bit `0x200`. A queued body also loses the bit `0x1000` and its slot: the queue is searched linearly,
the slots behind the one found move forward by the CRT's memmove (`0x005FFC40`) and the end moves back by one slot. A body that the search does not find still
moves the end back by one slot, and the last slot then is lost. `0x00566220` is the vector's growth for records of 36 bytes (nine words): when the capacity in bytes
is smaller than count × 36, the block is reallocated by `0x006035E0` (old block, new size), and begin, end and the end of the allocation are set for the used part and the new size.
The routine is used by the constructor of the world for a vector at `+0x20754`, with a count of 0x18.

## Constructing and destroying the world

`0x00565A10` constructs the world (the sweep's grid, then the rest): after the sweep's initialisation (`0x0056E180`) it takes four blocks of
`0x1000` bytes from the allocator `0x006035E0` (old block 0, size `0x1000`) in this order: the queue of bodies (`+0x8D0`), and, after
the empty circular list of bodies at `+0x8DC`, three vectors at `+0x8EC`, `+0x8F8` and `+0x904` (the last holds the contacts; the first two are
not understood yet). Each vector is three words: begin, end (both the block) and the end of the allocation. `0x400` objects of `0x44` bytes from `+0xF720` get the
word `0x0067BC0C`, which looks like a vtable. The vector of records at `+0x20754` is emptied and gets room for `0x18` records (`0x00566220`). The rest
are constants: `1.0f` at `+0x910`, the floats `0x3727C5AC` (`+0x20738`), `0x3DCCCCCD` (`+0x2073C`), `0.25f` (`+0x20740`), `1.25f` (`+0x20744`) and zeros.
`0x00565B90` destroys it: the block of the records is freed (its address is copied to `+0x20758` first), the `0x400` objects get the word
`0x0066A064` of the base class (counting down from `+0x20720`), the blocks of `+0x904`, `+0x8F8`, `+0x8EC` are freed, the circular list is cleared (`0x005661F0`),
the queue's block is freed and the sweep's pool at `+0x858` is released (`0x0054D440`, which frees a chain of blocks and keeps its last one).
The free is the CRT's `0x006023ED`.

The harness's allocator stub hands out one fixed block, so all four vectors of the construction get the same block: the comparison with the lift
proves registers, stack and memory but cannot tell which block went to which vector. The unit test in `test_world.c` has an allocator that counts and checks the assignment.
`0x006023ED` is a stub in `compare.c` that folds the freed pointers into the word `0x121380`.

## The helpers of the LCP solver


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
| `0x00574030` | `fo2_lcp_direction` | The step for index i in direction dir: solves the row of A for i with L, scales by d, solves with L^T, writes the unknowns `a[C[j]]` (negated for `dir > 0`) and the change of the slack for the bounded indices and for i. |

### What is odd

- **The swap has a special case below 3.** When both indices are under 3, the game swaps the entries of a fixed
  3x3 corner and ignores the rows from 3 on. The general case swaps the row of the first index against the row of
  the second up to the first's diagonal, the column of the first against the row of the second between them, the two
  diagonal entries, and the columns of both below the second.
- **The sums are in double.** x87 keeps the sum of `Dell[j] * ell[j]` in a register; the one-term and two-term cases
  have their own code but compute the same thing as the loop. In `0x00573C90` the sum does not use the rounded
  float `ell[j]` but the double product `d[j] * Dell[j]`, unlike `0x00573B80`, whose sum multiplies the rounded
  `ell`. `1 / (A[i][i] - sum)` is one double division rounded once to float.
- **The stack slot of an argument is a variable.** `0x005739C0` uses the slot of its argument as a counter and as
  the temporary of its swaps, and in one branch it overwrites the saved `ecx` with a pointer, so `ecx` leaves the
  function changed. The adapter leaves the same values.
- **The FPU never leaks.** The lift keeps these functions' x87 stacks local (the `NFS_LW` scheme), so the shared
  window sees nothing of them; the adapters only have to reproduce flags and registers.
- **Lifted callees.** The solve (`0x005B1EA0`), the row removal (`0x00575420`) and the move of memory (`0x005FFC40`)
  stay lifted. The C functions reach them, and the swap, through hooks, so that the adapter can set the registers
  and the stack the game has at each call (they show in the callees' saved registers).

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

### The direction of a step (`0x00574030`)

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

### The world step (`0x0056C850`)

`0x0056C850` (`fo2_world_step`, ret 8: the world and the time step as a float) is the last function of the physics
that was lifted and not readable. One call is one step of the world. It runs seven phases:

- P0: the contact count (`+0xF714`) and the joint count (`+0x20720`) are zeroed; the contact scan `0x00565F10` runs.
- P1: for every body of the world's circular list (`+0x8DC`; nodes of `{previous, next, body}`; `+0x8E0` the first) the
  chain of joints is rebuilt (`0x00564A20`), the mark at `+0xEC` is cleared, and the function at `+0x14C`, when there is
  one, is called with the time step and the word at `+0x144` (cdecl).
- P2: the narrowphase `0x005692B0`; then the two island vectors (`+0x8EC` bodies, `+0x8F8` joints) are emptied (their
  end goes back to their begin).
- P3: every body without a mark seeds an island. The bodies still to visit are on a stack of 512 words in the frame;
  a body is marked when it is taken off (the seed) or put on (the others). A popped body goes into the body vector,
  adds its state to the island's OR, and each link of its chain (`+0xFC`: `{joint, other body, next, previous}`) whose
  joint has no one at `+0x0C` marks the joint, appends it to the joint vector and pushes the other body (when there is
  one and it has no mark). With bit 1 of the byte at `+0x20748` an island is solved by `0x00573780` only when one of its
  bodies has the bit `0x80` and its bodies then lose `0x20000`; the other islands are held (`0x20000` set, the force
  at `+0xF0` and the torque at `+0x100` cleared). Without the bit every island is solved. The vectors are emptied after
  every island.
- P4: the sweep is updated (`0x0056EA50`, the list's sentinel as the second argument). Every body loses the bits `0x30`;
  one with something at `+0x150` that is not queued gets `0x1000` and goes into the queue vector at `+0x8D0`.
- P5: the first vector is emptied. A body with `0x4` or `0x10000` that has not `0x20000` counts: when its linear
  velocity squared (`+0xD0`) is not above 0.0225 (the float at `0x0067E19C`) and its angular velocity squared (`+0xE0`)
  not above 1.44 (`0x0067E198`), the word at `+0x114` goes up, else it is cleared; the word at `+0x116` goes up in
  both cases. Without `0x10000` it joins the first vector when `+0x114` is above 12 or `+0x116` above 2000 (signed
  16-bit words, so they stop at 0x7FFF and a wrapped counter does not count; NaN is not above a limit, so a NaN body
  counts as slow). With bit 2 of `+0x20748` every body loses `0x20000`.
- P6: the bodies of the first vector are released (`0x00565DC0`, eax the body, edi the world). The vector's length is
  read again after every release.

The vectors grow through the allocator `0x006035E0` (old block, size in bytes) exactly when they are full: to three
halves of the length, but at least four words, and the old words move with it. The same code is at four sites (the body
vector, the joint vector, the queue, the body vector in P5); the readable code has one function for it.

Notes from the reconstruction:

- **The stack of 512 words.** The original has no bound. Its stack starts at `esp + 0x24` of the frame and the slot
  after the 512th is the return address, then the world argument. This is 512 and not 508 (WM's map): `0x24 + 4 * 512
  = 0x824`, the return address. The readable code stops pushing at 512 (nothing then is lost for a world the original
  survives; an island of more bodies on the stack at once made the original write over its own arguments). The
  comparison has stars and chains of exactly 508 bodies (an island's stack peaks at 507 for a star).
- **The runtime's hook.** The lifted function starts with `RECOMP_HOOK(0x0056C850)` (the race stamp for `fo2InRace`, and
  `FO2_PHYSICS_HALF`: skip every other step, or run with 0.02 by writing `[esp+8]`). A call that reaches the adapter
  would bypass it, so `__wrap_sub_0056C850` calls `recomp_hook(0x0056C850)` first, returns at once (`esp + 12`) when
  `g_recomp_skip_function` is set, and reads the time step after the hook. `tests/adapters/link.c` and the comparison
  define `recomp_hook` and `g_recomp_skip_function` (the comparison's hook skips or rewrites the time step in 6 % of the
  cases).
- **The allocator's exit registers do not matter.** The step does not read `edx` or `ecx` as the allocator left them:
  at each of the four sites the registers are loaded again or computed (`edx = eax + edi * 4`, `ecx = [esp+0x20] + eax`)
  before the first read. Only `eax` (the new block) is used. (WM's remark that the step reads the new end from edx or
  ecx is not right; the harness's allocator mode 6 and 48 are enough.)
- **eax, ecx, edx and the flags on return** are not reproduced. The only caller (`0x00472847`) loads `eax` and `edx`
  before it reads them and does not read `ecx` or the flags. The comparison leaves them out, compares `esp ebx esi edi
  ebp`, the x87 stack and control word, the allocator's calls, and every byte of the regions.
- **Calls through the dispatch.** The adapter calls every callee with `call_guest(address)`: the game's dispatch reaches
  the readable versions (`0x00565F10`, `0x00564A20`, `0x005692B0`, `0x00573780`, `0x0056EA50`, `0x00565DC0`) and the
  lifted allocator and callbacks; in the comparison the dispatcher in `compare_triangles.inc` reaches stand-ins or the
  readable adapters. The arguments are where the original has them (the frame is 0x814 bytes plus four pushes; the
  callee's frames follow), so that the narrowphase and the sweep put their frames at the same addresses.

### The comparison

`compare_worldstep.inc` (prefix `ws_`) runs the lifted step and the adapter from one snapshot on a private stack (the
stack's top is `0x780000`; the dead stack is filled with the word 3 and left out of the comparison). 10,000 cases:

- three in four with stand-ins for the six callees (`ws_stub_*`): they log their arguments into a hash and change the
  world where the step can see it (the visited bits of joints, flags, the vectors, counters). check.py rewrites the
  lifted step's calls of those callees into `ws_lift_*` (a small, fixed clause, as for `0x00566C40`); the adapter's calls
  come through the dispatcher (`ws_route_*`). Worlds have 0 to 508 bodies (stars, chains, rings, random graphs, track
  joints, joints to bodies that are not in the list), flags with every bit the step reads, vectors with no block, full,
  with room, speeds around both limits (including NaN and infinity), counters around 12, 2000 and the 16-bit wrap, the
  three bits of `+0x20748`, queues that are full, and some shrinking release stand-ins (the vector read again);
- one in four with the real callees: the lifted functions on the lift's side and the readable ones on the adapter's. These
  worlds have one to four bodies in a sweep placed by the lifted code (eight meters apart, so there are no pairs), a
  rigid body each (mass, inertia, velocity, force), up to four joints with their rings of attachments and the chain
  built by `0x00564A20`, the node pool at `0x0069D2FC`, and the constants of the solver. Before each real callee the stack
  below it is filled with the word 3 (the callee-saved registers differ between the lifted step and the adapter, and the
  callees push them; a stale word a callee reads is then the same);
- a replay of the whole guest memory in about 260 cases (what a callee writes or reads outside the regions: this is
  what showed a fixture that had a joint without a first body, whose body at address 0 got written).

Coverage: all 85 labels of the lifted function are reached (a build with a counter after every label, in `/tmp`, not
committed). A mutation in each phase of the readable code fails the comparison (the 2000 limit, the growth, the freeze
test, the order of the solver's vectors, the P5 test of `0x10000`).

`WS_VERBOSE=1` lists the first 40 differing bytes; `WS_REAL_MASK=<bits>` (bit 0 the scan, then the chain, narrowphase,
solver, sweep, release) makes only those callees real in the real cases, for bisecting.

### Gaps

- The real cases have at most four bodies and no pairs: the scan and the narrowphase run on empty pair lists (they are
  compared with the lift on their own, `0x00565F10` and `0x005692B0`). A world with pairs would need the whole contact
  path (surface table, joint pool, mesh) inside this comparison.
- The body callbacks `+0x14C` are a stand-in in the comparison (as `+0x150`, `+0x154` and `+0x158` are for the other
  functions): their real targets are not mapped (WM's list of unresolved edges).
- The 512-slot guard (above) is the only difference from the original, and only where the original breaks.
- The race count of `0x0056C850`: the integrator's counts build.

### The narrowphase (`0x005692B0`)

`0x005692B0` (`fo2_narrowphase`) takes the world. A pair limit (phase A: 8/4/2/1 contacts, or 4/2/1 when bit 0 of
`+0x20748` is set, by the number of pairs) is passed to the box tests of `0x005691C0` for each pair of `+0x904`.
For every contact the kernel gives both bodies' velocity at the point (`spin x lever + velocity`, at contact
`+0x18` and `+0x24`) and the speed along the normal. A body with bit `0x40` (watch) whose other body's point speed,
scaled by the weights (`+0x10C`) and its factor (`+0xDC`), passes its threshold (`+0x120`) gets the threshold reset
(`+0x124`), takes the other's impact source (`0x0056A6B0`), dissolves its group (`0x0056F770`), ends the watch and
calls `+0x158`. A contact with |speed| > 0.01 may become the pressing contact (the most negative speed, below -0.01),
the strongest one (event, `+0x6C` of the frame) and, while the world has fewer than 0x400, a contact joint
(`0x0056A850`). The pressing contact goes, in each body's frame, to the vector at `+0x140` of each body that asks
(bit `0x100`; bit `0x4000` needs the other's tag at `+0x128` to be 1000), with the shares `{0,2}`, `{2,0}` or
`{r, 2-r}`, `r = 2 * second_speed / |speed|`, and the impulse `-(w1*w2/(w1+w2)) * speed`. The world's event
function (`+0x2074C`) gets the strongest contact when its value reaches `+0x20750` and a body has bit `0x400`.
Phase C gathers the watched bodies of the list at `+0x8DC`, in a vector at `+0x8EC`, and releases them
(`0x00564AA0`, `0x00565DC0`). Phase D visits each body: bit `0x800` is cleared; a body in motion (bit 2, not
`0x20000`, fewer than 0x3F8 contacts) asks the mesh (`0x00570040`, up to 5 contacts, 1 with more than 0x50 bodies
or 5 with bit `0x01000000`), every contact becomes a joint against the track, then the body keeps the contacts in
its frame (bit `0x2000`; vector full stops the loop), or only looks for the strongest (shape id at `+0x11C`); the
strongest goes to the event function and to the world's list at `+0x20754` (0x24-byte records); `+0x154` runs last.

Notes from the reconstruction:

- The original's frame is used as storage: `fo2_narrowphase` takes `frame` (esp after the prologue) and reads and
  writes the slots at the original's offsets (`NF_*`), because the callbacks and callees see the contact buffer
  (`+0x170`), the strongest-contact event (`+0x6C`, 0x20 bytes) and the mesh event (`+0x38`, 0x24 bytes).
- Unreachable code in the lift (the same comparison guards it twice): the growth call `0x00436A90` at `0x00569AA8`
  and `0x00569CBC`, the in-line growth at `0x0056A2B0`, the call of `0x0056AA50` at `0x0056A608`. Omitted;
  `sub_00436A90` is named in the `.inc` only so that the lift links.
- Stale stack words: the first twelve bytes of the mesh event (`+0x38`) and the strongest event's unwritten fields
  are read by the event function and keep whatever the stack held. Reproduced because the frame is the stack.
- Constants: `0x0067DB6C` = 0.0, `0x0067DC2C` = 2.0, `0x0067DBB4` = 0.01, best speed starts at -0.01.
- Float sums keep the original's order (`fo2_narrow_normal_speed` etc.); the unrolled scan of the mesh contacts
  sums the third and fourth contact of each four in the other order (z, y, x); that is `consider_event`.
- Callee-saved registers matter for the stack: the callees push ebx/esi/edi, so the core reports them per call
  (`Fo2NarrowRegs`) and the adapter loads them.

The adapter compares the whole region, esp, ebx, esi, edi and ebp against the lift in 10,000 random worlds (box pairs, box pairs with callbacks and the event function, a mesh body); eax, ecx, edx and the flags are not compared because the caller overwrites them.

### The rows of a contact joint (`0x0056F2D0`)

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

### The LCP solver (`0x00574A50`)

`0x00574A50` (`fo2_lcp_solve`, ODE's `dSolveLCP`) in [lcp.c](physics/lcp.c):

- `fo2_lcp_solve` in `src/physics/lcp.c` reproduces the solver bit for bit. It matched
  the lift on 40000 memory-only systems, and the harness runs 10000 per check. About 95%
  solve, 3% give up (the failure path zeroes x and w and returns 0).
- Interface (cdecl, `ret 0x2c`): object (world+0x870), n, nub, A, x, b, w, lo, hi,
  findex, work block. Work block (0x248 bytes, n <= 8): L 0x000, d 0x100, q 0x120,
  out 0x140, dell 0x160, ell 0x180, permutation 0x1a0, c 0x1c0, copy 0x1e0, scratch
  0x200/0x220, state bytes 0x240.
- Path A (nub >= n): factor, solve, x[0..7] = b[0..7], w[0..7] = 0, return 1. Path B
  runs the pivot loop with at most 2n+1 steps per row, so it has no unbounded loop.
- The object's 0x28 holds the caller's findex and 0x54 the permutation. The names
  `FO2_LCP_P` and `FO2_LCP_FINDEX` are swapped relative to that. The values stay,
  because `lcp_guest.c` reads 0x28. Fields 0x2c and 0x3c point to the same array.
  A friction loop reads out[-1] for rows with findex = -1 after a friction row.
- Stack: the solver alone needs 260 bytes below its entry esp, and 1912 bytes inside
  `compare_joint`. `STACK_BELOW` is now 2176. The solver is NFS_LW, so the x87 stack
  leaves no residue.
- The jump table at 0x00575404 (6 entries) is not loaded by the harness. `lcps_tables()`
  seeds it, and `compare_joint` calls it too.
- Harness: `check.py` inserts `observe_lcp_solver(esp)` into the extracted solver.
  `compare.c` logs the argument words. `check_adapter` has a second compared region
  and an ignore range. `compare_joint` uses well-formed systems and compares the
  argument logs of both runs. It ignores five dead words of the joint's frame that the
  lifted callees leave and the C versions do not.
- Systems whose answer is NaN are replaced in the fixture builder. Two NaNs of
  different signs make a result's sign depend on the operand order the compiler picks.

### The LDLT factor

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

### Removing a row from the factor

`0x00575420` (`fo2_ldlt_remove_row`, ODE's `dLDLTRemove` with `dRemoveRowCol` inside) takes the object of the LCP solver and a position r in C (stack, the callee pops both: `ret 8`) and removes row and column r from the factor of the clamped set. It reads nC at +0x04, A at +0x10, L at +0x30, d at +0x34, C at +0x58 and two vectors that [lcp.h](physics/lcp.h) does not name: +0x48 holds the vector a of the update (nC floats) and +0x4C two rows of 8 floats of scratch that `0x005B1A00` uses. [lcp.c](physics/lcp.c)'s `fo2_lcp_move_to_n` is its caller.

- **The last row is a no-op.** For r = nC - 1 the function returns at once and touches nothing, since L, d keep valid entries for the set that shrinks by one.
- **The update is a rank one term.** Cutting row r out does not give the factor of the smaller matrix: the lower right block (rows r and up) changes by a * a^T. For r = 0 the vector is a[i] = -A(C[i], C[0]), for r > 0 it is `a[i] = L[r + i] . t - A(C[r + i], C[r])` with `t[k] = L[r][k] / d[k]` (d holds reciprocals, so this is a product with D). In both cases a[0] gets 1 added, and the lifted `0x005B1A00` (ODE's `dLDLTAddTL`) applies it to the block with the scratch. The entry of A for two indices is the lower triangle at (max, min), rows of 8.
- **The sums.** The dot product of a row with t is in double, rounded to float once. For an odd r it starts with the first product alone, otherwise from +0; so a sum of exact zeros can leave -0 or +0 (the comparison hits it). `t` and a are stored as floats.
- **Cutting the row out.** Afterwards the entries right of column r of the rows above move left by one (a `memmove` per row, the lifted CRT call), the first r entries of each row below move up by one row, the block right of r moves up diagonally (both as inline `rep movsd`), and d shifts left over entry r (one more CRT call). r = 0 has no rows above and nothing in the first columns, and its code skips straight to the diagonal block.
- **The stack.** The game keeps nine words of locals and counters below the saved `ebp`; the adapter leaves the final value of each, including counters that run down to zero and the last dot product. The two lifted callees are called with the registers the game holds at each call (they show on the stack, `0x005B1A00` saves four of them).
- **The comparison** covers every pair (n2, r) up to 8 clamped rows (the last row, r = 0, blocks of four from nC = 4 and r = 4) with a consistent state (an SPD matrix, its factor, the reciprocals, a random permutation C), so that the lifted `0x00573EB0` cases in `compare_lcp.inc` reach the real removal now and no longer a stand-in.

### The reduction of mesh contacts (`0x0056F7D0`)

Reduces a mesh contact list to at most five contacts. Done and bit-exact against the lift
(10,000 cases, `mesh reduce`).

- **Inputs.** EDI = contacts (stride 0x38: position[3] +0, normal[3] +0xc, velocity[3] +0x18,
  local position[3] +0x24, depth +0x30, tag +0x34, as 0x00571080 writes them). Stack, `ret 0xc`:
  destination (+4), limit (+8, unsigned), count (+0xc). Frame: 0x3c bytes + saved ebx, ebp, esi.
  Constants: 0.0 (0x67db6c), 1.0 (0x67db74), epsilon 1e-5 (0x67de60, passed in).
- **Output.** EAX = number of contacts written to the destination (1 to 5). ECX/EDX leave the copy
  loops' last values (the adapter replays them). Flags: `add esp, 0x3c`.
- **Callee.** 0x005B1940 (lifted, through `Fo2MeshPlaneBasis`): ECX = unit direction, ESI and EDX
  receive two unit vectors perpendicular to it. It reads/writes only the caller's frame at
  esp+0x18/0x28/0x34 and 8 bytes below the call.
- **Pass 1** (unrolled by 4, then singly): x += normal.x in an x87 register (never rounded), y and z
  rounded to float each step; the deepest contact (strictly greater depth, first wins, start -1.0).
  If limit < 5, copy the deepest to the destination and return 1.
- **Pass 2**: direction = sum / |sum|, but the deepest contact's normal if |sum|^2 <= epsilon. The
  x component uses the double inverse, y and z the float-rounded one (frame +0x50). Basis p, q from
  the callee. Per contact the p and q products of the position are summed in a slot-dependent order
  (contact 0 and slot 1: y,z,x; slots 2 and 3: x,y,z; slot 4: z,x,y; singles: x,z,y). p is compared
  unrounded against float min/max, q is rounded to float and compared against float min and the
  *unrounded* initial / stored max in an x87 register. Update min only on strictly less, else max
  only on strictly greater. Indices are kept in frame +0x18..0x24.
- **Pass 3**: list = deepest, then each of the four extreme indices not yet in it (max five).
  Copy the contacts to the destination.
- **Frame image the adapter writes** (so the saved stack compares): +0 esi, +4 ebp, +8 ebx, +0xc
  deepest depth (min p when reduced), +0x10 max p, +0x14 min q, +0x18..0x24 extreme indices (when
  limit < 5: +0x1c, +0x20 hold the y and z sums), +0x28 p, +0x34 q then the list over it, +0x50 the
  last float scratch.
- **Not modelled:** a negative or huge count (the lift loops on unsigned compares), a destination
  overlapping the contacts, and NaN normals (NaN operand order is compiler-dependent; the cases
  avoid them).
- **For P3 (stable declarations in mesh.h):** `Fo2MeshContact`, `Fo2MeshPlaneBasis` and
  `fo2_mesh_reduce_contacts` are new and stay. Existing declarations are untouched.

### The query of a collision mesh (`0x00570040`)

`0x00570040` (`fo2_mesh_query`, [mesh_collide.c](physics/mesh_collide.c)) collects the contacts between a rigid box and
a collision mesh. The box's world bounds (`0x0056D6D0`) become a range of cells, which must meet the grid's range on
every axis. A tree of 8-byte nodes covers the cells: an inner node splits one axis (children at the offset in bits 8..
of its first word, relative to the root; the halves at +4 and +6 are the near child's last and the far child's first
cell), a leaf holds a block pair for the triangle unpacker (`0x0056D3D0`), and a node without bit 2 is empty. A leaf is
kept if `0x00562BB0` says its cells touch the box. The kept leaves unpack (at most 256 triangles); each triangle whose
tag is enabled in the caller's table (bit 0 of the byte at +0x0C of 20-byte records) is moved into world units
(int16 x unit) and handed to `0x00571080`, which writes at most one 0x38-byte contact. The loop stops at 32 contacts.
More than three go to `0x0056F7D0`, which picks the ones to keep. The argument slot of the contact pointer is advanced
as the contacts are written. The callees take guest addresses of the intermediate results, so `Fo2MeshQueryFrame` lives
in guest memory.

## The constraint of a joint

`0x00572FB0` is a joint's share of the step, and its shape is that of ODE's joints (`getInfo1`, `getInfo2` and the solver of the system).
The joint's two virtual methods report its number of rows and the rows that nothing bounds, and then fill a block of eleven words with the
inverse step, the error reduction, the Jacobian rows of both bodies, the right-hand side `c`, the softness, the bounds and the friction indices.
The routine weights the rows with the inverse mass and inertia of each body (`0x00572DA0`, or `0x00572E60` when bit 4 or 5 of the joint's flags asks for the joint's scale),
builds J·M⁻¹·Jᵀ (`0x005720A0` and `0x00572250`), adds the inverse step times the softness to its diagonal, and forms the right-hand side
c/h − J(v/h + M⁻¹f) (`0x00572420`, `0x005725B0`). The solver at `0x00574A50` stays lifted; it receives eleven arguments and leaves λ where c was.
`0x00572850` applies λ to each body. A body whose state has bit `0x40000` collects the size of the impulse times the step at `+0x110`. A limit object at `+0x34` of the joint
breaks the joint when the force (bit 4) or the torque (bit 8) exceeds the limit stored at its `+4` or `+8`: the joint loses bit 4 of its flags, the limit gains bit 0,
bit 1 of the limit unlinks the joint from the bodies (`0x00564A60`), and bit 4 sets bit 1 of the bodies' states.

## The step of the solver

`0x00573780` runs one step for a list of bodies and a list of joints. It copies two words of the world (`+0x20724`, `+0x20728`)
to `+0x20730` and `+0x20734`; the first is the time step that later goes to the integration. Each body gets its index at `+0xEC`. Its
geometry holds the inertia diagonal and its inverse four floats apart (`+0x20` and `+0x30`); they are scaled by the body's mass (`+0x10C`)
and inverse mass (`+0xDC`) and become the inertia in world space (`0x00572C10`) for the gyroscopic torque (`0x00572CE0`) and the inverse
inertia in a 0x40-byte slot of an array on the stack. Joints with bit 2 of the byte at `+8` set go to `0x00572FB0` together with the slots
of their two bodies; a joint with only one body leaves the second slot of the pair as it was before, at first the address of the joint list.
Last, each body is integrated with the inverse in its slot (`0x00564640`) and its index is set to 1. `0x00572FB0` stays lifted.

## Chains of touching bodies

Bodies that touch are chained into a group. The header holds a count and the first body; each body keeps the
header at `+0xB0` and the next body at `+0xB4`. `0x0056F750` puts a body at the front, `0x0056F7A0` points every body of
a chain at its header and `0x0056F770` undoes that, forgetting the header and clearing bit `0x40` of every body's state. `0x0056F2B0`
fills a two-word record from a bit of an object: 3 if bit 0 of the byte at `+8` is set, else 1, and 0 for the second word.
What the words mean is open.

`0x00565F10` scans the world for touching bodies. It walks the world's list; for every body it follows the chain of pair records at `+0x98`,
skips records already seen, boxes outside the body's mask and joint partners, marks the record and tests the gap along one axis, then the two rotated boxes
(`0x0056D830`). A hit goes to the contact vector at `+0x904`, and a sleeping partner and its group are collected to join the world's list
(`0x00565D50`) once the scan is over. Fixed bodies and sensors (bit `0x80000`, which only gets bit `0x100000` set) produce no contact. The game keeps the
two lists on a 0x6020-byte stack frame without a bound check; the C version aborts at 2048 and 4092 entries.

## Body groups and list storage

The car constructor calls `0x00565C20` and stores the result at vehicle offset `0x258`
(`0x0042E41E`), which is offset `0xA8` of the rigid body. The counter at `0x008DA754`
skips zero, including after wraparound. The loop at `0x004251D0` copies the same value to
offset `0xA8` of each associated body, stepping by `0x170` bytes. That establishes a shared
group ID. Whether it also controls collision filtering is still open.

Removing a joint link (`0x00564A60`) and clearing a whole circular list (`0x005661F0`)
both recycle nodes through `0x0069D2FC`. Clearing walks backwards from the sentinel and
pushes each node onto the free list through its previous pointer. This preserves the
original forward order ahead of the old free nodes. The same routine serves four direct
call sites, including the physics cleanup at `0x00565BE9`.

## The inertia in world space

A body's inertia is a diagonal in its own frame. `0x00572C10` turns it into world space as Bᵀ·diag(d)·B
for the rotation basis B of the body, once for the inertia and once for its inverse. It scales the rows of B
by the diagonal into a block in its aligned frame, then has the basis product at `0x0052AC80` finish the
multiplication. The scaled rows are float products of the diagonal and the basis, so the C code does the same. The adapter
passes that block to the real product, so the result matches in every byte the routine touches.

## The joints' system of equations

For `0x00572FB0`, start with
[ODE's `dInternalStepIsland_x2`](https://github.com/odedevs/ode/blob/0.5.0/ode/src/step.cpp#L527-L835).
Both build the constraint matrix explicitly before solving for the forces. In the game the
matrix calls are at `0x005731C7` and `0x00573239`, followed by the solve at `0x0057352C`.
Whether its target (`0x00574A50`) implements ODE's `dSolveLCP` remains open.
[QuickStep](https://github.com/odedevs/ode/blob/0.5.0/ode/src/quickstep.cpp#L690) instead passes
the constraint rows directly to an iterative solver.

The solver `0x00572FB0` holds the joints between two bodies together. Each
constraint of a joint is a row J of six numbers: three for linear motion,
three for rotation. [solver.c](physics/solver.c) builds the
system of equations A·λ = b from them. `fo2_set_constraint_matrix` and
`fo2_add_constraint_matrix` fill the matrix A with dot products of the rows,
first for one body, then for the other. When adding, the game writes
the upper half first and then the lower half. On the diagonal these are the same
cell, so the value is added there twice. ODE's
[`MultiplyAdd2_p8r`](https://github.com/odedevs/ode/blob/0.5.0/ode/src/step.cpp#L85-L107)
adds each entry once. Whether the game's double addition is intended is open. The
C code does exactly the same. `fo2_constraint_rhs` and `fo2_constraint_rhs_pair`
compute the right-hand side b from a target value and the current velocities.
Once λ is solved, `fo2_apply_constraint_impulse` adds the force Jᵀ·λ to a body's force
and torque. The game computes the sum in a loop that takes four rows
at a time. Along the way it rounds some intermediate values to float and
others not, depending on whether they stay in a register. The C code follows this
pattern step by step; otherwise the results would not be bit-exact.

## The tire

Each wheel carries a small tire object at +0xF0 with its own method table (`0x0066AA20`). Two of its
methods decide how a FlatOut 2 car drives. [tire.c](vehicle/tire.c) holds both. In a test race the forces ran
about 50,000 times in some 1,430 race frames with eight cars, four to five times per car and frame.

`fo2_tire_update` (`0x0044E0F0`) computes what the tire does to the car in one physics step:

- The contact point lies one radius below the wheel's center. The car body's velocity there, plus its spin,
  gives the speed of the ground under the tire.
- Along the tire runs the axle crossed with the ground normal, across it the normal crossed with the wheel's
  heading. If either is too short, as on a wall, the wheel's own axes take over.
- The slip ratio compares how fast the tread moves with how fast the ground moves. The slip angle is the
  angle between the tire's heading and its path. At speed both follow directly. Slowly, they relax towards
  that value over a distance tied to the tire's circumference, so a standing car does not jitter.
- The load decides the stiffness and the grip. The game reads them per surface from the
  `Data.Physics.TireDynamics` settings (`Fo2TireDynamics`): `ZStiffness` and `ZFriction` along the tire,
  `XStiffness` and `XFriction` across it, a camber stiffness, `PneumaticTrail` and `PneumaticOffset`.
- Two curves of the form sin(c · atan(b − e · atan(b))) shape the result, as in Pacejka's "magic formula": one
  for the combined slip, one for a second lateral force from the pneumatic trail. The force stays within a
  friction circle, so braking hard leaves less grip for steering.
- The forces act at the contact point and add a torque to the body. Near standstill the tire also damps the
  speed at the contact. A static friction part, set by `FrictionBoost`, acts at the point below the wheel's
  center.
- Back on the wheel go the torque of the longitudinal force, a drag from the lateral force (`InducedDragCoeff`),
  the rolling resistance and the brake. A wheel that is neither driven nor braked simply rolls with the ground.

`fo2_wheel_integrate_spin` (`0x0044F080`) then turns the wheel: the tire's torque accelerates it, the
resistance slows it down to zero at most, and the angle stays within one turn. A free wheel that would cross
zero speed in one step stops at ±0.0001 rad/s. A wheel tied to a `Fo2WheelSpinControl` takes a fixed
acceleration per side instead. Which part of the car that control is remains open.

For the rebuild this is the core of the handling. The x87 keeps many intermediate values in double, and the C
does the same where the game does. The lifted code differs from the CPU in one place: its `fdivp` leaves the
dividend unchanged when the divisor is zero, where the CPU yields infinity. Two divisions here use `fdivp`,
by the friction coefficient times the stiffness or the load. The C divides as the CPU does, and the
comparison keeps those divisors nonzero, as they are in the game's data.

## The car model after the physics step

Once per frame and car, [nodes.c](vehicle/nodes.c) moves the parts of the car model that
follow the physics. Ghidra calls the function `CreateMatrix_ModelViewMaybe`, but it builds
no view matrix. A part of the model is a scene node with its local transform at +0x40.
`fo2_vehicle_update_nodes` does the following:

- Each wheel node takes its wheel's pose, which the wheel keeps at +0x40.
- For each wheel the vehicle records two heights as ratios, one against a link node and
  one against an arm node.
- An axle node per axle lies along the line between its two wheels and tilts with their
  height difference.
- A spinning part turns about the car's length, one turn every 255 frames, driven by the
  frame counter of the PlayerHost.
- The center of mass, which the rigid body keeps in its inertia record (`+0x26C` points to it), is moved into
  world space.

In a test race with eight cars the function ran 17,880 times, eight times per frame. For the
rebuild this is the place where the car model gets its transforms each frame. Motion vectors
would need the previous frame's transforms from here.

The node fields have names by what the code does with them, not by what they show in the car
model. What the link and arm nodes are, and which part spins, is still open.

## A player's motion on the ground

Once per frame and player, [motion.c](player/motion.c) (`0x0046B8C0`, Ghidra's
`Player_UpdatePositionAndVelocity`) reads the car's rigid body and fills a block of 0x58 bytes at
player + 0x428 (`Fo2PlayerMotion`):

- the position with the height set to zero,
- the heading: the car's forward axis without its height, normalized. When the nose points within
  about 8° of straight up or down, the up axis takes its place, turned to face forward,
- the right-hand side, the heading turned by 90°,
- the travel direction: the velocity on the ground, normalized, above 1 m/s, otherwise the heading,
- the steering direction: both front wheels' headings added, turned into the world and normalized,
  or the heading when the wheels cancel out,
- the velocity, and an acceleration smoothed as a quarter of the last value plus 75 times the change
  in velocity,
- the speed on the ground.

The local player in a career also adds the distance driven to the profile's odometer (settings + 0x1404).
In a test race the function ran 11,720 times, about eight times per frame. Which parts of the game read
these fields is still open: offsets like 0x44C appear in too many other structs to tell from the code
alone. The x87 shows in two places. The heading's x is scaled by the reciprocal in double, its z by the
same value rounded to float. Each axis of the acceleration rounds its intermediate values to float at
a different step.

## The camera paths

Some of the game's cameras fly along keyframes: [path.c](camera/path.c) holds the code that
moves them. A path object keeps the index of the current key at +0x04 and the position
between that key and the next, from 0 to 1, at +0x08. The keys sit in a `std::vector`.
Between two keys the game draws a Catmull-Rom curve, which passes through every key and
takes its direction from the keys on either side. At the ends of a path one of those
neighbours is missing. The game then mirrors the next key through the current one
(2 · key − other), and the last key itself stands still.

There are three kinds of value along a path. `fo2_path_point` moves a point, such as the
camera's position or the spot it looks at. `fo2_path_fov` moves the field of view, stored in
degrees and returned in radians. `fo2_path_point_in_frame` first moves every key by a matrix
that the camera manager (pointer at `0x008E8424`) holds, so that the path can follow a car.
`fo2_path_key_in_frame` and `fo2_path_offset_key_in_frame` return a single key that way,
without a curve. In a test race the first three run on every frame, as often as the cars
are updated, so the race camera itself moves along such a path. Which cameras use the
other four is still open.

The game writes the curve out for each axis, and the three axes round differently: X keeps
its halved neighbours in an x87 register, Y and Z store them as floats first. The two point
functions also keep a different mirrored coordinate unrounded. The C follows each of these
steps, which is why `fo2_path_point` and `fo2_path_point_in_frame` share the curve but not
the rounding.

## A find along the way

While rebuilding [motor.c](physics/motor.c), the original differed from the generated code.
When a joint hits a stop, in the original it bounces back at both stops,
each with its own factor. In the generated code the bounce at the lower stop was missing.
The cause was a bug in the recompiler: it treated a floating-point comparison
as if it set the CPU flags. The same bug was in two places in the AI that is
meant to consider other cars only ahead of or only behind itself. Patch `0017` in
`tools/recomp/patches/pcrecomp/` fixes it. The details are in
`docs/recomp-build.md`.

The triangle test in [overlap.c](physics/overlap.c) found a second one. When a comparison involves a
NaN, the CPU sets the flags so that "below" and "equal" hold. The recompiler counted it as "greater",
so the game's minimum-of-three picked a NaN where the CPU keeps the other value. Patch `0018` fixes
that for all 42 such places in the game.

The C functions therefore follow the EXE, not the generated code. Where the two differ,
the original's machine code decides.

## Tests

From the project directory, the first command runs the standalone tests.
The second additionally compares every function with its generated twin.

```sh
python3 tests/math/check.py
python3 tests/math/check.py --lift
```

With `--linked`, the test uses `nm` to check that every selected function exists in the
finished program only as an adapter. This needs builds with a symbol table.

```sh
python3 tests/math/check.py --lift --linked build/fo2.x86_64 --linked build/win64/FlatOut2/FlatOut2.exe
```

The `--sanitize` option also enables AddressSanitizer and UndefinedBehaviorSanitizer
for the adapters and the generated comparison code.

```sh
python3 tests/math/check.py --lift --sanitize
```

The tests need Python 3 and Clang or `CC=gcc`. `--lift` also requires
`external/flatout2-portmaster` and the output of `tools/recomp/lift.sh`.
[check.py](../tests/math/check.py) copies the generated functions by their
addresses into a temporary directory and compiles them with the recomp's x87
macros. The constants and tables from the EXE serve as the game's memory.
[compare.c](../tests/math/compare.c) and the `compare_*.inc` files pass the
inputs through the original registers and the stack and compare the results
bitwise: 10,000 reproducible input sets, 1,220,008 comparisons in total. On top of that
come 1,598,460 checks of the 143 adapters for registers, flags, stack and x87 state.

The tests compare finite inputs against the local recomp, not against the
original Windows EXE at runtime. A linked-in function must therefore
also prove itself in a test race.

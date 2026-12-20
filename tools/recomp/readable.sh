# Shared by the Linux and Windows host builds. Compile these as ordinary C
# so only the ABI boundary sees the guest registers. Host objects are rebuilt
# on every link, including after edits under src/.
for module in math/{matrix,basis,quaternion,euler,transform,conversion,interpolation} physics/{body,dynamics,hinge,solver,joint_list,overlap,sweep,constraints,motor,triangles} vehicle/wheel; do
    unit "$CC" "$root/src/$module.c" "${opt[@]}" -std=c11 -fno-math-errno "-I$root/src"
done
for adapter in rotation_guest matrix_guest physics_guest pose_guest solver_guest sweep_guest constraint_guest triangle_guest; do
    unit "$CC" "$root/tools/recomp/$adapter.c" "${opt[@]}" "${appdef[@]}" "-I$rinc" "-I$root/src"
done

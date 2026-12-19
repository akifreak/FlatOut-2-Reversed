# Shared by the Linux and Windows host builds. Compile these as ordinary C
# so only the ABI boundary sees the guest registers. Host objects are rebuilt
# on every link, including after edits under src/.
for module in math/{matrix,basis,quaternion} physics/{body,dynamics,hinge,solver}; do
    unit "$CC" "$root/src/$module.c" "${opt[@]}" -std=c11 -fno-math-errno "-I$root/src"
done
for adapter in rotation_guest physics_guest; do
    unit "$CC" "$root/tools/recomp/$adapter.c" "${opt[@]}" "${appdef[@]}" "-I$rinc" "-I$root/src"
done
readable_link=(-Wl,--wrap=sub_0052A5E0 -Wl,--wrap=sub_0052A630 -Wl,--wrap=sub_0052A680
               -Wl,--wrap=sub_005643B0 -Wl,--wrap=sub_00565220 -Wl,--wrap=sub_0056AA90
               -Wl,--wrap=sub_0056DD90)

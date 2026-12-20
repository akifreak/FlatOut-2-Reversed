# Shared by the Linux and Windows host builds. Compile these as ordinary C
# so only the ABI boundary sees the guest registers. Host objects are rebuilt
# on every link, including after edits under src/.
for module in "$root"/src/*/*.c; do
    unit "$CC" "$module" "${opt[@]}" -std=c11 -fno-math-errno "-I$root/src"
done
for adapter in "$root"/tools/recomp/*_guest.c; do
    unit "$CC" "$adapter" "${opt[@]}" "${appdef[@]}" "-I$rinc" "-I$root/src"
done

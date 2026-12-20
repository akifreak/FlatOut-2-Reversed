# Shared by the two shell builds when CMake is disabled.
for module in "$root"/src/*/*.c; do
    unit "$CC" "$module" "${opt[@]}" -std=c11 -fno-math-errno "-I$root/src"
done
for adapter in "$root"/tools/recomp/*_guest.c; do
    unit "$CC" "$adapter" "${opt[@]}" "${appdef[@]}" "-I$rinc" "-I$root/src"
done

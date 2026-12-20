# Sourced by build_host with the target platform as $1. Keep the CMake
# cache outside hobj, which is recreated before each host link.
local readable_objects=()
if [[ ${FO2_CMAKE:-0} == 1 ]]; then
    local dir=$root/build/cmake/host-$1
    local ninja_path=$root/.venv/bin:$PATH
    local platform=()
    if [[ $1 == win64 ]]; then
        platform=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64)
    fi
    PATH="$ninja_path" cmake -S "$root" -B "$dir" -G Ninja "${platform[@]}" \
        -DCMAKE_C_COMPILER="$CC" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        "-DCMAKE_C_FLAGS_RELWITHDEBINFO=${opt[*]}" -DFO2_BUILD_TESTS=OFF
    PATH="$ninja_path" cmake --build "$dir" --target fo2_readable fo2_adapters --parallel "$JOBS"
    mapfile -t readable_objects < "$dir/readable-RelWithDebInfo.txt"
    return 0
fi

for module in "$root"/src/*/*.c; do
    unit "$CC" "$module" "${opt[@]}" -std=c11 -fno-math-errno "-I$root/src"
done
for adapter in "$root"/tools/recomp/*_guest.c; do
    unit "$CC" "$adapter" "${opt[@]}" "${appdef[@]}" "-I$rinc" "-I$root/src"
done

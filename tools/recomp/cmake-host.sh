# Sourced from build_host. Keep platform caches separate from the test presets.
# The standalone shell integration test builds just the C modules and adapters.
local dir=$root/build/cmake/host-$1
local ninja_path=$root/.venv/bin:$PATH
local options=(-DFO2_LINK_HOST=OFF) targets=(fo2_readable fo2_adapters)
if [[ $1 == win64 ]]; then
    options+=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64)
fi
if [[ ${2:-} == runtime ]]; then
    options+=(-DFO2_BUILD_RUNTIME=ON "-DCMAKE_CXX_COMPILER=$CXX"
              "-DCMAKE_CXX_FLAGS_RELWITHDEBINFO=${opt[*]}")
    if [[ $1 == win64 ]]; then
        options+=("-DFO2_SDL_DIR=$sdl")
    fi
    targets+=(fo2_runtime)
else
    options+=(-DFO2_BUILD_RUNTIME=OFF)
fi
if [[ -n ${3:-} ]]; then
    # Give CMake the same current object list as the shell linker. Keep
    # this input stable so standalone Ninja runs can skip reconfiguration.
    mkdir -p "$dir"
    printf '%s\n' "${guest_objects[@]}" > "$dir/guest-objects.tmp"
    if cmp -s "$dir/guest-objects.tmp" "$dir/guest-objects.txt"; then
        rm "$dir/guest-objects.tmp"
    else
        mv "$dir/guest-objects.tmp" "$dir/guest-objects.txt"
    fi
    options+=(-DFO2_LINK_HOST=ON)
    targets=(fo2_game)
fi
PATH="$ninja_path" cmake -S "$root" -B "$dir" -G Ninja "${options[@]}" \
    -DCMAKE_C_COMPILER="$CC" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    "-DCMAKE_C_FLAGS_RELWITHDEBINFO=${opt[*]}" -DFO2_BUILD_TESTS=OFF
PATH="$ninja_path" cmake --build "$dir" --target "${targets[@]}" --parallel "$JOBS"
if [[ -n ${3:-} ]]; then
    # Keep the cached executable separate so switching back from the
    # shell linker cannot fool Ninja's timestamp check.
    local binary=$dir/${3##*/}
    if ! cmp -s "$binary" "$3"; then
        cp "$binary" "$3.tmp"
        mv -f "$3.tmp" "$3"
    fi
    return 0
fi
mapfile -t host_objects < "$dir/readable-RelWithDebInfo.txt"
if [[ ${2:-} == runtime ]]; then
    mapfile -t -O "${#host_objects[@]}" host_objects < "$dir/runtime-RelWithDebInfo.txt"
fi

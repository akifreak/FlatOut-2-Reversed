# Sourced by build_guest after the platform has selected its compiler flags.
local dir=$root/build/cmake/guest-$1
local ninja_path=$root/.venv/bin:$PATH
local platform=()
if [[ $1 == win64 ]]; then
    platform=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64)
fi
mkdir -p "$dir"
printf '%s\n' $OPT "${guest_flags[@]}" > "$dir/guest-options.tmp"
if cmp -s "$dir/guest-options.tmp" "$dir/guest-options.txt"; then
    rm "$dir/guest-options.tmp"
else
    mv "$dir/guest-options.tmp" "$dir/guest-options.txt"
fi
PATH="$ninja_path" cmake -S "$root/cmake/guest" -B "$dir" -G Ninja "${platform[@]}" \
    -DCMAKE_C_COMPILER="$CC" -DFO2_PYTHON="${PYTHON:-python3}"
PATH="$ninja_path" cmake --build "$dir" --target fo2_guest --parallel "$JOBS"
mapfile -t guest_objects < "$dir/guest-objects.txt"

# Shared by the Linux and MinGW shell builds. Keep the adapters in sync
# even when only the host was requested after a new lift.
mkdir -p "$gobj"
"${PYTHON:-python3}" -I "$root/tools/recomp/readable_guest.py" "$gen" "$gobj" "${readable_targets[@]}"

# Start the largest translation units first. Pass compiler arguments as
# separate words all the way to the worker, including paths with spaces.
find "$gen" -maxdepth 1 -name '*recomp_*.c' -printf '%s %p\n' | sort -rn | cut -d' ' -f2- |
while IFS= read -r source; do
    name=${source##*/}
    object=$gobj/${name%.c}.o
    if [[ -f $gobj/readable/$name ]]; then
        source=$gobj/readable/$name
    fi
    if [[ -f $object && $object -nt $source &&
          $object -nt $rinc/recomp_types.h && $object -nt $rinc/recomp_simd.h &&
          $object -nt $rt/guest/arm64_guest.h && $object -nt $gen/nfs_lw.h ]]; then
        continue
    fi
    printf '%s\0' "$source"
done | xargs -0 -r -P "$JOBS" -I{} bash -c '
    set -e
    source=$1; shift
    name=${source##*/}; base=${name%.c}; object=$gobj/$base.o
    if "$CC" -c "$source" -o "$object.tmp" "$@" 2> "$gobj/$base.log"; then
        mv -f "$object.tmp" "$object"
        echo "  CC $base"
    else
        rm -f "$object.tmp"
        echo "  FAILED $base: $(head -5 "$gobj/$base.log")"
        exit 255
    fi' _ {} $OPT "${guest_flags[@]}" || return $?
echo "guest objects complete ($gobj)"

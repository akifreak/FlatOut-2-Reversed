# The object cache survives a new lift. Only link units still present in
# the generated sources, including the DLL, dispatch and import units.
guest_objects=()
for guest_source in "$gen"/*recomp_*.c; do
    [[ -f $guest_source ]] || continue
    guest_base=${guest_source##*/}
    guest_object=$gobj/${guest_base%.c}.o
    if [[ ! -f $guest_object ]]; then
        echo "Missing guest object: $guest_object" >&2
        return 1
    fi
    guest_objects+=("$guest_object")
done
if (( ${#guest_objects[@]} == 0 )); then
    echo "No generated guest sources in $gen" >&2
    return 1
fi

# Sourced inside build_host on both platforms. Keep the subsystem in the
# object name so e.g. math/solver.c and physics/solver.c can coexist.
local pids=() names=()
unit() {   # <compiler> <source> <flags...>
    local cc=$1 source=$2 name
    shift 2
    name=${source##*/}
    name=${name%.*}
    if [[ $source == "$root/src/"* ]]; then
        local relative=${source#"$root/src/"}
        name=src-${relative%%/*}-$name
    fi
    "$cc" -c "$source" -o "$hobj/$name.o" "$@" 2> "$hobj/$name.log" &
    pids+=($!)
    names+=("$name")
}

finish_units() {
    local failed=0 i
    for i in "${!pids[@]}"; do
        if wait "${pids[$i]}"; then
            echo "  CC ${names[$i]}"
        else
            failed=$((failed + 1))
            echo "  FAILED ${names[$i]}:"
            head -15 "$hobj/${names[$i]}.log" | sed 's/^/    /'
        fi
    done
    (( failed == 0 )) || { echo "host: $failed failed"; return 1; }
}

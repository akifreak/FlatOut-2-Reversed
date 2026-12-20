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

build_overlay() {
    local imgui="$root/external/imgui" file
    [[ -f $imgui/imgui.h ]] || { echo "Run git submodule update --init external/imgui"; return 1; }
    for file in "$root/tools/recomp/dxvk/perf_overlay.cpp" "$imgui"/{imgui,imgui_draw,imgui_tables,imgui_widgets,backends/imgui_impl_dx9}.cpp; do
        unit "$CXX" "$file" "$@" -I"$imgui" -DIMGUI_DISABLE_WIN32_FUNCTIONS -DIMGUI_DISABLE_TIME_FUNCTIONS
    done
}

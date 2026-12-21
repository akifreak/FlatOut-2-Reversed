# Sourced by lift.sh. Only a completed DLL lift gets a catalog.mode stamp.
invalidate_dll_catalog_on_mode_change() {  # <DLL work dir> <generated sources dir> <mode>
    local work=$1 gen=$2 mode=$3 stamp=$1/catalog.mode
    if [[ -f $stamp && $(<"$stamp") == "$mode" ]]; then
        return
    fi
    # Invalidate the stamp first so a retry after interruption clears the old seeds again.
    rm -f -- "$stamp" "$work/lift.done" "$work/jumptable_seeds.json" \
        "$work/seeds_all.json" "$work"/catalog*.json "$gen/lw.done"
}

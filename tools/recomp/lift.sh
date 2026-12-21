#!/usr/bin/env bash
# Lift FlatOut2.exe and d3dx9_30.dll to C with pcrecomp — a Linux port of the upstream
# catalog.ps1 / catalog_module.ps1 / lw.ps1 / make_*.py steps (external/flatout2-portmaster/BUILD.md).
#
#   tools/recomp/lift.sh [game dir]     (default: "assets/FlatOut2")
#   FO2_DLL_CATALOG=full               use the original DLL catalog as an oracle
#
# The game dir must hold the GOG/Zoom FlatOut2.exe (MD5 1f8cae2b47276ca134750ba438aa35ca) and d3dx9_30.dll.
# Output goes to build/ (gitignored: everything there is derived from the game binary):
#   build/lift/        exe analysis: seeds, catalog
#   build/lift_d3dx/   the DLL's relocated copy, seeds, catalog
#   build/gen/         lifted C of both modules, nfs_lw.h (x87 stack in double throughout)
#   build/include/     fo2_exe_profile.h, fo2_text_tables.h for this lift (shadow the upstream copies)
# Steps already done are skipped; delete the matching output to redo one.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
game=${1:-"$root/assets/FlatOut2"}
port=$root/external/flatout2-portmaster
py="$root/.venv/bin/python -I"
dll_catalog_mode=${FO2_DLL_CATALOG:-cached}
case $dll_catalog_mode in
    cached|full) ;;
    *) echo "FO2_DLL_CATALOG must be cached or full" >&2; exit 1 ;;
esac
source "$root/tools/recomp/dll_catalog_mode.sh"

# Upstream's scripts read their config/ next to them (hooks.txt: the instructions that call recomp_hook first).
# They run from a copy in build/lift-port/, whose config/hooks.txt also gets our own hook sites
# (tools/recomp/hooks.txt), so the submodule stays clean. A change of the config lifts again.
lport=$root/build/lift-port
rm -rf "$lport"; mkdir -p "$lport"
cp -a "$port/scripts" "$port/config" "$lport/"
{ printf '\n# tools/recomp/hooks.txt\n'; cat "$root/tools/recomp/hooks.txt"; } >> "$lport/config/hooks.txt"
# config/skippable.txt likewise (functions a hook may end at once), and our source patches on the lifted C
# (tools/recomp/lift-patches.txt, applied by lift_patches.py right after the lift): their checksum is part of the config's.
{ printf '\n# tools/recomp/skippable.txt\n'; cat "$root/tools/recomp/skippable.txt"; } >> "$lport/config/skippable.txt"
cp "$root/tools/recomp/lift-patches.txt" "$lport/config/lift-patches.txt"
scripts=$lport/scripts

# The lifter: pcrecomp at the NFSU2 port's pin (external/pcrecomp is checked out there) with its patches
# plus ours (tools/recomp/patches/pcrecomp). Upstream pcrecomp has none of RECOMP_HOOK / the x87 window
# that run_lift.py and the runtime's recomp_types.h expect. Rebuilt when a patch changes.
pin=35548b8
export PCRECOMP=$root/build/pcrecomp
pstamp=$PCRECOMP/.patched
pdir=$root/tools/recomp/patches/pcrecomp
if [[ ! -f $pstamp ]] || [[ -n $(find "$pdir" -newer "$pstamp" -print -quit) ]]; then
    rm -rf "$PCRECOMP"
    git -C "$root/external/pcrecomp" worktree prune
    git -C "$root/external/pcrecomp" worktree add -q --detach "$PCRECOMP" "$pin"
    git -C "$PCRECOMP" -c user.name=lift -c user.email=lift@localhost am -q "$pdir"/*.patch
    touch "$pstamp"
fi
work=$root/build/lift
dwork=$root/build/lift_d3dx
gen=$root/build/gen
inc=$root/build/include
mkdir -p "$work" "$dwork" "$gen" "$inc"

exe=$work/FlatOut2.exe
want=1f8cae2b47276ca134750ba438aa35ca
[[ -f $exe ]] || cp "$game/FlatOut2.exe" "$exe"
[[ -f $dwork/d3dx9_30.orig.dll ]] || cp "$game/d3dx9_30.dll" "$dwork/d3dx9_30.orig.dll"
have=$(md5sum "$exe" | cut -d' ' -f1)
[[ $have == "$want" ]] || { echo "FlatOut2.exe MD5 $have, need $want (GOG/Zoom v2.1.0.9)" >&2; exit 1; }

# Seed passes shared by both modules: merge seeds, catalog, jump-table seeds, until the count settles.
catalog_passes() {   # <analysis image> <work dir>
    local image=$1 dir=$2 previous=-1 count pass
    for pass in 1 2 3 4; do
        count=$($py "$scripts/merge_seeds.py" "$dir")
        echo "pass $pass: $count seeds"
        [[ $count == "$previous" ]] && break
        previous=$count
        $py "$scripts/run_lift.py" catalog "$image" "$dir/seeds_all.json" "$dir/catalog.json" | tail -1
        $py "$scripts/jump_table_seeds.py" "$image" "$dir/catalog.json" "$dir/jumptable_seeds.json"
    done
}

lift_summary() { grep -E '"functions"|lift_failures|unimplemented_total|seconds' || true; }

echo "== FlatOut2.exe: seeds and catalog"
if [[ ! -f $work/catalog.done ]]; then
    [[ -f $work/vtable_seeds.json ]] || $py "$PCRECOMP/tools/cpp/vtable_scan.py" "$exe" --seeds "$work/vtable_seeds.json" | tail -1
    [[ -f $work/rtti_seeds.json ]] || $py "$PCRECOMP/tools/cpp/rtti.py" "$exe" --seeds "$work/rtti_seeds.json" | tail -1
    # catalog.ps1 never runs this, though NOTES.md §5 counts on its seeds
    [[ -f $work/reloc_seeds.json ]] || $py "$scripts/reloc_seeds.py" "$exe" "$work/reloc_seeds.json"
    catalog_passes "$exe" "$work"
    $py "$scripts/sled_seeds.py" "$exe" "$work/catalog.json"
    $py "$scripts/data_pointer_rescue.py" "$exe" "$work/catalog.json"
    touch "$work/catalog.done"
fi

echo "== FlatOut2.exe: lift"
# Sources edited by upstream's x87float.py (single-precision physics, no longer run here) cannot be turned
# back reliably: lift them again (seconds) and redo the x87 window.
if grep -lq '#define NFS_LW_T float' "$gen"/recomp_[0-9]*.c 2>/dev/null; then
    echo "single-precision sources from an earlier run: lifting again"
    rm -f "$work/lift.done" "$gen/lw.done"
fi
config_sum=$(cat "$lport"/config/*.txt | md5sum | cut -d' ' -f1)
if [[ -f $work/lift.done && $(cat "$work/lift.config" 2>/dev/null) != "$config_sum" ]]; then
    echo "hooks or other config changed: lifting again"
    rm -f "$work/lift.done" "$gen/lw.done"
fi
# A lifter rebuilt from changed patches lifts both modules again: its output is what changed.
if [[ -f $work/lift.done && $pstamp -nt $work/lift.done ]]; then
    echo "the lifter changed: lifting again"
    rm -f "$work/lift.done" "$dwork/lift.done" "$gen/lw.done"
fi
if [[ ! -f $work/lift.done ]]; then
    $py "$scripts/run_lift.py" lift "$exe" "$work/catalog.json" "$gen" | lift_summary
    $py "$root/tools/recomp/lift_patches.py" "$lport/config/lift-patches.txt" "$gen" "$inc/fo2_lift_patches.h"
    touch "$work/lift.done"
    echo "$config_sum" > "$work/lift.config"
fi

echo "== d3dx9_30.dll: relocate to 0x00A00000, $dll_catalog_mode catalog, reachable filter, lift"
# the analysis copy keeps the DLL's file name (reachable_filter matches the exe's imports by it), so the
# original lives as d3dx9_30.orig.dll and the copy only exists once relocated
dll=$dwork/d3dx9_30.dll
invalidate_dll_catalog_on_mode_change "$dwork" "$gen" "$dll_catalog_mode"
if [[ ! -f $dwork/lift.done ]]; then
    rm -f -- "$dwork/catalog.mode"
    if [[ ! -f $dll || ! -f $dwork/reloc_seeds.json ]]; then
        $py "$scripts/prepare_module.py" "$dwork/d3dx9_30.orig.dll" 0x00A00000 "$dll" "$dwork/reloc_seeds.json"
    fi
    if [[ $dll_catalog_mode == full ]]; then
        catalog_passes "$dll" "$dwork"
        # Much of .text is really data. Lift only what the EXE can reach.
        $py "$scripts/reachable_filter.py" "$exe" "$dll" "$dwork/catalog.json" "$dwork/catalog_reachable.json"
    else
        $py -B "$root/tools/recomp/dll_catalog.py" "$exe" "$dll" "$dwork" --portmaster "$lport"
    fi
    rm -f -- "$gen"/d3dx_* "$gen/lw.done"
    $py "$scripts/run_lift.py" lift "$dll" "$dwork/catalog_reachable.json" "$gen" --prefix d3dx_ | lift_summary
    printf '%s\n' "$dll_catalog_mode" > "$dwork/catalog.mode"
    touch "$dwork/lift.done"
fi

echo "== local x87 window (lw)"
# Upstream's lw.ps1 then runs x87float.py, which turns the physics (0x562000-0x575000) to single precision
# for speed on handhelds. Left out on purpose: the x87 stack stays double everywhere.
if [[ ! -f $gen/lw.done ]]; then
    info=$gen/nfs_lw_info.json
    $py "$scripts/lw/annotate.py" strip "$gen"
    $py "$scripts/lw/analyze.py" "$gen" "$info" 2>&1 | tail -2
    $py "$scripts/lw/annotate.py" apply "$gen" "$info"
    $py "$scripts/lw/annotate.py" header "$gen" "$info" "$gen/nfs_lw.h"
    touch "$gen/lw.done"
fi

echo "== function names from the FlatOut-2-decomp Ghidra database"
# 2,204 of the 7,818 functions are named there (same addresses as this exe). The names go in as comments in
# front of sub_xxxxxxxx; cheap and repeatable, so it runs every time. Needs Ghidra (GHIDRA_INSTALL_DIR,
# default /opt/ghidra) once, to export build/ghidra/functions.tsv.
tsv=$root/build/ghidra/functions.tsv
ghidra=${GHIDRA_INSTALL_DIR:-/opt/ghidra}
db=$root/external/FlatOut-2-decomp/FlatOut2.exe.gzf
if [[ ! -f $tsv && -x $ghidra/support/analyzeHeadless && -f $db ]]; then
    mkdir -p "$root/build/ghidra"
    GHIDRA_INSTALL_DIR=$ghidra "$ghidra/support/analyzeHeadless" "$root/build/ghidra" P -import "$db" -noanalysis -overwrite \
        -scriptPath "$root/tools/recomp/ghidra" -postScript DumpNames.java "$tsv" > "$root/build/ghidra/headless.log" 2>&1 || true
fi
if [[ -f $tsv ]]; then
    $py "$root/tools/recomp/names.py" "$tsv" "$exe" "$gen"
else
    echo "no $tsv (Ghidra not found, set GHIDRA_INSTALL_DIR): the lift keeps its sub_ names"
fi

echo "== exe profile and .text switch tables for this lift"
$py "$scripts/make_exe_profile.py" "$exe" "$inc/fo2_exe_profile.h"
$py "$scripts/make_text_tables.py" "$exe" "$gen" "$inc/fo2_text_tables.h"
echo "lift complete: $gen"

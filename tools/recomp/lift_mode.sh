# Sourced by lift.sh for the developer tool route and its completion stamps.

configure_lift_route() {  # <checkout root>
    lift_route=${FO2_LIFTER:-rust}
    route_stamp=$lift_route
    case $lift_route in
        python) ;;
        rust)
            fo2lift=${FO2LIFT:-"$1/tools/fo2lift/target/release/fo2lift"}
            [[ $fo2lift == /* ]] || fo2lift=$PWD/$fo2lift
            # the default binary is built on demand (a few seconds); FO2LIFT names a binary the caller built
            if [[ -z ${FO2LIFT:-} && ! -x $fo2lift && -f $1/tools/fo2lift/Cargo.toml ]] && command -v cargo > /dev/null; then
                cargo build --release --locked --manifest-path "$1/tools/fo2lift/Cargo.toml" >&2 || return 1
            fi
            if [[ ! -f $fo2lift || ! -x $fo2lift ]]; then
                printf 'FO2_LIFTER=rust requires an executable fo2lift at %s; build it with cargo or set FO2LIFT.\n' "$fo2lift" >&2
                return 1
            fi
            local digest version
            if ! digest=$(sha256sum < "$fo2lift") ||
               ! version=$("$fo2lift" --version) || [[ -z $version ]]; then
                printf 'Cannot identify the fo2lift binary at %s.\n' "$fo2lift" >&2
                return 1
            fi
            printf -v route_stamp 'rust\nsha256=%s\nversion=%s' "${digest%% *}" "$version"
            ;;
        *) echo "FO2_LIFTER must be python or rust" >&2; return 1 ;;
    esac
}

invalidate_exe_catalog_on_mode_change() {  # <exe work dir> <generated sources dir> <stamp contents>
    local work=$1 gen=$2 mode=$3 stamp=$1/catalog.mode
    if [[ -f $work/catalog.done && -f $work/catalog.json ]]; then
        if [[ -f $stamp && $(<"$stamp") == "$mode" ]] ||
           [[ ! -e $stamp && $mode == python ]]; then
            return
        fi
    fi
    # Clear the legacy completion marker before removing the stamp. After
    # interruption, an unstamped Rust catalog must never count as legacy Python.
    rm -f -- "$work/catalog.done" "$work/lift.done" "$gen/lw.done" \
        "$stamp" "$work/jumptable_seeds.json" "$work/seeds_all.json" "$work/catalog.json"
}

dll_needs_prepare() {  # <DLL work dir> <preparer stamp contents>
    local work=$1 mode=$2 stamp=$1/prepare.mode
    [[ -f $work/d3dx9_30.dll && -f $work/reloc_seeds.json ]] || return 0
    if [[ -f $stamp ]]; then
        [[ $(<"$stamp") != "$mode" ]]
        return
    fi
    # A one-line DLL catalog stamp predates the Rust route. Adopt its Python
    # preparation so a cached/full change can still reuse the relocated file.
    local previous=
    if [[ -f $work/catalog.mode ]]; then
        previous=$(<"$work/catalog.mode")
    fi
    [[ $mode != python || ( $previous != cached && $previous != full ) ]]
}

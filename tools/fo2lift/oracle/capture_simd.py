#!/usr/bin/env python3
"""Replay one pinned Python lift and record which functions call SimdEmitter.emit."""

import argparse
from contextlib import contextmanager, redirect_stderr, redirect_stdout
import importlib
import json
import os
from pathlib import Path
import runpy
import shutil
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import MAIN, REF, WORK, matches_running_oracle, sha256, write_json
from snapshot import normal_stats

MODULES = {
    "exe": ("", "exe-data-pointer-rescue/catalog.json"),
    "dll": ("d3dx_", "dll-reachable-filter/catalog_reachable.json"),
}


@contextmanager
def capture_calls(lifter_type):
    seen = set()
    lift_function = lifter_type.lift_function

    def lift(self, function):
        emitter = self._simd
        emit = emitter.emit

        def record(instruction):
            seen.add(function.address)
            return emit(instruction)

        # lift32.py:786-787 probes handles before any call to emit. Only
        # emission by this lifter while inside lift_function counts.
        with patch.object(emitter, "emit", record):
            return lift_function(self, function)

    with patch.object(lifter_type, "lift_function", lift):
        yield seen


def run_staged(script, pcrecomp, image, catalog, gen, prefix):
    args = [str(script), "lift", str(image), str(catalog), str(gen)]
    if prefix:
        args.extend(("--prefix", prefix))
    with (
        patch.dict(os.environ, {"PCRECOMP": str(pcrecomp), "TMPDIR": str(gen.parent)}),
        patch.object(sys, "path", [str(pcrecomp / "tools/lift"), *sys.path]),
        patch.object(sys, "argv", args),
        open(os.devnull, "w") as quiet,
        redirect_stdout(quiet),
        redirect_stderr(quiet),
    ):
        lifter_type = importlib.import_module("lift32").Lifter
        with capture_calls(lifter_type) as seen:
            runpy.run_path(str(script), run_name="__main__")
    return seen


def same_lift(reference, generated, prefix):
    expected = {p.relative_to(reference) for p in reference.rglob("*") if p.is_file()}
    actual = {p.relative_to(generated) for p in generated.rglob("*") if p.is_file()}
    stats = Path(f"{prefix}lift_stats.json")
    if stats not in expected or expected != actual:
        return False
    for path in expected:
        left, right = reference / path, generated / path
        if path == stats:
            if normal_stats(left.read_bytes()) != normal_stats(right.read_bytes()):
                return False
        elif left.read_bytes() != right.read_bytes():
            return False
    return True


def verify_and_publish(ref, generated, module, seen, pins_digest):
    prefix, _ = MODULES[module]
    if not same_lift(ref / f"{module}-lift", generated, prefix):
        return False
    if sha256(ref / "pins.json") != pins_digest:
        return False

    target = ref / "simd-functions"
    staging = target.with_name("simd-functions.tmp")
    staging.mkdir()
    try:
        name = f"{module}.json"
        write_json(staging / name, {"addresses": sorted(seen), "pins_sha256": pins_digest})
        if target.exists():
            # The other module may already have published; keep its file in place.
            (staging / name).replace(target / name)
        else:
            staging.rename(target)
    finally:
        if staging.exists():
            shutil.rmtree(staging)
    return True


def capture(module, main, ref, work):
    main, ref, work = (path.resolve() for path in (main, ref, work))
    game = main / "assets/FlatOut2"
    pins = ref / "pins.json"
    pins_digest = sha256(pins)
    if not matches_running_oracle(json.loads(pins.read_bytes()), main, game):
        raise ValueError("pins.json does not match the running oracle")

    prefix, catalog = MODULES[module]
    image = game / "FlatOut2.exe" if module == "exe" else ref / "dll-prepare-module/d3dx9_30.dll"
    work.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=f"capture-simd-{module}-", dir=work) as temporary:
        stage = Path(temporary)
        port = main / "external/flatout2-portmaster"
        shutil.copytree(port / "scripts", stage / "scripts", ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copytree(ref / "lift-config", stage / "config")
        # Use the same command and inputs as H1, keeping raw output private.
        gen = stage / "gen"
        seen = run_staged(stage / "scripts/run_lift.py", main / "build/pcrecomp",
                          image, ref / catalog, gen, prefix)
        if not verify_and_publish(ref, gen, module, seen, pins_digest):
            raise ValueError("raw lift or pins differ from the reference")
    return len(seen)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", choices=MODULES)
    args = parser.parse_args()
    try:
        count = capture(args.module, MAIN, REF, WORK)
    except Exception as error:
        # Python's own lift diagnostics can contain VAs or decoded text.
        print(f"{args.module}: SIMD capture failed ({type(error).__name__})")
        return 1
    print(f"{args.module}: raw lift IDENTICAL; {count} SIMD functions")
    return 0


if __name__ == "__main__":
    sys.exit(main())

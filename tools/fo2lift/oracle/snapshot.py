#!/usr/bin/env python3
"""Replay the source kit's Python lift, publishing each output before it is mutated."""

import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import MAIN, REF, WORK, matches_running_oracle, sha256, source_pins, write_json

HERE = Path(__file__).resolve().parent


def load_builder(main):
    script = main / "tools/release/fo2build.py"
    spec = importlib.util.spec_from_file_location("fo2build", script)
    builder = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = builder
    spec.loader.exec_module(builder)
    return builder


class Snapshot:
    def __init__(self, main, ref, work):
        self.main, self.ref, self.work = main, ref, work
        self.build = work / "build"
        self.port = work / "flatout2-portmaster"
        self.pass_number = 0
        self.env = {**os.environ, "PCRECOMP": str(main / "build/pcrecomp"), "TMPDIR": str(work)}

    def tool(self, relative):
        path = Path(relative)
        if path.parts[:2] == ("external", "flatout2-portmaster"):
            return self.port.joinpath(*path.parts[2:])
        if path.parts[:2] == ("external", "pcrecomp"):
            return (self.main / "build/pcrecomp").joinpath(*path.parts[2:])
        return self.main / path

    def stage(self):
        port = self.main / "external/flatout2-portmaster"
        for name in ("scripts", "config"):
            shutil.copytree(port / name, self.port / name, ignore=shutil.ignore_patterns("__pycache__"))
        for name in ("hooks.txt", "skippable.txt"):
            with (self.port / "config" / name).open("ab") as output:
                output.write(f"\n# tools/recomp/{name}\n".encode() + self.tool(f"tools/recomp/{name}").read_bytes())
        (self.port / "project-tools").mkdir()
        shutil.copyfile(self.tool("tools/recomp/dll_catalog.py"), self.port / "project-tools/dll_catalog.py")
        # R6 needs the config exactly as run_lift.py sees it (hooks and skippable lists appended).
        saved = self.ref / "lift-config"
        shutil.copytree(self.port / "config", saved.with_name("lift-config.tmp"))
        saved.with_name("lift-config.tmp").rename(saved)
        # make_kit.py patches the Portmaster runtime; no patch may silently start
        # changing scripts or config this oracle copied without applying it.
        for patch in self.tool("tools/recomp/patches").glob("*.patch"):
            if any(line.startswith((b"+++ b/scripts/", b"+++ b/config/", b"--- a/scripts/", b"--- a/config/"))
                   for line in patch.read_bytes().splitlines()):
                raise RuntimeError(f"Unstaged Portmaster patch: {patch.name}")

    def save(self, step, *paths):
        target = self.ref / step
        temp = self.ref / f"{step}.tmp"
        temp.mkdir()
        for path in paths:
            shutil.copyfile(path, temp / path.name)
        temp.rename(target)
        print(f"{step}: {len(paths)} files", flush=True)

    def run(self, script, *args, capture=False, status=False):
        stdout = subprocess.PIPE if capture else subprocess.DEVNULL
        result = subprocess.run([sys.executable, "-I", "-B", script, *args], env=self.env,
                                cwd=self.work, stdout=None if status else stdout,
                                stderr=subprocess.DEVNULL, text=True)
        if result.returncode:
            raise RuntimeError(f"{Path(script).name}: exit {result.returncode}")
        return result.stdout

    def py(self, script, *args, log, capture=False):
        name = script.name
        gen = self.build / "gen"
        if name == "dll_catalog.py":
            self.run(HERE / "capture_dll.py", *args[:3], self.port, self.ref, status=True)
            return
        if name == "analyze.py":
            self.run(HERE / "capture_lw.py", script, *args, self.work / "passes.json")
            self.save("lw-analyze", args[1], self.work / "passes.json")
            return

        print(f"{log}: {name} started", flush=True)
        output = self.run(script, *args, capture=capture)
        if name == "merge_seeds.py":
            self.pass_number += 1
            self.save(f"exe-merge-seeds.pass{self.pass_number}", args[0] / "seeds_all.json")
        elif name == "run_lift.py":
            if args[0] == "catalog":
                self.save(f"exe-catalog.pass{self.pass_number}", args[-1])
            else:
                prefix = "d3dx_" if log == "lift-dll.log" else ""
                self.save("dll-lift" if prefix else "exe-lift", *sorted(gen.glob(f"{prefix}recomp_*")),
                          gen / f"{prefix}lift_stats.json")
        elif name == "prepare_module.py":
            self.save("dll-prepare-module", *args[2:])
        elif name == "jump_table_seeds.py":
            self.save(f"exe-jump-table-seeds.pass{self.pass_number}", args[-1])
        elif name == "lift_patches.py":
            self.save("lift-patches", *sorted(gen.glob("recomp_[0-9]*.c")), args[-1])
        elif name == "annotate.py":
            paths = [args[-1]] if args[0] == "header" else sorted(gen.glob("*recomp_[0-9]*.c"))
            self.save(f"lw-{args[0]}", *paths)
        else:
            commands = {
                "vtable_scan": "exe-vtable-scan", "rtti": "exe-rtti", "reloc_seeds": "exe-reloc-seeds",
                "sled_seeds": "exe-sled-seeds", "data_pointer_rescue": "exe-data-pointer-rescue",
                "make_exe_profile": "exe-profile", "make_text_tables": "text-tables",
            }
            self.save(commands[script.stem], args[-1])
        return output


def compare_r3(gen, inc, historical, baseline, *, report):
    stats = {"lift_stats.json", "d3dx_lift_stats.json"}
    identical = True
    for folder, directory in (("gen", gen), ("include", inc)):
        expected = {}
        for line in (historical / f"{folder}.sha").read_text().splitlines():
            digest, name = line.split(maxsplit=1)
            name = Path(name).as_posix()
            if name in stats:
                old = baseline / folder / name
                if sha256(old) != digest:
                    raise RuntimeError(f"Round 3 stats baseline does not match hash: {name}")
            expected[name] = digest
        actual = {p.relative_to(directory).as_posix(): p for p in directory.rglob("*") if p.is_file()}
        for name in sorted(expected.keys() | actual.keys()):
            if name not in actual or name not in expected:
                if report:
                    print(f"{folder}/{name}: file set differs")
                identical = False
                continue
            new_hash = sha256(actual[name])
            if new_hash == expected[name]:
                continue
            if name in stats:
                old = (baseline / folder / name).read_bytes()
                new = actual[name].read_bytes()
                if normal_stats(new) == normal_stats(old):
                    continue
            if report:
                print(f"{folder}/{name}: {expected[name]} {new_hash}")
            identical = False
        if report:
            print(f"{folder}: {len(expected)} expected, {len(actual)} actual")
    return identical


def normal_stats(data):
    # Keep every other byte, including whitespace and object order.
    json.loads(data)
    normal, matches = re.subn(rb'("seconds"[ \t\r\n]*:[ \t\r\n]*)-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?',
                              rb"\g<1>0", data)
    if matches != 1:
        raise ValueError("Expected one seconds field")
    return normal


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--main", type=Path, default=MAIN)
    parser.add_argument("--game", type=Path)
    parser.add_argument("--ref", type=Path, default=REF)
    parser.add_argument("--work", type=Path, default=WORK / "snapshot")
    parser.add_argument("--ref-r3", type=Path, default=REF.with_name("ref-r3"))
    parser.add_argument("--verify-only", action="store_true", help="verify an existing completed replay")
    args = parser.parse_args()
    main = args.main.resolve()
    game = (args.game or main / "assets/FlatOut2").resolve(strict=True)
    ref, work = args.ref.resolve(), args.work.resolve()
    if args.verify_only:
        verify(main, game, ref, args.ref_r3)
        return
    if work.is_relative_to(ref) or ref.is_relative_to(work):
        parser.error("reference and work outputs overlap")
    for path in (ref, work):
        allowed = (Path("/tmp/opencode"), REF.parent, WORK.parent)
        if not any(path.is_relative_to(root) for root in allowed):
            parser.error("output must be inside /tmp/opencode or FO2_ORACLE_REF/FO2_ORACLE_WORK's parents")
        if path.is_relative_to(game) or game.is_relative_to(path):
            parser.error("output overlaps the game")
        path.mkdir(parents=True, exist_ok=True)
        if any(path.iterdir()):
            parser.error(f"output directory is not empty: {path.name}")
    pins = source_pins(main, game)
    builder = load_builder(main)
    ctx = Snapshot(main, ref, work)
    ctx.stage()
    write_json(ref / "pins.json", pins)
    for step in builder.LIFT_STEPS:
        print(step, flush=True)
        builder.LIFT_FUNCTIONS[step](ctx, {"exe": game / builder.EXE_NAME, "dll": game / builder.DLL_NAME})
    for folder in ("gen", "include"):
        (ctx.build / folder).rename(ref / folder)
    verify(main, game, ref, args.ref_r3)


DEV_MARKER = "lw.done"  # exactly gen/lw.done; every other file stays strictly compared


def synthesize_history(main, directory):
    """No earlier reference tree is left: take the last accepted lift in main/build (gen and include) as the history."""
    for folder in ("gen", "include"):
        root = main / "build" / folder
        # lw.done is a developer marker of lift.sh; the builder's lift never writes it.
        lines = [f"{sha256(p)}  {p.relative_to(root).as_posix()}" for p in sorted(root.rglob("*"))
                 if p.is_file() and not (folder == "gen" and p.relative_to(root).as_posix() == DEV_MARKER)]
        if not lines:
            raise RuntimeError(f"{root} is empty: nothing to accept the snapshot against")
        (directory / f"{folder}.sha").write_text("\n".join(lines) + "\n")
    return directory


def verify(main, game, ref, historical):
    if not (historical / "gen.sha").is_file():
        historical = synthesize_history(main, Path(tempfile.mkdtemp(prefix="history-", dir=ref)))
        print(f"No earlier reference: accepting against {main}/build/gen and build/include", flush=True)
    pins = json.loads((ref / "pins.json").read_bytes())
    if not matches_running_oracle(pins, main, game):
        raise RuntimeError("The oracle inputs changed during the snapshot")
    gen, inc = ref / "gen", ref / "include"
    baseline = main / "build"
    export = baseline / "ghidra/functions.tsv"
    names = main / "tools/recomp/names.py"
    if not export.is_file() or compare_r3(gen, inc, historical, baseline, report=False):
        identical = compare_r3(gen, inc, historical, baseline, report=True)
    else:
        # Round 3 ran lift.sh's developer-only naming pass. Reproduce the pass
        # itself on a temporary copy rather than ignoring any bytes in the diff.
        with tempfile.TemporaryDirectory(prefix="round3-gen-", dir=ref) as directory:
            named = Path(directory) / "gen"
            shutil.copytree(gen, named)
            subprocess.run([sys.executable, "-IB", names, export, game / "FlatOut2.exe", named],
                           stdout=subprocess.DEVNULL, check=True)
            identical = compare_r3(named, inc, historical, baseline, report=True)
        if identical:
            write_json(ref / "round3-names.json", {"name_export_sha256": sha256(export), "script_sha256": sha256(names)})
            print("Round 3 developer naming pass reproduced", flush=True)
    if not identical:
        raise RuntimeError("Final gen/include differ from round 3")
    print("Round 3 gen/include IDENTICAL", flush=True)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(str(error))

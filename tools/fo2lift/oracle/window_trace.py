#!/usr/bin/env python3
"""Replay each executable catalog pass and DLL pass 1 with window tracing."""

import argparse
from collections import deque
import contextlib
import json
from pathlib import Path
import os
import sys
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import MAIN, REF, WORK, sha256


class Trace:
    def __init__(self, stream, decode):
        self.stream = stream
        self.decode = decode
        self.probe = None
        self.interior = None
        self.count = 0
        self.pending = deque()

    @contextlib.contextmanager
    def window(self, va, requested, available, mode):
        sizes = []
        entry = [{"va": va, "requested": requested, "available": available, "mode": mode, "sizes": sizes}, False]
        self.pending.append(entry)
        try:
            yield sizes
        finally:
            entry[1] = True
            while self.pending and self.pending[0][1]:
                row, _ = self.pending.popleft()
                self.stream.write(json.dumps(row) + "\n")
                self.count += 1

    def instrument_decode(self, decoder, code, va):
        decoded = self.decode(decoder, code, va)
        if self.interior is not None:
            start, requested = self.interior
            if start != va or decoder.detail:
                raise RuntimeError("Unexpected decoder in the interior walk")
            with self.window(va, requested, len(code), "probe") as sizes:
                for instruction in decoded:
                    sizes.append(instruction.size)
                    yield instruction
        elif self.probe is not None and decoder is self.probe[0]:
            for instruction in decoded:
                self.probe[1].append(instruction.size)
                yield instruction
        else:
            yield from decoded

    def interior_walk(self, original):
        def drop(read_va, *args, **kwargs):
            def read(va, size):
                self.interior = va, size
                return read_va(va, size)

            try:
                return original(read, *args, **kwargs)
            finally:
                self.interior = None

        return drop


def instrument(base, trace):
    class Traced(base):
        def disassemble_at(self, va, max_bytes=4096):
            data = self.read_bytes(va, max_bytes)
            with trace.window(va, max_bytes, None if data is None else len(data), "detail") as sizes:
                for instruction in super().disassemble_at(va, max_bytes):
                    sizes.append(instruction.size)
                    yield instruction

        def probes_as_function_body(self, va, window=4096):
            bounds = self.code_section_bounds(va)
            if bounds is None:
                return super().probes_as_function_body(va, window)
            requested = min(window, bounds[1] - va)
            data = self.read_bytes(va, requested)
            with trace.window(va, requested, None if data is None else len(data), "probe") as sizes:
                trace.probe = self._probe_md, sizes
                try:
                    return super().probes_as_function_body(va, window)
                finally:
                    trace.probe = None

    return Traced


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--main", type=Path, default=MAIN)
    parser.add_argument("--ref", type=Path, default=REF)
    parser.add_argument("--work", type=Path, default=WORK / "snapshot")
    parser.add_argument("--game", type=Path)
    args = parser.parse_args()
    if not args.ref.resolve().is_relative_to(Path("/tmp/opencode")):
        parser.error("output must be inside /tmp/opencode")
    game = args.game or args.main / "assets/FlatOut2"
    os.environ["PCRECOMP"] = str(args.main / "build/pcrecomp")
    port = args.work / "flatout2-portmaster"
    sys.path[:0] = [str(port / "scripts"), str(port / "project-tools")]
    import run_lift
    import disasm32
    import dll_catalog

    out = args.ref / "window-trace"
    out.mkdir()
    passes = [(catalog, game / "FlatOut2.exe", disasm32.Disassembler)
              for catalog in sorted(args.ref.glob("exe-catalog.pass[1-4]"))]
    passes.append((args.ref / "dll-catalog.pass1", args.ref / "dll-prepare-module" / "d3dx9_30.dll",
                   dll_catalog.CachedDisassembler))
    for checkpoint, image, base in passes:
        name = checkpoint.name
        seeds = args.ref / name.replace("-catalog.", "-merge-seeds.") / "seeds_all.json"
        trace_path = out / f"{name}.jsonl"
        temporary = out / f"{name}.tmp"
        actual = out / "catalog.tmp"
        with temporary.open("w", encoding="ascii", newline="\n") as stream:
            trace = Trace(stream, disasm32.decode)
            print(f"{name}: start", flush=True)
            with open(os.devnull, "w") as quiet, contextlib.redirect_stdout(quiet), \
                    patch.object(disasm32, "decode", trace.instrument_decode), \
                    patch.object(disasm32, "drop_mid_instruction_entries",
                                 trace.interior_walk(disasm32.drop_mid_instruction_entries)), \
                    patch.object(run_lift, "Disassembler", instrument(base, trace)):
                run_lift.cmd_catalog(str(image), seeds, actual)
            if trace.pending:
                raise RuntimeError(f"{name}: unfinished decode windows")
        if sha256(actual) != sha256(checkpoint / "catalog.json"):
            raise RuntimeError(f"{name}: tracing changed catalog output")
        actual.unlink()
        temporary.rename(trace_path)
        print(f"{name}: {trace.count} windows {sha256(trace_path)}", flush=True)


if __name__ == "__main__":
    main()

"""Record live x87 delta maps at analyze.py's own pass boundary."""

import hashlib
import json
from pathlib import Path
import runpy
import sys


def main(script, gen, info, output):
    source = script.read_text(encoding="utf-8").splitlines()
    line = next(i for i, text in enumerate(source, 1)
                if text.lstrip().startswith("print('pass', it, 'known deltas',"))
    passes = []

    def trace(frame, event, _arg):
        if event == "line" and frame.f_lineno == line:
            scope = frame.f_globals
            deltas = scope["deltas"]
            payload = json.dumps(deltas, sort_keys=True, separators=(",", ":")).encode("ascii")
            passes.append({"pass": scope["it"], "known": len(deltas), "changed": scope["changed"],
                           "sha256": hashlib.sha256(payload).hexdigest()})
        return trace

    def enter(frame, event, _arg):
        if event == "call" and frame.f_code.co_filename == str(script):
            if frame.f_code.co_name == "<module>":
                return trace
        return None

    sys.argv[:] = [str(script), str(gen), str(info)]
    sys.settrace(enter)
    try:
        runpy.run_path(str(script), run_name="__main__")
    finally:
        sys.settrace(None)
    if not passes:
        raise RuntimeError("No x87 iterations observed")
    output.write_text(json.dumps(passes, indent=2) + "\n", encoding="ascii")


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))

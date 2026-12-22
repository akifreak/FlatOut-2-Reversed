"""Observe the unmodified cached DLL pipeline and publish each completed step."""

import contextlib
import os
import shutil
import subprocess
import sys
from pathlib import Path
from unittest.mock import patch


def main(exe, dll, work, port, ref):
    sys.path[:0] = [str(port / "scripts"), str(port / "project-tools")]
    import dll_catalog

    number = 0
    run_script = subprocess.check_output
    status = sys.stdout

    def save(step, name, per_pass=True):
        stage = ref / (f"dll-{step}.pass{number}" if per_pass else f"dll-{step}")
        temporary = stage.with_suffix(stage.suffix + ".tmp")
        temporary.mkdir()
        shutil.copyfile(work / name, temporary / name)
        temporary.rename(stage)
        print(stage.name, file=status, flush=True)

    class SnapshotDisassembler(dll_catalog.CachedDisassembler):
        def find_functions(self, *args, **kwargs):
            result = super().find_functions(*args, **kwargs)
            print(f"dll-catalog.pass{number}: {len(result)} functions", file=status, flush=True)
            return result

    def script(command, **kwargs):
        nonlocal number
        result = run_script(command, **kwargs)
        name = Path(command[3]).name
        if name == "merge_seeds.py":
            number += 1
            save("merge-seeds", "seeds_all.json")
            return result
        if name == "jump_table_seeds.py":
            save("catalog", "catalog.json")
            save("jump-table-seeds", "jumptable_seeds.json")
        elif name == "reachable_filter.py":
            save("reachable-filter", "catalog_reachable.json", per_pass=False)
        return ""

    # dll_catalog and its called tools may print addresses. The snapshot only emits
    # the stage names and counts above; their actual outputs are the checkpoint files.
    with open(os.devnull, "w") as quiet, contextlib.redirect_stdout(quiet), \
            patch.object(dll_catalog, "CachedDisassembler", SnapshotDisassembler), \
            patch.object(dll_catalog.subprocess, "check_output", script):
        dll_catalog.catalog_dll(exe, dll, work, port / "scripts", None)


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))

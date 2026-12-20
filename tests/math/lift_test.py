"""Bridge CMake's comparison target to the local reference used by check.py."""

import argparse
from pathlib import Path
import subprocess
import sys

# CMake runs this file with -I. Import only from this test directory.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from check import extract_reference, guest_data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--extract", type=Path)
    action.add_argument("--run", type=Path)
    args = parser.parse_args()
    if args.extract:
        # A failed extraction must not leave a partial header for the next build.
        tmp = args.extract.with_suffix(".tmp")
        try:
            extract_reference(tmp)
            tmp.replace(args.extract)
        finally:
            tmp.unlink(missing_ok=True)
    else:
        subprocess.run([args.run], input=guest_data(), check=True)


if __name__ == "__main__":
    main()

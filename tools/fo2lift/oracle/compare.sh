#!/usr/bin/env bash
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
main=${FO2_ORACLE_MAIN:-/home/lukas/Projekte/FlatOut2Recomp}
exec "$main/.venv/bin/python" -IB "$here/compare.py" --main "$main" "$@"

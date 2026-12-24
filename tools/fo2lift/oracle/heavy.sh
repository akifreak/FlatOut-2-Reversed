#!/usr/bin/env bash
# Serialise the oracle jobs, bound their time, and report aggregate process RSS.
set -euo pipefail

if (( $# < 5 )); then
    echo "Usage: heavy.sh NAME TIMEOUT MIN_AVAILABLE_GIB MIN_DISK_GIB COMMAND [ARGS...]" >&2
    exit 2
fi

name=$1 limit=$2 memory=$3 disk=$4
shift 4
work=${FO2_ORACLE_WORK:-/tmp/opencode/r4-work}
mkdir -p "$work"
exec 9>"$work/heavy.lock"
flock -n 9 || { echo "Another oracle job holds the lock" >&2; exit 1; }

available=$(awk '$1 == "MemAvailable:" { print $2 }' /proc/meminfo)
free_disk=$(df -Pk "$work" | awk 'NR == 2 { print $4 }')
printf '%s preflight: RAM available=%s KiB, disk available=%s KiB\n' "$name" "$available" "$free_disk"
if (( available < memory * 1048576 || free_disk < disk * 1048576 )); then
    echo "$name: resource preflight failed" >&2
    exit 1
fi

SECONDS=0
peak=0
next_heartbeat=0
timeout -k 30s "$limit" "$@" 9>&- &
root=$!
trap 'kill -TERM "$root" 2>/dev/null || true' INT TERM
while kill -0 "$root" 2>/dev/null; do
    rss=$(ps -eo pgid=,rss= | awk -v group="$root" '$1 == group { rss += $2 } END { print rss+0 }')
    if (( rss > peak )); then peak=$rss; fi
    if (( SECONDS >= next_heartbeat )); then
        printf '%s heartbeat: %ss, RSS=%s KiB\n' "$name" "$SECONDS" "$rss"
        next_heartbeat=$(( SECONDS + 30 ))
    fi
    sleep 1
done
result=0
wait "$root" || result=$?
printf '%s: %ss, peak RSS=%s KiB, exit=%s\n' "$name" "$SECONDS" "$peak" "$result" |
    tee "$work/$name.metrics"
exit "$result"

#!/usr/bin/env python3
"""Run a command under a time limit while sampling its peak memory and the peak disk use of some folders.

    python3 -I gate_run.py --limit SECONDS --result FILE [--disk DIR]... [--env-match TEXT] -- command...

Dev only (used by gate.sh, never part of a kit). The command runs in its own process group; on the time limit the
group is killed (exit code 124). Memory: the sum of RSS over the command's descendants and its process group, plus,
with --env-match, every process of this user whose environment contains TEXT (a Wine prefix: wineserver is not a
child). The sum counts shared pages more than once, so it is an upper bound. Also recorded: the lowest MemAvailable
seen. Disk: the allocated size of every file under the --disk folders (hard links counted once), sampled every 20 s.
FILE gets one JSON object: exit, seconds, peak_rss_kb, min_mem_available_kb, peak_disk_bytes (all --disk folders
together), peak_disk_by_dir (the peak of each folder alone, a list of {"dir", "bytes"} in --disk order; the peaks
need not occur at the same time), timed_out.
The exit code is the command's."""

import argparse
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import time


def rss_kb(pid):
    try:
        for line in Path(f"/proc/{pid}/status").read_text().splitlines():
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
    except (OSError, ValueError):
        pass
    return 0


def process_table():
    table = {}
    for entry in os.scandir("/proc"):
        if not entry.name.isdigit():
            continue
        try:
            stat = Path(entry.path, "stat").read_text()
            fields = stat.rsplit(")", 1)[1].split()
            table[int(entry.name)] = (int(fields[1]), int(fields[2]))  # ppid, pgrp
        except (OSError, IndexError, ValueError):
            continue
    return table


def family(root_pid, pgid, table):
    members = {pid for pid, (_, grp) in table.items() if grp == pgid}
    members.add(root_pid)
    changed = True
    while changed:
        changed = False
        for pid, (ppid, _) in table.items():
            if ppid in members and pid not in members:
                members.add(pid)
                changed = True
    return members


def env_matches(text, table):
    needle = text.encode()
    found = set()
    uid = os.getuid()
    for pid in table:
        try:
            if os.stat(f"/proc/{pid}").st_uid != uid:
                continue
            if needle in Path(f"/proc/{pid}/environ").read_bytes():
                found.add(pid)
        except OSError:
            continue
    return found


def disk_bytes(folders):
    seen = set()
    total = 0
    for folder in folders:
        for base, dirs, files in os.walk(folder):
            for name in files + dirs:
                try:
                    st = os.lstat(os.path.join(base, name))
                except OSError:
                    continue
                key = (st.st_dev, st.st_ino)
                if key in seen:
                    continue
                seen.add(key)
                total += st.st_blocks * 512
    return total


def sample_disk(folders, peak, peak_by_dir):
    """One sample: the combined size and each folder alone; returns the updated peaks."""
    return (max(peak, disk_bytes(folders)),
            [max(old, disk_bytes([f])) for f, old in zip(folders, peak_by_dir)])


def mem_available_kb():
    for line in Path("/proc/meminfo").read_text().splitlines():
        if line.startswith("MemAvailable:"):
            return int(line.split()[1])
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--limit", type=int, required=True)
    parser.add_argument("--result", type=Path, required=True)
    parser.add_argument("--disk", type=Path, action="append", default=[])
    parser.add_argument("--env-match")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command:
        parser.error("no command")
    start = time.monotonic()
    proc = subprocess.Popen(command, start_new_session=True)
    peak_rss = 0
    min_avail = mem_available_kb()
    peak_disk = 0
    peak_by_dir = [0] * len(args.disk)
    next_disk = 0.0
    timed_out = False
    while True:
        try:
            code = proc.wait(timeout=2)
            break
        except subprocess.TimeoutExpired:
            pass
        now = time.monotonic()
        table = process_table()
        members = family(proc.pid, proc.pid, table)
        if args.env_match:
            members |= env_matches(args.env_match, table)
        peak_rss = max(peak_rss, sum(rss_kb(p) for p in members))
        min_avail = min(min_avail, mem_available_kb())
        if args.disk and now >= next_disk:
            peak_disk, peak_by_dir = sample_disk(args.disk, peak_disk, peak_by_dir)
            next_disk = now + 20
        if now - start > args.limit:
            timed_out = True
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except OSError:
                pass
            proc.wait()
            code = 124
            break
    if args.disk:
        peak_disk, peak_by_dir = sample_disk(args.disk, peak_disk, peak_by_dir)
    result = {"exit": code, "seconds": round(time.monotonic() - start), "peak_rss_kb": peak_rss,
              "min_mem_available_kb": min_avail, "peak_disk_bytes": peak_disk,
              "peak_disk_by_dir": [{"dir": str(d), "bytes": b} for d, b in zip(args.disk, peak_by_dir)],
              "timed_out": timed_out}
    args.result.write_text(json.dumps(result) + "\n")
    return code if code >= 0 else 128 - code


if __name__ == "__main__":
    sys.exit(main())

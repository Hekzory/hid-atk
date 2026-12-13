# SPDX-License-Identifier: GPL-2.0-only
"""Report executable lines in the module, excluding the kernel headers."""
import gzip
import json
import os
from pathlib import Path
import sys

with gzip.open(sys.argv[1], "rt") as report:
    files = json.load(report)["files"]

sources = {"hid-atk.c", "atk-protocol.h"}
counts = {}
for item in files:
    source = Path(item["file"]).name
    if source not in sources:
        continue
    for line in item["lines"]:
        key = (source, line["line_number"])
        counts[key] = counts.get(key, 0) + line["count"]

if {key[0] for key in counts} != sources or not any(counts.values()):
    sys.exit("Missing kernel coverage data")
covered = sum(count > 0 for count in counts.values())
percent = f"{100 * covered / len(counts):.1f}"
summary = f"Kernel module line coverage: {covered}/{len(counts)} ({percent}%)"
print(summary)
for source in sorted(sources):
    missed = sorted(n for (name, n), hits in counts.items() if name == source and not hits)
    if missed:
        print(f"{source} uncovered lines: {', '.join(map(str, missed))}")
if os.environ.get("GITHUB_STEP_SUMMARY"):
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as out:
        print(summary, file=out)
if os.environ.get("GITHUB_OUTPUT"):
    with open(os.environ["GITHUB_OUTPUT"], "a") as out:
        print(f"coverage={percent}", file=out)

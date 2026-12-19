# SPDX-License-Identifier: GPL-2.0-only
"""Count source lines and gcov branch outcomes, excluding kernel headers."""
import gzip
import json
import os
from pathlib import Path
import sys

with gzip.open(sys.argv[1], "rt") as report:
    data = json.load(report)

sources = {"hid-atk.c", "atk-protocol.h", "atk-poll.h"}
counts = {}
branches = []
for item in data["files"]:
    source = Path(item["file"]).name
    if source not in sources:
        continue
    for line in item["lines"]:
        key = (source, line["line_number"])
        counts[key] = counts.get(key, 0) + line["count"]
        branches.extend(branch["count"] for branch in line["branches"])

if {key[0] for key in counts} != sources or not any(counts.values()):
    sys.exit("Missing kernel coverage data")
if not branches:
    sys.exit("Missing branch data, run gcov with -b")


def coverage(values, name):
    hit = sum(count > 0 for count in values)
    percent = 100 * hit / len(values)
    summary = f"Kernel module {name} coverage: {hit}/{len(values)} ({percent:.1f}%)"
    print(summary)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as out:
            print(summary, file=out)
    return percent


print(f"Coverage compiler: GCC {data['gcc_version']}")
lines = coverage(counts.values(), "line")
outcomes = coverage(branches, "branch")
for source in sorted(sources):
    missed = sorted(n for (name, n), hits in counts.items() if name == source and not hits)
    if missed:
        print(f"{source} uncovered lines: {', '.join(map(str, missed))}")

# Sanitizer instrumentation adds compiler-specific control flow. Gate only
# the standard stable and longterm builds, using unrounded percentages.
if os.environ.get("COVERAGE_GATE") == "1" and (lines < 100 or outcomes < 80):
    sys.exit("Required coverage: 100% of executable lines and at least 80% of branches")
if os.environ.get("GITHUB_OUTPUT"):
    with open(os.environ["GITHUB_OUTPUT"], "a") as out:
        print(f"coverage={lines:.1f}", file=out)
        print(f"branches={outcomes:.1f}", file=out)

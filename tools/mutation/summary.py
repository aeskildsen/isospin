# Copyright (C) 2026 Anders Eskildsen
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Prints the mutant counts of a mutation run and writes the surviving mutants.

Usage: python3 -I summary.py <survivors.txt> <report.json>...

Each report is the Mutation Testing Elements JSON of one test program, in the
order of the run. A mutant is caught if one program kills it or times out on
it. The last report alone is not sufficient: Mull's cache keeps only the
killed mutants, so a later program runs a timed-out mutant again and can
report it as survived.
"""

import json
import sys

survivors_path, reports = sys.argv[1], sys.argv[2:]
caught = {}  # (file, line, column, mutator) -> caught
survived = {}
for report in reports:
    try:
        with open(report) as f:
            files = json.load(f)["files"]
    except OSError:
        sys.exit(f"No report {report}; see the log of that test in logs/")
    for path, entry in files.items():
        for m in entry["mutants"]:
            start = m["location"]["start"]
            key = (path, start["line"], start["column"], m["mutatorName"])
            ok = m["status"] in ("Killed", "Timeout")
            caught[key] = caught.get(key, False) or ok
            if not ok:
                survived[key] = m.get("replacement", "")

left = sorted(k for k, ok in caught.items() if not ok)
with open(survivors_path, "w") as out:
    for path, line, column, mutator in left:
        replacement = survived[(path, line, column, mutator)]
        out.write(f"{path}:{line}:{column}: {mutator}: {replacement}\n")

total = len(caught)
killed = total - len(left)
score = 100 * killed / total if total else 100
print(
    f"Mutants: {total}; killed or timed out: {killed}; survived: {len(left)}; score: {score:.0f} %"
)

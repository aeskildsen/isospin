# Copyright (C) 2026 Anders Eskildsen
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Prints the mutant counts of a Mull report (Mutation Testing Elements JSON).

Usage: python3 -I summary.py <report.json>
"""
import collections
import json
import sys

try:
    with open(sys.argv[1]) as f:
        files = json.load(f)["files"]
except OSError:
    sys.exit("No report; see the log of the last test in logs/")
count = collections.Counter(m["status"] for f in files.values() for m in f["mutants"])
total = sum(count.values())
survived = count["Survived"]
killed = total - survived
score = 100 * killed / total if total else 100
print(f"Mutants: {total}; killed: {killed}; survived: {survived}; score: {score:.0f} %")

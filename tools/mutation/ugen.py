# Copyright (C) 2026 Anders Eskildsen
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Prints the folder, the core sources and the tests of one hand-written UGen
as bash assignments (DIR, CORE, TESTS), for in-container.sh.

Usage: python3 -I ugen.py <repository> <name>

Looks in supercollider.toml, then in tests/fixtures/supercollider.toml.
"""

import shlex
import sys
import tomllib
from pathlib import Path

root, name = Path(sys.argv[1]), sys.argv[2]
for manifest in ("supercollider.toml", "tests/fixtures/supercollider.toml"):
    with open(root / manifest, "rb") as f:
        natives = tomllib.load(f).get("native", [])
    for native in natives:
        if native.get("name") == name:
            if not native.get("tests"):
                sys.exit(f"ugen.py: {name} has no tests in {manifest}")
            print(f"DIR={shlex.quote(str(root / native['dir']))}")
            print("CORE=(" + " ".join(shlex.quote(c) for c in native["core"]) + ")")
            print("TESTS=(" + " ".join(shlex.quote(t) for t in native["tests"]) + ")")
            sys.exit(0)
sys.exit(f"ugen.py: no [[native]] table with name = {name!r}")

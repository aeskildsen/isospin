#!/usr/bin/env bash
# ruff (check and format) on the Python scripts and tools. The argument
# `correct` also fixes and formats the code. `just lint` runs actionlint
# before this script. The settings are in ruff.toml. clang-tidy checks the
# C++ UGens in `just check` and `just test` (scripts/check-native.py), because
# it needs the compiler flags of the build.
set -euo pipefail
cd "$(dirname "$0")/../.."
if [ "${1:-check}" = correct ]; then
	ruff check --fix .
	ruff format .
fi
ruff check .
ruff format --check .

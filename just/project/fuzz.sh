#!/usr/bin/env bash
# A long run of the libFuzzer targets of the release UGens: the fast check
# (scripts/check-native.py without the SuperPos fuzz test), with the given run
# time in seconds for each target. The corpus of each target stays in
# build/fuzz/<target>/corpus, so each run continues from the last one. An
# input that fails is written to build/fuzz/<target>/.
set -euo pipefail
cd "$(dirname "$0")/../.."
source just/project/pins.sh
python3 -I scripts/check-native.py --manifest supercollider.toml \
	--skip-test test/superpos_fuzz.cpp --fuzz-time "${1:-600}" \
	--sc-include "$SC_INCLUDE" --supersonic "$SUPERSONIC"

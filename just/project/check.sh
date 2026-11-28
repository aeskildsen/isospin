#!/usr/bin/env bash
# Fast check: builds and checks the release UGens (supercollider.toml),
# without the SuperPos fuzz test (about 40 s; just test runs it) and with
# 5 s for each libFuzzer target,
# against SuperCollider and SuperSonic at the CI commits. Then renders the
# help pages with SCDoc (skipped without sclang on PATH).
set -euo pipefail
cd "$(dirname "$0")/../.."
source just/project/pins.sh
python3 -I scripts/check-native.py --manifest supercollider.toml \
	--skip-test test/superpos_fuzz.cpp --fuzz-time 5 \
	--sc-include "$SC_INCLUDE" --supersonic "$SUPERSONIC"
python3 -I scripts/check-help.py

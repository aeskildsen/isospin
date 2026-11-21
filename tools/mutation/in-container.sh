#!/usr/bin/env bash
# Copyright (C) 2026 Anders Eskildsen
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# The part of tools/mutation/mutation.sh that runs in the container.
# /src is the repository (read only), /dl holds the Mull packages, /work is
# the output folder build/mutation/<name>/.
#
# Usage: in-container.sh <name> <workers>
set -euo pipefail
name=$1
workers=$2

export DEBIAN_FRONTEND=noninteractive
echo "mutation: install clang-20 and Mull"
apt-get update -qq
apt-get install -y -qq clang-20 libclang-cpp20 libllvm20 python3 >/dev/null 2>&1
dpkg -i /dl/Mull-0.39.1-ubuntu-amd64-24.04.deb /dl/Mull-20-0.39.1-LLVM-20.1.2-ubuntu-amd64-24.04.deb >/dev/null

cd /work
rm -rf build reports logs summary.txt survivors.txt
mkdir -p build reports logs

# The UGen folder, its core sources and its tests, from the manifest.
eval "$(python3 -I /src/tools/mutation/ugen.py /src "$name")"

# Mutate only the DSP core: its sources and the headers of its folder.
{
	echo "mutators:"
	echo "  - cxx_all"
	echo "includePaths:"
	for core in "${CORE[@]}"; do
		echo "  - '^$(printf '%s' "$DIR/$core" | sed 's/[.]/\\./g')\$'"
	done
	echo "  - '^$(printf '%s' "$DIR" | sed 's/[.]/\\./g')/[^/]*\\.h\$'"
} >mull.yml

flags=(-std=c++17 -O1 -g -grecord-command-line -fpass-plugin=/usr/lib/mull-ir-frontend-20
	-I"$DIR" -I/src/native/include)
core_objects=()
# Not mutated: the getenv() that keeps its results (see getenv_cache.cpp).
clang++-20 -std=c++17 -O2 -c /src/tools/mutation/getenv_cache.cpp -o build/getenv_cache.o
core_objects+=(build/getenv_cache.o)
for core in "${CORE[@]}"; do
	obj="build/core_$(basename "$core").o"
	clang++-20 "${flags[@]}" -c "$DIR/$core" -o "$obj"
	core_objects+=("$obj")
done

# Each test program in the order of the manifest. The cache is shared, so a
# mutant that one program kills stays killed; the next program runs only the
# mutants that are still alive. summary.py combines the reports of all programs.
# A fuzz test (a test whose name has "fuzz") gets the number of sets as its
# first argument: its default run is too long to repeat for each mutant.
reports=()
for test in "${TESTS[@]}"; do
	exe="build/$(basename "$test" .cpp)"
	clang++-20 "${flags[@]}" -c "$DIR/$test" -o "$exe.o"
	clang++-20 "${core_objects[@]}" "$exe.o" -o "$exe"
	args=()
	case "$test" in *fuzz*) args=(3000) ;; esac
	label=$(basename "$test" .cpp)
	echo "mutation: $name: $label"
	mull-runner-20 --workers "$workers" --timeout 120000 --minimum-timeout 20000 \
		--cache-path build/mull.cache \
		--reporters IDE --reporters Elements --report-dir reports --report-name "$label" \
		"$exe" "${args[@]}" >"logs/$label.log" 2>&1 || true
	grep -E "Surviving mutants|No mutants|error" "logs/$label.log" | tail -2 || true
	reports+=("reports/$label.json")
done

{
	echo "Mutation testing of $name (Mull 0.39.1, clang-20, cxx_all), $(date -u +%Y-%m-%d)"
	echo "Tests, in this order: ${TESTS[*]}"
	python3 -I /src/tools/mutation/summary.py survivors.txt "${reports[@]}" || true
	echo "Survivors: survivors.txt; reports of each test program: reports/<test>.html"
} | tee summary.txt

#!/usr/bin/env bash
# Copyright (C) 2026 Anders Eskildsen
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Mutation testing of one hand-written UGen with Mull (see README.md).
#
# Usage: tools/mutation/mutation.sh <name> [workers]
#   name     the `name` of a [[native]] table in supercollider.toml or
#            tests/fixtures/supercollider.toml, for example Pulsar
#   workers  parallel test runs (default: all CPUs)
#
# Runs in a throwaway ubuntu:24.04 container (podman, else docker). The
# repository is mounted read only. The reports go to build/mutation/<name>/.
set -euo pipefail
cd "$(dirname "$0")/../.."

name=${1:?usage: tools/mutation/mutation.sh <name> [workers]}
workers=${2:-$(nproc)}

# Mull 0.39.1 for LLVM 20 on Ubuntu 24.04, with the SHA-256 of each package
# (the digests that GitHub gives for the release assets).
MULL_URL=https://github.com/mull-project/mull/releases/download/0.39.1
MULL_DEBS=(
	"Mull-0.39.1-ubuntu-amd64-24.04.deb 5a39de65f8e78b93cc9f15fce7b24583af1dd14d84f5b41baf742cc556149617"
	"Mull-20-0.39.1-LLVM-20.1.2-ubuntu-amd64-24.04.deb 3c581fe5b7beeec89ff42cc97ff1c50d8257edfd43a424cb03750b48b2a7e848"
)
IMAGE=docker.io/library/ubuntu:24.04@sha256:78d4744ead1f5b19b04d0df558ab182a5300903900755e515b2ca4d10eb2044d

if command -v podman >/dev/null; then
	engine=podman
elif command -v docker >/dev/null; then
	engine=docker
else
	echo "mutation: needs podman or docker" >&2
	exit 1
fi

dl=build/mutation/dl
out=build/mutation/$name
mkdir -p "$dl" "$out"
for entry in "${MULL_DEBS[@]}"; do
	read -r file sum <<<"$entry"
	if [ ! -f "$dl/$file" ]; then
		echo "mutation: download $file"
		curl -fsSL -o "$dl/$file.part" "$MULL_URL/$file"
		mv "$dl/$file.part" "$dl/$file"
	fi
	echo "$sum  $dl/$file" | sha256sum -c --quiet - || {
		echo "mutation: $dl/$file has the wrong SHA-256; remove it and try again" >&2
		exit 1
	}
done

"$engine" run --rm \
	-v "$PWD:/src:ro" \
	-v "$PWD/$dl:/dl:ro" \
	-v "$PWD/$out:/work" \
	"$IMAGE" bash /src/tools/mutation/in-container.sh "$name" "$workers"

# Requires just 1.23.0 or later.
# The release recipe below replaces the release recipe of just/tailor.just.
set allow-duplicate-recipes
import 'just/loader.just'

# List available recipes
default:
    @just --list

# Fast check: the release UGens without the SuperPos fuzz test (libFuzzer 5 s for each target), against the CI commits of SuperCollider and SuperSonic, and the help pages
check:
    bash just/project/check.sh

# Build the loadable SuperCollider plugin into build/sc-plugin/isospin, then load and render it in scsynth and supernova
sc-plugin:
    bash just/project/sc-plugin.sh

# Link build/sc-plugin/isospin into your SuperCollider user extension folder
sc-install:
    bash just/project/sc-install.sh

# A/B render of two versions of a sound in NRT, with a comparison (see tools/ab/README.md)
ab config:
    bash tools/ab/ab.sh {{config}}

# A long run of the libFuzzer targets (default 600 s each) after the fast check; the corpus stays in build/fuzz
fuzz seconds="600":
    bash just/project/fuzz.sh {{seconds}}

# Mutation testing of one hand-written UGen with Mull in a throwaway container (see tools/mutation/README.md)
mutation name workers="":
    bash tools/mutation/mutation.sh {{name}} {{workers}}

# Create a local release tag with just release <x.y.z>, after the checks of the version, the working tree and CHANGELOG.md
release $VERSION:
    #!/usr/bin/env bash
    set -euo pipefail

    fail() { echo "Error: $*" >&2; exit 1; }

    [[ "${VERSION}" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] \
        || fail "VERSION must be in format x.y.z (e.g., 0.1.0)"

    # The tag must match the source files, so the checkout must be clean.
    [[ -z "$(git status --porcelain)" ]] || fail "Working directory is not clean"

    branch="$(git branch --show-current)"
    [[ "${branch}" == main ]] || fail "Release from main, not from ${branch:-a detached HEAD}"

    grep -qF "## [${VERSION}] - " CHANGELOG.md \
        || fail "CHANGELOG.md has no section for ${VERSION}"

    ! git show-ref --tags --verify --quiet "refs/tags/v${VERSION}" \
        || fail "Tag v${VERSION} already exists"
    # A local clone can miss tags that were pushed from another clone.
    [[ -z "$(git ls-remote --tags origin "refs/tags/v${VERSION}")" ]] \
        || fail "Tag v${VERSION} already exists on origin"

    git tag -a "v${VERSION}" -m "v${VERSION}"
    echo "Tag v${VERSION} created on $(git rev-parse --short HEAD)"
    echo ""
    echo "To publish the release:"
    echo "  git push origin v${VERSION}"

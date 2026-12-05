# AGENTS.md

Guidance for coding agents in this repository. `DEVELOPING.md` is the reference for the toolchain, the build, the checks and the release. Read it first. `CONTRIBUTING.md` has the rules for names and for the tests of hand-written UGens.

## Environment

- Run each command in the Nix dev shell: `nix develop -c <command>`. Do not rely on direnv; it loads only in interactive terminals.
- Use the `just` recipes (`just --list`). `just check` is the fast check; `just test` runs the checks of CI; `just lint` runs actionlint and ruff.
- The scripts run with `python3 -I` and use only the standard library. Do not add a Python dependency to a script that the build or the checks run.

## Code

- Each SuperCollider class starts with `Iso` (see "Names" in `CONTRIBUTING.md`). The build stops on a class without the prefix.
- A function of a hand-written DSP core that runs on the audio thread has the mark `ISOSPIN_NONBLOCKING`. It must not allocate, lock or block.
- Do not change the nixpkgs pin alone. It is in `flake.nix`, `.github/workflows/check.yml`, `.github/workflows/sc-plugin.yml` and flux-engine's `Containerfile`, and a new Faust can change the generated sources.
- The SuperSonic pin in `check.yml` is a fixed reference for the rules of static linking. Do not move it to follow flux-engine.

## Releases

- A pull request that changes the UGens, the release or the build output adds a line under `## [Unreleased]` in `CHANGELOG.md`.
- A release is a tag push: `just release <x.y.z>` makes the tag after its checks, and `git push origin v<x.y.z>` releases. Both are outward-facing: flux-engine's Track workflow opens a bump pull request within a day. Do them only when the user tells you to.

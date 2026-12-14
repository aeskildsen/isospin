# Changelog

All notable changes to this project are documented in this file. The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Safety checks for the hand-written C++ UGens: stricter warnings with GCC and Clang, sanitizer builds (ASan, UBSan, RealtimeSanitizer), clang-tidy, libFuzzer targets (`just fuzz`) and mutation testing (`just mutation <name>`).
- `isospin/realtime.h` in the static sources: the `ISOSPIN_NONBLOCKING` mark for functions that run on the audio thread.
- Model tests for Pulsar and SuperPos: each core runs next to an independent model of it, and the output must be the same.

### Changed

- The loadable plugin, the build checks and the mutation tests use C++20 (was C++17). The flux-engine build already used C++20.
- `IsoPulsar` help: a NaN or infinite `energy` gives silence, and the wobble range is given correctly.
- SuperPos source comments: two behaviours that are kept on purpose (the second trigger of `wrapTrigger` for a phase below -1, and the first grain of the live source at position 0).
- `just lint` also runs ruff on the Python scripts and tools. The dev shell has ruff.
- The README is for users. The toolchain, the build checks and the release are in `DEVELOPING.md`.
- The build checks compile the UGens against SuperSonic v0.99.0, a fixed reference for the rules of static linking. The reference no longer follows the SuperSonic version of flux-engine.
- `just release` stops when `CHANGELOG.md` has no section for the version.

## [0.7.0] - 2026-11-21

### Changed

- **Breaking:** each SuperCollider class has the prefix `Iso`: `PhysWoodbar` is now `IsoWoodbar`, `Pulsar` is `IsoPulsar`, `SuperPos` is `IsoSuperPos` and `SuperPosLive` is `IsoSuperPosLive`. The arguments did not change.
- The build stops when a class of a hand-written UGen has no prefix `Iso`, or when the wrapper sources do not register a UGen of its class file.

## [0.6.0] - 2026-11-21

### Added

- `Pulsar`, a pulsar synthesis UGen in C++.
- A loadable SuperCollider plugin for Linux, macOS and Windows (`isospin-sc-*.zip` in each release), for scsynth and supernova.
- `just ab`: an A/B render of two versions of a sound in NRT, with a comparison.

## [0.5.0] - 2026-11-17

### Added

- Help pages for all UGens. The help of the Faust UGens comes from Markdown.

### Changed

- The build checks compile the UGens against SuperSonic v0.97.0.
- The repository has Tailor's settings, a Nix dev shell and the shared `just` recipes.

## [0.4.0] - 2026-11-15

### Added

- `SuperPos` and `SuperPosLive`, hand-written granular UGens in C++.
- Hand-written C++ UGens in the static sources, with build checks against the headers of SuperCollider and SuperSonic.

## [0.3.0] - 2026-11-07

### Changed

- The Faust UGens compile against the plugin API of SuperSonic v0.95.0 and later, which can have more than one World in one process (plural guest). The change applies only with SuperSonic's headers; with the headers of scsynth the code is as Faust makes it.

## [0.2.0] - 2026-10-24

### Added

- The SuperCollider class files of the UGens, in the static sources, for sclang.

## [0.1.0] - 2026-10-24

### Added

- `PhysWoodbar`, a struck wooden bar in Faust, with its wood library.
- The static SuperCollider UGen sources (`isospin-sc-static-<version>.tar.gz`) and the release workflow that builds them.

[Unreleased]: https://github.com/aeskildsen/isospin/compare/v0.7.0...HEAD
[0.7.0]: https://github.com/aeskildsen/isospin/compare/v0.6.0...v0.7.0
[0.6.0]: https://github.com/aeskildsen/isospin/compare/v0.5.0...v0.6.0
[0.5.0]: https://github.com/aeskildsen/isospin/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/aeskildsen/isospin/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/aeskildsen/isospin/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/aeskildsen/isospin/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/aeskildsen/isospin/releases/tag/v0.1.0

# Changelog

All notable changes to this project are documented in this file. The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Safety checks for the hand-written C++ UGens: stricter warnings with GCC and Clang, sanitizer builds (ASan, UBSan, RealtimeSanitizer), clang-tidy, libFuzzer targets (`just fuzz`) and mutation testing (`just mutation <name>`).
- `isospin/realtime.h` in the static sources: the `ISOSPIN_NONBLOCKING` mark for functions that run on the audio thread.
- Model tests for Pulsar and SuperPos: each core runs next to an independent model of it, and the output must be the same.

### Changed

- `IsoPulsar` help: a NaN or infinite `energy` gives silence, and the wobble range is given correctly.
- SuperPos source comments: two behaviours that are kept on purpose (the second trigger of `wrapTrigger` for a phase below -1, and the first grain of the live source at position 0).

[Unreleased]: https://github.com/aeskildsen/isospin/compare/v0.7.0...HEAD

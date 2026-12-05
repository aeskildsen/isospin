# Developing isospin

This document tells you how to build and check isospin, and how to release it. `CONTRIBUTING.md` has the rules for names and for the tests of hand-written UGens.

## Toolchain

| Tool | Version | Used for |
|---|---|---|
| Faust | 2.85.9 (the version of the releases) | The Faust UGens |
| Python | 3.11 or later | All scripts |
| GCC and Clang | Clang 20 or later, with their sanitizers, and clang-tidy | The build checks |
| CMake | 3.16 or later | The loadable plugin |
| SuperCollider | 3.14 or later (`sclang`, `scsynth`, `supernova`) | The help pages and the plugin load check |

With Nix, `flake.nix` gives a shell with the same Faust, Python and C++ compilers as CI (the same pinned nixpkgs), CMake, ruff and `just`. Run `nix develop`, or `nix develop -c <command>` for one command. With direnv and nix-direnv, run `direnv allow` once; the shell then loads when you go into the folder.

md2misc is a git submodule in `external/md2misc`. Clone with `git clone --recurse-submodules`, or run `git submodule update --init`. md2misc is GPL-3.0; it is a build tool and is not in the release.

### Just recipes

The `just` recipes are the same in all repositories of the Flux stack. Run `just --list` to see them all. Run them in the dev shell.

| Recipe | What it runs in isospin |
|---|---|
| `just check` | The fast check: `check-native.py` for the release UGens without the SuperPos fuzz test, and the help pages |
| `just test` | The CI checks: `check-native.py` for the release list and for the test list, and `check-help.py` |
| `just lint` | actionlint, then ruff (`ruff check` and `ruff format --check`, settings in `ruff.toml`). `just lint correct` fixes and formats first. clang-tidy runs in `check` and `test` |
| `just build` | A development build of the static UGen sources into `build/sc-static` |
| `just release <x.y.z>` | Makes the annotated tag `v<x.y.z>`, after it checks the working tree, the branch, `CHANGELOG.md` and the tags on `origin` |
| `just sc-plugin` | Builds the loadable plugin into `build/sc-plugin/isospin`, and loads and renders it in scsynth and supernova |
| `just sc-install` | Links `build/sc-plugin/isospin` into your SuperCollider user extension folder |
| `just fuzz [seconds]` | A long run of the libFuzzer targets of the release list (default 600 s each) |
| `just mutation <name>` | Mutation testing of one hand-written UGen (see `tools/mutation/README.md`) |
| `just ab <config>` | An A/B render of two versions of a sound (see `tools/ab/README.md`) |

`check` and `test` get SuperCollider and SuperSonic at the commits in `.github/workflows/check.yml` into `build/pins`, once.

## Static SuperCollider UGens

`scripts/build-sc-static.py` makes C++ sources for UGens that are linked into the server binary, as [SuperSonic](https://github.com/samaaron/supersonic) needs (it cannot load plugins at run time). `supercollider.toml` lists the UGens. For each UGen the script runs Faust with the `supercollider.cpp` architecture and then `scripts/faust-static-ugen.py`, which gives each UGen its own names and a `<Class>_Load` function. The output also has the Faust headers, a CMake file with the source list and build settings (`isospin.cmake`) and a header with `Isospin_Load()` (`isospin_sc_static.h`). For sclang, the output has the class file of each UGen (`classes/<Unit>.sc`, for example `classes/IsoWoodbar.sc`). The script makes it from the Faust JSON description, with the same arguments and defaults as `faust2sc.py`.

The output also has a help page for each UGen (`help/<Unit>.schelp`). [md2misc](https://github.com/aeskildsen/md2misc) makes it from the Markdown file next to the UGen source: `woodbar.md`, `native/superpos/IsoSuperPos.md`. For a Faust UGen, the build adds the arguments from the tooltips and ranges of the controls. The build stops if a page is missing, or if its arguments are not those of the class file.

Development build into a folder (writes only the files that changed):

```sh
python3 -I scripts/build-sc-static.py --out build/sc-static
```

Release build (needs a clean working tree; the same commit and Faust version give the same bytes):

```sh
python3 -I scripts/build-sc-static.py --release 0.1.0 --tarball dist
```

## Loadable plugin

`scripts/build-sc-plugin.py` builds the same sources as a loadable plugin, with CMake (`sc-plugin/CMakeLists.txt`): `isospin` for scsynth and `isospin_supernova` for supernova (`.so` on Linux, `.scx` on macOS and Windows), and installs a SuperCollider extension folder `isospin/` with the plugins, the class files and the help pages. It takes a static build folder or a release tarball (`--static`) and the include folder of the SuperCollider source (`--sc-include`); without `--static` it makes a development build first. `--zip DIR` also writes `isospin-sc-<version>-<platform>.zip`. On macOS the plugin is one universal binary. `sc-plugin/README.md` is the README of the zip.

`scripts/check-sc-plugin.py` loads the extension folder in scsynth and supernova, as the only user extension, and renders each UGen in non-real-time mode. Each render must have sound and no bad values.

The workflow `.github/workflows/sc-plugin.yml` builds the plugin on Linux (Ubuntu 22.04, so glibc 2.35 or later), macOS and Windows (MSVC), and runs the load check on Linux and macOS. `check.yml` runs it on each pull request with a development build; `release.yml` runs it with the release tarball.

For your own use, `just sc-plugin` builds and checks the plugin, and `just sc-install` links it into your user extension folder. After the next `just sc-plugin`, recompile the class library to use the new build. `just sc-install` stops if another copy of an isospin class is installed.

## Hand-written C++ UGens

A UGen can also be hand-written C++ (a `[[native]]` table in `supercollider.toml`; the comments there give the fields). The release gets its sources without change. Keep the DSP core apart from the UGen wrapper: the core uses no SuperCollider headers, so that test programs can run it under the sanitizers. The wrapper includes `isospin/sc_plugin_table.h`, which makes the same source work in SuperSonic (more than one engine in a process) and with stock scsynth headers. Mark each core function that runs on the audio thread with `ISOSPIN_NONBLOCKING` from `isospin/realtime.h`: such a function must not allocate, lock or block, and the checks below test this. `tests/fixtures/native/fixture` is a small example.

## Build checks

`scripts/check-native.py` makes a development build and compiles every UGen source with GCC and with Clang, two ways each: against stock SuperCollider headers (linked into a loadable scsynth plugin) and against SuperSonic's headers with the defines of its engine. The hand-written sources compile with strict warnings, among them the warnings for implicit conversions that change a value or its precision. With Clang, `-Wfunction-effects` stops the build when a function marked `ISOSPIN_NONBLOCKING` calls a function that Clang cannot show to be nonblocking. Then, for the hand-written UGens, it:

- runs the tests with AddressSanitizer and UndefinedBehaviorSanitizer (with `float-cast-overflow`) and the assertions of the hardened C++ standard library (`_GLIBCXX_ASSERTIONS`);
- runs the tests again with RealtimeSanitizer, which stops a test when a marked function calls `malloc`, `free`, a lock or another call that can block;
- runs each libFuzzer target (`fuzz` in the manifest) for a fixed time (`--fuzz-time`, default 30 s). libFuzzer is a coverage-guided fuzzer: it changes its inputs to reach new branches of the core. The corpus and any input that fails stay in `build/fuzz/<target>/`;
- runs clang-tidy on the core and wrapper sources, with the checks of `.clang-tidy`.

Each hand-written UGen has a fuzz test among its tests (`native/superpos/test/superpos_fuzz.cpp`, `native/pulsar/test/pulsar_fuzz.cpp`); the checks run it with seed 1, and `<program> <sets> <seed>` gives a longer run. The libFuzzer target of each UGen uses the same parameter sets and checks. By default the script uses `tests/fixtures/supercollider.toml`, which has a hand-written test UGen next to woodbar; `--manifest supercollider.toml` checks the release list. `just fuzz [seconds]` runs the libFuzzer targets of the release list for longer.

Mutation testing checks how well the tests of a UGen catch wrong results: `just mutation <name>` runs [Mull](https://github.com/mull-project/mull) on the DSP core in a throwaway container. It is not part of the checks; `CONTRIBUTING.md` says when to run it.

```sh
python3 -I scripts/check-native.py \
    --sc-include <SuperCollider source>/include \
    --supersonic <SuperSonic source>
```

`scripts/check-help.py` renders each help page with SCDoc (SuperCollider 3.14 or later) and compiles the code of the page. Without `sclang` it is skipped.

The workflow `.github/workflows/check.yml` runs both checks on each pull request (`check-native.py` for both lists), with the headers of SuperCollider 3.14.1 and SuperSonic v0.99.0. The SuperSonic pin is a fixed reference for the rules of static linking. It does not follow the SuperSonic version of flux-engine: flux-engine tests each isospin release against its own SuperSonic (its Track workflow).

## Release

Before a release, move the lines of `## [Unreleased]` in `CHANGELOG.md` to a new section `## [<x.y.z>] - <date>`, add its link at the end of the file, and merge this change. Then push a tag `v<version>` to release: `just release <x.y.z>` makes it on `main`, and stops when `CHANGELOG.md` has no section for the version. The workflow `.github/workflows/release.yml` builds `isospin-sc-static-<version>.tar.gz` with Faust from a pinned nixpkgs, builds the plugin zips from it, and attaches all of them and their `.sha256` files to a GitHub release. [flux-engine](https://github.com/aeskildsen/flux-engine) takes its UGens from these releases: its Track workflow opens a bump pull request within a day.

The nixpkgs pin that gives Faust is in `flake.nix`, `.github/workflows/check.yml`, `.github/workflows/sc-plugin.yml` and flux-engine's `Containerfile`. Change them together: a new Faust can change the generated sources.

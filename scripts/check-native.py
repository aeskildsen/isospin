#!/usr/bin/env python3
# Copyright (C) 2026 Anders Eskildsen
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build checks for the static SuperCollider UGen sources.

Makes a development build with build-sc-static.py and then, with GCC and
with Clang:

  1. Compiles every UGen source against stock SuperCollider headers and links
     them, with isospin_sc_static.h, into a loadable scsynth plugin. The link
     does not allow undefined symbols, so a load function that is declared
     but not defined (or that has the wrong linkage) stops the check.
  2. Compiles every UGen source against SuperSonic's headers, with the
     defines of SuperSonic's engine (CLOCKWORK_GUEST and others), and links
     them into a shared library in the same way. Only for this link, a test
     file defines SuperSonic's constant interface table.
     Hand-written sources must need no dynamic initialisation here (see
     check_static_init).

Then, for the hand-written UGens ([[native]]):

  3. Builds each test program (`tests`) with its DSP core (`core`), with
     GCC, AddressSanitizer and UndefinedBehaviorSanitizer, and runs it. Exit
     code 0 is a pass.
  4. Builds each test program again with Clang and RealtimeSanitizer, and
     runs it. A function with the mark ISOSPIN_NONBLOCKING
     (native/include/isospin/realtime.h) that calls malloc, free, a lock or
     another function that can block stops the program.
  5. Builds each libFuzzer target (`fuzz`) with its DSP core, with Clang,
     AddressSanitizer and UndefinedBehaviorSanitizer, and runs it for a fixed
     time (--fuzz-time). The corpus and the inputs that fail stay in
     build/fuzz/<target>/, so that a local run continues from the last one.
  6. Runs clang-tidy on the DSP core and the wrapper sources, with the checks
     of .clang-tidy in the repository root.

The test programs and the fuzz targets compile with the assertions of the
hardened C++ standard library (_GLIBCXX_ASSERTIONS): an index out of range of
a std::vector, for example, stops the program.

Hand-written UGen sources compile with -Wall -Wextra -Werror, -Wshadow and
-Wnull-dereference. The DSP core and the wrapper also get the warnings for
implicit conversions that can change a value or its precision
(CONVERSION_WARNINGS); write such a conversion with static_cast. With Clang,
-Wfunction-effects stops the check when a function with the mark
ISOSPIN_NONBLOCKING calls a function that Clang cannot show to be
nonblocking. The SuperCollider and SuperSonic headers are system headers
here, so that their own warnings do not stop the check. The UGen wrapper
sources (`plugin`) do not get the two uninitialised-variable warnings: the
server constructs each unit with placement new in memory that it filled
before, and GCC sees the fields of SCUnit as uninitialised. The DSP core
(`core`) keeps them. The wrapper sources also do not get -Wsign-conversion:
the buffer macros of SuperCollider (GET_BUF) convert a signed value to
unsigned.

Usage:
    check-native.py --sc-include DIR --supersonic DIR [--manifest FILE]
                    [--work DIR] [--skip-test PATH ...] [--fuzz-time SECONDS]

    --sc-include  The SuperCollider header folder that has plugin_interface/,
                  common/ and server/: <prefix>/include/SuperCollider of an
                  installation, or include/ of a source tree.
    --supersonic  A SuperSonic source tree (the repository root).
    --manifest    The UGen list (default: tests/fixtures/supercollider.toml,
                  which has a Faust UGen and a hand-written test UGen).
    --work        The work folder (default: a temporary folder).
    --skip-test   A test program not to build and run, as the manifest names
                  it (for example test/superpos_fuzz.cpp). Can be given more
                  than one time. For a fast local check; CI runs all tests.
    --fuzz-time   The run time of each libFuzzer target in seconds (default
                  30). 0 does not build or run the targets.

Needs faust, GCC (GXX, default g++) and Clang 20 or later (CLANGXX, default
clang++) with their sanitizers, clang-tidy (CLANG_TIDY, default clang-tidy),
and Python 3.11 or later.
"""

import argparse
import importlib.util
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# The defines of SuperSonic's engine (dsp/scsynth/CMakeLists.txt) that shape
# its headers or the plugin macros.
GUEST_DEFINES = ["CLOCKWORK_GUEST=1", "STATIC_PLUGINS=1", "NO_LIBSNDFILE=1", "SC_AUDIO_API=3"]

# The include folders of SuperSonic's engine, relative to dsp/scsynth.
GUEST_INCLUDES = [
    ".",
    "synth/include/common",
    "synth/include/plugin_interface",
    "synth/include/server",
    "synth/common",
    "synth/server",
    "synth/external_libraries",
    "synth/external_libraries/nova-simd",
]

STOCK_INCLUDES = ["plugin_interface", "common", "server"]

# The warnings of all hand-written sources, the tests included.
NATIVE_WARNINGS = ["-Wall", "-Wextra", "-Werror", "-Wshadow", "-Wnull-dereference"]
# Implicit conversions that can change a value or its precision. Only for the
# DSP core and the wrapper.
CONVERSION_WARNINGS = ["-Wconversion", "-Wsign-conversion", "-Wdouble-promotion"]
CORE_WARNINGS = NATIVE_WARNINGS + CONVERSION_WARNINGS
TEST_WARNINGS = NATIVE_WARNINGS

# float-cast-overflow (a float to int conversion of a value out of range, NaN
# included) is not in GCC's "undefined" group.
SANITIZERS = [
    "-fsanitize=address,undefined,float-cast-overflow",
    "-fno-sanitize-recover=all",
    "-fno-omit-frame-pointer",
    "-g",
    "-O1",
]
REALTIME_SANITIZER = ["-fsanitize=realtime", "-fno-omit-frame-pointer", "-g", "-O1"]
FUZZER = [
    "-fsanitize=fuzzer,address,undefined,float-cast-overflow",
    "-fno-sanitize-recover=all",
    "-fno-omit-frame-pointer",
    "-g",
    "-O1",
]

# The assertions of the hardened standard library (libstdc++, which GCC and
# Clang use on Linux), for the test programs and the fuzz targets.
HARDENING = ["-D_GLIBCXX_ASSERTIONS"]

# The include folder of the isospin headers (realtime.h, fuzz_dice.h) for the
# tests and the fuzz targets.
NATIVE_INCLUDE = ROOT / "native" / "include"


class Compiler:
    """A C++ compiler and the warnings that differ between GCC and Clang."""

    def __init__(self, name: str, command: list[str], plugin_extra: list[str], extra: list[str]):
        self.name = name
        self.command = command
        # The warnings that the wrapper sources do not get (see the top of
        # this file). Clang does not know -Wno-maybe-uninitialized.
        self.plugin_warnings = (
            CORE_WARNINGS + ["-Wno-sign-conversion", "-Wno-uninitialized"] + plugin_extra
        )
        # Warnings for all hand-written sources.
        self.extra = extra


def gcc(command: list[str]) -> Compiler:
    return Compiler("gcc", command, ["-Wno-maybe-uninitialized"], [])


def clang(command: list[str]) -> Compiler:
    # The Nix wrapper of Clang adds linker options also to a compile-only
    # command; Clang warns that they are not used.
    return Compiler(
        "clang", command, [], ["-Wfunction-effects", "-Wno-unused-command-line-argument"]
    )


STOCK_LOAD = """\
// A loadable scsynth plugin with all UGens of the build.
#include <SC_PlugIn.h>

#include "isospin_sc_static.h"

PluginLoad(Isospin) { Isospin_Load(inTable); }
"""

GUEST_LOAD = """\
// All UGens of the build, linked as SuperSonic links them. The engine defines
// gInterfaceTable; this file defines it only so that the link is complete.
#include <SC_PlugIn.h>

#include "isospin_sc_static.h"

const InterfaceTable gInterfaceTable {};

void IsospinCheck_Load(InterfaceTable* table) { Isospin_Load(table); }
"""


def load_build_script():
    sys.dont_write_bytecode = True
    path = ROOT / "scripts" / "build-sc-static.py"
    spec = importlib.util.spec_from_file_location("build_sc_static", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def run(args: list[str], **kwargs) -> None:
    print("+", shlex.join(args), flush=True)
    result = subprocess.run(args, check=False, **kwargs)
    if result.returncode != 0:
        sys.exit(f"check-native: FAIL (exit code {result.returncode})")


class Variant:
    """One way to compile the UGen sources: a header set and its defines."""

    def __init__(
        self,
        name: str,
        system_includes: list[Path],
        defines: list[str],
        load: str,
        check_init: bool,
    ):
        self.name = name
        self.system_includes = system_includes
        self.defines = defines
        self.load = load
        # Check the hand-written sources for dynamic initialisation. Only for
        # SuperSonic's headers: the stock headers have dynamic constants of
        # their own (for example pi), which SuperSonic makes constexpr.
        self.check_init = check_init


def check_static_init(objects: list[Path]) -> None:
    """Stops when a hand-written source needs dynamic initialisation. GCC
    gives such a file a _GLOBAL__sub_I_ function, which the .init_array
    section calls; SuperSonic's web build does not call it. The objects must
    be compiled with -O0 -fno-builtin: with optimisation, GCC computes some
    values at compile time (std::acos(-1.)) that Emscripten does not."""
    for obj in objects:
        symbols = subprocess.run(
            ["nm", str(obj)], check=True, capture_output=True, text=True
        ).stdout
        if "_GLOBAL__sub_I_" in symbols:
            sys.exit(
                f"check-native: FAIL: {obj.name} needs dynamic initialisation of a "
                "namespace-scope or static variable; SuperSonic's web build does not run it "
                "(use constexpr values)"
            )


def compile_variant(
    compiler: Compiler,
    variant: Variant,
    out: Path,
    work: Path,
    ugens: list[dict],
    natives: list[dict],
) -> None:
    label = f"{variant.name} ({compiler.name})"
    print(f"== {label}: compile and link", flush=True)
    obj_dir = work / f"{variant.name}-{compiler.name}"
    obj_dir.mkdir(parents=True, exist_ok=True)
    cxx = compiler.command
    base = cxx + ["-std=c++17", "-O2", "-fPIC", "-c"]
    base += [f"-isystem{p}" for p in variant.system_includes]
    base += [f"-D{d}" for d in variant.defines]
    objects = []
    native_objects = []

    for u in ugens:
        obj = obj_dir / f"{u['class']}.o"
        run(
            base
            + [
                f"-I{out / 'include'}",
                f'-DSC_FAUST_PREFIX="{u["prefix"]}"',
                str(out / "src" / f"{u['class']}.cpp"),
                "-o",
                str(obj),
            ]
        )
        objects.append(obj)

    for n in natives:
        sources = [(rel, CORE_WARNINGS) for rel in n["core"]]
        sources += [(rel, compiler.plugin_warnings) for rel in n["plugin"]]
        for rel, warnings in sources:
            obj = obj_dir / n["name"] / (rel.replace("/", "_") + ".o")
            obj.parent.mkdir(parents=True, exist_ok=True)
            run(
                base
                + warnings
                + compiler.extra
                + [
                    f"-I{out / 'include'}",
                    f"-I{out / 'src' / n['name']}",
                    str(out / "src" / n["name"] / rel),
                    "-o",
                    str(obj),
                ]
            )
            objects.append(obj)
            if not variant.check_init:
                continue
            # A second object without optimisation, for check_static_init.
            plain = obj.with_suffix(".O0.o")
            run(
                [a for a in base if a != "-O2"]
                + ["-O0", "-fno-builtin"]
                + [
                    f"-I{out / 'include'}",
                    f"-I{out / 'src' / n['name']}",
                    str(out / "src" / n["name"] / rel),
                    "-o",
                    str(plain),
                ]
            )
            native_objects.append(plain)

    load_src = obj_dir / "isospin_load.cpp"
    load_src.write_text(variant.load)
    load_obj = obj_dir / "isospin_load.o"
    run(
        base
        + compiler.plugin_warnings
        + compiler.extra
        + [f"-I{out}", str(load_src), "-o", str(load_obj)]
    )
    objects.append(load_obj)

    check_static_init(native_objects)

    library = obj_dir / "isospin.so"
    run(
        cxx
        + ["-shared", "-Wl,--no-undefined", "-o", str(library)]
        + [str(o) for o in objects]
        + ["-lm"]
    )
    print(f"OK: {label}: {library}", flush=True)


def build_test(compiler: Compiler, flags: list[str], n: dict, source: str, exe: Path) -> None:
    """Builds one test program or fuzz target of a hand-written UGen with its
    DSP core."""
    folder = ROOT / n["dir"]
    exe.parent.mkdir(parents=True, exist_ok=True)
    sources = [str(folder / rel) for rel in n["core"]] + [str(folder / source)]
    run(
        compiler.command
        + ["-std=c++17"]
        + flags
        + HARDENING
        + TEST_WARNINGS
        + compiler.extra
        + [f"-I{folder}", f"-I{NATIVE_INCLUDE}"]
        + sources
        + ["-o", str(exe)]
    )


def sanitizer_env() -> dict:
    env = dict(os.environ)
    env.setdefault("ASAN_OPTIONS", "abort_on_error=0:halt_on_error=1")
    env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")
    env.setdefault("RTSAN_OPTIONS", "halt_on_error=1")
    return env


def run_tests(
    compiler: Compiler, flags: list[str], kind: str, work: Path, natives: list[dict], skip: set[str]
) -> int:
    count = 0
    for n in natives:
        for test in n["tests"]:
            if test in skip:
                print(f"== {n['name']}: {test} ({kind}) skipped (--skip-test)", flush=True)
                continue
            print(f"== {n['name']}: {test} with {kind}", flush=True)
            exe = work / f"tests-{compiler.name}" / n["name"] / Path(test).stem
            build_test(compiler, flags, n, test, exe)
            run([str(exe)], env=sanitizer_env())
            count += 1
    return count


def run_fuzz(compiler: Compiler, work: Path, natives: list[dict], seconds: int) -> int:
    """Runs each libFuzzer target for `seconds`. The corpus and the inputs that
    fail go to build/fuzz/<target>/ in the repository."""
    count = 0
    for n in natives:
        for target in n["fuzz"]:
            name = Path(target).stem
            print(f"== {n['name']}: {target} with libFuzzer for {seconds} s", flush=True)
            exe = work / "fuzz" / n["name"] / name
            build_test(compiler, FUZZER, n, target, exe)
            keep = ROOT / "build" / "fuzz" / name
            corpus = keep / "corpus"
            corpus.mkdir(parents=True, exist_ok=True)
            args = [
                str(exe),
                f"-max_total_time={seconds}",
                "-timeout=10",
                "-rss_limit_mb=2048",
                "-print_final_stats=1",
                f"-artifact_prefix={keep}/",
                str(corpus),
            ]
            print("+", shlex.join(args), flush=True)
            result = subprocess.run(args, env=sanitizer_env(), check=False)
            if result.returncode != 0:
                sys.exit(
                    f"check-native: FAIL: {target} found an input that fails; it is in {keep}/ "
                    f"(run {name} with that file to see the fault again)"
                )
            count += 1
    return count


def system_includes(compiler: Compiler) -> list[str]:
    """The folders that the compiler searches for <...> headers. clang-tidy
    does not always find the C++ standard library headers alone (for example
    in a Nix shell with GCC and Clang); it gets these folders."""
    result = subprocess.run(
        compiler.command + ["-x", "c++", "-std=c++17", "-E", "-v", "-"],
        input="",
        capture_output=True,
        text=True,
        check=True,
    )
    folders, inside = [], False
    for line in result.stderr.splitlines():
        if line.startswith("#include <...> search starts here:"):
            inside = True
        elif line.startswith("End of search list."):
            break
        elif inside:
            folders.append(line.strip())
    return folders


def run_tidy(tidy: list[str], compiler: Compiler, sc_include: Path, natives: list[dict]) -> int:
    """Runs clang-tidy on the DSP core and wrapper sources, with the stock
    SuperCollider headers and the system headers of `compiler` (Clang). The
    checks are in .clang-tidy; it makes each finding an error."""
    system = [f"-isystem{folder}" for folder in system_includes(compiler)]
    files = 0
    for n in natives:
        folder = ROOT / n["dir"]
        sources = [str(folder / rel) for rel in n["core"] + n["plugin"]]
        print(f"== {n['name']}: clang-tidy", flush=True)
        run(
            tidy
            + ["--quiet", f"--config-file={ROOT / '.clang-tidy'}"]
            + sources
            + ["--", "-std=c++17", f"-I{folder}", f"-I{NATIVE_INCLUDE}"]
            + [f"-isystem{sc_include / s}" for s in STOCK_INCLUDES]
            + system
        )
        files += len(sources)
    return files


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--sc-include", type=Path, required=True)
    parser.add_argument("--supersonic", type=Path, required=True)
    parser.add_argument(
        "--manifest", type=Path, default=ROOT / "tests" / "fixtures" / "supercollider.toml"
    )
    parser.add_argument("--work", type=Path)
    parser.add_argument("--skip-test", action="append", default=[], metavar="PATH")
    parser.add_argument("--fuzz-time", type=int, default=30, metavar="SECONDS")
    args = parser.parse_args()

    sc_include = args.sc_include.resolve()
    for sub in STOCK_INCLUDES:
        if not (sc_include / sub).is_dir():
            sys.exit(f"check-native: no {sub}/ in {sc_include}")
    scsynth = args.supersonic.resolve() / "dsp" / "scsynth"
    if not (scsynth / "synth" / "include" / "plugin_interface").is_dir():
        sys.exit(f"check-native: {args.supersonic} is not a SuperSonic source tree")

    compilers = [
        gcc(shlex.split(os.environ.get("GXX", "g++"))),
        clang(shlex.split(os.environ.get("CLANGXX", "clang++"))),
    ]
    tidy = shlex.split(os.environ.get("CLANG_TIDY", "clang-tidy"))
    build = load_build_script()
    manifest = args.manifest.resolve()
    ugens, natives = build.read_manifest(manifest)
    unknown = set(args.skip_test) - {t for n in natives for t in n["tests"]}
    if unknown:
        sys.exit(
            f"check-native: --skip-test names no test in {manifest}: {', '.join(sorted(unknown))}"
        )

    with tempfile.TemporaryDirectory() as tmp:
        work = (args.work or Path(tmp)).resolve()
        out = work / "out"
        print(f"== Development build of {manifest}", flush=True)
        run(
            [
                sys.executable,
                "-I",
                str(ROOT / "scripts" / "build-sc-static.py"),
                "--out",
                str(out),
                "--manifest",
                str(manifest),
            ]
        )

        stock = Variant(
            "stock", [sc_include / s for s in STOCK_INCLUDES], [], STOCK_LOAD, check_init=False
        )
        guest = Variant(
            "supersonic",
            [scsynth / s for s in GUEST_INCLUDES],
            GUEST_DEFINES,
            GUEST_LOAD,
            check_init=True,
        )
        for compiler in compilers:
            for variant in (stock, guest):
                compile_variant(compiler, variant, out, work, ugens, natives)

        gnu, llvm = compilers
        skip = set(args.skip_test)
        tests = run_tests(
            gnu, SANITIZERS, "AddressSanitizer and UndefinedBehaviorSanitizer", work, natives, skip
        )
        tests += run_tests(llvm, REALTIME_SANITIZER, "RealtimeSanitizer", work, natives, skip)
        fuzz = run_fuzz(llvm, work, natives, args.fuzz_time) if args.fuzz_time > 0 else 0
        tidy_files = run_tidy(tidy, llvm, sc_include, natives)

    print(
        f"check-native: OK ({len(ugens)} Faust UGens, {len(natives)} hand-written "
        f"UGens, {tests} test runs, {fuzz} fuzz targets, clang-tidy on {tidy_files} files)"
    )


if __name__ == "__main__":
    main()

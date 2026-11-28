// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A fuzz test of the SuperPos DSP core. It runs the core with random and
// extreme controls and buffers: zero, negative and very large values, NaN and
// infinity, an empty buffer, a buffer of one frame, a buffer with two
// channels, and a change of buffer while grains play. superpos_fuzz_set.h has
// the parameter sets and their checks.
//
// scripts/check-native.py builds it with AddressSanitizer and
// UndefinedBehaviorSanitizer, which stop it at a bad memory access or
// undefined behaviour.
//
// It also checks that a run of the default length reaches the paths that it
// tests: the fade-out at a record head, both settings of normalize, and a
// full pool.
//
// Usage: superpos_fuzz [sets] [seed]
// The defaults (100000 sets for each source, seed 1) are the run of the
// build checks. A different seed or more sets give a longer run.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "superpos_fuzz_set.h"

using namespace superpos_test;

int main(int argc, char** argv) {
    const long sets = argc > 1 ? std::atol(argv[1]) : 100000;
    const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
    TestBuffer first, second;
    // Each source has its own random sequence, so that a change of one does
    // not change the run of the other.
    const auto runAll = [&](auto mode, uint64_t modeSeed) {
        using Mode = decltype(mode);
        Dice dice(modeSeed);
        Coverage coverage;
        Failure failure {};
        for (long set = 0; set < sets; ++set) {
            if (!runSet<Mode>(dice, first, second, set, coverage, failure)) {
                std::printf("superpos_fuzz: FAIL (%s source) at set %ld (seed %llu): %s (%g)\n", Mode::name,
                            failure.set, static_cast<unsigned long long>(seed), failure.what, failure.value);
                return false;
            }
        }
        std::printf("superpos_fuzz: %s source: %ld grains; %ld sets with grains, %ld with a full pool; %ld grains "
                    "faded at a record head; %ld blocks with normalize on, %ld off\n",
                    Mode::name, coverage.grains, coverage.setsWithGrains, coverage.setsWithFullPool, coverage.faded,
                    coverage.normalizeOn, coverage.normalizeOff);
        // A run of the default length must reach the paths that it tests.
        if (sets >= 100000) {
            const bool fadesReached = !Mode::kHasHead || coverage.faded > 1000;
            if (!fadesReached || coverage.normalizeOn < 1000 || coverage.normalizeOff < 1000
                || coverage.setsWithFullPool < 100) {
                std::printf("superpos_fuzz: FAIL (%s source): the run did not reach the fade-out, both normalize "
                            "settings and a full pool often enough\n",
                            Mode::name);
                return false;
            }
        }
        return true;
    };
    if (!runAll(FileMode {}, seed) || !runAll(LiveMode {}, seed ^ 0x5eed5eed5eed5eedull))
        return 1;
    std::printf("superpos_fuzz: OK (%ld sets for each source, seed %llu)\n", sets,
                static_cast<unsigned long long>(seed));
    return 0;
}

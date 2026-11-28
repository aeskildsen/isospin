// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A fuzz test of the Pulsar DSP core. It runs the core with random and
// extreme controls (zero, negative and very large values, NaN and infinity),
// random block sizes and sample rates. pulsar_fuzz_set.h has the parameter
// sets and their checks.
//
// scripts/check-native.py builds it with AddressSanitizer and
// UndefinedBehaviorSanitizer, which stop it at a bad memory access or
// undefined behaviour.
//
// It also checks that a run of the default length reaches the paths that it
// tests: sets with sound, and sets with a full pool.
//
// Usage: pulsar_fuzz [sets] [seed]
// The defaults (20000 sets, seed 1) are the run of the build checks. A
// different seed or more sets give a longer run.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "pulsar_fuzz_set.h"

using namespace pulsar_test;

int main(int argc, char** argv) {
    const long sets = argc > 1 ? std::atol(argv[1]) : 20000;
    const uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
    Dice dice(seed);
    Coverage coverage;
    Failure failure {};
    for (long set = 0; set < sets; ++set) {
        if (!runSet(dice, coverage, failure)) {
            std::printf("pulsar_fuzz: FAIL at set %ld (seed %llu): %s (%g)\n", set,
                        static_cast<unsigned long long>(seed), failure.what, static_cast<double>(failure.value));
            return 1;
        }
    }
    std::printf("pulsar_fuzz: %ld sets with sound, %ld with a full pool\n", coverage.setsWithSound,
                coverage.setsWithDroppedGrains);
    if (sets >= 20000 && (coverage.setsWithSound < sets / 10 || coverage.setsWithDroppedGrains < 10)) {
        std::printf("pulsar_fuzz: FAIL: the run did not reach sound and a full pool often enough\n");
        return 1;
    }
    std::printf("pulsar_fuzz: OK (%ld sets, seed %llu)\n", sets, static_cast<unsigned long long>(seed));
    return 0;
}

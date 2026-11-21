// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A libFuzzer target for the Pulsar DSP core. libFuzzer is a coverage-guided
// fuzzer: it records which branches of the core an input reaches, and
// changes the inputs to reach new branches.
//
// Each input is one parameter set of pulsar_fuzz_set.h, with the same checks.
// The bytes of the input are the random values of the set.
//
// scripts/check-native.py builds it with Clang, -fsanitize=fuzzer,
// AddressSanitizer and UndefinedBehaviorSanitizer, and runs it for a fixed
// time. A failed check prints the set and stops the program; libFuzzer then
// writes the input to a crash- file. To run it again on that input:
//
//     pulsar_fuzz_target crash-<hash>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "pulsar_fuzz_set.h"

using namespace pulsar_test;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    Dice dice(data, size);
    Coverage coverage;
    Failure failure {};
    if (!runSet(dice, coverage, failure)) {
        std::printf("pulsar_fuzz_target: FAIL: %s (%g)\n", failure.what, static_cast<double>(failure.value));
        std::abort();
    }
    return 0;
}

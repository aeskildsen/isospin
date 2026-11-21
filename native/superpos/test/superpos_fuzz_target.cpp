// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A libFuzzer target for the SuperPos DSP core. libFuzzer is a
// coverage-guided fuzzer: it records which branches of the core an input
// reaches, and changes the inputs to reach new branches. Thus it finds rare
// paths faster than the random sets of superpos_fuzz.cpp.
//
// Each input is one parameter set of superpos_fuzz_set.h, with the same
// checks. The first byte selects the source (file or live); the other bytes
// are the random values of the set.
//
// scripts/check-native.py builds it with Clang, -fsanitize=fuzzer,
// AddressSanitizer and UndefinedBehaviorSanitizer, and runs it for a fixed
// time. A failed check prints the set and stops the program; libFuzzer then
// writes the input to a crash- file. To run it again on that input:
//
//     superpos_fuzz_target crash-<hash>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "superpos_fuzz_set.h"

using namespace superpos_test;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 1)
        return 0;
    const bool live = (data[0] & 1) != 0;
    Dice dice(data + 1, size - 1);
    TestBuffer first, second;
    Coverage coverage;
    Failure failure {};
    const bool ok = live ? runSet<LiveMode>(dice, first, second, 0, coverage, failure)
                         : runSet<FileMode>(dice, first, second, 0, coverage, failure);
    if (!ok) {
        std::printf("superpos_fuzz_target: FAIL (%s source): %s (%g)\n", live ? "live" : "file", failure.what,
                    static_cast<double>(failure.value));
        std::abort();
    }
    return 0;
}

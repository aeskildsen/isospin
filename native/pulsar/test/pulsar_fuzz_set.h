// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// One parameter set of the Pulsar fuzz tests: a sample rate, a seed, and
// blocks of random sizes, with random and extreme controls that change
// between the blocks. Most sets have 1 to 12 blocks, and the controls change
// before a third of the blocks. One set in 8 is long: up to 400 blocks (about
// 1 s at 48 kHz), its freq is low (0.5 to 50 Hz, when it is not an extreme
// value), and the controls change before one block in 50. Its grain pools can
// then get full. Two programs use it:
//
//   - pulsar_fuzz.cpp: random sets from a seed (all compilers).
//   - pulsar_fuzz_target.cpp: sets from the input of libFuzzer, a
//     coverage-guided fuzzer (Clang only).
//
// For each set, runSet() checks that:
//
//   - each output sample is finite;
//   - the active grain count stays in the pools.
#pragma once

#include <cmath>
#include <cstdint>
#include <initializer_list>

#include <isospin/fuzz_dice.h>

#include "pulsar_core.h"

namespace pulsar_test {

using isospin_test::control;
using isospin_test::Dice;

// The largest block of a set. A server block is usually 64 samples; larger
// blocks test the parts of kChunk samples in the core.
constexpr int kMaxBlock = 256;
constexpr int kMaxBlocks = 12;
constexpr int kMaxLongBlocks = 400;
constexpr double kSampleRates[] = { 8000., 44100., 48000., 96000., 192000. };

// Half of the time an extreme value (as control()), else a value in [lo, hi)
// with a uniform logarithm: low and high frequencies are equally frequent.
inline float logControl(Dice& dice, double lo, double hi) {
    if (dice.below(2) == 0)
        return control(dice, lo, hi);
    return static_cast<float>(lo * std::pow(hi / lo, dice.unit()));
}

// Random controls. The ranges go a little past the ranges of the core, so
// that the clip is tested; control() also gives extreme values.
inline pulsar::Controls randomControls(Dice& dice, bool lowFreq) {
    pulsar::Controls c;
    c.freq = logControl(dice, 0.5, lowFreq ? 50. : 25000.);
    c.energy = control(dice, -0.5, 1.5);
    c.velocity = control(dice, -0.5, 1.5);
    c.formant1 = control(dice, 0., 20.);
    c.formant2 = control(dice, 0., 20.);
    c.overlap0 = control(dice, -1., 5.);
    c.overlap1 = control(dice, -1., 5.);
    c.overlap2 = control(dice, -1., 5.);
    c.wobble = control(dice, -1., 3.);
    c.detune = control(dice, -5., 25.);
    c.jitter = control(dice, -0.5, 1.5);
    c.law = control(dice, -0.5, 1.5);
    c.width = control(dice, -0.5, 1.5);
    return c;
}

struct Failure {
    const char* what;
    float value;
};

// Counts that show that the run reached the grain code, not only silence.
struct Coverage {
    long sets = 0;
    long setsWithSound = 0;
    long setsWithDroppedGrains = 0;
};

inline bool runSet(Dice& dice, Coverage& coverage, Failure& failure) {
    constexpr int kMaxActive = pulsar::kTrains * pulsar::kChannels * pulsar::kGrainsPerTrain;
    pulsar::Core core;
    core.init(kSampleRates[dice.below(static_cast<int>(sizeof(kSampleRates) / sizeof(kSampleRates[0])))]);
    core.seed(static_cast<uint32_t>(dice.next()), static_cast<uint32_t>(dice.next()),
              static_cast<uint32_t>(dice.next()));
    float left[kMaxBlock], right[kMaxBlock];
    bool sound = false;
    const bool longSet = dice.below(8) == 0;
    const int blocks = 1 + dice.below(longSet ? kMaxLongBlocks : kMaxBlocks);
    const int change = longSet ? 50 : 3;
    pulsar::Controls c = randomControls(dice, longSet);
    for (int k = 0; k < blocks; ++k) {
        if (dice.below(change) == 0)
            c = randomControls(dice, longSet);
        const int n = 1 + dice.below(kMaxBlock);
        core.process(c, left, right, n);
        for (const float* out : { left, right }) {
            for (int i = 0; i < n; ++i) {
                if (!std::isfinite(out[i])) {
                    failure = { "output is not finite", out[i] };
                    return false;
                }
                sound = sound || out[i] != 0.f;
            }
        }
        if (core.activeGrains() < 0 || core.activeGrains() > kMaxActive) {
            failure = { "the active grain count is outside the pools", static_cast<float>(core.activeGrains()) };
            return false;
        }
    }
    ++coverage.sets;
    coverage.setsWithSound += sound;
    coverage.setsWithDroppedGrains += core.droppedGrains() > 0;
    return true;
}

} // namespace pulsar_test

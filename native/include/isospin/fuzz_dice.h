// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The source of random values for the fuzz tests of the hand-written UGens.
// For the tests only: the release does not get this file.
//
// A Dice has two modes:
//   - From a seed: a SplitMix64 sequence. Its values are the same on all
//     platforms, so a seed gives the same run everywhere. The random fuzz
//     tests use this mode.
//   - From bytes: the input of a coverage-guided fuzzer (libFuzzer). Each
//     value takes the next 8 bytes of the input (fewer at its end). After the
//     input, the values come from the SplitMix64 sequence of seed 0. The
//     fuzzer changes the bytes to reach new code, and each byte controls a
//     known value.
//
// control() gives an extreme value half of the time (zero, a denormal, a
// very large value, infinity, NaN) and otherwise a value in the normal range
// of the control.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace isospin_test {

class Dice {
public:
    explicit Dice(uint64_t seed) : mState(seed) {}
    Dice(const uint8_t* data, size_t size) : mState(0), mData(data), mSize(size) {}

    uint64_t next() {
        if (mSize > 0) {
            const size_t k = mSize < 8 ? mSize : 8;
            uint64_t v = 0;
            std::memcpy(&v, mData, k);
            mData += k;
            mSize -= k;
            return v;
        }
        uint64_t z = (mState += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }

    // An integer in [0, n).
    int below(int n) { return static_cast<int>(next() % static_cast<uint64_t>(n)); }

    // A value in [0, 1).
    double unit() { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); }

    double range(double lo, double hi) { return lo + (hi - lo) * unit(); }

private:
    uint64_t mState;
    const uint8_t* mData = nullptr;
    size_t mSize = 0;
};

constexpr float kInf = std::numeric_limits<float>::infinity();
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

constexpr float kExtremes[] = {
    0.f,
    -0.f,
    1e-45f, // the smallest denormal
    -1e-45f,
    1e-30f,
    -1e-30f,
    1e-7f,
    -1.f,
    1.f,
    4.f,
    1e4f,
    -1e4f,
    1e30f,
    -1e30f,
    std::numeric_limits<float>::max(),
    std::numeric_limits<float>::lowest(),
    kInf,
    -kInf,
    kNaN,
};

// Half of the time an extreme value, else a value in [lo, hi).
inline float control(Dice& dice, double lo, double hi) {
    if (dice.below(2) == 0)
        return kExtremes[dice.below(static_cast<int>(sizeof(kExtremes) / sizeof(kExtremes[0])))];
    return static_cast<float>(dice.range(lo, hi));
}

} // namespace isospin_test

// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Tests of the random generator and the pink noise of the Pulsar core, with
// fixed seeds and the values that SuperCollider's code gives for them.
// scripts/check-native.py builds them with AddressSanitizer and
// UndefinedBehaviorSanitizer. Exit code 0 is a pass.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "pulsar_core.h"

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

// The first values of the generator. The expected values are from the taus88
// generator of L'Ecuyer (1996), which is RGen of SuperCollider, computed
// separately from this code.
bool sequence(pulsar::Random r, const uint32_t (&expected)[4]) {
    for (uint32_t value : expected)
        if (r.next() != value)
            return false;
    return true;
}

void testRandom() {
    constexpr uint32_t kDefault[4] = { 0xa0f181b2u, 0x0dd74e22u, 0x9354c517u, 0x84536fc6u };
    constexpr uint32_t kSeed111317[4] = { 0x0020a080u, 0x0a002e80u, 0x4828816au, 0x805da000u };
    constexpr uint32_t kSeed2816[4] = { 0x00202080u, 0x02002c80u, 0x48088062u, 0x804d2000u };

    check(sequence(pulsar::Random(), kDefault), "Random: the default state gives the RGen sequence");
    pulsar::Random r;
    r.seed(11, 13, 17);
    check(sequence(r, kSeed111317), "Random: seed 11, 13, 17 gives the RGen sequence");
    // Each component has a smallest valid value (2, 8, 16). A smaller seed
    // gives the default value of that component.
    r.seed(1, 7, 15);
    check(sequence(r, kDefault), "Random: seeds below the smallest values give the default state");
    r.seed(2, 8, 16);
    check(sequence(r, kSeed2816), "Random: the smallest valid seeds are used as they are");

    pulsar::Random u;
    check(u.uniform() == 0xa0f181b2u / 4294967296.0, "Random: uniform is next() / 2^32");
}

uint32_t bits(float x) {
    uint32_t b;
    std::memcpy(&b, &x, sizeof b);
    return b;
}

// The expected values are from a separate model of PinkNoise_Ctor and
// PinkNoise_next (server/plugins/NoiseUGens.cpp, SuperCollider 3.14.1), with
// the same float bit operations, on the taus88 generator above.
void testPink() {
    constexpr uint32_t kFirst[8] = { 0xbe33cbf0u, 0xbd6e8040u, 0xbd4a6f80u, 0x3d074940u,
                                     0x3da88380u, 0x3df8ce40u, 0x3c996500u, 0xbd351040u };
    pulsar::Random r;
    r.seed(11, 13, 17);
    pulsar::Pink pink;
    pink.init(r);
    bool same = true;
    for (uint32_t want : kFirst)
        same = same && bits(pink.next(r)) == want;
    check(same, "Pink: the first values are the PinkNoise values");
    // The constructor of PinkNoise uses 18 random numbers, and each value 2.
    // The next number of the generator shows that Pink uses the same count.
    check(r.next() == 0x47107689u, "Pink: the same count of random numbers as PinkNoise");

    // A long run reaches the rare values: random numbers with 16 or more
    // trailing zero bits, which choose row 0 to 15 again. The check is a
    // FNV-1a hash of the bits of 1000000 values.
    r.seed(11, 13, 17);
    pink.init(r);
    uint32_t hash = 2166136261u;
    float lo = 0.f, hi = 0.f;
    for (int i = 0; i < 1000000; ++i) {
        const float x = pink.next(r);
        lo = x < lo ? x : lo;
        hi = x > hi ? x : hi;
        hash = (hash ^ bits(x)) * 16777619u;
    }
    std::printf("Pink: 1000000 values from %.4f to %.4f, hash %08x\n", static_cast<double>(lo),
                static_cast<double>(hi), hash);
    check(hash == 0x340ab20du, "Pink: 1000000 values are the PinkNoise values");
}

} // namespace

int main() {
    testRandom();
    testPink();
    std::printf("%s\n", failures ? "pulsar_random_test: FAIL" : "pulsar_random_test: OK");
    return failures ? 1 : 0;
}

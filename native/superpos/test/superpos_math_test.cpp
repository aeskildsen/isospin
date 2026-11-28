// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Tests of the position helpers (superpos_math.h) and of the random generator
// of the SuperPos core, with fixed inputs and the values that SuperCollider's
// functions give for them. scripts/check-native.py builds them with
// AddressSanitizer and UndefinedBehaviorSanitizer. Exit code 0 is a pass.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

#include "superpos_core.h"
#include "superpos_math.h"

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

constexpr double kInf = std::numeric_limits<double>::infinity();

void testWrap() {
    using superpos::detail::wrap;
    check(wrap(5., 0., 10.) == 5., "wrap: a value in the range stays");
    check(wrap(0., 0., 10.) == 0., "wrap: lo stays");
    check(wrap(10., 0., 10.) == 0., "wrap: hi gives lo");
    check(wrap(12.5, 0., 10.) == 2.5, "wrap: one range above");
    check(wrap(20., 0., 10.) == 0., "wrap: two ranges above gives lo");
    check(wrap(37.5, 0., 10.) == 7.5, "wrap: more than one range above");
    check(wrap(-2.5, 0., 10.) == 7.5, "wrap: one range below");
    check(wrap(-10., 0., 10.) == 0., "wrap: one full range below gives lo");
    check(wrap(-27.5, 0., 10.) == 2.5, "wrap: more than one range below");
    check(wrap(7., 2., 6.) == 3., "wrap: lo is not 0, above");
    check(wrap(1., 2., 6.) == 5., "wrap: lo is not 0, below");
    check(wrap(15., 2., 6.) == 3., "wrap: lo is not 0, more than one range above");
    check(wrap(-7., 2., 6.) == 5., "wrap: lo is not 0, more than one range below");
    check(wrap(5., 3., 3.) == 3. && wrap(1., 3., 3.) == 3., "wrap: an empty range gives lo");
}

void testLoopPosition() {
    using superpos::detail::loopPosition;
    check(loopPosition(50., 100.) == 50., "loopPosition: a position in the buffer stays");
    check(loopPosition(0., 100.) == 0., "loopPosition: 0 stays");
    check(loopPosition(100., 100.) == 0., "loopPosition: the end gives 0");
    check(loopPosition(150., 100.) == 50., "loopPosition: one buffer after");
    check(loopPosition(200., 100.) == 0., "loopPosition: two buffers after gives 0");
    check(loopPosition(350., 100.) == 50., "loopPosition: more than one buffer after");
    check(loopPosition(-25., 100.) == 75., "loopPosition: one buffer before");
    check(loopPosition(-100., 100.) == 0., "loopPosition: one full buffer before gives 0");
    check(loopPosition(-250., 100.) == 50., "loopPosition: more than one buffer before");
    // -1e-20 + 100 rounds to 100, which is outside the buffer.
    check(loopPosition(-1e-20, 100.) == 0., "loopPosition: a very small negative position gives 0");
    const double large = loopPosition(1e300, 100.);
    check(large >= 0. && large < 100., "loopPosition: a very large position is in the buffer");
    // A NaN position is not tested: it stays NaN, and startGrain() starts no
    // grain with a phase or rate that is not finite.
    check(loopPosition(kInf, 100.) == 0. && loopPosition(-kInf, 100.) == 0., "loopPosition: infinity gives 0");
}

// Calls wrapTrigger and checks the trigger and the new phase.
bool trigger(double inc, double phase, float expectedTrigger, double expectedPhase) {
    const float t = superpos::detail::wrapTrigger(inc, phase);
    return t == expectedTrigger && phase == expectedPhase;
}

void testWrapTrigger() {
    check(trigger(0.1, 0.5, 0.f, 0.5), "wrapTrigger: no trigger before 1");
    check(trigger(0.1, 0., 0.f, 0.), "wrapTrigger: no trigger at 0 for a positive increment");
    check(trigger(0.1, 1., 1.f, 0.), "wrapTrigger: a trigger at 1");
    check(trigger(0.1, 1.25, 1.f, 0.25), "wrapTrigger: a trigger after 1 keeps the rest");
    check(trigger(0.1, 2., 1.f, 0.), "wrapTrigger: a phase of 2 wraps to 0");
    check(trigger(0.1, 3.5, 1.f, 0.5), "wrapTrigger: a phase of more than 2 wraps into [0, 1)");
    check(trigger(0., 1., 1.f, 0.), "wrapTrigger: an increment of 0 counts as positive");
    check(trigger(-0.1, 0.5, 0.f, 0.5), "wrapTrigger: no trigger above 0 for a negative increment");
    check(trigger(-0.1, 1., 0.f, 1.), "wrapTrigger: no trigger at 1 for a negative increment");
    check(trigger(-0.1, 0., 1.f, 1.), "wrapTrigger: a trigger at 0 for a negative increment");
    check(trigger(-0.1, -0.25, 1.f, 0.75), "wrapTrigger: a trigger below 0 keeps the rest");
}

void testFold() {
    using superpos::detail::fold;
    check(fold(0.5f, 0.f, 1.f) == 0.5f, "fold: a value in the range stays");
    check(fold(0.f, 0.f, 1.f) == 0.f && fold(1.f, 0.f, 1.f) == 1.f, "fold: the limits stay");
    check(fold(1.25f, 0.f, 1.f) == 0.75f, "fold: above hi reflects at hi");
    check(fold(-0.25f, 0.f, 1.f) == 0.25f, "fold: below lo reflects at lo");
    check(fold(2.25f, 0.f, 1.f) == 0.25f, "fold: two ranges above");
    check(fold(3.5f, 0.f, 1.f) == 0.5f, "fold: three ranges above reflects again");
    check(fold(-1.75f, 0.f, 1.f) == 0.25f, "fold: more than one range below");
    check(fold(5.f, 2.f, 4.f) == 3.f, "fold: lo is not 0");
    check(fold(std::nanf(""), 0.f, 1.f) == 0.5f, "fold: NaN gives the centre");
    check(fold(static_cast<float>(kInf), 2.f, 4.f) == 3.f, "fold: infinity gives the centre");
}

// The first values of the generator. The expected values are from the taus88
// generator of L'Ecuyer (1996), which is RGen of SuperCollider, computed
// separately from this code.
bool sequence(superpos::Random r, const uint32_t (&expected)[4]) {
    for (uint32_t value : expected)
        if (r.next() != value)
            return false;
    return true;
}

void testRandom() {
    constexpr uint32_t kDefault[4] = {0xa0f181b2u, 0x0dd74e22u, 0x9354c517u, 0x84536fc6u};
    constexpr uint32_t kSeed111317[4] = {0x0020a080u, 0x0a002e80u, 0x4828816au, 0x805da000u};
    constexpr uint32_t kSeed2816[4] = {0x00202080u, 0x02002c80u, 0x48088062u, 0x804d2000u};

    check(sequence(superpos::Random(), kDefault), "Random: the default state gives the RGen sequence");
    superpos::Random r;
    r.seed(11, 13, 17);
    check(sequence(r, kSeed111317), "Random: seed 11, 13, 17 gives the RGen sequence");
    // Each component has a smallest valid value (2, 8, 16). A smaller seed
    // gives the default value of that component.
    r.seed(1, 7, 15);
    check(sequence(r, kDefault), "Random: seeds below the smallest values give the default state");
    r.seed(2, 8, 16);
    check(sequence(r, kSeed2816), "Random: the smallest valid seeds are used as they are");

    superpos::Random u;
    check(u.uniform() == 0xa0f181b2u / 4294967296.0, "Random: uniform is next() / 2^32");
}

} // namespace

int main() {
    testWrap();
    testLoopPosition();
    testWrapTrigger();
    testFold();
    testRandom();
    std::printf("%s\n", failures ? "superpos_math_test: FAIL" : "superpos_math_test: OK");
    return failures ? 1 : 0;
}

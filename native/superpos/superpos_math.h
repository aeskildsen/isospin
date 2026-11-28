// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later AND GPL-3.0-or-later
//
// The position helpers of the SuperPos core, in a header so that
// test/superpos_math_test.cpp can test them directly.
//
// Adapted from SuperCollider 3.14.1 (https://github.com/supercollider/supercollider):
// wrap() (sc_wrap), loopPosition() (sc_gloop), wrapTrigger() (Impulse) and
// fold() (sc_fold).
//     Copyright (c) 2002 James McCartney. All rights reserved.
//     These files are free software under the GNU General Public License,
//     version 2 or (at your option) any later version. This file uses them
//     under version 3 or (at your option) any later version, which permits
//     their combination with the GNU Affero General Public License version 3
//     (section 13 of each licence).
#pragma once

#include <cmath>

// The helpers of the per-sample grain loop must be inlined into it. GCC at
// -O2 does not inline them into both versions of playGrainWith by itself.
#if defined(__GNUC__) || defined(__clang__)
#define SUPERPOS_INLINE inline __attribute__((always_inline))
#else
#define SUPERPOS_INLINE inline
#endif

namespace superpos {
namespace detail {

// Wraps `in` into [lo, hi), as sc_wrap of SuperCollider (double version).
inline double wrap(double in, double lo, double hi) {
    double range;
    if (in >= hi) {
        range = hi - lo;
        in -= range;
        if (in < hi)
            return in;
    } else if (in < lo) {
        range = hi - lo;
        in += range;
        if (in >= lo)
            return in;
    } else {
        return in;
    }
    if (hi == lo)
        return lo;
    return in - range * std::floor((in - lo) / range);
}

// Wraps a read position into [0, hi), as sc_gloop of GrainBuf, but the result
// is always in [0, hi).
SUPERPOS_INLINE double loopPosition(double in, double hi) {
    if (in >= hi) {
        in -= hi;
        if (in < hi)
            return in;
    } else if (in < 0.) {
        in += hi;
        // A very small negative position plus hi can round to hi. sc_gloop
        // returns it; here the general case below makes it 0.
        if (in >= 0. && in < hi)
            return in;
    } else {
        return in;
    }
    in -= hi * std::floor(in / hi);
    // For a very large position the result can be rounded to hi, or be NaN.
    // Both would read outside the buffer.
    if (!(in >= 0. && in < hi))
        return 0.;
    return in;
}

// The trigger output for the current phase. When the phase passes 1 (or 0
// for a negative increment), it wraps and the trigger is 1. As Impulse.
// For a negative increment, a phase below -1 stays negative after the wrap,
// and the next sample gives a second trigger. Impulse does the same. Keep
// it, so that the output stays the same as GrainBuf.
inline float wrapTrigger(double inc, double& phase) {
    if (inc < 0.) {
        if (phase <= 0.) {
            phase += 1.;
            if (phase <= 0.)
                phase -= std::ceil(phase);
            return 1.f;
        }
        return 0.f;
    }
    if (phase >= 1.) {
        phase -= 1.;
        if (phase >= 1.)
            phase -= std::floor(phase);
        return 1.f;
    }
    return 0.f;
}

// Folds `in` into [lo, hi] (reflects it at the limits), as sc_fold. NaN and
// infinity give lo + (hi - lo) / 2.
inline float fold(float in, float lo, float hi) {
    if (!std::isfinite(in))
        return lo + (hi - lo) * 0.5f;
    if (in >= lo && in <= hi)
        return in;
    const double range = static_cast<double>(hi) - static_cast<double>(lo);
    const double range2 = range + range;
    const double x = static_cast<double>(in) - static_cast<double>(lo);
    double c = x - range2 * std::floor(x / range2);
    if (c >= range)
        c = range2 - c;
    return static_cast<float>(c + static_cast<double>(lo));
}

} // namespace detail
} // namespace superpos

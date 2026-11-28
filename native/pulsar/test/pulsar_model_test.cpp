// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Tests of the random and modulation part of the Pulsar core: the LFOs
// (wobble), the trigger offsets (detune), the noise on the energy (jitter),
// the stereo width, and the handling of NaN and out-of-range controls.
//
// A model in this file calculates the output directly from the description in
// pulsar_core.h: each grain with std::sin, with the random values of the note
// from pulsar::Random and pulsar::Pink (pulsar_random_test checks these
// against SuperCollider). The model also gives a list of the grains. The
// tests compare the output of the core with the model, and check the grain
// list against the ranges that IsoPulsar.md specifies.
//
// scripts/check-native.py builds the tests with AddressSanitizer and
// UndefinedBehaviorSanitizer. Exit code 0 is a pass.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <vector>

#include "pulsar_core.h"

namespace {

constexpr double kPi = 3.141592653589793;

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

// The controls of each block, from the block index.
using Schedule = std::function<pulsar::Controls(int block)>;

Schedule constant(const pulsar::Controls& c) {
    return [c](int) { return c; };
}

struct Stereo {
    std::vector<float> left, right;
    std::vector<int> active; // activeGrains() after each block
    long dropped = 0;
};

// The seed of a note, as the render function of pulsar_core_test.
void seedNote(uint32_t seed, uint32_t (&abc)[3]) {
    abc[0] = seed;
    abc[1] = seed * 7u + 11u;
    abc[2] = seed * 13u + 17u;
}

// Runs the core for `blocks` blocks of n samples.
Stereo runCore(const Schedule& schedule, int n, int blocks, uint32_t seed, double sampleRate = 48000.) {
    pulsar::Core core;
    core.init(sampleRate);
    uint32_t abc[3];
    seedNote(seed, abc);
    core.seed(abc[0], abc[1], abc[2]);
    Stereo s;
    std::vector<float> l(static_cast<size_t>(n)), r(static_cast<size_t>(n));
    for (int b = 0; b < blocks; ++b) {
        core.process(schedule(b), l.data(), r.data(), n);
        s.left.insert(s.left.end(), l.begin(), l.end());
        s.right.insert(s.right.end(), r.begin(), r.end());
        s.active.push_back(core.activeGrains());
    }
    s.dropped = core.droppedGrains();
    return s;
}

// One grain of the model.
struct Event {
    long start; // sample
    int train, channel;
    double freq; // Hz
    double dur; // seconds, before the limit of 4 samples
    double e; // the energy with noise at the start sample
    double durFactor; // the LFO factor on the duration
    double freqFactor; // the LFO factor on the frequency
    long length; // samples
};

struct ModelResult {
    std::vector<double> out[pulsar::kChannels];
    std::vector<Event> events;
    std::vector<int> active; // the grains that play after each block
};

// The model. The controls must be in their ranges.
ModelResult model(const Schedule& schedule, int n, int blocks, uint32_t seed, double sr = 48000.) {
    constexpr int kTrains = pulsar::kTrains, kChannels = pulsar::kChannels;
    const long total = static_cast<long>(n) * blocks;

    // The random values of the note, in the order of the SynthDef: the LFO
    // phases of the left and of the right channel, the trigger offsets of
    // trains 1 and 2, the upper ends of the frequency LFOs of trains 0 and 2,
    // then the noise of each channel.
    uint32_t abc[3];
    seedNote(seed, abc);
    pulsar::Random random;
    random.seed(abc[0], abc[1], abc[2]);
    double phaseLeft[6], phaseRight[6];
    for (double& p : phaseLeft)
        p = random.uniform();
    for (double& p : phaseRight)
        p = random.uniform();
    double offset[kTrains] = { 0., 0., 0. };
    offset[1] = 2. * random.uniform() - 1.;
    offset[2] = 2. * random.uniform() - 1.;
    const double top0 = 1. + 0.5 * random.uniform();
    const double top2 = 1. + 0.2 * random.uniform();
    pulsar::Pink pink[kChannels];
    for (pulsar::Pink& p : pink)
        p.init(random);

    const double lfoRate[6] = { 6., 8., 6., 7., 6., 8. };
    const double lawPower[kTrains] = { 1.1, 1.5, 1.1 };
    const double freqLo[kTrains] = { 0.9, 0.95, 0.95 };
    const double freqHi[kTrains] = { top0, 1.05, top2 };

    std::vector<double> sig[kChannels][kTrains], gain[kChannels][kTrains];
    for (int c = 0; c < kChannels; ++c)
        for (int k = 0; k < kTrains; ++k) {
            sig[c][k].assign(static_cast<size_t>(total), 0.);
            gain[c][k].assign(static_cast<size_t>(total), 0.);
        }

    ModelResult res;
    double noise[kChannels] = {}, ePrev[kChannels] = {}, gPrev[kChannels][kTrains] = {};
    double lfoCycles[kChannels][6] = {}; // the LFO phase at the block start, in cycles from phase 0
    double trigPhase[kTrains] = { 1., 1., 1. };
    for (int b = 0; b < blocks; ++b) {
        const pulsar::Controls c = schedule(b);
        const double freq = c.freq;
        const long b0 = static_cast<long>(b) * n;

        // The noise: Lag.kr(0.02) of PinkNoise.kr, one value in each block.
        // The lag falls to 0.001 of a step in 0.02 s.
        const double blocksIn20ms = 0.02 * sr / n;
        const double lagCoef = std::pow(0.001, 1. / blocksIn20ms);
        for (int ch = 0; ch < kChannels; ++ch) {
            const double raw = pink[ch].next(random);
            noise[ch] = b == 0 ? raw : lagCoef * noise[ch] + (1. - lagCoef) * raw;
        }
        // width: the noise of the right channel turns from the noise of the
        // left channel to its own, at constant power.
        const double angle = c.width * kPi / 2.;
        const double chNoise[kChannels] = { noise[0], std::cos(angle) * noise[0] + std::sin(angle) * noise[1] };

        double eEnd[kChannels], gEnd[kChannels][kTrains];
        const double lev = 0.003 * std::pow(100., static_cast<double>(c.velocity));
        const double u = (std::clamp(freq, 50., 1500.) - 50.) / 1450.;
        const double gainPower[kTrains] = { 0.7, 1.1 + 0.4 * u, 1.5 + u };
        for (int ch = 0; ch < kChannels; ++ch) {
            // At jitter 1 the factor is the noise mapped from [-1, 1] to
            // [0.1, 1]; jitter scales the distance from 1.
            const double factor = 1. - c.jitter * (1. - (0.55 + 0.45 * chNoise[ch]));
            eEnd[ch] = c.energy * std::max(0., factor);
            for (int k = 0; k < kTrains; ++k)
                gEnd[ch][k] = std::pow(lev * eEnd[ch], gainPower[k]);
            if (b == 0) {
                ePrev[ch] = eEnd[ch];
                for (int k = 0; k < kTrains; ++k)
                    gPrev[ch][k] = gEnd[ch][k];
            }
            for (int k = 0; k < kTrains; ++k)
                for (int i = 0; i < n; ++i)
                    gain[ch][k][static_cast<size_t>(b0 + i)] = gPrev[ch][k] + (gEnd[ch][k] - gPrev[ch][k]) * i / n;
        }

        // The LFO phase of channel ch, LFO j, at sample i of the block.
        auto lfo = [&](int ch, int j, int i) {
            const double start = ch == 0 ? phaseLeft[j] : (1. - c.width) * phaseLeft[j] + c.width * phaseRight[j];
            const double rate = eEnd[ch] * lfoRate[j];
            return std::sin(2. * kPi * (start + lfoCycles[ch][j] + rate * i / sr));
        };
        // A LFO value s in [-1, 1] mapped to [lo, hi], with the depth wobble
        // around 1.
        auto lfoRange = [&](double lo, double hi, double s) {
            const double v = lo + (hi - lo) * (s + 1.) / 2.;
            return 1. + c.wobble * (v - 1.);
        };

        const double overlap[kTrains] = { c.overlap0, c.overlap1, c.overlap2 };
        const double ratio[kTrains] = { 1., c.formant1, c.formant2 };
        for (int k = 0; k < kTrains; ++k) {
            const double trigFreq = std::max(1., freq + c.detune * offset[k]);
            for (int i = 0; i < n; ++i) {
                const bool trigger = trigPhase[k] >= 1.;
                if (trigger)
                    trigPhase[k] -= 1.;
                trigPhase[k] += trigFreq / sr;
                if (!trigger)
                    continue;
                for (int ch = 0; ch < kChannels; ++ch) {
                    const double e = ePrev[ch] + (eEnd[ch] - ePrev[ch]) * i / n;
                    const double ep = std::pow(e, lawPower[k]);
                    // law 0: 1.05 - e^q; law 1: 0.05 + e^q.
                    const double shape = (1. - c.law) * (1.05 - ep) + c.law * (0.05 + ep);
                    const double durFactor = lfoRange(0.87, 1.15, lfo(ch, 2 * k, i));
                    const double freqFactor = lfoRange(freqLo[k], freqHi[k], lfo(ch, 2 * k + 1, i));
                    Event ev { b0 + i, k, ch, freq * ratio[k] * freqFactor, overlap[k] * shape * durFactor / freq,
                               e, durFactor, freqFactor, 0 };
                    // A GrainSin grain: a sine from phase 0 under a Hann window
                    // of max(4, dur * sampleRate) samples.
                    const int length = static_cast<int>(std::max(4., ev.dur * sr));
                    ev.length = length;
                    res.events.push_back(ev);
                    for (int j = 0; j < length && ev.start + j < total; ++j) {
                        const double w = std::sin(kPi * (j + 1) / length);
                        sig[ch][k][static_cast<size_t>(ev.start + j)]
                            += w * w * std::sin(2. * kPi * ev.freq * j / sr);
                    }
                }
            }
        }

        for (int ch = 0; ch < kChannels; ++ch) {
            ePrev[ch] = eEnd[ch];
            for (int k = 0; k < kTrains; ++k)
                gPrev[ch][k] = gEnd[ch][k];
            for (int j = 0; j < 6; ++j)
                lfoCycles[ch][j] += eEnd[ch] * lfoRate[j] * n / sr;
        }
        const long end = b0 + n;
        int playing = 0;
        for (const Event& ev : res.events)
            playing += ev.start + ev.length > end ? 1 : 0;
        res.active.push_back(playing);
    }

    // The mix of the trains, then LeakDC (coefficient 0.995).
    for (int ch = 0; ch < kChannels; ++ch) {
        res.out[ch].assign(static_cast<size_t>(total), 0.);
        double x1 = 0., y1 = 0.;
        for (size_t t = 0; t < static_cast<size_t>(total); ++t) {
            double x = 0.;
            for (int k = 0; k < kTrains; ++k)
                x += gain[ch][k][t] * sig[ch][k][t];
            y1 = x - x1 + 0.995 * y1;
            x1 = x;
            res.out[ch][t] = y1;
        }
    }
    return res;
}

// Compares the core with the model. Returns the grain list of the model. The
// result is printed when `report` is true or when the check fails.
std::vector<Event> compare(const char* name, const Schedule& schedule, int n, int blocks, uint32_t seed,
                           double sr = 48000., bool report = false) {
    const Stereo s = runCore(schedule, n, blocks, seed, sr);
    const long dropped = s.dropped;
    ModelResult m = model(schedule, n, blocks, seed, sr);
    double worst = 0., peak = 0.;
    for (size_t t = 0; t < s.left.size(); ++t) {
        worst = std::fmax(worst, std::fabs(s.left[t] - m.out[0][t]));
        worst = std::fmax(worst, std::fabs(s.right[t] - m.out[1][t]));
        peak = std::fmax(peak, std::fmax(std::fabs(m.out[0][t]), std::fabs(m.out[1][t])));
    }
    const bool ok = dropped == 0 && peak > 1e-3 && worst < 1e-5 * peak + 1e-7 && s.active == m.active;
    if (report || !ok)
        std::printf("model: %s (seed %u): %zu grains, peak %.4f, largest difference %.2e\n", name, seed,
                    m.events.size(), peak, worst);
    check(dropped == 0, "model: no grain is dropped");
    check(peak > 1e-3, "model: the output is not silent");
    check(worst < 1e-5 * peak + 1e-7, "model: the core gives the output of the model");
    check(s.active == m.active, "model: activeGrains() is the count of grains that play");
    return std::move(m.events);
}

// Controls with all random parts on and values that are not the defaults.
pulsar::Controls busy() {
    pulsar::Controls c;
    c.freq = 110.f;
    c.energy = 0.9f;
    c.velocity = 0.3f;
    c.formant1 = 3.f;
    c.formant2 = 7.5f;
    c.overlap0 = 0.5f;
    c.overlap1 = 1.f;
    c.overlap2 = 3.f;
    c.wobble = 1.7f;
    c.detune = 12.f;
    c.jitter = 0.6f;
    c.law = 0.6f;
    c.width = 0.35f;
    return c;
}

void testModel() {
    const pulsar::Controls defaults;
    for (uint32_t seed : { 1u, 2u, 3u })
        compare("default controls", constant(defaults), 64, 750, seed, 48000., true);

    // An energy envelope that falls, as Env.perc: e, the gains and the LFO
    // rates change in each block.
    const Schedule perc = [](int b) {
        pulsar::Controls c = busy();
        c.energy = static_cast<float>(0.95 * std::exp(-b / 300.));
        return c;
    };
    compare("busy controls, falling energy, blocks of 64", perc, 64, 900, 4, 48000., true);
    compare("busy controls, falling energy, blocks of 50", perc, 50, 1100, 5, 48000., true);
    compare("busy controls, falling energy, blocks of 200", perc, 200, 300, 6, 48000., true);
    compare("busy controls, blocks of 1", constant(busy()), 1, 9000, 7, 48000., true);

    // A rising energy, with the other law and width values.
    const Schedule rise = [](int b) {
        pulsar::Controls c = busy();
        c.freq = 523.f;
        c.energy = static_cast<float>(std::min(1., 0.05 + b / 400.));
        c.law = 1.f;
        c.width = 1.f;
        c.wobble = 0.4f;
        c.jitter = 1.f;
        c.detune = 20.f;
        return c;
    };
    compare("rising energy, law 1, width 1", rise, 64, 600, 8, 48000., true);

    pulsar::Controls narrow = busy();
    narrow.width = 0.f;
    narrow.law = 0.f;
    narrow.freq = 1800.f;
    compare("width 0, law 0, freq 1800", constant(narrow), 64, 400, 9, 48000., true);
    compare("default controls at 44100 Hz", constant(defaults), 64, 700, 10, 44100., true);

    // overlap 0 gives grains of 4 samples. Some of them end at the last
    // sample of a block, and must not count as active after it.
    pulsar::Controls shortest;
    shortest.freq = 1003.f;
    shortest.overlap0 = shortest.overlap1 = shortest.overlap2 = 0.f;
    compare("overlap 0, grains of 4 samples", constant(shortest), 64, 750, 11, 48000., true);
}

// The limits of init() and process(), and a full grain pool.
void testEdges() {
    const pulsar::Controls c;
    const Stereo normal = runCore(constant(c), 64, 200, 3);
    for (double sr : { 0., -1., std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() }) {
        const Stereo s = runCore(constant(c), 64, 200, 3, sr);
        char what[80];
        std::snprintf(what, sizeof what, "init: sample rate %g gives 48000 Hz", sr);
        check(s.left == normal.left && s.right == normal.right, what);
    }

    // A call with no samples changes nothing.
    pulsar::Core core;
    core.init(48000.);
    uint32_t abc[3];
    seedNote(3, abc);
    core.seed(abc[0], abc[1], abc[2]);
    std::vector<float> l(64), r(64), left, right;
    for (int b = 0; b < 200; ++b) {
        core.process(c, l.data(), r.data(), 0);
        core.process(c, l.data(), r.data(), -5);
        core.process(c, l.data(), r.data(), 64);
        left.insert(left.end(), l.begin(), l.end());
        right.insert(right.end(), r.begin(), r.end());
    }
    check(left == normal.left && right == normal.right, "process: a call with n <= 0 changes nothing");

    // At 2 Hz with the longest grains and the largest detune, the pools of
    // trains 1 and 2 get full (seed 2 gives trigger offsets that fill them):
    // droppedGrains() counts the grains that do not start.
    pulsar::Controls low;
    low.freq = 2.f;
    low.overlap0 = low.overlap1 = low.overlap2 = 4.f;
    low.wobble = 2.f;
    low.detune = 20.f;
    low.law = 1.f;
    const Stereo a = runCore(constant(low), 64, 3000, 2), b = runCore(constant(low), 64, 6000, 2);
    int most = 0;
    for (int n : b.active)
        most = std::max(most, n);
    std::printf("pool at 2 Hz: %ld grains dropped in 4 s, %ld in 8 s, at most %d active\n", a.dropped, b.dropped,
                most);
    check(a.dropped > 0 && b.dropped > a.dropped, "pool: droppedGrains() counts up when a pool is full");
    check(most >= pulsar::kChannels * pulsar::kGrainsPerTrain
              && most <= pulsar::kTrains * pulsar::kChannels * pulsar::kGrainsPerTrain,
          "pool: activeGrains() reaches the size of a full pool in each channel");
}

// The smallest and the largest value of a field of the events that match.
struct Span {
    double lo = std::numeric_limits<double>::infinity();
    double hi = -std::numeric_limits<double>::infinity();
    void add(double x) {
        lo = std::fmin(lo, x);
        hi = std::fmax(hi, x);
    }
};

pulsar::Controls steady(float energy) {
    pulsar::Controls c;
    c.energy = energy;
    c.jitter = 0.f;
    return c;
}

void testWobble() {
    // wobble 1: the LFOs move the grain durations by 0.87 to 1.15, the
    // frequency of train 0 by 0.9 to a random value from 1 to 1.5, train 1 by
    // 0.95 to 1.05, and train 2 by 0.95 to a random value from 1 to 1.2.
    Span dur, f0, f1, f2, top0, top2;
    for (uint32_t seed = 1; seed <= 30; ++seed) {
        const std::vector<Event> ev = compare("wobble 1", constant(steady(1.f)), 64, 375, seed);
        Span note0, note2;
        for (const Event& e : ev) {
            dur.add(e.durFactor);
            (e.train == 0 ? note0 : e.train == 1 ? f1 : note2).add(e.freqFactor);
        }
        f0.add(note0.lo);
        f2.add(note2.lo);
        top0.add(note0.hi);
        top2.add(note2.hi);
    }
    std::printf("wobble 1: duration %.3f to %.3f; train 0 from %.3f, top %.3f to %.3f; train 1 %.3f to %.3f; "
                "train 2 from %.3f, top %.3f to %.3f\n",
                dur.lo, dur.hi, f0.lo, top0.lo, top0.hi, f1.lo, f1.hi, f2.lo, top2.lo, top2.hi);
    check(dur.lo >= 0.87 && dur.lo < 0.872 && dur.hi <= 1.15 && dur.hi > 1.148, "wobble 1: duration 0.87 to 1.15");
    check(f0.lo >= 0.9 && f0.hi < 0.91 && top0.lo >= 1. && top0.hi <= 1.5 && top0.lo < 1.15 && top0.hi > 1.35,
          "wobble 1: train 0 frequency 0.9 to a random top from 1 to 1.5");
    check(f1.lo >= 0.95 && f1.lo < 0.952 && f1.hi <= 1.05 && f1.hi > 1.048, "wobble 1: train 1 frequency 0.95 to 1.05");
    check(f2.lo >= 0.95 && f2.hi < 0.96 && top2.lo >= 1. && top2.hi <= 1.2 && top2.lo < 1.06 && top2.hi > 1.14,
          "wobble 1: train 2 frequency 0.95 to a random top from 1 to 1.2");

    // wobble 2 doubles the distance from 1; wobble 0 gives 1.
    pulsar::Controls c = steady(1.f);
    c.wobble = 2.f;
    Span d2, t1;
    for (const Event& e : compare("wobble 2", constant(c), 64, 375, 3)) {
        d2.add(e.durFactor);
        if (e.train == 1)
            t1.add(e.freqFactor);
    }
    check(d2.lo >= 0.74 && d2.lo < 0.745 && d2.hi <= 1.3 && d2.hi > 1.295, "wobble 2: duration 0.74 to 1.30");
    check(t1.lo >= 0.9 && t1.lo < 0.905 && t1.hi <= 1.1 && t1.hi > 1.095, "wobble 2: train 1 frequency 0.9 to 1.1");
    c.wobble = 0.f;
    bool flat = true;
    for (const Event& e : compare("wobble 0", constant(c), 64, 200, 3))
        flat = flat && e.durFactor == 1. && e.freqFactor == 1.;
    check(flat, "wobble 0: no LFO on the durations and frequencies");
}

// The count of sign changes of v - centre over the grains of one train and
// channel 0.
int crossings(const std::vector<Event>& ev, int train, bool duration, double centre) {
    int count = 0, last = 0;
    for (const Event& e : ev) {
        if (e.train != train || e.channel != 0)
            continue;
        const double v = (duration ? e.durFactor : e.freqFactor) - centre;
        const int sign = v > 0. ? 1 : -1;
        if (last != 0 && sign != last)
            ++count;
        last = sign;
    }
    return count;
}

void testLfoRate() {
    // The LFO rate is e * 6 Hz on the durations and e * 8, 7, 8 Hz on the
    // frequencies. A sine has 2 sign changes in each cycle.
    const double seconds = 4.;
    const std::vector<Event> ev = compare("LFO rate at energy 0.5", constant(steady(0.5f)), 64, 3000, 11);
    struct Want {
        int train;
        bool duration;
        double centre, rate;
    };
    const Want wants[] = { { 0, true, 1.01, 3. }, { 1, true, 1.01, 3. }, { 2, true, 1.01, 3. },
                           { 1, false, 1., 3.5 }, { 0, false, -1., 4. } };
    for (const Want& w : wants) {
        double centre = w.centre;
        if (centre < 0.) {
            // Train 0: the centre of its random range.
            Span s;
            for (const Event& e : ev)
                if (e.train == 0)
                    s.add(e.freqFactor);
            centre = 0.5 * (s.lo + s.hi);
        }
        const double rate = crossings(ev, w.train, w.duration, centre) / (2. * seconds);
        std::printf("LFO rate: train %d %s: %.2f Hz (want %.2f)\n", w.train, w.duration ? "duration" : "frequency",
                    rate, w.rate);
        check(std::fabs(rate - w.rate) <= 0.25, "LFO rate: e times the rate factor");
    }
}

void testDetune() {
    // detune 20: trains 1 and 2 trigger at freq plus a random offset in
    // +-20 Hz; train 0 at freq.
    pulsar::Controls c = steady(1.f);
    c.detune = 20.f;
    double largest = 0.;
    bool inRange = true, exact0 = true;
    for (uint32_t seed = 1; seed <= 12; ++seed) {
        const std::vector<Event> ev = compare("detune 20", constant(c), 64, 1500, seed);
        long first[3] = { -1, -1, -1 }, last[3] = {}, count[3] = {};
        for (const Event& e : ev) {
            if (e.channel != 0)
                continue;
            if (first[e.train] < 0)
                first[e.train] = e.start;
            last[e.train] = e.start;
            ++count[e.train];
        }
        for (int k = 0; k < 3; ++k) {
            const double rate = (count[k] - 1) * 48000. / static_cast<double>(last[k] - first[k]);
            const double off = rate - 440.;
            if (k == 0)
                exact0 = exact0 && std::fabs(off) < 0.05;
            else
                inRange = inRange && std::fabs(off) <= 20.05;
            largest = std::fmax(largest, k == 0 ? 0. : std::fabs(off));
        }
    }
    std::printf("detune 20: largest offset %.2f Hz\n", largest);
    check(exact0, "detune: train 0 triggers at freq");
    check(inRange, "detune: the offsets of trains 1 and 2 are at most detune");
    check(largest > 15., "detune: the offsets use the range");

    c.detune = 0.f;
    std::vector<long> starts[3];
    for (const Event& e : compare("detune 0", constant(c), 64, 300, 2))
        if (e.channel == 0)
            starts[e.train].push_back(e.start);
    check(starts[0] == starts[1] && starts[0] == starts[2], "detune 0: the three trains trigger together");
}

void testJitter() {
    // jitter 1: e is energy times noise from 0.1 to 1. jitter 0.5 halves the
    // distance from 1. jitter 0 gives no noise.
    for (float jitter : { 1.f, 0.5f, 0.f }) {
        pulsar::Controls c;
        c.energy = 0.8f;
        c.jitter = jitter;
        const double energy = static_cast<double>(c.energy);
        Span e;
        double sum = 0.;
        size_t count = 0;
        for (uint32_t seed = 1; seed <= 6; ++seed)
            for (const Event& ev : compare("jitter", constant(c), 64, 1500, seed)) {
                e.add(ev.e / energy);
                sum += ev.e / energy;
                ++count;
            }
        const double mean = sum / static_cast<double>(count);
        std::printf("jitter %.1f: e / energy %.3f to %.3f, mean %.3f\n", static_cast<double>(jitter), e.lo, e.hi,
                    mean);
        const double lo = 1. - 0.9 * jitter;
        check(e.lo >= lo - 1e-9 && e.hi <= 1. + 1e-9, "jitter: e / energy is in [1 - 0.9 jitter, 1]");
        if (jitter > 0.f)
            check(e.hi - e.lo > 0.3 * (1. - lo) && std::fabs(mean - (1. - 0.45 * jitter)) < 0.1 * jitter,
                  "jitter: the noise moves e around the centre of the range");
        else
            check(e.lo == 1. && e.hi == 1., "jitter 0: e is energy");
    }
}

void testWidth() {
    // The mean difference of e between the channels grows with width.
    double last = -1.;
    for (float width : { 0.f, 0.3f, 1.f }) {
        pulsar::Controls c;
        c.energy = 1.f;
        c.width = width;
        double diff = 0.;
        size_t pairs = 0;
        double lfoDiff = 0.;
        for (uint32_t seed = 1; seed <= 4; ++seed) {
            const std::vector<Event> ev = compare("width", constant(c), 64, 750, seed);
            // The model gives the two channels of a grain one after the other.
            for (size_t i = 0; i + 1 < ev.size(); i += 2) {
                diff += std::fabs(ev[i].e - ev[i + 1].e);
                lfoDiff += std::fabs(ev[i].freqFactor - ev[i + 1].freqFactor);
                ++pairs;
            }
        }
        diff /= static_cast<double>(pairs);
        lfoDiff /= static_cast<double>(pairs);
        std::printf("width %.1f: mean difference of e %.4f, of the frequency factor %.4f\n",
                    static_cast<double>(width), diff, lfoDiff);
        if (width == 0.f)
            check(diff == 0. && lfoDiff == 0., "width 0: the channels have the same e and LFOs");
        else
            check(diff > last + 0.01 && lfoDiff > 0.001, "width: the channels differ more as width grows");
        last = diff;
    }
}

// A NaN or infinite control gives the default value, and a value outside its
// range gives the nearest limit. A NaN or infinite energy gives 0 (silence).
// The core output is compared with itself, so the check is exact.
void testControlValues() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    struct Field {
        float pulsar::Controls::*member;
        const char* name;
        float lo, hi;
        bool checkDefault;
    };
    // energy has its own check below: a NaN or infinite energy gives 0.
    const Field fields[] = {
        { &pulsar::Controls::freq, "freq", 1.f, 24000.f, false },
        { &pulsar::Controls::energy, "energy", 0.f, 1.f, false },
        { &pulsar::Controls::velocity, "velocity", 0.f, 1.f, true },
        { &pulsar::Controls::formant1, "formant1", 0.25f, 16.f, true },
        { &pulsar::Controls::formant2, "formant2", 0.25f, 16.f, true },
        { &pulsar::Controls::overlap0, "overlap0", 0.f, 4.f, true },
        { &pulsar::Controls::overlap1, "overlap1", 0.f, 4.f, true },
        { &pulsar::Controls::overlap2, "overlap2", 0.f, 4.f, true },
        { &pulsar::Controls::wobble, "wobble", 0.f, 2.f, true },
        { &pulsar::Controls::detune, "detune", 0.f, 20.f, true },
        { &pulsar::Controls::jitter, "jitter", 0.f, 1.f, true },
        { &pulsar::Controls::law, "law", 0.f, 1.f, true },
        { &pulsar::Controls::width, "width", 0.f, 1.f, true },
    };
    auto same = [](const pulsar::Controls& a, const pulsar::Controls& b) {
        const Stereo x = runCore(constant(a), 64, 200, 3), y = runCore(constant(b), 64, 200, 3);
        return x.left == y.left && x.right == y.right;
    };
    pulsar::Controls base;
    base.freq = 220.f;
    base.energy = 0.7f;
    for (const Field& f : fields) {
        char what[96];
        pulsar::Controls a = base, b = base;
        a.*f.member = f.hi * 1.5f + 1.f;
        b.*f.member = f.hi;
        std::snprintf(what, sizeof what, "controls: %s above its range gives %g", f.name, static_cast<double>(f.hi));
        check(same(a, b), what);
        a.*f.member = f.lo - 0.5f;
        b.*f.member = f.lo;
        std::snprintf(what, sizeof what, "controls: %s below its range gives %g", f.name, static_cast<double>(f.lo));
        check(same(a, b), what);
        if (!f.checkDefault)
            continue;
        const pulsar::Controls defaults;
        b = base;
        b.*f.member = defaults.*f.member;
        for (float bad : { nan, inf, -inf }) {
            a = base;
            a.*f.member = bad;
            std::snprintf(what, sizeof what, "controls: %s %g gives the default value", f.name,
                          static_cast<double>(bad));
            check(same(a, b), what);
        }
    }

    // energy: a NaN or infinite value gives 0, so the output is silent.
    pulsar::Controls zeroEnergy = base;
    zeroEnergy.energy = 0.f;
    for (float bad : { nan, inf, -inf }) {
        pulsar::Controls badEnergy = base;
        badEnergy.energy = bad;
        char what[96];
        std::snprintf(what, sizeof what, "controls: energy %g gives 0", static_cast<double>(bad));
        check(same(badEnergy, zeroEnergy), what);
    }
    const Stereo silent = runCore(constant(zeroEnergy), 64, 200, 3);
    bool allZero = true;
    for (float v : silent.left)
        allZero = allZero && v == 0.f;
    for (float v : silent.right)
        allZero = allZero && v == 0.f;
    check(allZero, "controls: energy 0 gives silence");

    // freq: a NaN or infinite value keeps the last valid value; before the
    // first valid value it is 440 Hz.
    const Schedule withNan = [&](int b) {
        pulsar::Controls c = base;
        c.freq = b < 20 ? 300.f : b % 2 ? nan : inf;
        return c;
    };
    pulsar::Controls at300 = base;
    at300.freq = 300.f;
    Stereo x = runCore(withNan, 64, 200, 3), y = runCore(constant(at300), 64, 200, 3);
    check(x.left == y.left && x.right == y.right, "controls: a NaN freq keeps the last valid value");
    pulsar::Controls nanFreq = base, at440 = base;
    nanFreq.freq = nan;
    at440.freq = 440.f;
    check(same(nanFreq, at440), "controls: a NaN freq at the start gives 440 Hz");
}

} // namespace

int main() {
    testModel();
    testEdges();
    testWobble();
    testLfoRate();
    testDetune();
    testJitter();
    testWidth();
    testControlValues();
    std::printf("%s\n", failures ? "pulsar_model_test: FAIL" : "pulsar_model_test: OK");
    return failures ? 1 : 0;
}

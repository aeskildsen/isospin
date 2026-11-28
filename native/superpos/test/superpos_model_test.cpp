// Copyright (C) 2026 Anders Eskildsen
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Tests of the grain engine of SuperPos with the file source, against a model.
//
// The model in this file calculates the output from the description in
// superpos_core.h: the trigger as Impulse, the interval of a trigger, the
// chance of a trigger, the random values of a grain, the window of each grain
// from std::sin and the level control. The model uses superpos::Random and the
// helpers of superpos_math.h (superpos_math_test checks them). The core must
// give the output of the model, the same grain counts, and the same random
// values for the last grain, for many controls, block sizes, sample rates and
// buffers, and for controls that are out of range, NaN or infinite.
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

#include "superpos_core.h"
#include "superpos_math.h"

namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

// Clips to [0, 1]. NaN gives `otherwise`.
float clip01(float x, float otherwise) {
    if (x != x)
        return otherwise;
    return x < 0.f ? 0.f : (x > 1.f ? 1.f : x);
}

float finiteOr0(float x) { return std::isfinite(x) ? x : 0.f; }

// The model of the engine. With `live` false, the source is the file source
// (a read pointer). With `live` true, it is the live source (a circular
// record buffer).
class Model {
public:
    struct Grain {
        double phase, rate, length;
        int counter; // samples that are still to play
        long played = 0; // samples that were played
        float pan1, pan2, texture;
        bool fading = false;
        float fade = 1.f, fadeStep = 0.f;
        int fadeFrom = 0;
    };

    Model(const std::vector<float>& data, double bufferRate, double sampleRate, int maxGrains, int blockSize,
          bool live)
        : mData(data), mBufferRate(bufferRate), mSampleRate(sampleRate), mMaxGrains(maxGrains), mLive(live),
          mBlockSize(std::max(1, blockSize)) {
        mFrames = static_cast<uint32_t>(data.size());
        mSlopeFactor = 1. / std::max(1, blockSize);
        mMaxGrainSamples = std::min(1073741824., std::max(4., 10. * sampleRate));
        mGainCoef = 1. - std::exp(-(1. / sampleRate) / 0.00311);
    }

    superpos::Random random;
    float pointerRate = 1.f;
    long started = 0, dropped = 0, faded = 0;
    superpos::GrainStart lastStart {};
    uint32_t head = 0;

    int active() const { return static_cast<int>(mGrains.size()); }

    // The buffer of the next block has `frames` frames. `id` tells the
    // memory of the buffer: another id is another buffer. A buffer that is
    // not `usable` (no data, two channels or no frames) gives no grains.
    void setBuffer(uint32_t frames, int id, bool usable = true) {
        mFrames = frames;
        mId = id;
        mUsable = usable && frames > 0;
    }

    // The live source: the input, the freeze and position controls.
    void setInput(const float* in, int inStep, bool record, float freeze, float position) {
        mIn = in;
        mInStep = inStep;
        mRecord = record;
        mFrozen = freeze >= 0.5f;
        mPosition = static_cast<double>(clip01(position, 0.f));
    }

    const std::vector<float>& data() const { return mData; }

    // The constructor sample: the grain that it starts stays, and the
    // trigger and the source do not move on.
    void prime(const superpos::Controls& c, float* left, float* right) { run(c, left, right, 1, false); }

    void process(const superpos::Controls& c, float* left, float* right, int n) { run(c, left, right, n, true); }

private:
    void run(const superpos::Controls& c, float* left, float* right, int n, bool keep) {
        if (n <= 0)
            return;
        const double sampleDur = 1. / mSampleRate;
        const double frames = static_cast<double>(mFrames);
        const float framesRecip = mFrames > 0 ? 1.f / static_cast<float>(mFrames) : 0.f;
        double rate = static_cast<double>(pointerRate * static_cast<float>(mBufferRate * sampleDur));
        if (!std::isfinite(rate))
            rate = 0.;
        double work = mPointer;
        if (mLive)
            liveBegin(n);

        std::fill(left, left + n, 0.f);
        std::fill(right, right + n, 0.f);
        // A grain that has ended leaves at the start of the next block. With
        // a buffer that is not usable, the grains only count down.
        long played = 0;
        for (size_t i = 0; i < mGrains.size();) {
            Grain& g = mGrains[i];
            if (!mUsable)
                g.counter -= n;
            if (g.counter <= 0) {
                mGrains.erase(mGrains.begin() + static_cast<long>(i));
                continue;
            }
            if (mUsable)
                played += play(g, left, right, std::min(g.counter, n));
            ++i;
        }

        const float trigFreq = c.overlap / c.grainDur;
        double inc = static_cast<double>(trigFreq * static_cast<float>(sampleDur));
        if (!std::isfinite(inc))
            inc = 0.;
        if (!mTrigIncSet) {
            mTrigInc = inc;
            mTrigIncSet = true;
        }
        double prevInc = mTrigInc;
        const double incSlope = (inc - prevInc) * mSlopeFactor;
        double trigPhase = mTrigPhase;
        const float regularity = clip01(c.regularity, 0.f);
        const float probability = clip01(c.probability, 0.f);
        const superpos::Random randomBefore = random;
        const double scaleBefore = mTrigScale;

        for (int i = 0; i < n; ++i) {
            float trig = superpos::detail::wrapTrigger(prevInc, trigPhase);
            if (trig > 0.f) {
                mTrigScale = intervalScale(regularity);
                if (probability < 1.f && !(random.uniform() < static_cast<double>(probability)))
                    trig = 0.f;
            }
            prevInc += incSlope;
            trigPhase += prevInc * mTrigScale;

            // The pointer: the phase of the sample, then it moves on.
            float pos = 0.f;
            double grainPointer = 0.;
            if (!mLive) {
                work = superpos::detail::wrap(work, 0., frames);
                pos = static_cast<float>(work) * framesRecip;
                grainPointer = work;
                work += rate;
            }

            if (trig > 0.f && mPrevTrig <= 0.f)
                played += startGrain(c, left, right, i, n, pos, grainPointer, i);
            mPrevTrig = trig;
        }

        if (!(c.normalize < 0.5f))
            applyLevel(left, right, n, played, keep);

        mTrigInc = inc;
        if (keep) {
            mPointer = work;
            mTrigPhase = trigPhase;
            if (mLive) {
                head = mHeadEnd;
                mWasFrozen = mFrozen;
                mLastId = mId;
                mLastFrames = mUsable ? mFrames : 0;
            }
        } else {
            random = randomBefore;
            mTrigScale = scaleBefore;
        }
    }

    // The start of a block of the live source: the limits, the recording.
    void liveBegin(int n) {
        const uint32_t frames = mUsable ? mFrames : 0;
        mLimitsChanged = mFrozen != mWasFrozen || frames != mLastFrames || mId != mLastId;
        if (frames == 0) {
            mHeadStart = mHeadEnd = 0;
            return;
        }
        mHeadStart = head % mFrames;
        mHeadEnd = mHeadStart;
        if (!mFrozen && mRecord && mIn) {
            uint32_t h = mHeadStart;
            for (int i = 0; i < n; ++i) {
                mData[h] = mIn[i * mInStep];
                h = (h + 1) % mFrames;
            }
            mHeadEnd = h;
        }
        if (mLimitsChanged)
            limitGrains();
    }


    // The number of samples that a grain can play before it leaves the
    // limits of a distance behind the head of [2, frames - 2 - block size].
    double samplesBeforeCross(double phase, double rate) const {
        const double frames = static_cast<double>(mFrames);
        const double lo = 2., hi = frames - 2. - mBlockSize;
        const double distance = superpos::detail::wrap(static_cast<double>(mHeadStart) - phase, 0., frames);
        if (!(distance >= lo && distance <= hi))
            return 0.;
        const double speed = (mFrozen ? 0. : 1.) - rate;
        if (speed > 0.)
            return (hi - distance) / speed;
        if (speed < 0.)
            return (lo - distance) / speed;
        return HUGE_VAL;
    }

    // A grain that would reach a limit plays on, and ends before it with a
    // linear fade-out over its last 5 ms (or all that it has).
    void limitGrains() {
        if (!mUsable)
            return;
        const double fadeSamples = std::max(1., std::round(0.005 * mSampleRate));
        for (Grain& g : mGrains) {
            if (g.counter <= 0)
                continue;
            const double before = samplesBeforeCross(g.phase, g.rate);
            if (!(before < g.counter))
                continue;
            const int remaining = static_cast<int>(std::floor(before));
            ++faded;
            if (remaining < 1) {
                g.counter = 0;
                continue;
            }
            const int length = static_cast<int>(std::min(fadeSamples, static_cast<double>(remaining)));
            if (!g.fading) {
                g.fading = true;
                g.fade = 1.f;
            }
            g.counter = remaining;
            g.fadeFrom = length;
            g.fadeStep = g.fade / static_cast<float>(length);
        }
    }

    // The start phase of a grain of the live source, or NaN.
    double livePlace(bool scattered, double scatterFrames, double rate, double length, int tick) const {
        const double frames = static_cast<double>(mFrames);
        const double headSpeed = mFrozen ? 0. : 1.;
        const double headNow = static_cast<double>(mHeadStart) + (mFrozen ? 0. : static_cast<double>(tick));
        const double drift = (headSpeed - rate) * length;
        const double lo = 2. - std::min(0., drift);
        const double hi = frames - 2. - mBlockSize - std::max(0., drift);
        if (!(lo <= hi))
            return std::nan("");
        double distance = mPosition * frames;
        if (scattered)
            distance += scatterFrames;
        distance = std::min(std::max(distance, lo), hi);
        return superpos::detail::wrap(headNow - distance, 0., frames);
    }

    double intervalScale(float regularity) {
        if (regularity <= 0.f)
            return 1.;
        const double e = -std::log(1. - random.uniform());
        const double r = static_cast<double>(regularity);
        return 1. / std::max(1e-4, (1. - r) + r * e);
    }

    // Plays `count` samples of a grain into left and right, and returns count.
    long play(Grain& g, float* left, float* right, int count) {
        const double frames = static_cast<double>(mFrames);
        float fade = g.fade;
        for (int j = 0; j < count; ++j) {
            // The position in the buffer, with a wrap at the end.
            double p = std::fmod(g.phase, frames);
            if (p < 0.)
                p += frames;
            if (p >= frames)
                p = 0.;
            const size_t i0 = static_cast<size_t>(p);
            const size_t i1 = (i0 + 1) % mFrames;
            const float frac = static_cast<float>(p - static_cast<double>(i0));
            const float b = mData[i0], c = mData[i1];
            const double t = static_cast<double>(g.played + 1) / g.length;
            const double s = std::sin(kPi * t);
            const float hann = static_cast<float>(s * s);
            const double tri = 2. * t;
            const float x = std::max(0.f, static_cast<float>(tri < 1. ? tri : 2. - tri));
            float w;
            if (g.texture < 0.5f)
                w = std::min(1.f, x * (0.5f / (g.texture + 0.01f)));
            else if (g.texture >= 1.f)
                w = hann;
            else
                w = x + (g.texture - 0.5f) * 2.f * (hann - x);
            if (g.fading) {
                if (g.counter - j <= g.fadeFrom)
                    fade = std::max(0.f, fade - g.fadeStep);
                w *= fade;
            }
            const float value = w * (b + frac * (c - b));
            left[j] += value * g.pan1;
            right[j] += value * g.pan2;
            // The grain keeps the wrapped position, so that a buffer that
            // changes its length does not change it again later.
            g.phase = p + g.rate;
            ++g.played;
        }
        g.fade = fade;
        g.counter -= count;
        return count;
    }

    long startGrain(const superpos::Controls& c, float* left, float* right, int offset, int n, float pos,
                    double grainPointer, int tick) {
        const double frames = static_cast<double>(mFrames);
        if (!mUsable)
            return 0;
        if (active() >= mMaxGrains) {
            ++dropped;
            return 0;
        }
        superpos::GrainStart start {};
        const float detuneStep = std::fabs(finiteOr0(c.detuneStep));
        if (detuneStep > 0.f)
            start.detune = static_cast<float>(random.uniform() * 2. - 1.) * detuneStep;
        const float scatter = finiteOr0(c.scatter);
        if (scatter != 0.f)
            start.scatter = random.uniform() * static_cast<double>(scatter) * mSampleRate;
        const float spread = clip01(c.stereoSpread, 0.f);
        float pan = finiteOr0(c.pan);
        if (spread > 0.f)
            pan = static_cast<float>(static_cast<double>(pan - spread) + random.uniform() * 2. * static_cast<double>(spread));
        start.pan = superpos::detail::fold(pan, -1.f, 1.f);

        float ratio = std::pow(2.f, c.transpose / 12.f);
        if (start.detune != 0.f)
            ratio *= std::pow(2.f, start.detune / 12.f);
        // The live source records at the server rate: no buffer rate.
        const float bufRateScale =
            mLive ? 1.f : static_cast<float>(static_cast<double>(static_cast<float>(mBufferRate)) * (1. / mSampleRate));
        const float rate32 = ratio * bufRateScale;
        const double rate = static_cast<double>(rate32);
        double length = static_cast<double>(c.grainDur) * mSampleRate;
        length = length > 4. ? length : 4.;
        length = length < mMaxGrainSamples ? length : mMaxGrainSamples;

        double phase;
        if (mLive) {
            phase = livePlace(scatter != 0.f, start.scatter, rate, length, tick);
        } else {
            float p = pos;
            if (scatter != 0.f)
                p = static_cast<float>(superpos::detail::wrap((grainPointer + start.scatter) / frames, 0., 1.));
            phase = static_cast<double>(p * static_cast<float>(frames));
        }
        if (!std::isfinite(phase) || !std::isfinite(rate))
            return 0;

        Grain g {};
        g.phase = phase;
        g.rate = rate;
        g.length = length;
        g.counter = static_cast<int>(length);
        const float angle = std::min(std::max(start.pan * 0.5f + 0.5f, 0.f), 1.f) * (static_cast<float>(kPi) * 0.5f);
        g.pan1 = std::cos(angle);
        g.pan2 = std::sin(angle);
        g.texture = clip01(c.texture, 1.f);
        ++started;
        lastStart = start;
        const int count = std::min(g.counter, n - offset);
        const long result = play(g, left + offset, right + offset, count);
        if (g.counter > 0)
            mGrains.push_back(g);
        return result;
    }

    // The mean number of grains in each sample, smoothed (rise 0.434 ms, fall
    // 4.48 ms); the gain follows its target with a time constant of 3.11 ms.
    void applyLevel(float* left, float* right, int n, long played, bool keep) {
        const double target = static_cast<double>(played) / n;
        const double seconds = target > mCount ? 0.000434 : 0.00448;
        const double count = mCount + (1. - std::exp(-n * (1. / mSampleRate) / seconds)) * (target - mCount);
        const double gainTarget = 1. / std::sqrt(std::max(1., count));
        double gain = mGain;
        for (int i = 0; i < n; ++i) {
            gain += mGainCoef * (gainTarget - gain);
            left[i] = static_cast<float>(static_cast<double>(left[i]) * gain);
            right[i] = static_cast<float>(static_cast<double>(right[i]) * gain);
        }
        if (keep) {
            mCount = count;
            mGain = gain;
        }
    }

    std::vector<float> mData;
    double mBufferRate, mSampleRate;
    int mMaxGrains;
    bool mLive;
    int mBlockSize;
    uint32_t mFrames = 0;
    bool mUsable = true;
    double mSlopeFactor = 0., mMaxGrainSamples = 0., mGainCoef = 0.;
    std::vector<Grain> mGrains;
    double mPointer = 0.;
    double mTrigPhase = 1., mTrigInc = 0., mTrigScale = 1.;
    bool mTrigIncSet = false;
    float mPrevTrig = 0.f;
    double mCount = 0., mGain = 1.;
    // The live source.
    const float* mIn = nullptr;
    int mInStep = 0;
    bool mRecord = true, mFrozen = false, mWasFrozen = false, mLimitsChanged = false;
    double mPosition = 0.;
    int mId = 0, mLastId = 0;
    uint32_t mLastFrames = 0, mHeadStart = 0, mHeadEnd = 0;
};

using Schedule = std::function<superpos::Controls(int block)>;

// What the buffer view of a block is. A view that is not usable gives no
// grains: no data, two channels, or no frames.
enum ViewMode { kUsable = 0, kNoData = 1, kTwoChannels = 2, kNoFrames = 3 };
using ViewSchedule = std::function<int(int block)>;

superpos::BufferView makeView(int mode, const float* data, uint32_t frames, double rate) {
    switch (mode) {
    case kNoData:
        return { nullptr, frames, 1, rate };
    case kTwoChannels:
        return { data, frames, 2, rate };
    case kNoFrames:
        return { data, 0, 1, rate };
    default:
        return { data, frames, 1, rate };
    }
}

struct Scenario {
    const char* name;
    Schedule controls;
    double seconds = 1.5;
    double sampleRate = 48000.;
    double bufferRate = 48000.;
    uint32_t frames = 20011;
    int maxGrains = 64;
    int initBlock = 64;
    std::vector<int> blocks { 64 };
    float pointerRate = 1.f;
    float pointerRate2 = kNaN; // from the middle of the run, if not NaN
    uint32_t seed = 1;
    ViewSchedule view = nullptr; // null: always usable
};

// A buffer that is not smooth: two sines and noise, so that a position that
// is wrong by a fraction of a frame changes the output.
std::vector<float> testData(uint32_t frames) {
    std::vector<float> data(frames);
    superpos::Random r;
    r.seed(31, 37, 41);
    for (uint32_t i = 0; i < frames; ++i)
        data[i] = static_cast<float>(0.5 * std::sin(0.05 * i) + 0.3 * std::sin(0.31 * i + 1.) +
                                     0.2 * (r.uniform() * 2. - 1.));
    return data;
}

// Runs the core and the model side by side. Returns the largest difference.
double runScenario(const Scenario& s, bool quiet = false) {
    const std::vector<float> data = testData(s.frames);
    superpos::BufferView buf { data.data(), s.frames, 1, s.bufferRate };
    std::vector<superpos::Grain> pool(static_cast<size_t>(s.maxGrains));
    superpos::Core core;
    core.init(pool.data(), s.maxGrains, s.sampleRate, s.initBlock);
    core.seed(s.seed, s.seed * 7u + 11u, s.seed * 13u + 17u);
    core.source().setPointerRate(s.pointerRate);
    Model model(data, s.bufferRate, s.sampleRate, s.maxGrains, s.initBlock, false);
    model.random.seed(s.seed, s.seed * 7u + 11u, s.seed * 13u + 17u);
    model.pointerRate = s.pointerRate;

    std::vector<float> l1(512), r1(512), l2(512), r2(512);
    double worst = 0.;
    bool counts = true, starts = true, finite = true;
    auto compare = [&](int n) {
        for (int i = 0; i < n; ++i) {
            worst = std::fmax(worst, std::fabs(static_cast<double>(l1[i]) - l2[i]));
            worst = std::fmax(worst, std::fabs(static_cast<double>(r1[i]) - r2[i]));
            finite = finite && std::isfinite(l1[i]) && std::isfinite(r1[i]);
        }
        counts = counts && core.activeGrains() == model.active() && core.startedGrains() == model.started
                 && core.droppedGrains() == model.dropped;
        starts = starts && core.lastStart().detune == model.lastStart.detune
                 && core.lastStart().scatter == model.lastStart.scatter && core.lastStart().pan == model.lastStart.pan;
    };
    superpos::Controls c = s.controls(0);
    core.prime(buf, c, l1.data(), r1.data());
    model.prime(c, l2.data(), r2.data());
    compare(1);
    const long total = static_cast<long>(s.seconds * s.sampleRate);
    long done = 0;
    int b = 0;
    while (done < total) {
        const int n = s.blocks[static_cast<size_t>(b) % s.blocks.size()];
        c = s.controls(b);
        if (!std::isnan(s.pointerRate2) && done * 2 >= total) {
            core.source().setPointerRate(s.pointerRate2);
            model.pointerRate = s.pointerRate2;
        }
        const int mode = s.view ? s.view(b) : kUsable;
        buf = makeView(mode, data.data(), s.frames, s.bufferRate);
        model.setBuffer(buf.frames, 0, mode == kUsable);
        core.process(buf, c, l1.data(), r1.data(), n);
        model.process(c, l2.data(), r2.data(), n);
        compare(n);
        // A block of no samples changes nothing.
        if (b % 5 == 0) {
            core.process(buf, c, l1.data(), r1.data(), 0);
            core.process(buf, c, l1.data(), r1.data(), -3);
        }
        done += n;
        ++b;
    }
    if (!quiet)
        std::printf("model: %-34s %5ld grains, %4ld dropped, largest difference %.2e\n", s.name, core.startedGrains(),
                core.droppedGrains(), worst);
    check(worst < 1e-5, s.name);
    check(finite, "the output is finite");
    check(counts, "the counts of active, started and dropped grains are those of the model");
    check(starts, "the random values of the last grain are those of the model");
    if (!quiet)
        check(core.startedGrains() > 0, "the cloud starts grains");
    return worst;
}

// One block of the live source: what the UGen gives to the engine.
struct LiveBlock {
    int n = 64;
    float freeze = 0.f;
    float position = 0.5f;
    uint32_t frames = 4800; // frames of the buffer, at most the memory
    int memory = 0; // 0 or 1: the buffer memory
    int inStep = 1; // 0: one input value for the block
    bool record = true; // false: no memory to write
    int mode = kUsable; // the view of the buffer
};

struct LiveScenario {
    const char* name;
    std::function<superpos::Controls(int block)> controls;
    std::function<LiveBlock(int block)> blocks;
    double seconds = 3.;
    int maxGrains = 64;
    int initBlock = 64;
    uint32_t memoryFrames = 4800;
    uint32_t seed = 21;
    double sampleRate = 48000.;
};

// Runs the live engine and the model side by side. The input is noise, so
// that a read at a wrong place changes the output.
double runLive(const LiveScenario& s, bool quiet = false) {
    std::vector<float> memory[2] = { std::vector<float>(s.memoryFrames, 0.f), std::vector<float>(s.memoryFrames, 0.f) };
    std::vector<superpos::Grain> pool(static_cast<size_t>(s.maxGrains));
    superpos::LiveCore core;
    core.init(pool.data(), s.maxGrains, s.sampleRate, s.initBlock);
    core.seed(s.seed, s.seed + 1u, s.seed + 2u);
    Model model(std::vector<float>(s.memoryFrames, 0.f), s.sampleRate, s.sampleRate, s.maxGrains, s.initBlock, true);
    model.random.seed(s.seed, s.seed + 1u, s.seed + 2u);

    superpos::Random noise;
    noise.seed(5, 6, 7);
    std::vector<float> in(1024), l1(1024), r1(1024), l2(1024), r2(1024);
    double worst = 0.;
    bool counts = true, starts = true, heads = true, finite = true, same = true;
    auto compare = [&](int n) {
        for (int i = 0; i < n; ++i) {
            worst = std::fmax(worst, std::fabs(static_cast<double>(l1[i]) - l2[i]));
            worst = std::fmax(worst, std::fabs(static_cast<double>(r1[i]) - r2[i]));
            finite = finite && std::isfinite(l1[i]) && std::isfinite(r1[i]);
        }
        counts = counts && core.activeGrains() == model.active() && core.startedGrains() == model.started
                 && core.droppedGrains() == model.dropped && core.fadedGrains() == model.faded;
        starts = starts && core.lastStart().detune == model.lastStart.detune
                 && core.lastStart().scatter == model.lastStart.scatter && core.lastStart().pan == model.lastStart.pan;
        heads = heads && core.source().head() == model.head;
    };
    int current = 0;
    auto fill = [&](const LiveBlock& lb) {
        for (int i = 0; i < lb.n; ++i)
            in[static_cast<size_t>(i)] = static_cast<float>(noise.uniform() * 2. - 1.);
        // Another memory holds the same content as the one before.
        if (lb.memory != current) {
            memory[lb.memory] = memory[current];
            current = lb.memory;
        }
    };
    auto setInputs = [&](const LiveBlock& lb) {
        float* data = lb.record ? memory[current].data() : nullptr;
        core.source().setInput(in.data(), lb.inStep, data, lb.freeze, lb.position);
        model.setInput(in.data(), lb.inStep, lb.record, lb.freeze, lb.position);
        model.setBuffer(lb.frames, lb.memory, lb.mode == kUsable);
    };
    LiveBlock lb = s.blocks(0);
    lb.n = 1;
    fill(lb);
    setInputs(lb);
    superpos::Controls c = s.controls(0);
    superpos::BufferView view = makeView(lb.mode, memory[current].data(), lb.frames, s.sampleRate);
    core.prime(view, c, l1.data(), r1.data());
    model.prime(c, l2.data(), r2.data());
    compare(1);
    const long total = static_cast<long>(s.seconds * s.sampleRate);
    long done = 0;
    int b = 0;
    while (done < total) {
        lb = s.blocks(b);
        fill(lb);
        setInputs(lb);
        view = makeView(lb.mode, memory[current].data(), lb.frames, s.sampleRate);
        c = s.controls(b);
        core.process(view, c, l1.data(), r1.data(), lb.n);
        model.process(c, l2.data(), r2.data(), lb.n);
        compare(lb.n);
        // The memory of the model and the core hold the same frames.
        same = same && std::equal(memory[current].begin(), memory[current].end(), model.data().begin());
        done += lb.n;
        ++b;
    }
    if (!quiet)
        std::printf("model: %-34s %5ld grains, %4ld dropped, %3ld faded, largest difference %.2e\n", s.name,
                    core.startedGrains(), core.droppedGrains(), core.fadedGrains(), worst);
    check(worst < 1e-5, s.name);
    check(finite, "live: the output is finite");
    check(counts, "live: the counts of grains are those of the model");
    check(starts, "live: the random values of the last grain are those of the model");
    check(heads, "live: the record head is that of the model");
    check(same, "live: the recorded buffer is that of the model");
    return worst;
}

superpos::Controls liveBase() {
    superpos::Controls c { 0.02f, 4.f, 0.f };
    c.detuneStep = 3.f;
    c.scatter = 0.03f;
    c.stereoSpread = 0.5f;
    return c;
}

void testLive() {
    const auto steady = [](int) { return LiveBlock {}; };
    runLive({ "live: steady", [](int) { return liveBase(); }, steady });

    runLive({ "live: normalize off, texture", [](int b) {
                 superpos::Controls c = liveBase();
                 c.normalize = 0.f;
                 c.texture = (b % 4) * 0.3f;
                 c.regularity = 0.5f;
                 return c;
             }, [](int b) {
                 LiveBlock lb;
                 lb.position = static_cast<float>(b % 11) / 10.f;
                 return lb;
             } });

    // Freeze goes on and off while grains play; short and long grains, grains
    // that read at the rate of the head and faster.
    for (float grainDur : { 0.05f, 0.5f })
        for (float transpose : { 0.f, 12.f, -7.f })
            runLive({ "live: freeze toggles", [=](int) {
                         superpos::Controls c { grainDur, 1.5f, transpose };
                         c.scatter = 0.05f;
                         return c;
                     }, [](int b) {
                         LiveBlock lb;
                         lb.freeze = ((b / 90) % 2) ? 1.f : 0.f;
                         lb.position = (b % 3) * 0.4f;
                         return lb;
                     }, 5.0 }, true);
    runLive({ "live: freeze toggles", [](int) { return superpos::Controls { 0.3f, 3.f, 0.f }; },
              [](int b) {
                  LiveBlock lb;
                  lb.freeze = ((b / 50) % 2) ? 1.f : 0.f;
                  lb.position = 0.02f;
                  return lb;
              }, 5.0 });

    // The buffer changes: its length, and its memory.
    runLive({ "live: buffer length changes", [](int) { return superpos::Controls { 0.1f, 3.f, 0.f }; },
              [](int b) {
                  LiveBlock lb;
                  const uint32_t lengths[] = { 4800, 2400, 3000, 4800, 1000, 4000 };
                  lb.frames = lengths[(b / 100) % 6];
                  lb.position = 0.7f;
                  return lb;
              }, 6.0 });
    runLive({ "live: long grains, buffer changes", [](int) { return superpos::Controls { 0.3f, 2.f, 0.f }; },
              [](int b) {
                  LiveBlock lb;
                  const uint32_t lengths[] = { 4800, 1500, 4000, 900, 4800, 2000 };
                  lb.frames = lengths[(b / 25) % 6];
                  lb.position = 0.6f;
                  return lb;
              }, 8.0 });
    runLive({ "live: buffer memory changes", [](int) { return superpos::Controls { 0.1f, 3.f, 0.f }; },
              [](int b) {
                  LiveBlock lb;
                  lb.memory = (b / 60) % 2;
                  lb.position = 0.3f;
                  return lb;
              }, 4.0 });

    // Block sizes other than the one at init; an input that is one value.
    runLive({ "live: block sizes, constant input", [](int) { return liveBase(); }, [](int b) {
                 LiveBlock lb;
                 const int sizes[] = { 1, 7, 64, 200, 33, 512 };
                 lb.n = sizes[b % 6];
                 lb.inStep = (b % 4 == 3) ? 0 : 1;
                 lb.position = 0.9f;
                 return lb;
             } });

    // A small buffer: a grain at a high rate does not fit, a grain at the
    // rate of the head does. In a buffer of 700 frames, grains of 480
    // samples fit at rates 2 and 0.5.
    for (uint32_t frames : { 300u, 700u })
      for (float transpose : { 12.f, 0.f, -12.f })
        runLive({ "live: small buffer", [=](int) {
                     superpos::Controls c { 0.01f, 1.f, transpose };
                     c.scatter = 0.002f;
                     return c;
                 }, [=](int) {
                     LiveBlock lb;
                     lb.frames = frames;
                     lb.position = 0.5f;
                     return lb;
                 }, 1.0, 64, 64, 4800 });

    // Controls out of range, and no memory to write.
    runLive({ "live: position out of range, NaN", [](int) { return liveBase(); }, [](int b) {
                 LiveBlock lb;
                 const float positions[] = { -1.f, 2.f, kNaN, kInf, 0.f, 1.f };
                 lb.position = positions[(b / 20) % 6];
                 lb.freeze = (b / 30) % 5 == 4 ? kNaN : 0.f;
                 return lb;
             } });
    runLive({ "live: no memory to write", [](int) { return liveBase(); }, [](int b) {
                 LiveBlock lb;
                 lb.record = (b / 50) % 2 == 0;
                 return lb;
             } });

    // Edge cases of the limits. The sample rate is 1024 Hz, so that all
    // values are exact in float and double: a buffer of 2048 frames, grains of
    // 512 samples at rate 0.5, one grain at a time. The first block has one
    // sample, and the freeze goes on in the second block. At that time, the
    // grain of the constructor sample has 510 samples left, and it is
    // `position` times 2048 frames behind the head. The freeze makes it
    // move towards the head by 0.5 frames in each sample.
    //   257 frames: the grain reaches the limit in exactly the samples that
    //   it has left, so it plays on, with no fade.
    //   2.5 frames: it reaches the limit after 1 sample, and plays this one.
    for (float position : { 257.f / 2048.f, 5.f / 4096.f })
        runLive({ "live: grain reaches the limit as it ends", [](int) {
                     superpos::Controls c { 0.5f, 0.5f, -12.f };
                     c.normalize = 0.f;
                     return c;
                 }, [=](int b) {
                     LiveBlock lb;
                     lb.n = b == 0 ? 1 : 64;
                     lb.frames = 2048;
                     lb.freeze = b >= 1 ? 1.f : 0.f;
                     lb.position = position;
                     return lb;
                 }, 1.5, 64, 64, 2048, 21, 1024. });

    // A grain at the rate of the head and at the limit stays there. When the
    // buffer memory changes, the grain stays at 2 frames from the head: it
    // is at the limit, not outside it.
    runLive({ "live: grain at the limit, memory changes", [](int) {
                 superpos::Controls c { 0.5f, 2.f, 0.f };
                 c.normalize = 0.f;
                 return c;
             }, [](int b) {
                 LiveBlock lb;
                 lb.position = 0.f;
                 lb.memory = b >= 190 ? (b / 40) % 2 : 0;
                 return lb;
             }, 4.0 });

    // A buffer where the lowest and the highest distance are the same: 4
    // frames more than a block. A grain at the rate of the head fits.
    runLive({ "live: no room to spare", [](int) { return superpos::Controls { 0.01f, 2.f, 0.f }; }, [](int) {
                 LiveBlock lb;
                 lb.frames = 68;
                 return lb;
             }, 1.0 });

    // Grains that read at the edge of the buffer while nothing changes: none
    // is cut.
    for (float position : { 0.f, 1.f })
        for (float transpose : { 7.f, -5.f, 12.f, -12.f })
            runLive({ "live: steady, grains at the limits", [=](int) {
                         superpos::Controls c { 0.25f, 0.5f, transpose };
                         c.normalize = 0.f;
                         return c;
                     }, [=](int) {
                         LiveBlock lb;
                         lb.frames = 48000;
                         lb.position = position;
                         return lb;
                     }, 1.2, 64, 64, 48000 }, true);

    // A freeze value of exactly 0.5 freezes.
    runLive({ "live: freeze 0.5", [](int) { return liveBase(); }, [](int b) {
                 LiveBlock lb;
                 const float values[] = { 0.f, 0.5f, 0.49f, 1.f, 0.5f };
                 lb.freeze = values[(b / 60) % 5];
                 return lb;
             } });

    // A buffer that cannot make grains for a while.
    runLive({ "live: unusable buffer for a while", [](int) {
                 superpos::Controls c = liveBase();
                 c.grainDur = 0.2f;
                 return c;
             }, [](int b) {
                 LiveBlock lb;
                 if (b >= 150 && b < 190)
                     lb.mode = kNoData;
                 else if (b >= 400 && b < 440)
                     lb.mode = kTwoChannels;
                 else if (b >= 700 && b < 710)
                     lb.mode = kNoFrames;
                 return lb;
             }, 3.0 });

    // A small pool, and the block size of init other than 64.
    runLive({ "live: small pool", [](int) { return superpos::Controls { 0.2f, 30.f, 0.f }; }, steady, 2.0, 6, 200 });

    // The extremes of the engine controls with the live source.
    const float values[] = { kNaN, kInf, -kInf, -1.f, 0.f, 2.f, 1e30f };
    for (int field = 0; field < 11; ++field)
        for (float v : values)
            runLive({ "live: extreme control", [=](int) {
                         superpos::Controls c = liveBase();
                         float* f[] = { &c.grainDur, &c.overlap, &c.transpose, &c.regularity, &c.probability,
                                        &c.texture, &c.detuneStep, &c.scatter, &c.pan, &c.stereoSpread, &c.normalize };
                         *f[field] = v;
                         return c;
                     }, steady, 0.3 }, true);
}

superpos::Controls base() { return superpos::Controls { 0.025f, 5.f, 0.f }; }

void testScenarios() {
    runScenario({ "defaults", [](int) { return base(); } });

    runScenario({ "normalize off, hann", [](int) {
                     superpos::Controls c = base();
                     c.normalize = 0.f;
                     return c;
                 } });

    runScenario({ "busy cloud", [](int) {
                     superpos::Controls c { 0.04f, 12.f, 3.f };
                     c.regularity = 0.6f;
                     c.probability = 0.7f;
                     c.texture = 0.3f;
                     c.detuneStep = 2.f;
                     c.scatter = 0.03f;
                     c.pan = 0.3f;
                     c.stereoSpread = 0.8f;
                     return c;
                 }, 2.0, 48000., 48000., 20011, 64, 64, { 64 }, 0.7f });

    // The texture from 0 to 1 in steps, and a texture that is out of range or
    // NaN.
    const float textures[] = { 0.f, 0.1f, 0.25f, 0.49f, 0.5f, 0.51f, 0.75f, 0.99f, 1.f, 1.5f, -0.5f, kNaN, kInf };
    runScenario({ "textures", [&](int b) {
                     superpos::Controls c { 0.02f, 20.f, 0.f };
                     c.texture = textures[(b / 40) % 13];
                     return c;
                 }, 3.0, 48000., 48000., 20011, 64, 64, { 64 }, 0.3f });

    runScenario({ "regularity 1, pan folds", [](int) {
                     superpos::Controls c { 0.03f, 8.f, -5.f };
                     c.regularity = 1.f;
                     c.pan = 0.9f;
                     c.stereoSpread = 1.f;
                     c.detuneStep = 0.5f;
                     return c;
                 }, 3.0 });

    runScenario({ "small pool drops grains", [](int) {
                     superpos::Controls c { 0.1f, 40.f, 0.f };
                     c.regularity = 0.5f;
                     return c;
                 }, 2.0, 48000., 48000., 20011, 5 });

    // Block sizes other than the one at init, and controls that change in
    // each block: the trigger rate moves over the block.
    runScenario({ "block sizes, changing controls", [](int b) {
                     superpos::Controls c { (b % 2) ? 0.01f : 0.05f, (b % 3) ? 4.f : 15.f, static_cast<float>(b % 7) };
                     c.pan = (b % 4) * 0.5f - 0.75f;
                     c.regularity = (b % 5) * 0.25f;
                     c.stereoSpread = (b % 3) * 0.3f;
                     c.scatter = (b % 2) ? 0.f : 0.01f;
                     return c;
                 }, 3.0, 48000., 48000., 20011, 64, 64, { 1, 7, 50, 64, 200, 33, 512 } });

    runScenario({ "one-sample blocks", [](int) {
                     superpos::Controls c { 0.002f, 3.f, 1.f };
                     c.regularity = 0.4f;
                     c.scatter = 0.001f;
                     return c;
                 }, 0.2, 48000., 48000., 20011, 64, 1, { 1 } });

    // A short buffer of odd length at another rate: the pointer wraps often,
    // and goes backwards and forwards.
    runScenario({ "short buffer, 44.1 kHz buffer", [](int) {
                     superpos::Controls c { 0.03f, 6.f, 0.f };
                     c.scatter = 0.05f;
                     c.stereoSpread = 0.5f;
                     return c;
                 }, 2.0, 48000., 44100., 3001, 64, 64, { 64 }, -1.3f, 0.37f });

    runScenario({ "22.05 kHz", [](int) { return superpos::Controls { 0.05f, 6.f, 2.f, 0.3f, 0.8f }; }, 2.0, 22050.,
                  22050., 5000, 64, 64, { 128 } });

    runScenario({ "96 kHz", [](int) {
                     superpos::Controls c { 0.01f, 5.f, -3.f };
                     c.detuneStep = 1.f;
                     return c;
                 }, 1.0, 96000., 48000., 20011, 64, 64, { 100 }, 2.f });

    // A seed other than the default state, and the smallest random values.
    runScenario({ "another seed", [](int) {
                     superpos::Controls c { 0.03f, 7.f, 0.f, 1.f, 0.6f };
                     c.detuneStep = 3.f;
                     c.scatter = 0.02f;
                     c.stereoSpread = 0.4f;
                     return c;
                 }, 2.0, 48000., 48000., 20011, 64, 64, { 64 }, 1.f, kNaN, 999u });

    // Very dense random triggers: an interval can be very short. The small
    // pool keeps the run short.
    runScenario({ "dense random triggers", [](int) {
                     superpos::Controls c { 0.01f, 300.f, 0.f };
                     c.regularity = 1.f;
                     return c;
                 }, 1.5, 48000., 48000., 20011, 8 });

    // A pointer rate that is infinite or NaN stops the pointer. A very large
    // one moves it far, and the position wraps.
    for (float rate : { kInf, -kInf, kNaN, 1e30f })
        runScenario({ "pointer rate not finite", [](int) {
                         superpos::Controls c { 0.03f, 6.f, 0.f };
                         c.scatter = 0.02f;
                         return c;
                     }, 0.6, 48000., 48000., 20011, 64, 64, { 64 }, 1.f, rate }, true);

    // A buffer that cannot make grains for a while: no data, two channels or
    // no frames. The grains that play count down and end, the cloud goes on.
    runScenario({ "unusable buffer for a while", [](int) {
                     superpos::Controls c { 0.2f, 6.f, 0.f };
                     c.regularity = 0.5f;
                     c.probability = 0.8f;
                     c.detuneStep = 1.f;
                     c.scatter = 0.01f;
                     return c;
                 }, 3.0, 48000., 48000., 20011, 64, 64, { 64 }, 1.f, kNaN, 1u,
                 [](int b) {
                     if (b >= 150 && b < 190)
                         return static_cast<int>(kNoData);
                     if (b >= 400 && b < 440)
                         return static_cast<int>(kTwoChannels);
                     if (b >= 700 && b < 710)
                         return static_cast<int>(kNoFrames);
                     return static_cast<int>(kUsable);
                 } });

    // Grains of 4 samples (the shortest) and a few more, which end in the
    // block where they start.
    runScenario({ "grains of 4 samples", [](int) { return superpos::Controls { 0.00001f, 0.3f, 0.f }; }, 0.3 });
    runScenario({ "grains that end in their block", [](int) {
                     superpos::Controls c { 0.0002f, 1.2f, 0.f };
                     return c;
                 }, 0.3, 48000., 48000., 20011, 3 });

    // The chance of a trigger is exactly the first random value: that
    // trigger starts no grain. The seed is one where the value has few
    // enough bits for a float.
    for (uint32_t seed = 100; seed < 1000000; ++seed) {
        superpos::Random r;
        r.seed(seed, seed * 7u + 11u, seed * 13u + 17u);
        const double u = r.uniform();
        const float p = static_cast<float>(u);
        if (p > 0.3f && p < 0.95f && static_cast<double>(p) == u) {
            runScenario({ "probability equal to the random value", [p](int) {
                             superpos::Controls c { 0.05f, 4.f, 0.f };
                             c.probability = p;
                             return c;
                         }, 1.0, 48000., 48000., 20011, 64, 64, { 64 }, 1.f, kNaN, seed });
            break;
        }
    }

    // One grain of 15 s plays for 10 s.
    runScenario({ "grain longer than 10 s", [](int) {
                     superpos::Controls c { 15.f, 0.07f, 0.f };
                     return c;
                 }, 12.0, 48000., 48000., 20011, 4, 64, { 480 } });
}

// Controls that are out of range, NaN or infinite. The model has the rules of
// the documentation: a limit for a value out of range, the default for NaN.
void testExtremeControls() {
    const float values[] = { kNaN, kInf, -kInf, -1.f, 0.f, 0.5f, 2.f, 1e30f, -1e30f };
    for (int field = 0; field < 11; ++field) {
        for (float v : values) {
            const Scenario s { "extreme control", [=](int) {
                                  superpos::Controls c { 0.02f, 8.f, 2.f, 0.5f, 0.8f, 0.6f, 1.f, 0.01f, 0.2f, 0.3f, 1.f };
                                  float* f[] = { &c.grainDur, &c.overlap, &c.transpose, &c.regularity, &c.probability,
                                                 &c.texture, &c.detuneStep, &c.scatter, &c.pan, &c.stereoSpread,
                                                 &c.normalize };
                                  *f[field] = v;
                                  return c;
                              }, 0.3, 48000., 48000., 20011, 64, 64, { 64, 17 } };
            const double worst = runScenario(s, true);
            if (worst >= 1e-5)
                std::printf("  control %d, value %g\n", field, static_cast<double>(v));
        }
    }
}

} // namespace

int main() {
    testScenarios();
    testExtremeControls();
    testLive();
    std::printf("%s\n", failures ? "superpos_model_test: FAIL" : "superpos_model_test: OK");
    return failures ? 1 : 0;
}

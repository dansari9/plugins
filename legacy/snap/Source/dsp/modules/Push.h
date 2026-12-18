#pragma once
#include "ModuleBase.h"
#include "PushConstants.h"
#include "../common/TargetFocusMix.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace snap
{
// Multi-stage antialiased bus-density stage (x1/x2/x4): 2x linear-phase halfband oversampling (exact integer latency
// absorbed inside the existing Target/Focus lookahead budget) + singularity-free ADAA1 algebraic soft saturation +
// program-dependent dual-release upward bus glue + C2-smooth ceiling knee + dynamic low-mid de-mud.
class Push final : public ModuleBase
{
public:
    struct Params
    {
        float amount = 0, mix = 1, target = 0, focusLo = constants::focusMinHz, focusHi = constants::focusMaxHz;
        int mult = 0;
        float tone = 0;
    };

    Push() { mix.reset(1.0f); }

    void setParams(const Params& p)
    {
        amount.setTarget(p.amount), tone.setTarget(p.tone);
        const auto nextMult = static_cast<size_t>(std::clamp(p.mult, 0, static_cast<int>(weights.size()) - 1));
        if (nextMult != mult)
        {
            mult = nextMult;
            for (size_t k = 0; k < weights.size(); ++k)
            {
                weights[k].reset(weights[k].value());
                weights[k].setTarget(k == mult ? 1.0f : 0.0f);
            }
        }
        mix.setTarget(p.mix), target.setTarget(p.target);
        focus.setEdges(p.focusLo, p.focusHi);
    }

    void prepare(double fs, int channels, int maxBlock, bool lowLatency) override
    {
        using namespace pushConstants;
        sampleRate = fs;
        const int maxTotal = std::max(TargetFocusMix::lookaheadFor(fs, false), TargetFocusMix::lookaheadFor(fs, true));
        mask.prepare(fs, channels, maxTotal);
        focus.prepare(fs, channels, maxBlock, osLatency);
        mix.prepare(fs), target.prepare(fs);
        transient.assign(static_cast<size_t>(maxBlock), 0.0f);
        weight.assign(static_cast<size_t>(maxBlock), 0.0f);

        amount.prepare(fs), tone.prepare(fs);
        for (auto& w : weights)
            w.prepare(fs);

        const double fs2 = 2.0 * fs;
        const auto onePole = [](double rate, double hz) {
            const double clamped = std::min(hz, rate * constants::crossoverMaxFraction);
            return static_cast<float>(-std::expm1(-juce::MathConstants<double>::twoPi * clamped / rate));
        };
        // Pre/post emphasis shelf runs at 2x rate; slow envelopes and low-mid de-mud run at base rate.
        pole = onePole(fs2, tonePivotHz);
        demudLoPole = onePole(fs, demudLoHz);
        demudHiPole = onePole(fs, demudHiHz);

        fastAtt = EnvelopeFollower::coef(fs, fastAttackMs);
        fastRel = EnvelopeFollower::coef(fs, fastReleaseMs);
        slowAtt = EnvelopeFollower::coef(fs, slowAttackMs);
        slowRel = EnvelopeFollower::coef(fs, slowReleaseMs);
        detAtt = EnvelopeFollower::coef(fs, detAttackMs);
        detFastRel = EnvelopeFollower::coef(fs, detFastReleaseMs);
        detSlowRel = EnvelopeFollower::coef(fs, detSlowReleaseMs);
        glueAtt = EnvelopeFollower::coef(fs, glueAttackMs);
        glueRel = EnvelopeFollower::coef(fs, glueReleaseMs);
        meterRel = EnvelopeFollower::coef(fs, meterReleaseMs);

        applyLookahead(lowLatency);
        reset();
    }

    void reset() override
    {
        mask.reset(), focus.reset();
        mix.reset(mix.targetValue()), target.reset(target.targetValue());
        for (auto& ch : channelState)
            ch = {};
        amount.reset(amount.targetValue()), tone.reset(tone.targetValue());
        for (size_t k = 0; k < weights.size(); ++k)
            weights[k].reset(k == mult ? 1.0f : 0.0f);
        idleSamples = osTailSamples;
        limitMeter.store(0.0f, std::memory_order_relaxed);
    }

    int latency() const override { return mask.getLookahead() + pushConstants::osLatency; }

    void setLowLatency(bool low) override
    {
        applyLookahead(low);
        reset();
    }

    void process(juce::AudioBuffer<float>& io, int n) override
    {
        using namespace pushConstants;
        const juce::ScopedNoDenormals noDenormals;

        mask.process(io, n, transient.data());
        focus.split(io, n);

        inMeter = addedMeter = 0.0f;
        const int numCh = std::min(io.getNumChannels(), static_cast<int>(channelState.size()));

        // Fast bypass path when completely idle (zero FIR / stage math while keeping ring history warm).
        if (amount.value() == 0.0f && !amount.isSmoothing() && idleSamples >= osTailSamples)
        {
            for (int c = 0; c < numCh; ++c)
            {
                auto& ch = channelState[static_cast<size_t>(c)];
                float* samples = io.getWritePointer(c);
                int idx = ch.idx;
                for (int i = 0; i < n; ++i)
                {
                    const float x0 = samples[i];
                    ch.upBuf[static_cast<size_t>(idx)] = x0;
                    const float xDelayed = ch.upBuf[static_cast<size_t>((idx - osLatency) & ringMask)];
                    idx = (idx + 1) & ringMask;
                    inMeter = std::max(inMeter, std::abs(xDelayed));
                    samples[i] = xDelayed;
                }
                ch.idx = idx;
            }
            if (tone.isSmoothing() || weights[0].isSmoothing() || weights[1].isSmoothing() || weights[2].isSmoothing())
            {
                for (int i = 0; i < n; ++i)
                {
                    tone.next();
                    for (auto& w : weights)
                        w.next();
                }
            }
            for (size_t i = 0; i < static_cast<size_t>(n); ++i)
                weight[i] = mix.next() * TransientMask::weight(transient[i], target.next());
            focus.merge(io, weight.data(), n);
            limitMeter.store(0.0f, std::memory_order_relaxed);
            return;
        }

        const bool staticParams = !amount.isSmoothing() && !tone.isSmoothing();
        const bool staticWeights = !weights[0].isSmoothing() && !weights[1].isSmoothing() && !weights[2].isSmoothing();

        // Fast channel-outer path for steady-state active playback (no per-sample smoother or crossfade overhead).
        if (staticParams && staticWeights && amount.value() > 0.0f)
        {
            const StepParams sp = computeStepParams(amount.value(), tone.value());
            const int nStages = stageCounts[mult];
            idleSamples = 0;
            for (int c = 0; c < numCh; ++c)
            {
                auto& ch = channelState[static_cast<size_t>(c)];
                float* samples = io.getWritePointer(c);
                int idx = ch.idx;
                float chIn = 0.0f, chAdded = 0.0f;
                for (int i = 0; i < n; ++i)
                {
                    const float x0 = samples[i];
                    ch.upBuf[static_cast<size_t>(idx)] = x0;
                    const float xDelayed = ch.upBuf[static_cast<size_t>((idx - osLatency) & ringMask)];
                    chIn = std::max(chIn, std::abs(xDelayed));

                    const float uEven = upsampleEven(ch.upBuf, idx);
                    const float uOdd = ch.upBuf[static_cast<size_t>((idx - (halfbandHalfTaps - 1)) & ringMask)];

                    float y0 = uEven, y1 = uOdd;
                    for (int st = 0; st < nStages; ++st)
                        runStagePair(ch.stages[static_cast<size_t>(st)], y0, y1, sp);

                    ch.dnEven[static_cast<size_t>(idx)] = y0 - uEven;
                    ch.dnOdd[static_cast<size_t>(idx)] = y1 - uOdd;
                    const float yDown = downsampleDelta(ch.dnEven, ch.dnOdd, idx);
                    idx = (idx + 1) & ringMask;

                    samples[i] = xDelayed + yDown;
                    chAdded = std::max(chAdded, std::abs(yDown));
                }
                ch.idx = idx;
                inMeter = std::max(inMeter, chIn);
                addedMeter = std::max(addedMeter, chAdded);
            }
        }
        else
        {
            StepParams sp {};
            if (staticParams)
                sp = computeStepParams(amount.value(), tone.value());

            for (int i = 0; i < n; ++i)
            {
                const float a = amount.next();
                const float t = tone.next();
                if (!staticParams)
                    sp = computeStepParams(a, t);

                std::array<float, stageCounts.size()> w;
                size_t last = 0;
                for (size_t k = 0; k < w.size(); ++k)
                    if ((w[k] = weights[k].next()) > 0.0f)
                        last = k;

                const bool active = a > 0.0f;
                if (active)
                    idleSamples = 0;
                else if (idleSamples < osTailSamples)
                    ++idleSamples;

                for (int c = 0; c < numCh; ++c)
                {
                    auto& ch = channelState[static_cast<size_t>(c)];
                    const float x0 = io.getSample(c, i);
                    const int idx = ch.idx;
                    ch.upBuf[static_cast<size_t>(idx)] = x0;
                    const float xDelayed = ch.upBuf[static_cast<size_t>((idx - osLatency) & ringMask)];
                    inMeter = std::max(inMeter, std::abs(xDelayed));

                    if (!active && idleSamples >= osTailSamples)
                    {
                        ch.dnEven[static_cast<size_t>(idx)] = 0.0f;
                        ch.dnOdd[static_cast<size_t>(idx)] = 0.0f;
                        ch.idx = (idx + 1) & ringMask;
                        io.setSample(c, i, xDelayed);
                        continue;
                    }

                    const float uEven = upsampleEven(ch.upBuf, idx);
                    const float uOdd = ch.upBuf[static_cast<size_t>((idx - (halfbandHalfTaps - 1)) & ringMask)];

                    float d0 = 0.0f, d1 = 0.0f;
                    if (active)
                    {
                        float y0 = uEven, y1 = uOdd;
                        int stage = 0;
                        for (size_t k = 0; k <= last; ++k)
                        {
                            for (; stage < stageCounts[k]; ++stage)
                                runStagePair(ch.stages[static_cast<size_t>(stage)], y0, y1, sp);
                            d0 += w[k] * (y0 - uEven);
                            d1 += w[k] * (y1 - uOdd);
                        }
                    }

                    ch.dnEven[static_cast<size_t>(idx)] = d0;
                    ch.dnOdd[static_cast<size_t>(idx)] = d1;
                    const float yDown = downsampleDelta(ch.dnEven, ch.dnOdd, idx);
                    ch.idx = (idx + 1) & ringMask;

                    if (active)
                    {
                        io.setSample(c, i, xDelayed + yDown);
                        addedMeter = std::max(addedMeter, std::abs(yDown));
                    }
                    else
                    {
                        io.setSample(c, i, xDelayed);
                    }
                }
            }
        }

        for (size_t i = 0; i < static_cast<size_t>(n); ++i)
            weight[i] = mix.next() * TransientMask::weight(transient[i], target.next());
        focus.merge(io, weight.data(), n);

        float deepest = 1.0f;
        for (int c = 0; c < numCh; ++c)
            for (const auto& stage : channelState[static_cast<size_t>(c)].stages)
                deepest = std::min(deepest, stage.limit);
        limitMeter.store(amount.targetValue() > 0.0f ? juce::Decibels::gainToDecibels(deepest, -60.0f) : 0.0f, std::memory_order_relaxed);
    }

    float limitDb() const { return limitMeter.load(std::memory_order_relaxed); } // display: deepest reduction (<= 0 dB)
    float inPeak() const { return inMeter; }                                      // audio thread: peak input before mix/target/focus
    float addedPeak() const { return addedMeter; }                                // audio thread: peak push delta before mix/target/focus

private:
    static constexpr int ringLen = 16; // power of 2 >= 2 * halfbandHalfTaps (12) and > osLatency (11)
    static constexpr int ringMask = ringLen - 1;
    static constexpr int osTailSamples = 2 * pushConstants::halfbandHalfTaps;

    struct StepParams
    {
        float stageBlend = 0.0f;
        float preHigh = 1.0f, preShelf = 0.0f;
        float postShelf = 0.0f, postInv = 1.0f;
        float drive = 1.0e-3f, satNorm = 1000.0f;
        float gamma = 0.0f, preBoost = 1.0f;
        float refCeilK = 1.04f, ceilK = 1.60f;
        float demudMax = 0.0f;
        bool hasTone = false;
    };

    struct Stage
    {
        float pre = 0.0f, post = 0.0f;
        float envFast = 0.0f, envSlow = 0.0f;
        float detFast = 0.0f, detSlow = 0.0f;
        float glueGain = 1.0f;
        float uPrev = 0.0f, rPrev = 1.0f;
        float dmLo = 0.0f, dmHi = 0.0f;
        float limit = 1.0f;
    };

    struct ChannelState
    {
        std::array<float, ringLen> upBuf {}, dnEven {}, dnOdd {};
        int idx = 0;
        std::array<Stage, pushConstants::stageCounts.back()> stages {};
    };

    void applyLookahead(bool lowLatency)
    {
        const int total = TargetFocusMix::lookaheadFor(sampleRate, lowLatency);
        mask.setLookahead(std::max(0, total - pushConstants::osLatency));
        focus.setDelay(pushConstants::osLatency);
    }

    StepParams computeStepParams(float a, float t) const
    {
        using namespace pushConstants;
        StepParams p;
        const float ac = std::clamp(a, 0.0f, 1.0f);
        const float a2 = ac * ac;
        const float aEff = (ac / (ac + amountTaperKnee * (1.0f - ac))) * (ac * (1.0f + amountToeKnee) / (ac + amountToeKnee));
        p.stageBlend = a2 / (a2 + stageBlendKnee * (1.0f - ac));

        p.hasTone = std::abs(t) > 1.0e-6f;
        if (p.hasTone)
        {
            p.preHigh = std::exp2(toneOctaves * t);
            p.preShelf = 1.0f / p.preHigh - p.preHigh;
            const float postOct = toneOctaves * t * (1.0f - (1.0f - postTiltRatio) * aEff);
            const float postHigh = std::exp2(postOct);
            p.postShelf = 1.0f / postHigh - postHigh;
            p.postInv = 1.0f / (postHigh + p.postShelf * pole);
        }

        p.drive = std::max(1.0e-3f, driveMax * aEff);
        p.satNorm = std::sqrt(1.0f + p.drive * p.drive) / p.drive;
        p.gamma = compRatio * aEff;
        p.preBoost = 1.0f + satDriveBoost * aEff;
        p.refCeilK = refCeilBase - refCeilDrop * aEff;
        p.ceilK = ceilIdleKnee - (ceilIdleKnee - ceilKnee) * p.stageBlend;
        p.demudMax = demudPerStage * aEff;
        return p;
    }

    static inline float upsampleEven(const std::array<float, ringLen>& buf, int idx)
    {
        using namespace pushConstants;
        const float s = halfbandTaps[0] * (buf[static_cast<size_t>(idx)] + buf[static_cast<size_t>((idx - 11) & ringMask)])
                      + halfbandTaps[1] * (buf[static_cast<size_t>((idx - 1) & ringMask)] + buf[static_cast<size_t>((idx - 10) & ringMask)])
                      + halfbandTaps[2] * (buf[static_cast<size_t>((idx - 2) & ringMask)] + buf[static_cast<size_t>((idx - 9) & ringMask)])
                      + halfbandTaps[3] * (buf[static_cast<size_t>((idx - 3) & ringMask)] + buf[static_cast<size_t>((idx - 8) & ringMask)])
                      + halfbandTaps[4] * (buf[static_cast<size_t>((idx - 4) & ringMask)] + buf[static_cast<size_t>((idx - 7) & ringMask)])
                      + halfbandTaps[5] * (buf[static_cast<size_t>((idx - 5) & ringMask)] + buf[static_cast<size_t>((idx - 6) & ringMask)]);
        return 2.0f * s;
    }

    static inline float downsampleDelta(const std::array<float, ringLen>& even, const std::array<float, ringLen>& odd, int idx)
    {
        using namespace pushConstants;
        return 0.5f * odd[static_cast<size_t>((idx - 6) & ringMask)]
             + halfbandTaps[0] * (even[static_cast<size_t>(idx)] + even[static_cast<size_t>((idx - 11) & ringMask)])
             + halfbandTaps[1] * (even[static_cast<size_t>((idx - 1) & ringMask)] + even[static_cast<size_t>((idx - 10) & ringMask)])
             + halfbandTaps[2] * (even[static_cast<size_t>((idx - 2) & ringMask)] + even[static_cast<size_t>((idx - 9) & ringMask)])
             + halfbandTaps[3] * (even[static_cast<size_t>((idx - 3) & ringMask)] + even[static_cast<size_t>((idx - 8) & ringMask)])
             + halfbandTaps[4] * (even[static_cast<size_t>((idx - 4) & ringMask)] + even[static_cast<size_t>((idx - 7) & ringMask)])
             + halfbandTaps[5] * (even[static_cast<size_t>((idx - 5) & ringMask)] + even[static_cast<size_t>((idx - 6) & ringMask)]);
    }

    // Fast transcendental-free ( (ref/det)^gamma - 1 ) using z = (ref - det)/(ref + det), avoiding ref/det division.
    static inline float fastPowExpm1(float ref, float det, float gamma)
    {
        const float z = (ref - det) / (ref + det);
        const float z2 = z * z;
        const float lnr = 2.0f * z * (1.0f + z2 * (0.33333334f + z2 * (0.2f + z2 * 0.14285715f)));
        const float x = gamma * lnr;
        return x * (1.0f + x * (0.5f + x * (0.16666667f + x * 0.041666668f)));
    }

    static inline float c2Ceiling(float y, float knee, float invWidth, float width)
    {
        const float ay = std::abs(y);
        if (ay <= knee)
            return y;
        const float t = (ay - knee) * invWidth;
        return std::copysign(knee + width * (t / std::sqrt(1.0f + t * t)), y);
    }

    // Processes one 2x-oversampled pair (y0, y1) through a single Push stage: slow envelopes and linear de-mud
    // update once per base sample, while the pre/post shelf, ADAA1 saturation, and C2 ceiling run at full 2x rate.
    inline void runStagePair(Stage& s, float& y0, float& y1, const StepParams& sp) const
    {
        using namespace pushConstants;
        float pre0 = y0, pre1 = y1;
        if (sp.hasTone)
        {
            s.pre += pole * (y0 - s.pre);
            pre0 = sp.preHigh * y0 + sp.preShelf * s.pre;
            s.pre += pole * (y1 - s.pre);
            pre1 = sp.preHigh * y1 + sp.preShelf * s.pre;
        }

        // Program-dependent dual-release macro peak anchor (base rate).
        const float mag = std::max(std::abs(pre0), std::abs(pre1));
        s.envFast = mag + (mag > s.envFast ? fastAtt : fastRel) * (s.envFast - mag);
        s.envSlow = mag + (mag > s.envSlow ? slowAtt : slowRel) * (s.envSlow - mag);
        const float anchor = std::max(s.envFast, s.envSlow);
        const float ref = std::max({ referenceFloor, anchor, 0.92f * mag });

        // Peak-calibrated dual-release RMS detector: pre0^2 + pre1^2 == mean(2 * pre^2) == A^2 on steady sine.
        const float p2 = pre0 * pre0 + pre1 * pre1;
        s.detFast = p2 + (p2 > s.detFast ? detAtt : detFastRel) * (s.detFast - p2);
        s.detSlow = p2 + (p2 > s.detSlow ? detAtt : detSlowRel) * (s.detSlow - p2);
        const float rmsDet = std::sqrt(std::max(0.0f, detFastWeight * s.detFast + (1.0f - detFastWeight) * s.detSlow));
        const float det = std::max(rmsDet, detPeakFloor * s.envFast);

        const float detClamped = std::max(det, compFloor * ref);
        float targetGlue = 1.0f;
        if (sp.gamma > 1.0e-6f && ref > detClamped)
        {
            const float gate = anchor / (anchor + glueGateFloor);
            targetGlue = 1.0f + gate * fastPowExpm1(ref, detClamped, sp.gamma);
        }
        const float gCoef = targetGlue < s.glueGain ? glueAtt : glueRel;
        s.glueGain = targetGlue + gCoef * (s.glueGain - targetGlue);

        const float gain = s.glueGain * sp.preBoost;
        float g0 = pre0 * gain, g1 = pre1 * gain;

        // Subtle dynamic low-mid de-mud (220-620 Hz, linear -> base rate).
        const float avg = 0.5f * (g0 + g1);
        s.dmLo += demudLoPole * (avg - s.dmLo);
        s.dmHi += demudHiPole * (avg - s.dmHi);
        const float glueAct = std::clamp((s.glueGain - 1.0f) * 2.0f, 0.0f, 1.0f);
        const float dmSub = (sp.demudMax * glueAct) * (s.dmHi - s.dmLo);
        g0 -= dmSub;
        g1 -= dmSub;

        // Singularity-free ADAA1 algebraic soft saturation + C2 ceilings at full 2x rate.
        const float invRef = sp.drive / ref;
        constexpr float invRefCeilW = 1.0f / refCeilWidth;
        constexpr float ceilW = ceilMax - ceilKnee;
        constexpr float invCeilW = 1.0f / ceilW;

        const float du0 = g0 * invRef;
        const float r0 = std::sqrt(1.0f + du0 * du0);
        const float sat0 = ((du0 + s.uPrev) / (r0 + s.rPrev)) * sp.satNorm;
        const float lim0 = c2Ceiling(ref * c2Ceiling(sat0, sp.refCeilK, invRefCeilW, refCeilWidth), sp.ceilK, invCeilW, ceilW);

        const float du1 = g1 * invRef;
        const float r1 = std::sqrt(1.0f + du1 * du1);
        const float sat1 = ((du1 + du0) / (r1 + r0)) * sp.satNorm;
        const float lim1 = c2Ceiling(ref * c2Ceiling(sat1, sp.refCeilK, invRefCeilW, refCeilWidth), sp.ceilK, invCeilW, ceilW);
        s.uPrev = du1;
        s.rPrev = r1;

        const float preMag = std::max(std::abs(g0), std::abs(g1));
        const float limMag = std::max(std::abs(lim0), std::abs(lim1));
        const float instGain = (preMag > 1.0e-5f && limMag < preMag) ? (limMag / preMag) : 1.0f;
        s.limit = instGain < s.limit ? instGain : instGain + meterRel * (s.limit - instGain);

        float post0 = lim0, post1 = lim1;
        if (sp.hasTone)
        {
            post0 = (lim0 - sp.postShelf * (1.0f - pole) * s.post) * sp.postInv;
            s.post += pole * (post0 - s.post);
            post1 = (lim1 - sp.postShelf * (1.0f - pole) * s.post) * sp.postInv;
            s.post += pole * (post1 - s.post);
        }

        y0 += sp.stageBlend * (post0 - y0);
        y1 += sp.stageBlend * (post1 - y1);
    }

    TransientMask mask;
    FocusSplitter focus = [] {
        FocusSplitter f;
        f.setEdges(constants::focusMinHz, constants::focusMaxHz);
        return f;
    }();
    Smoother mix, target, amount, tone;
    std::vector<float> transient, weight;
    std::atomic<float> limitMeter { 0.0f };
    std::array<Smoother, pushConstants::stageCounts.size()> weights;
    std::array<ChannelState, 2> channelState;
    size_t mult = 0;
    int idleSamples = osTailSamples;
    double sampleRate = 48000.0;
    float inMeter = 0.0f, addedMeter = 0.0f;
    float pole = 0.0f, demudLoPole = 0.0f, demudHiPole = 0.0f;
    float fastAtt = 0.0f, fastRel = 0.0f, slowAtt = 0.0f, slowRel = 0.0f;
    float detAtt = 0.0f, detFastRel = 0.0f, detSlowRel = 0.0f;
    float glueAtt = 0.0f, glueRel = 0.0f, meterRel = 0.0f;
};
} // namespace snap

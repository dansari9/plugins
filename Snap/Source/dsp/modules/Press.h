#pragma once
#include "ModuleBase.h"
#include "PressConstants.h"
#include "../common/EnvelopeFollower.h"
#include "../common/Smoother.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace snap
{
class Press final : public ModuleBase
{
public:
    struct Params
    {
        float amount = 0;
        int mode = 0;
        float downUp = -1, mix = 1, bands = 0;
        float attack = 0; // -1 slow .. +1 fast: scales the mode's attack time by 2^(-3 attack); 0 leaves it as it is
    };

    Press() { setParams(Params {}); }

    void prepare(double fs, int channels, int, bool) override
    {
        using namespace pressConstants;
        const float maxCutoff = std::nextafter(static_cast<float>(fs * constants::crossoverMaxFraction), 0.0f);
        for (size_t k = 0; k < filters.size(); ++k)
        {
            auto& filter = filters[k];
            filter.prepare({ fs, 1, static_cast<juce::uint32>(channels) });
            filter.setType(juce::dsp::LinkwitzRileyFilterType::lowpass);
            filter.setCutoffFrequency(std::min(crossoverHz[k], maxCutoff));
        }
        for (auto& detector : detectors)
        {
            detector.peak.prepare(fs, peakAttackMs, peakReleaseMs);
            detector.reference.prepare(fs, referenceAttackMs, referenceReleaseMs);
        }
        for (auto* smoother : { &amount, &downUp, &mix, &bands, &modeRamp })
            smoother->prepare(fs);
        for (size_t k = 0; k < modes.size(); ++k)
            preparedModes[k] = coefficients(fs, maxCutoff, modes[k]);
        const double twoPi = juce::MathConstants<double>::twoPi;
        dcPole = 1.0f - EnvelopeFollower::coef(fs, 1000.0 / (twoPi * evenDcBlockHz));
        weightHpfPole = 1.0f - EnvelopeFollower::coef(fs, 1000.0 / (twoPi * autoWeightHpfHz));
        weightShelfPole = 1.0f - EnvelopeFollower::coef(fs, 1000.0 / (twoPi * autoWeightShelfHz));
        autoMeasPole = 1.0f - EnvelopeFollower::coef(fs, autoMeasureMs);
        autoConfPole = 1.0f - EnvelopeFollower::coef(fs, autoConfMs);
        autoTrimPole = 1.0f - EnvelopeFollower::coef(fs, autoTrimMs);
        autoAvgPole = 1.0f - EnvelopeFollower::coef(fs, autoAvgMs);
        reset();
    }

    void reset() override
    {
        for (auto& filter : filters)
            filter.reset();
        for (auto& detector : detectors)
        {
            detector.peak.reset(), detector.reference.reset();
            detector.fast = detector.slow = detector.reduction = 0;
        }
        for (auto& tracker : autoTrackers)
            tracker.reset();
        for (auto* smoother : { &amount, &downUp, &mix, &bands })
            smoother->reset(smoother->targetValue());
        evenDc = {};
        scS1 = {}, scS2 = {};
        dryLp = {}, dryHs = {}, wetLp = {}, wetHs = {};
        wasActive = false, wasBandsActive = false, wasTrimActive = false;
        modeFrom = modeTo = preparedModes[mode];
        modeRamp.reset(1);
        downMeter.store(0, std::memory_order_relaxed);
        upMeter.store(0, std::memory_order_relaxed);
        makeupMeter.store(0, std::memory_order_relaxed);
    }

    void setParams(const Params& p)
    {
        amount.setTarget(p.amount), downUp.setTarget(p.downUp), mix.setTarget(p.mix), bands.setTarget(p.bands);
        attackPower = std::exp2(pressConstants::attackOctaves * std::clamp(p.attack, -1.0f, 1.0f)); // coef^power = the scaled time's coef
        const auto nextMode = static_cast<size_t>(std::clamp(p.mode, 0, static_cast<int>(preparedModes.size()) - 1));
        if (nextMode != mode)
        {
            modeFrom = currentMode(modeRamp.value());
            mode = nextMode;
            modeTo = preparedModes[mode];
            modeRamp.reset(0), modeRamp.setTarget(1);
        }
    }

    int latency() const override { return 0; }

    // Takes over another instance's slow detectors and auto-makeup trackers, so a freshly reset copy that starts in
    // another chain position compresses and matches loudness like the one it replaces.
    void seedDetectors(const Press& other)
    {
        detectors = other.detectors;
        autoTrackers = other.autoTrackers;
        scS1 = other.scS1, scS2 = other.scS2;
        dryLp = other.dryLp, dryHs = other.dryHs, wetLp = other.wetLp, wetHs = other.wetHs;
        wasActive = other.wasActive, wasBandsActive = other.wasBandsActive, wasTrimActive = other.wasTrimActive;
    }

    // The current mode's attack in ms with the attack control applied (the editor's readout).
    static float attackMs(int mode, float attack)
    {
        return (float) pressConstants::modes[(size_t) std::clamp(mode, 0, (int) pressConstants::modes.size() - 1)].attackMs
               * std::exp2(-pressConstants::attackOctaves * std::clamp(attack, -1.0f, 1.0f));
    }
    float downwardDb() const { return downMeter.load(std::memory_order_relaxed); }
    float upwardDb() const { return upMeter.load(std::memory_order_relaxed); }
    float makeupDb() const { return makeupMeter.load(std::memory_order_relaxed); }

    void process(juce::AudioBuffer<float>& io, int n) override
    {
        juce::ScopedNoDenormals noDenormals;
        const int channels = io.getNumChannels();
        auto* const* audio = io.getArrayOfWritePointers();
        const float invCh = 1.0f / static_cast<float>(std::max(1, channels));
        float deepest = 0, highest = 0, lastMakeup = 0;

        for (int i = 0; i < n; ++i)
        {
            auto m = currentMode(modeRamp.next());
            if (attackPower != 1.0f)
                m[attack] = std::pow(m[attack], attackPower);
            const float a = amount.next(), direction = downUp.next(), blend = mix.next(), separation = bands.next();

            // Internal mode-dependent 2nd-order Butterworth TPT sidechain HPF for the broadband detector.
            const float g = m[scHpfG];
            const float h = 1.0f / (1.0f + sqrt2 * g + g * g);
            float fullPeak = 0;
            for (int c = 0; c < channels; ++c)
            {
                const size_t ch = static_cast<size_t>(c);
                const float x = audio[c][i];
                const float hp = (x - (sqrt2 + g) * scS1[ch] - scS2[ch]) * h;
                const float bp = g * hp + scS1[ch];
                scS1[ch] = flush(g * hp + bp);
                const float lp = g * bp + scS2[ch];
                scS2[ch] = flush(g * bp + lp);
                fullPeak = std::max(fullPeak, std::abs(hp));
            }

            auto& fullDetector = detectors[0];
            fullDetector.step(fullPeak, m);

            if (a <= 0)
            {
                if (wasActive)
                {
                    fullDetector.reduction = 0;
                    for (size_t k = 0; k < bandCount; ++k)
                        detectors[k + 1].reduction = 0;
                    for (auto& tracker : autoTrackers)
                        tracker.reset();
                    dryLp = {}, dryHs = {}, wetLp = {}, wetHs = {}, evenDc = {};
                    wasActive = false, wasBandsActive = false, wasTrimActive = false;
                }
                continue;
            }
            wasActive = true;

            const bool multiband = separation > 0;
            std::array<float, bandCount> bandPeaks {};
            std::array<std::array<float, bandCount>, 2> split {};
            if (multiband)
            {
                if (!wasBandsActive)
                {
                    for (auto& filter : filters)
                        filter.reset();
                    for (size_t k = 0; k < bandCount; ++k)
                    {
                        detectors[k + 1] = fullDetector;
                        autoTrackers[k + 1] = autoTrackers[0];
                    }
                    wasBandsActive = true;
                }
                for (int c = 0; c < channels; ++c)
                {
                    float residual = audio[c][i];
                    auto& parts = split[static_cast<size_t>(c)];
                    for (size_t k = 0; k < filters.size(); ++k)
                    {
                        parts[k] = filters[k].processSample(c, residual);
                        residual -= parts[k];
                    }
                    parts.back() = residual;
                    for (size_t k = 0; k < bandCount; ++k)
                        bandPeaks[k] = std::max(bandPeaks[k], std::abs(parts[k]));
                }
            }
            else if (wasBandsActive)
            {
                wasBandsActive = false;
            }

            const auto full = fullDetector.level(m);
            const Curve curve(m, a, direction);
            const auto broad = curve.gain(full, 0);
            fullDetector.reduction = broad.down;

            const float priorExtraDb = curve.priorExtraDb();
            const float priorExtraLin = linear(priorExtraDb);
            const float trimGate = std::min(1.0f, curve.downAmount * pressConstants::autoTrimRampSlope);
            if (trimGate <= 0 && wasTrimActive)
            {
                for (auto& tracker : autoTrackers)
                    tracker.reset();
                dryLp = {}, dryHs = {}, wetLp = {}, wetHs = {};
                wasTrimActive = false;
            }
            else if (trimGate > 0)
            {
                wasTrimActive = true;
            }

            const float broadTrimDb = autoTrackers[0].trimDb;
            const float minTrimDb = -priorExtraDb + pressConstants::autoMinTrimDb * std::min(1.0f, curve.upAmount * pressConstants::autoTrimRampSlope);
            lastMakeup = curve.downAmount * curve.baseMakeup + priorExtraDb + trimGate * broadTrimDb;
            const float pre = a * m[preDrive], even = a * a * m[evenDrive];

            std::array<float, bandCount> delta {};
            if (multiband)
            {
                for (size_t k = 0; k < bandCount; ++k)
                {
                    auto& detector = detectors[k + 1];
                    detector.step(bandPeaks[k], m);
                    const auto band = detector.level(m);
                    const Level control { std::lerp(full.down, band.down, separation),
                                          std::lerp(full.up, band.up, separation),
                                          std::lerp(full.absolute, band.absolute, separation) };
                    const float bandTrim = separation * m[bandMakeup] * pressConstants::stackMakeupDb[k];
                    const auto gain = curve.gain(control, bandTrim);
                    detector.reduction = gain.down;
                    const float bandDiffDb = separation * trimGate * (autoTrackers[k + 1].trimDb - broadTrimDb);
                    delta[k] = linear(gain.down + gain.up + curve.downAmount * (curve.baseMakeup + bandTrim) + bandDiffDb) - broad.linear;
                    deepest = std::min(deepest, gain.down), highest = std::max(highest, gain.up);

                    if (trimGate > 0)
                    {
                        const float gNoTrim = linear(gain.down + gain.up + curve.downAmount * curve.baseMakeup) * priorExtraLin;
                        float pDryK = 0, pWetK = 0;
                        for (int c = 0; c < channels; ++c)
                        {
                            const float dk = split[static_cast<size_t>(c)][k];
                            const float preFactor = pre > 0 ? 1.0f / (1.0f + pre * std::abs(audio[c][i])) : 1.0f;
                            const float wk = dk * gNoTrim * preFactor;
                            pDryK += dk * dk;
                            pWetK += wk * wk;
                        }
                        autoTrackers[k + 1].step(pDryK * invCh, pWetK * invCh, autoMeasPole, autoConfPole, autoTrimPole, autoAvgPole, minTrimDb);
                    }
                }
            }
            else
            {
                deepest = std::min(deepest, broad.down), highest = std::max(highest, broad.up);
            }

            const float trimLin = trimGate > 0 ? linear(trimGate * broadTrimDb) : 1.0f;
            float pDry = 0, pWet = 0;
            for (int c = 0; c < channels; ++c)
            {
                const size_t ch = static_cast<size_t>(c);
                const float dry = audio[c][i];
                // Gain-weighted bands, with their common part reconstructed directly from the dry input.
                float wet = dry * broad.linear;
                if (multiband)
                    for (size_t k = 0; k < bandCount; ++k)
                        wet += delta[k] * split[ch][k];
                // A common pre-saturation gain commutes with the band gain sum.
                if (pre > 0)
                    wet /= 1.0f + pre * std::abs(dry);
                if (even > 0)
                {
                    // The even term is even x r; r's DC is blocked, and the result still fades to exactly 0 with the drive.
                    const float driven = even * wet, denominator = 1.0f + driven * driven;
                    const float r = pressConstants::evenAsymmetry * driven * wet / denominator;
                    float& dc = evenDc[ch];
                    dc = flush(dc + dcPole * (r - dc));
                    wet = wet / std::sqrt(denominator) + even * (r - dc);
                }
                const float wet1 = wet * priorExtraLin;
                if (trimGate > 0)
                {
                    float wetMeas = wet1;
                    if (multiband)
                    {
                        wetMeas = dry * broad.linear;
                        if (pre > 0)
                            wetMeas /= 1.0f + pre * std::abs(dry);
                        wetMeas *= priorExtraLin;
                    }
                    dryLp[ch] = flush(dryLp[ch] + weightHpfPole * (dry - dryLp[ch]));
                    const float dhp = dry - dryLp[ch];
                    dryHs[ch] = flush(dryHs[ch] + weightShelfPole * (dhp - dryHs[ch]));
                    const float dk = dhp + pressConstants::autoWeightShelfGain * (dhp - dryHs[ch]);
                    pDry += dk * dk;

                    wetLp[ch] = flush(wetLp[ch] + weightHpfPole * (wetMeas - wetLp[ch]));
                    const float whp = wetMeas - wetLp[ch];
                    wetHs[ch] = flush(wetHs[ch] + weightShelfPole * (whp - wetHs[ch]));
                    const float wk = whp + pressConstants::autoWeightShelfGain * (whp - wetHs[ch]);
                    pWet += wk * wk;
                }
                if (blend > 0)
                    audio[c][i] = std::lerp(dry, wet1 * trimLin, blend);
            }

            if (trimGate > 0)
                autoTrackers[0].step(pDry * invCh, pWet * invCh, autoMeasPole, autoConfPole, autoTrimPole, autoAvgPole, minTrimDb);
        }

        downMeter.store(deepest, std::memory_order_relaxed);
        upMeter.store(highest, std::memory_order_relaxed);
        makeupMeter.store(lastMakeup, std::memory_order_relaxed);
    }

private:
    enum Coefficient
    {
        attack, release, slowAttack, slowRelease, slowShare, ratioStart, ratioEnd, upRatio, knee,
        downStart, downEnd, upStart, upEnd, makeup, feedback, preDrive, evenDrive, bandMakeup, scHpfG, coefficientCount
    };
    using Controls = std::array<float, coefficientCount>;
    static constexpr size_t bandCount = pressConstants::crossoverHz.size() + 1;
    static constexpr float sqrt2 = 1.4142135623730951f;

    static float flush(float v) { return std::abs(v) < constants::denormalFloor ? 0.0f : v; }

    static Controls coefficients(double fs, float maxCutoff, const pressConstants::Mode& m)
    {
        const float scHz = std::min(m.scHpfHz, maxCutoff);
        const float scG = static_cast<float>(std::tan(juce::MathConstants<double>::pi * static_cast<double>(scHz) / fs));
        return { EnvelopeFollower::coef(fs, m.attackMs), EnvelopeFollower::coef(fs, m.releaseMs),
                 EnvelopeFollower::coef(fs, m.slowAttackMs), EnvelopeFollower::coef(fs, m.slowReleaseMs),
                 m.slowShare, m.ratioStart, m.ratioEnd, m.upRatio, m.kneeDb, m.downStartDb, m.downEndDb,
                 m.upStartDb, m.upEndDb, m.makeupDb, m.feedback, m.preDrive, m.evenDrive, m.bandMakeup, scG };
    }

    Controls currentMode(float t) const
    {
        if (t >= 1)
            return modeTo;
        Controls m;
        for (size_t k = 0; k < m.size(); ++k)
            m[k] = std::lerp(modeFrom[k], modeTo[k], t);
        return m;
    }

    static float db(float level) { return 20.0f * std::log10(std::max(pressConstants::minLevel, level)); }
    static float linear(float gainDb) { return std::pow(10.0f, gainDb * 0.05f); }

    struct Level { float down, up, absolute; };

    struct Detector
    {
        void step(float input, const Controls& m)
        {
            const float peakLevel = peak.next(input);
            reference.next(peakLevel);
            const float key = m[feedback] <= 0 ? peakLevel : peakLevel * linear(m[feedback] * reduction);
            fast = follow(fast, key, m[attack], m[release]);
            slow = follow(slow, key, m[slowAttack], m[slowRelease]);
        }

        Level level(const Controls& m) const
        {
            const float levelDb = db(peak.value()), referenceDb = db(reference.value());
            const float releaseLevel = fast + m[slowShare] * std::max(0.0f, slow - fast);
            return { db(releaseLevel) - referenceDb, levelDb - referenceDb, levelDb };
        }

        static float follow(float state, float input, float a, float r)
        {
            const float v = input + (input > state ? a : r) * (state - input);
            return v < constants::denormalFloor ? 0.0f : v;
        }

        EnvelopeFollower peak, reference;
        float fast = 0, slow = 0, reduction = 0;
    };

    struct AutoTracker
    {
        void reset() { energyIn = energyWet = conf = avgIn = trimDb = 0; }

        void step(float pDry, float pWet, float measPole, float confPole, float trimPole, float avgPole, float minTrimDb)
        {
            using namespace pressConstants;
            if (pDry > autoAbsGate)
            {
                avgIn += avgPole * (pDry - avgIn);
                if (pDry > autoRelGate * avgIn)
                {
                    energyIn += measPole * (pDry - energyIn);
                    energyWet += measPole * (pWet - energyWet);
                    conf += confPole * (1.0f - conf);
                }
            }
            if (energyIn > autoEnergyFloor && energyWet > autoEnergyFloor)
            {
                const float rawTrim = std::clamp(10.0f * std::log10(energyIn / energyWet), minTrimDb, autoMaxTrimDb);
                trimDb = flush(trimDb + trimPole * (conf * rawTrim - trimDb));
            }
        }

        float energyIn = 0, energyWet = 0, conf = 0, avgIn = 0, trimDb = 0;
    };

    struct Gain { float linear = 1, down = 0, up = 0; };

    struct Curve
    {
        Curve(const Controls& m, float a, float direction)
            : downThreshold(std::lerp(m[downStart], m[downEnd], a)), upThreshold(std::lerp(m[upStart], m[upEnd], a)),
              kneeDb(m[knee]), downAmount(a * std::min(1.0f, 1.0f - direction)),
              upAmount(a * std::min(1.0f, 1.0f + direction)), baseMakeup(m[makeup]),
              rawDownSlope(1.0f - 1.0f / std::lerp(m[ratioStart], m[ratioEnd], a)),
              downSlope(rawDownSlope), upSlope(1.0f - 1.0f / m[upRatio]),
              colorPriorDb(m[preDrive] * pressConstants::autoPriorPreDb + m[evenDrive] * pressConstants::autoPriorEvenDb)
        {
            // Compensate the feedback detector for the portion of the gain reduction it already sees.
            downSlope /= 1.0f - m[feedback] * downAmount * downSlope;
        }

        float priorExtraDb() const
        {
            using namespace pressConstants;
            if (downAmount <= 0)
                return 0.0f;
            const float nomDown = downAmount * std::min(maxDownDb, rawDownSlope * softKnee(autoPriorNomDb - downThreshold));
            const float priorTotal = std::max(downAmount * baseMakeup, autoPriorScale * nomDown + downAmount * colorPriorDb);
            return priorTotal - downAmount * baseMakeup;
        }

        Gain gain(const Level& level, float bandTrim) const
        {
            using namespace pressConstants;
            if (downAmount <= 0 && upAmount <= 0)
                return {};
            const float down = -downAmount * std::min(maxDownDb, downSlope * softKnee(level.down - downThreshold));
            const float gate = std::clamp((level.absolute - gateLowDb) / (gateHighDb - gateLowDb), 0.0f, 1.0f);
            const float up = upAmount * gate * std::min(maxUpDb, upSlope * softKnee(upThreshold - level.up));
            return { linear(down + up + downAmount * (baseMakeup + bandTrim)), down, up };
        }

        float softKnee(float over) const
        {
            const float half = kneeDb * 0.5f;
            const float inside = std::clamp(over + half, 0.0f, kneeDb);
            return std::max(0.0f, over - half) + inside * inside / (2.0f * kneeDb);
        }

        float downThreshold, upThreshold, kneeDb, downAmount, upAmount, baseMakeup, rawDownSlope, downSlope, upSlope, colorPriorDb;
    };

    std::array<juce::dsp::LinkwitzRileyFilter<float>, bandCount - 1> filters;
    std::array<Detector, bandCount + 1> detectors;
    std::array<AutoTracker, bandCount + 1> autoTrackers;
    Smoother amount, downUp, mix, bands, modeRamp;
    std::array<Controls, pressConstants::modes.size()> preparedModes {};
    Controls modeFrom {}, modeTo {};
    size_t mode = 0;
    float attackPower = 1;
    std::array<float, 2> evenDc {}, scS1 {}, scS2 {};
    std::array<float, 2> dryLp {}, dryHs {}, wetLp {}, wetHs {};
    float dcPole = 0, weightHpfPole = 0, weightShelfPole = 0;
    float autoMeasPole = 0, autoConfPole = 0, autoTrimPole = 0, autoAvgPole = 0;
    bool wasActive = false, wasBandsActive = false, wasTrimActive = false;
    static_assert(std::atomic<float>::is_always_lock_free);
    std::atomic<float> downMeter { 0 }, upMeter { 0 }, makeupMeter { 0 };
};
} // namespace snap

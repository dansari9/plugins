#pragma once
#include "DriveConstants.h"
#include "ModuleBase.h"
#include "../common/TargetFocusMix.h"
#include <bit>
#include <cstdint>

namespace snap
{
class Drive final : public ModuleBase
{
public:
    struct Params
    {
        float amount = 0, mix = 1, target = 0, focusLo = constants::focusMinHz, focusHi = constants::focusMaxHz;
        int mode = 0;
        float flavor = 0;
    };

    void setParams(const Params& p)
    {
        amount.setTarget(p.amount), flavor.setTarget(p.flavor);
        const auto nextMode = static_cast<size_t>(std::clamp(p.mode, 0, static_cast<int>(weights.size()) - 1));
        if (nextMode != mode)
        {
            mode = nextMode;
            for (size_t m = 0; m < weights.size(); ++m)
            {
                weights[m].reset(weights[m].value());
                weights[m].setTarget(m == mode ? 1.0f : 0.0f);
            }
        }
        tfm.setParams(p.mix, p.target, p.focusLo, p.focusHi);
    }

    void prepare(double fs, int channels, int maxBlock, bool lowLatency) override
    {
        using namespace driveConstants;
        (void) logCoshLut();
        tfm.prepare(fs, channels, maxBlock, lowLatency, oversampleLatency);
        amount.prepare(fs), flavor.prepare(fs);
        for (auto& weight : weights)
            weight.prepare(fs);

        const auto poleAt = [](double rate, double hz) {
            return static_cast<float>(-std::expm1(-juce::MathConstants<double>::twoPi * std::min(hz, rate * constants::crossoverMaxFraction) / rate));
        };
        const double fs2 = 2.0 * fs;
        bass = poleAt(fs2, crunchBassHz), emphasis = poleAt(fs2, reelEmphasisHz), magnet = poleAt(fs2, reelMemoryHz);
        bumpLo = poleAt(fs2, reelBumpLoHz), bumpHi = poleAt(fs2, reelBumpHiHz), carrier = poleAt(fs2, wobbleCarrierHz);
        wobbleMod = poleAt(fs2, wobbleModHz), sheenPole = poleAt(fs2, sheenHz);
        dc = poleAt(fs, dcBlockHz), level = static_cast<float>(-std::expm1(-1000.0 / (levelMatchMs * fs)));
        for (size_t k = 0; k < 2; ++k)
        {
            pocketRoll[k] = poleAt(fs2, pocket[k].rolloffHz), reelRoll[k] = poleAt(fs2, reel[k].rolloffHz), glowRoll[k] = poleAt(fs2, glow[k].rolloffHz);
            holdStep[k] = std::min(1.0, crumble[k].rateHz / fs);
        }
        compAttack = EnvelopeFollower::coef(fs2, pocketAttackMs), compRelease = EnvelopeFollower::coef(fs2, pocketReleaseMs);
        delayCentre = static_cast<float>(fs2 * wobbleDelaySeconds), delaySwing = static_cast<float>(fs2 * wobbleSwingSeconds);
        delay.setSize(channels, static_cast<int>(std::ceil(delayCentre + delaySwing)) + 2);
        reset();
    }

    void reset() override
    {
        tfm.reset(), delay.clear();
        state = {};
        amount.reset(amount.targetValue()), flavor.reset(flavor.targetValue());
        for (size_t m = 0; m < weights.size(); ++m)
            weights[m].reset(m == mode ? 1.0f : 0.0f);
    }

    int latency() const override { return tfm.latency(); }
    void setLowLatency(bool low) override { tfm.setLowLatency(low); }

    void process(juce::AudioBuffer<float>& io, int n) override
    {
        using namespace driveConstants;
        const juce::ScopedNoDenormals noDenormals;
        tfm.begin(io, n);
        inMeter = addedMeter = 0.0f;
        const int channels = io.getNumChannels();

        bool weightsSteady = true;
        for (size_t m = 0; m < weights.size(); ++m)
            weightsSteady &= !weights[m].isSmoothing();
        if (weightsSteady && !amount.isSmoothing() && !flavor.isSmoothing())
        {
            const float a = amount.value();
            if (a <= 0.0f)
            {
                for (int c = 0; c < channels; ++c)
                {
                    auto& s = state[static_cast<size_t>(c)];
                    if (s.wasActive)
                        clearActiveState(c, s);
                    auto* ptr = io.getWritePointer(c);
                    float localIn = inMeter;
                    for (int i = 0; i < n; ++i)
                    {
                        const float xAligned = pushUp(s, ptr[i]);
                        localIn = std::max(localIn, std::abs(xAligned));
                        ptr[i] = xAligned;
                    }
                    inMeter = localIn;
                }
                tfm.end(io, n);
                return;
            }
            const float f = 0.5f * (flavor.value() + 1.0f);
            SampleCoefs sc;
            fillCoefs(sc, a, mode == 0, mode == 1, mode == 2, mode == 3);
            switch (mode)
            {
                case 0: processSteadyMode<0>(io, n, channels, a, f, sc); break;
                case 1: processSteadyMode<1>(io, n, channels, a, f, sc); break;
                case 2: processSteadyMode<2>(io, n, channels, a, f, sc); break;
                case 3: processSteadyMode<3>(io, n, channels, a, f, sc); break;
                case 4: processSteadyMode<4>(io, n, channels, a, f, sc); break;
                case 5: processSteadyMode<5>(io, n, channels, a, f, sc); break;
            }
            tfm.end(io, n);
            return;
        }

        for (int i = 0; i < n; ++i)
        {
            const float a = amount.next(), f = 0.5f * (flavor.next() + 1.0f);
            std::array<float, flavorLabels.size()> w;
            for (size_t m = 0; m < w.size(); ++m)
                w[m] = weights[m].next();

            if (a <= 0.0f)
            {
                for (int c = 0; c < channels; ++c)
                {
                    auto& s = state[static_cast<size_t>(c)];
                    const float xAligned = pushUp(s, io.getSample(c, i));
                    if (s.wasActive)
                        clearActiveState(c, s);
                    inMeter = std::max(inMeter, std::abs(xAligned));
                    io.setSample(c, i, xAligned);
                }
                continue;
            }

            const bool needOs = w[0] > 0.0f || w[1] > 0.0f || w[2] > 0.0f || w[3] > 0.0f || w[5] > 0.0f;
            const bool needSheen = w[0] > 0.0f || w[1] > 0.0f || w[2] > 0.0f || w[3] > 0.0f;
            SampleCoefs sc;
            fillCoefs(sc, a, w[0] > 0.0f, w[1] > 0.0f, w[2] > 0.0f, w[3] > 0.0f);

            for (int c = 0; c < channels; ++c)
            {
                auto& s = state[static_cast<size_t>(c)];
                s.wasActive = true;
                const float xAligned = pushUp(s, io.getSample(c, i));
                float x0 = 0.0f, x1 = 0.0f, sh0 = 0.0f, sh1 = 0.0f;
                if (needOs)
                {
                    upsample2x(s, x0, x1);
                    if (needSheen)
                    {
                        sh0 = computeSheen(s, x0, sc);
                        sh1 = computeSheen(s, x1, sc);
                    }
                }

                float delta = 0.0f;
                if (w[0] > 0.0f) delta += w[0] * (renderMode<0>(c, s, xAligned, x0, x1, sh0, sh1, a, f, sc) - xAligned);
                if (w[1] > 0.0f) delta += w[1] * (renderMode<1>(c, s, xAligned, x0, x1, sh0, sh1, a, f, sc) - xAligned);
                if (w[2] > 0.0f) delta += w[2] * (renderMode<2>(c, s, xAligned, x0, x1, sh0, sh1, a, f, sc) - xAligned);
                if (w[3] > 0.0f) delta += w[3] * (renderMode<3>(c, s, xAligned, x0, x1, sh0, sh1, a, f, sc) - xAligned);
                if (w[4] > 0.0f) delta += w[4] * (renderMode<4>(c, s, xAligned, x0, x1, sh0, sh1, a, f, sc) - xAligned);
                if (w[5] > 0.0f) delta += w[5] * (renderMode<5>(c, s, xAligned, x0, x1, sh0, sh1, a, f, sc) - xAligned);

                inMeter = std::max(inMeter, std::abs(xAligned));
                const float added = a * delta;
                io.setSample(c, i, xAligned + added);
                addedMeter = std::max(addedMeter, std::abs(added));
            }
        }
        tfm.end(io, n);
    }
    // Audio thread, for the display: the largest input sample and the largest change the shaping made (before mix,
    // target and focus) in the last process call.
    float inPeak() const { return inMeter; }
    float addedPeak() const { return addedMeter; }

private:
    static constexpr size_t halfbandPairs = driveConstants::halfbandTaps.size();
    static constexpr size_t halfbandBuf = 2 * halfbandPairs; // 12

    struct Adaa1 { double x = 0, F = 0; bool primed = false; };
    struct GridAdaa { double x = 0; bool primed = false; };
    struct Downsampler
    {
        std::array<float, halfbandBuf> ev {};
        std::array<float, halfbandPairs + 1> od {};
    };
    struct Tape { float pre = 0, memory = 0, de = 0, lo = 0, hi = 0, roll = 0; Adaa1 adaa; };
    struct Hold { double phase = 1; float sample = 0; };
    struct Level { float dry = 0, wet = 0, offset = 0; };

    struct SampleCoefs
    {
        float sheenDrv = 1, sheenInvDrv = 1, sheenB = 0, sheenTb = 0;
        std::array<float, 2> crunchInDrv {}, crunchInInv {}, crunchOutDrv {}, crunchOutInv {}, crunchB {}, crunchTb {};
        std::array<float, 2> pocketDrv {}, pocketInv {}, pocketB {}, pocketTb {};
        std::array<float, 2> reelDrv {}, reelFb {}, reelScale {}, reelDe {};
        std::array<float, 2> glowDrv {}, glowInv {}, glowB {}, glowTb {};
    };

    struct Channel
    {
        std::array<float, halfbandBuf> upBuf {};
        bool wasActive = false;
        float bass = 0, pocketEnvelope = 0, carrier = 0, sheenLp = 0, wobbleRingMod = 0, wobbleDelayMod = 0;
        Adaa1 sheenAdaa, wobbleRingAdaa, wobbleDelayAdaa, wobbleOutAdaa;
        std::array<Adaa1, 2> crunchInAdaa, crunchOutAdaa, pocketAdaa, glowAdaa;
        std::array<GridAdaa, 2> glowGrid;
        std::array<float, 2> pocketRoll {}, glowRoll {};
        std::array<Tape, 2> tape;
        std::array<Hold, 2> hold;
        std::array<Downsampler, driveConstants::flavorLabels.size()> down;
        std::array<Level, driveConstants::flavorLabels.size()> levels;
        int write = 0;
    };

    static float lowpass(float x, float coefficient, float& z) { return z += coefficient * (x - z); }

    static void fillCoefs(SampleCoefs& sc, float a, bool m0, bool m1, bool m2, bool m3)
    {
        using namespace driveConstants;
        if (m0 || m1 || m2 || m3)
        {
            sc.sheenDrv = std::lerp(1.0f, sheenDrive, a);
            sc.sheenInvDrv = 1.0f / sc.sheenDrv;
            sc.sheenB = a * sheenBias;
            sc.sheenTb = sc.sheenB / std::sqrt(1.0f + sc.sheenB * sc.sheenB);
        }
        if (m0)
            for (size_t k = 0; k < 2; ++k)
            {
                sc.crunchInDrv[k] = std::lerp(1.0f, crunch[k].inputDrive * driveScale, a);
                sc.crunchInInv[k] = 1.0f / sc.crunchInDrv[k];
                sc.crunchOutDrv[k] = std::lerp(1.0f, crunch[k].outputDrive, a);
                sc.crunchOutInv[k] = 1.0f / sc.crunchOutDrv[k];
                sc.crunchB[k] = a * crunch[k].bias;
                sc.crunchTb[k] = std::tanh(sc.crunchB[k]);
            }
        if (m1)
            for (size_t k = 0; k < 2; ++k)
            {
                sc.pocketDrv[k] = std::lerp(1.0f, pocket[k].drive * driveScale, a);
                sc.pocketInv[k] = 1.0f / sc.pocketDrv[k];
                sc.pocketB[k] = a * pocket[k].bias;
                sc.pocketTb[k] = std::tanh(sc.pocketB[k]);
            }
        if (m2)
            for (size_t k = 0; k < 2; ++k)
            {
                sc.reelDrv[k] = std::lerp(1.0f, reel[k].drive * driveScale, a);
                sc.reelFb[k] = a * reel[k].memory;
                sc.reelScale[k] = (1.0f - sc.reelFb[k]) / sc.reelDrv[k];
                sc.reelDe[k] = (reel[k].emphasis / (1.0f + reel[k].emphasis)) * (1.0f - a * reelDeEmphasisRelax);
            }
        if (m3)
            for (size_t k = 0; k < 2; ++k)
            {
                sc.glowDrv[k] = std::lerp(1.0f, glow[k].drive * driveScale, a);
                sc.glowInv[k] = 1.0f / sc.glowDrv[k];
                sc.glowB[k] = a * glow[k].bias;
                sc.glowTb[k] = std::tanh(sc.glowB[k]);
            }
    }

    static float pushUp(Channel& s, float x)
    {
        for (size_t j = halfbandBuf - 1; j > 0; --j)
            s.upBuf[j] = s.upBuf[j - 1];
        s.upBuf[0] = x;
        return s.upBuf[halfbandBuf - 1];
    }

    static void upsample2x(const Channel& s, float& out0, float& out1)
    {
        using namespace driveConstants;
        float acc = 0.0f;
        for (size_t k = 0; k < halfbandPairs; ++k)
            acc += halfbandTaps[k] * (s.upBuf[halfbandPairs - 1 - k] + s.upBuf[halfbandPairs + k]);
        out0 = 2.0f * acc;
        out1 = s.upBuf[halfbandPairs - 1];
    }

    static float downsample2x(Downsampler& d, float y0, float y1)
    {
        using namespace driveConstants;
        for (size_t j = halfbandBuf - 1; j > 0; --j)
            d.ev[j] = d.ev[j - 1];
        d.ev[0] = y0;
        for (size_t j = halfbandPairs; j > 0; --j)
            d.od[j] = d.od[j - 1];
        d.od[0] = y1;
        float acc = 0.5f * d.od[halfbandPairs];
        for (size_t k = 0; k < halfbandPairs; ++k)
            acc += halfbandTaps[k] * (d.ev[halfbandPairs - 1 - k] + d.ev[halfbandPairs + k]);
        return acc;
    }

    void clearActiveState(int c, Channel& s)
    {
        const auto savedUp = s.upBuf;
        s = {};
        s.upBuf = savedUp;
        if (c < delay.getNumChannels())
            delay.clear(c, 0, delay.getNumSamples());
    }

    struct LogCoshLut
    {
        static constexpr int N = 512;
        static constexpr double H = 0.025, invH = 40.0, maxX = N * H;
        static constexpr double ln2 = 0.69314718055994530941723212145818;
        struct Seg { double c0, c1, c2, c3; };
        std::array<Seg, N> seg {};

        LogCoshLut()
        {
            for (int i = 0; i < N; ++i)
            {
                const double x0 = i * H, x1 = (i + 1) * H;
                const double y0 = std::log1p(std::exp(-2.0 * x0));
                const double y1 = std::log1p(std::exp(-2.0 * x1));
                const double m0 = H * (std::tanh(x0) - 1.0);
                const double m1 = H * (std::tanh(x1) - 1.0);
                const double dy = y1 - y0;
                seg[static_cast<size_t>(i)] = { y0, m0, 3.0 * dy - 2.0 * m0 - m1, m0 + m1 - 2.0 * dy };
            }
        }

        double eval(double u) const
        {
            const double au = std::abs(u);
            if (au >= maxX)
                return au - ln2;
            const double pos = au * invH;
            const auto idx = static_cast<size_t>(pos);
            const double t = pos - static_cast<double>(idx);
            const auto& s = seg[idx];
            return au - ln2 + ((s.c3 * t + s.c2) * t + s.c1) * t + s.c0;
        }
    };

    static const LogCoshLut& logCoshLut()
    {
        static const LogCoshLut table;
        return table;
    }

    // Fast C1 cubic-Hermite LUT log(cosh(u)) accurate to 2e-9 (derivative error < 2.5e-7, -132 dB).
    static double logCosh(double u) { return logCoshLut().eval(u); }

    static float adaaTanh(double u, Adaa1& st)
    {
        const double F = logCosh(u);
        if (!st.primed)
        {
            st.primed = true;
            st.x = u;
            st.F = F;
            return static_cast<float>(std::tanh(u));
        }
        const double du = u - st.x;
        const double y = std::abs(du) < driveConstants::adaaEpsilon
                             ? std::tanh(0.5 * (u + st.x))
                             : (F - st.F) / du;
        st.x = u;
        st.F = F;
        return static_cast<float>(y);
    }

    static float adaaSoftClip(double u, Adaa1& st)
    {
        const double F = std::sqrt(1.0 + u * u);
        if (!st.primed)
        {
            st.primed = true;
            st.x = u;
            st.F = F;
            return static_cast<float>(u / F);
        }
        const double du = u - st.x;
        double y;
        if (std::abs(du) < driveConstants::adaaEpsilon)
        {
            const double um = 0.5 * (u + st.x);
            y = um / std::sqrt(1.0 + um * um);
        }
        else
            y = (F - st.F) / du;
        st.x = u;
        st.F = F;
        return static_cast<float>(y);
    }

    static float biasedClip(float x, float bias, float tanhBias, float drive, float invDrive, Adaa1& st)
    {
        const double u = static_cast<double>(drive) * static_cast<double>(x) + static_cast<double>(bias);
        return (adaaTanh(u, st) - tanhBias) * invDrive;
    }

    float computeSheen(Channel& s, float xu, const SampleCoefs& sc) const
    {
        const float hi = xu - lowpass(xu, sheenPole, s.sheenLp);
        const double u = static_cast<double>(sc.sheenDrv) * static_cast<double>(hi) + static_cast<double>(sc.sheenB);
        return (adaaSoftClip(u, s.sheenAdaa) - sc.sheenTb) * sc.sheenInvDrv;
    }

    static double glowGridAnti(double x, double knee, double k)
    {
        if (x <= knee)
            return 0.5 * x * x;
        const double u = x - knee;
        const double ku = k * u;
        const double tail = ku < 1.0e-3
                                ? u * u * (0.5 - ku * (1.0 / 3.0 - ku * (0.25 - 0.2 * ku)))
                                : (u - std::log1p(ku) / k) / k;
        return 0.5 * knee * knee + knee * u + tail;
    }

    static float adaaGlowGrid(float xf, float kneef, float kf, GridAdaa& st)
    {
        const double x = xf, knee = kneef, k = kf;
        if (!st.primed)
        {
            st.primed = true;
            st.x = x;
            const double u = std::max(0.0, x - knee);
            return static_cast<float>(x - u + u / (1.0 + k * u));
        }
        const double xp = st.x;
        st.x = x;
        if (k <= 0.0 || (x <= knee && xp <= knee))
            return static_cast<float>(0.5 * (x + xp));
        const double dx = x - xp;
        if (std::abs(dx) < driveConstants::adaaEpsilon)
        {
            const double xm = 0.5 * (x + xp);
            const double u = std::max(0.0, xm - knee);
            return static_cast<float>(xm - u + u / (1.0 + k * u));
        }
        return static_cast<float>((glowGridAnti(x, knee, k) - glowGridAnti(xp, knee, k)) / dx);
    }

    template <size_t M>
    float renderSubsample(int c, Channel& s, float xu, float sheen, float a, float f, const SampleCoefs& sc)
    {
        using namespace driveConstants;
        if constexpr (M == 0)
        {
            const float low = lowpass(xu, bass, s.bass);
            const auto voice = [&](size_t k) {
                const auto& v = crunch[k];
                const float pre = xu + a * (v.bass * low + v.treble * (xu - low));
                const float clipped = biasedClip(pre, sc.crunchB[k], sc.crunchTb[k], sc.crunchInDrv[k], sc.crunchInInv[k], s.crunchInAdaa[k]);
                return biasedClip(clipped, 0.0f, 0.0f, sc.crunchOutDrv[k], sc.crunchOutInv[k], s.crunchOutAdaa[k]) + a * v.sheen * sheen;
            };
            return std::lerp(voice(0), voice(1), f);
        }
        else if constexpr (M == 1)
        {
            const float mag = std::abs(xu);
            const float env = lowpass(mag, 1.0f - (mag > s.pocketEnvelope ? compAttack : compRelease), s.pocketEnvelope);
            const auto voice = [&](size_t k) {
                const auto& v = pocket[k];
                const float compression = 1.0f + a * v.compand * env;
                const float clipped = biasedClip(xu / compression, sc.pocketB[k], sc.pocketTb[k], sc.pocketDrv[k], sc.pocketInv[k], s.pocketAdaa[k]);
                return lowpass(clipped * compression + a * v.sheen * sheen, pocketRoll[k], s.pocketRoll[k]);
            };
            return std::lerp(voice(0), voice(1), f);
        }
        else if constexpr (M == 2)
        {
            const auto voice = [&](size_t k) {
                const auto& v = reel[k];
                auto& t = s.tape[k];
                const float pre = xu + v.emphasis * (xu - lowpass(xu, emphasis, t.pre));
                const float recorded = adaaTanh(static_cast<double>(sc.reelDrv[k]) * pre + static_cast<double>(sc.reelFb[k]) * t.memory, t.adaa);
                lowpass(recorded, magnet, t.memory);
                const float playback = recorded * sc.reelScale[k];
                const float flat = playback - sc.reelDe[k] * (playback - lowpass(playback, emphasis, t.de));
                const float hi = lowpass(flat, bumpHi, t.hi), lo = lowpass(flat, bumpLo, t.lo);
                return lowpass(flat + v.bump * (hi - lo) + a * v.sheen * sheen, reelRoll[k], t.roll);
            };
            return std::lerp(voice(0), voice(1), f);
        }
        else if constexpr (M == 3)
        {
            const auto voice = [&](size_t k) {
                const auto& v = glow[k];
                const float bent = adaaGlowGrid(xu, v.gridKnee, a * v.gridCompression, s.glowGrid[k]);
                const float sat = biasedClip(bent, sc.glowB[k], sc.glowTb[k], sc.glowDrv[k], sc.glowInv[k], s.glowAdaa[k]);
                return lowpass(sat + a * v.sheen * sheen, glowRoll[k], s.glowRoll[k]);
            };
            return std::lerp(voice(0), voice(1), f);
        }
        else if constexpr (M == 5)
        {
            const float side = xu - lowpass(xu, carrier, s.carrier);
            const float sideMod = lowpass(side, wobbleMod, s.wobbleRingMod);
            const float delayMod = lowpass(xu, wobbleMod, s.wobbleDelayMod);
            const float ring = std::lerp(xu, xu * adaaTanh(static_cast<double>(wobbleCarrierDrive) * sideMod, s.wobbleRingAdaa), wobbleRingDepth);
            const float tap = delayCentre + delaySwing * adaaTanh(static_cast<double>(wobbleDelayDrive) * delayMod, s.wobbleDelayAdaa);
            const int size = delay.getNumSamples(), whole = static_cast<int>(tap);
            auto* samples = delay.getWritePointer(c);
            samples[s.write] = xu;
            const int first = (s.write + size - whole) % size, second = (first + size - 1) % size;
            const float delayed = std::lerp(samples[first], samples[second], tap - static_cast<float>(whole));
            s.write = (s.write + 1) % size;
            const float raw = std::lerp(ring, std::lerp(xu, delayed, wobblePhaseDepth), f);
            return wobbleCeiling * adaaTanh(static_cast<double>(raw) / wobbleCeiling, s.wobbleOutAdaa);
        }
        else
            return xu;
    }

    template <size_t M>
    float renderMode(int c, Channel& s, float xAligned, float x0, float x1, float sh0, float sh1,
                     float a, float f, const SampleCoefs& sc)
    {
        using namespace driveConstants;
        float y = xAligned;
        if constexpr (M == 4)
        {
            const auto voice = [&](size_t k) {
                auto& h = s.hold[k];
                if (h.phase >= 1.0)
                {
                    h.phase -= 1.0;
                    h.sample = std::round(xAligned * crumble[k].levels) / crumble[k].levels;
                }
                h.phase += holdStep[k];
                return h.sample;
            };
            y = std::lerp(voice(0), voice(1), f);
        }
        else
        {
            const float y0 = renderSubsample<M>(c, s, x0, sh0, a, f, sc);
            const float y1 = renderSubsample<M>(c, s, x1, sh1, a, f, sc);
            y = downsample2x(s.down[M], y0, y1);
        }

        auto& match = s.levels[M];
        // Remove the asymmetric curves' DC and match their short-term power with bounded gain.
        y -= lowpass(y, dc, match.offset);
        const float dryPower = lowpass(xAligned * xAligned, level, match.dry), wetPower = lowpass(y * y, level, match.wet);
        return y * std::clamp(std::sqrt((dryPower + levelFloor) / (wetPower + levelFloor)), minMakeup, maxMakeup);
    }

    template <size_t M>
    void processSteadyMode(juce::AudioBuffer<float>& io, int n, int channels, float a, float f, const SampleCoefs& sc)
    {
        float localIn = inMeter, localAdded = addedMeter;
        for (int c = 0; c < channels; ++c)
        {
            auto& s = state[static_cast<size_t>(c)];
            s.wasActive = true;
            auto* ptr = io.getWritePointer(c);
            for (int i = 0; i < n; ++i)
            {
                const float xAligned = pushUp(s, ptr[i]);
                float x0 = 0.0f, x1 = 0.0f, sh0 = 0.0f, sh1 = 0.0f;
                if constexpr (M != 4)
                {
                    upsample2x(s, x0, x1);
                    if constexpr (M < 4)
                    {
                        sh0 = computeSheen(s, x0, sc);
                        sh1 = computeSheen(s, x1, sc);
                    }
                }
                const float y = renderMode<M>(c, s, xAligned, x0, x1, sh0, sh1, a, f, sc);
                const float added = a * (y - xAligned);
                ptr[i] = xAligned + added;
                localIn = std::max(localIn, std::abs(xAligned));
                localAdded = std::max(localAdded, std::abs(added));
            }
        }
        inMeter = localIn;
        addedMeter = localAdded;
    }

    TargetFocusMix tfm;
    Smoother amount, flavor;
    std::array<Smoother, driveConstants::flavorLabels.size()> weights;
    std::array<Channel, 2> state;
    juce::AudioBuffer<float> delay;
    size_t mode = 0;
    float inMeter = 0, addedMeter = 0;
    float bass = 0, emphasis = 0, magnet = 0, bumpLo = 0, bumpHi = 0, carrier = 0, wobbleMod = 0, sheenPole = 0, dc = 0, level = 0;
    float compAttack = 0, compRelease = 0, delayCentre = 0, delaySwing = 0;
    std::array<float, 2> pocketRoll {}, reelRoll {}, glowRoll {};
    std::array<double, 2> holdStep {};
};
} // namespace snap

#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

// arsonist: the distortion engine. No JUCE, no allocation after construction, plain doubles; the site's
// public/dsp/arsonist-core.js is this file line for line, and both are held to the same reference vectors
// (Tests/vectors.json). The algorithm is described in DSP.md.
//
// in -> pre high-pass -> pre-emphasis -> drive gain -> 8x up (Kaiser FIR) -> asymmetric tanh / hard-clip blend with
// first-order antiderivative anti-aliasing -> 8x down -> DC block -> de-emphasis -> tone tilt -> tone low-pass
// -> loudness match (output RMS follows input RMS) -> output gain.
namespace arsonist010
{
inline constexpr int oversampling = 8, taps = 32, latency = taps; // FIR taps per phase; the engine's delay in samples
inline constexpr int firSize = oversampling * taps + 1, ringSize = 512, histSize = 64, tick = 16;
inline constexpr double bias = 0.2, eps = 1e-6, powerFloor = 1e-8, tiny = 1e-30, pi = 3.141592653589793, ln2 = 0.6931471805599453;
inline constexpr double tanhBias = 0.197375320224904; // tanh(bias)

inline double bessel0(double x)
{
    double s = 1, t = 1;
    for (int k = 1; k < 40; ++k)
    {
        const double q = x / (2 * k);
        t *= q * q, s += t;
    }
    return s;
}
inline double lncosh(double x)
{
    const double a = std::abs(x);
    return a + std::log1p(std::exp(-2 * a)) - ln2;
}
inline double clipInt(double x)
{
    const double a = std::abs(x);
    return a <= 1 ? 0.5 * x * x : a - 0.5;
}
inline double hard(double x) { return x > 1 ? 1 : x < -1 ? -1 : x; }
inline double db(double v) { return std::pow(10.0, v / 20); }
inline double flush(double v) { return std::abs(v) < tiny ? 0 : v; }

// What the editor's picture reads, written by the audio thread with relaxed stores: the input's level (linear RMS over
// 30 ms), the same against its recent top (0..1), onsets (0..1: 1 at a hit, falling away over 90 ms; the largest of the
// block just played, so a long block cannot hide one) and the output's peak since the editor last took it (exchange it with 0).
struct Feed
{
    std::atomic<float> env { 0 }, energy { 0 }, hit { 0 }, peak { 0 };
};

class Engine
{
public:
    double p[3] { 25, 50, 0 }; // drive %, tone %, output dB: what the engine moves toward
    struct { double env = 0, energy = 0, hit = 0, peak = 0, flare = 0; } feed; // peak and flare: the largest output sample and hit since the reader last zeroed them

    explicit Engine(double sampleRate = 48000)
    {
        // The one low-pass both resamplers use: Kaiser-windowed sinc at the base rate's Nyquist, unity gain at DC.
        const double m = (firSize - 1) / 2.0, beta = 8.5, fc = 0.5 / oversampling, i0 = bessel0(beta);
        double sum = 0;
        for (int k = 0; k < firSize; ++k)
        {
            const double at = k - m, r = at / m;
            const double w = bessel0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / i0;
            const double s = 2 * k == firSize - 1 ? 2 * fc : std::sin(2 * pi * fc * at) / (pi * at);
            h[(size_t) k] = s * w, sum += h[(size_t) k];
        }
        for (auto& v : h)
            v /= sum;
        prepare(sampleRate);
    }
    void prepare(double sampleRate)
    {
        fs = sampleRate;
        kParam = 1 - std::exp(-tick / (0.03 * sampleRate)); // parameters glide over 30 ms, a step every `tick` samples
        kGain = 1 - std::exp(-1 / (0.002 * sampleRate)); // and the gains follow per sample
        kRms = 1 - std::exp(-1 / (0.3 * sampleRate));
        kAgc = 1 - std::exp(-1 / (0.003 * sampleRate));
        kRise = 1 - std::exp(-1 / (0.0005 * sampleRate));
        kFast = 1 - std::exp(-1 / (0.004 * sampleRate));
        kSlow = 1 - std::exp(-1 / (0.08 * sampleRate));
        kEnv = 1 - std::exp(-1 / (0.03 * sampleRate));
        hitDecay = std::exp(-tick / (0.09 * sampleRate));
        refDecay = std::exp(-tick / (4 * sampleRate));
        dcG = pole(12);
        reset();
    }
    void reset()
    {
        for (auto& c : ch)
            c = Channel();
        power.fill(0);
        pos = 0, dpos = 0, ppos = 0, clock = 0, first = true;
        pIn = 0, pWet = 0, agc = 1;
        pFast = 0, pSlow = 0, pEnv = 0, ref = 0, hit = 0;
        feed = {};
    }
    // input, output: 1 or 2 channels of n samples; output may be the input. T: float or double.
    template <typename T>
    void process(const T* const* input, T* const* output, int channels, int n)
    {
        const int nch = std::min(2, channels);
        double wet[2] {};
        for (int i = 0; i < n; ++i)
        {
            if (clock == 0)
                control();
            clock = (clock + 1) % tick;
            gain += kGain * (gainT - gain), blend += kGain * (blendT - blend);
            trim += kGain * (trimT - trim), out += kGain * (outT - out);
            const double m = blend, fb = (1 - m) * tanhBias + m * bias;
            const double small = gain * ((1 - m) * (1 - tanhBias * tanhBias) + m); // the chain's gain for a signal too small to bend
            double pin = 0, pwet = 0;
            for (int q = 0; q < nch; ++q)
            {
                auto& c = ch[q];
                double x = (double) input[q][i];
                if (!(x >= -64 && x <= 64))
                    x = x > 64 ? 64 : x < -64 ? -64 : 0; // NaN -> 0, absurd -> +-64
                pin += x * x;
                double v = (x - c.hp) * hpG, lp = v + c.hp;
                c.hp = lp + v, x -= lp;
                v = (x - c.pe) * peG, lp = v + c.pe;
                c.pe = lp + v, x += (peA - 1) * (x - lp);
                c.hist[(size_t) pos] = x * gain;
                for (int ph = 0; ph < oversampling; ++ph)
                {
                    double acc = 0;
                    for (int j = 0, k = ph; k < firSize; ++j, k += oversampling)
                        acc += h[(size_t) k] * c.hist[(size_t) ((pos - j) & (histSize - 1))];
                    const double u = acc * oversampling + bias, l1 = lncosh(u), c1 = clipInt(u), du = u - c.u0;
                    double y;
                    if (std::abs(du) > eps)
                        y = ((1 - m) * (l1 - c.l0) + m * (c1 - c.c0)) / du;
                    else
                    {
                        const double mid = 0.5 * (u + c.u0);
                        y = (1 - m) * std::tanh(mid) + m * hard(mid);
                    }
                    c.u0 = u, c.l0 = l1, c.c0 = c1;
                    c.down[(size_t) ((dpos + ph) & (ringSize - 1))] = y - fb;
                }
                double acc = 0;
                const int top = dpos; // phase 0 of this sample: the two filters together delay by exactly `latency` samples
                for (int k = 0; k < firSize; ++k)
                    acc += h[(size_t) k] * c.down[(size_t) ((top - k) & (ringSize - 1))];
                double y = acc;
                v = (y - c.dc) * dcG, lp = v + c.dc;
                c.dc = lp + v, y -= lp;
                v = (y - c.de) * peG, lp = v + c.de;
                c.de = lp + v, y += (deA - 1) * (y - lp);
                v = (y - c.tilt) * tiltG, lp = v + c.tilt;
                c.tilt = lp + v, y += (tiltA - 1) * (y - lp);
                const double v3 = y - c.ic2, v1 = a1 * c.ic1 + a2 * v3, v2 = c.ic2 + a2 * c.ic1 + a3 * v3;
                c.ic1 = 2 * v1 - c.ic1, c.ic2 = 2 * v2 - c.ic2;
                wet[q] = v2, pwet += v2 * v2;
            }
            pin /= nch, pwet /= nch;
            pos = (pos + 1) & (histSize - 1), dpos = (dpos + oversampling) & (ringSize - 1);
            // Loudness match: the output's 300 ms RMS is held to the input's (as it was `latency` samples ago), less a
            // trim that grows with drive. Out of silence the gain is the one a small signal needs, so nothing starts loud;
            // it rises in half a millisecond and falls in three.
            const double late = power[(size_t) ppos];
            power[(size_t) ppos] = pin, ppos = (ppos + 1) % latency;
            pIn += kRms * (late + tiny - pIn), pWet += kRms * (pwet + tiny - pWet);
            const double want = std::min(4.0, std::max(0.001, std::sqrt((pIn + powerFloor) / (pWet + powerFloor * small * small))));
            agc += (want > agc ? kRise : kAgc) * (want - agc);
            const double g = agc * trim * out;
            for (int q = 0; q < nch; ++q)
            {
                const double y = wet[q] * g;
                output[q][i] = (T) y;
                feed.peak = std::max(feed.peak, std::abs(y));
            }
            pFast += kFast * (pin + tiny - pFast), pSlow += kSlow * (pin + tiny - pSlow), pEnv += kEnv * (pin + tiny - pEnv);
        }
    }

private:
    struct Channel
    {
        std::array<double, histSize> hist {};
        std::array<double, ringSize> down {};
        double hp = 0, pe = 0, dc = 0, de = 0, tilt = 0, ic1 = 0, ic2 = 0;
        double u0 = bias, l0 = lncosh(bias), c0 = clipInt(bias);
    };
    double pole(double hz) const
    {
        const double g = std::tan(pi * std::min(hz, 0.45 * fs) / fs);
        return g / (1 + g);
    }
    // Every `tick` samples of the engine's own clock (so the result never depends on how the host cuts its blocks).
    void control()
    {
        const double dT = std::min(1.0, std::max(0.0, p[0] / 100)), tT = std::min(1.0, std::max(0.0, p[1] / 100)), oT = std::min(12.0, std::max(-24.0, p[2]));
        if (first)
            d = dT, t = tT, o = oT;
        else
            d += kParam * (dT - d), t += kParam * (tT - t), o += kParam * (oT - o);
        gainT = db(3 + 39 * std::pow(d, 1.3));
        blendT = 0.5 * d * d;
        trimT = db(-2 * d);
        outT = db(o);
        hpG = pole(20 + 90 * d);
        peG = pole(700), peA = db(5 * d), deA = db(-3.5 * d);
        tiltG = pole(1500), tiltA = db(10 * (t - 0.5));
        double fc = t < 0.5 ? 1400 * std::pow(9000.0 / 1400, 2 * t) : 9000 * std::pow(20000.0 / 9000, 2 * t - 1);
        fc = std::min({ 20000.0, 0.45 * fs, fc * std::pow(2.0, 0.8 * (1 - d)) });
        const double g = std::tan(pi * fc / fs), k = 1.4142135623730951;
        a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        if (first)
            gain = gainT, blend = blendT, trim = trimT, out = outT, first = false, agc = 1 / (gain * ((1 - blend) * (1 - tanhBias * tanhBias) + blend));
        for (auto& c : ch)
            c.hp = flush(c.hp), c.pe = flush(c.pe), c.dc = flush(c.dc), c.de = flush(c.de), c.tilt = flush(c.tilt), c.ic1 = flush(c.ic1), c.ic2 = flush(c.ic2);
        // The picture's feed, from the input: level, level against its recent top, onsets.
        const double env = std::sqrt(pEnv);
        ref = std::max({ env, ref * refDecay, 1e-3 });
        const double rise = 10 * std::log10((pFast + 1e-9) / (pSlow + 1e-9));
        const double on = pFast > 1e-6 ? std::min(1.0, std::max(0.0, (rise - 3) / 6)) : 0;
        hit = std::max(on, hit * hitDecay);
        feed.env = env, feed.energy = std::min(1.0, env / ref), feed.hit = hit, feed.flare = std::max(feed.flare, hit);
    }

    std::array<double, firSize> h {};
    Channel ch[2];
    std::array<double, histSize> power {};
    double fs = 48000, kParam = 0, kGain = 0, kRms = 0, kAgc = 0, kRise = 0, kFast = 0, kSlow = 0, kEnv = 0, hitDecay = 0, refDecay = 0, dcG = 0;
    double d = 0, t = 0, o = 0, gainT = 1, blendT = 0, trimT = 1, outT = 1, gain = 1, blend = 0, trim = 1, out = 1;
    double hpG = 0, peG = 0, peA = 1, deA = 1, tiltG = 0, tiltA = 1, a1 = 0, a2 = 0, a3 = 0;
    double pIn = 0, pWet = 0, agc = 1, pFast = 0, pSlow = 0, pEnv = 0, ref = 0, hit = 0;
    int pos = 0, dpos = 0, ppos = 0, clock = 0;
    bool first = true;
};
} // namespace arsonist010

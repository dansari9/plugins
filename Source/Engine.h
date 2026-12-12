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
//
// 0.2.0 adds three parameters after the first three (their indexes and behaviour are untouched; at feedback 0, fuel 0,
// mix 100 the output is 0.1.0's: the same arithmetic, the same bits unless the compiler fuses multiply-adds, then
// equal to about 1e-13):
//   fuel      fattens, before the loudness match: lows let into the clipper, a second heavier clipper beside the first,
//             a sustain compressor on what comes out.
//   feedback  a feedbacker beside the distortion: an octave shaper and a resonator that follows the note's pitch, held
//             at the level of what was just played, swelling in slowly while a note sounds.
//   mix       the input, as late as the engine's output, against all of the above.
//
// 0.3.0 adds `type` after those (index 6, a choice): which curve bends the signal. Type 0 is the one above, by the very
// same code: at type 0 the output is 0.2.1's. The others take the same place in the chain (the same 8x oversampling,
// each with its own antiderivative for the anti-aliasing), with their own gain into the curve. A change of type is a
// 30 ms crossfade of the two curves' outputs, the new one brought to the old one's level. fat's second clipper is the
// same for every type.
namespace arsonist
{
inline constexpr int oversampling = 8, taps = 32, latency = taps; // FIR taps per phase; the engine's delay in samples
inline constexpr int firSize = oversampling * taps + 1, ringSize = 512, histSize = 64, tick = 16;
inline constexpr double bias = 0.2, eps = 1e-6, powerFloor = 1e-8, tiny = 1e-30, pi = 3.141592653589793, ln2 = 0.6931471805599453;
inline constexpr double tanhBias = 0.197375320224904; // tanh(bias)
// fuel
inline constexpr double fuelHp = 0.7, fuelShelfHz = 200, fuelShelfDb = 9, fuelPre = 0.6, fuelDeDb = 4, fatGain = 4, fatMixMax = 0.5;
inline constexpr double bodyHz = 160, bodyMix = 0.7, compSlope = 0.25, compMin = 1.0 / 64, compMax = 64;
// feedback
inline constexpr double fbHpHz = 70, fbLpHz = 700, fbFund = 0.25, fbQ = 10, fbMinHz = 55, fbMaxHz = 1100, fbLoHz = 110, fbHiHz = 2200;
inline constexpr double fbTrack = 0.3, fbSchmitt = 0.3, fbFloor = 0.05, fbLimit = 0.7, fbLevel = 1, fbRoom = 0.5, fbGate = 0.05, fbGateAbs = 3e-4, fbDuckS = 0.3, fbFull = 0.7;
// mix
inline constexpr double mixK = 0.3;
// type
inline constexpr int numTypes = 7, typeIndex = 6; // the index of `type` among the parameters
// The types, in the order the parameter counts them (and `next` walks them): mild to wild.
inline constexpr const char* typeIds[numTypes] { "soft", "tube", "hard", "fuzz", "fold", "rect", "crush" }; // short, fixed: for state and code
inline constexpr const char* typeNames[numTypes] { "soft", "tube", "hard", "fuzz", "fold", "rectify", "crush" }; // what the page shows
inline constexpr double tubeK = 0.6, tubeGain = 1.5, tubePow = 0.7, tubeBias = 0.25, hardGain = 2, fuzzGain = 2, fuzzBias = 0.04, fuzzFloor = 0.5;
inline constexpr double foldGain = 1.25, rectGain = 2.5, rectPow = 0.45, rectFlip = 0.6, rectSmall = 0.4, crushGain = 22, crushPow = -0.27, crushOut = 2.5;
inline constexpr double fadeS = 0.03, fadePre = 0.15, mkMin = 0.125, mkMax = 8, mkS = 0.04, mkSnap = 1e-3, mkEps = 1e-9, mkHz = 4000, rho = 0.05, cap = 2;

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
inline bool exactly(double a, double b) { return ! (a < b) && ! (a > b); } // a == b, meant: the ends of a parameter are reached, and switch a stage off

// ---------------------------------------------------------------- the types' curves
// k: the type; u: the signal in the curve's own units (gain and bias applied); m: type 0's tanh / hard-clip blend, or
// crush's top step (lawAux).
// The curve itself.
inline double curve(int k, double u, double m)
{
    switch (k)
    {
        case 0: return (1 - m) * std::tanh(u) + m * hard(u);
        case 1: return u >= 0 ? std::tanh(u) : std::tanh(tubeK * u) / tubeK; // tube: soft both ways, more room below than above
        case 2: return hard(u);
        case 3: return u >= 0 ? std::tanh(u) : u < -fuzzFloor ? -fuzzFloor : u; // fuzz: a soft rail above, a hard floor below
        case 4: return std::sin(u); // fold: past the top the wave comes back down
        case 5:
        {
            const double t = std::tanh(u);
            return u >= 0 ? t : -rectFlip * t; // rectify: the lower half turned up, smaller
        }
        default:
        {
            const double q = std::floor(u + 0.5);
            return q > m ? m : q < -m ? -m : q; // crush: whole steps, up to the top one
        }
    }
}
// Its antiderivative (continuous everywhere), for the anti-aliasing.
inline double antiderivative(int k, double u, double m)
{
    switch (k)
    {
        case 0: return (1 - m) * lncosh(u) + m * clipInt(u);
        case 1: return u >= 0 ? lncosh(u) : lncosh(tubeK * u) / (tubeK * tubeK);
        case 2: return clipInt(u);
        case 3: return u >= 0 ? lncosh(u) : u < -fuzzFloor ? -fuzzFloor * u - 0.5 * fuzzFloor * fuzzFloor : 0.5 * u * u;
        case 4: return -std::cos(u);
        case 5: return u >= 0 ? lncosh(u) : -rectFlip * lncosh(u);
        default:
        {
            double q = std::floor(u + 0.5);
            q = q > m ? m : q < -m ? -m : q;
            return q * u - 0.5 * q * q;
        }
    }
}
// What each type does with the drive: g is the engine's drive gain (1.41 at drive 0 to 126 at drive 100).
// The gain into the curve,
inline double lawGain(int k, double g)
{
    switch (k)
    {
        case 0: return g;
        case 1: return tubeGain * std::pow(g, tubePow);
        case 2: return hardGain * g;
        case 3: return fuzzGain * g;
        case 4: return foldGain * std::sqrt(g);
        case 5: return rectGain * std::pow(g, rectPow);
        default: return crushGain * std::pow(g, crushPow); // crush: the steps get coarser as drive rises
    }
}
// where the signal rests on the curve (tg: that gain),
inline double lawBias(int k, double tg) { return k == 0 ? bias : k == 1 ? tubeBias * std::sqrt(tg) : k == 3 ? fuzzBias * tg : 0; }
// the scale of what comes out,
inline double lawOut(int k, double tg) { return k == 6 ? crushOut / tg : 1; }
// the curve's own setting: type 0's blend (m), crush's top step (the one nearest an output of 1),
inline double lawAux(int k, double tg, double m) { return k == 0 ? m : k == 6 ? std::max(1.0, std::floor(tg / crushOut + 0.5)) : 0; }
// and the stage's gain for a signal too small to bend (a nominal one where the curve is flat or kinked at rest; never 0).
inline double lawSmall(int k, double tg, double rest, double m)
{
    switch (k)
    {
        case 0: return tg * ((1 - m) * (1 - tanhBias * tanhBias) + m);
        case 1:
        {
            const double t = std::tanh(rest);
            return tg * (1 - t * t);
        }
        case 5: return tg * rectSmall;
        case 6: return crushOut;
        default: return tg;
    }
}
inline int typeOf(double v) { return v >= 0 ? (int) std::min(numTypes - 1.0, std::floor(v + 0.5)) : 0; } // NaN and negatives are type 0
inline double driveGain(double d) { return db(3 + 39 * std::pow(d, 1.3)); }

// The curve the engine is using for `type` at `drive01` (0..1), settled: its gain, bias and output scale, aux (type 0's
// blend, crush's top step) and dc, the curve's value at rest (the engine takes it off).
struct Shaper
{
    int type;
    double gain, bias, out, aux, dc;
};
inline Shaper shaperAt(double type, double drive01)
{
    const int k = typeOf(type);
    const double d = std::min(1.0, std::max(0.0, drive01)), m = 0.5 * d * d;
    const double gain = lawGain(k, driveGain(d)), rest = lawBias(k, gain), aux = lawAux(k, gain, m);
    return { k, gain, rest, lawOut(k, gain), aux, curve(k, rest, aux) };
}
// The static input -> output curve of `type` at `drive01`: x is the signal going into the stage (after the pre-emphasis,
// 1 = full scale), the result what the stage puts out for it (0 at x = 0; about -1..1 once it bends, tube reaches lower).
inline double transferCurve(double type, double drive01, double x)
{
    if (exactly(x, 0.0))
        return 0.0;
    const auto s = shaperAt(type, drive01);
    return s.out * (curve(s.type, s.gain * x + s.bias, s.aux) - s.dc);
}
// n points of it, x from -span to span.
inline void curvePoints(double type, double drive01, double* y, int n = 129, double span = 1)
{
    const auto s = shaperAt(type, drive01);
    for (int i = 0; i < n; ++i)
    {
        const double x = span * (2.0 * i / (n - 1) - 1);
        y[i] = exactly(x, 0.0) ? 0.0 : s.out * (curve(s.type, s.gain * x + s.bias, s.aux) - s.dc);
    }
}

// What the editor's picture reads, written by the audio thread with relaxed stores: the input's level (linear RMS over
// 30 ms), the same against its recent top (0..1), onsets (0..1: 1 at a hit, falling away over 90 ms; the largest of the
// block just played, so a long block cannot hide one), the output's peak since the editor last took it (exchange it with 0)
// and how far the feedback tone has come in (0..1).
struct Feed
{
    std::atomic<float> env { 0 }, energy { 0 }, hit { 0 }, peak { 0 }, swell { 0 };
};

class Engine
{
public:
    double p[7] { 25, 50, 0, 0, 0, 100, 0 }; // drive %, tone %, output dB, feedback %, fuel %, mix %, type 0..6: what the engine moves toward
    struct { double env = 0, energy = 0, hit = 0, peak = 0, flare = 0, swell = 0; } feed; // peak and flare: the largest output sample and hit since the reader last zeroed them; swell: how far the feedback tone has come in, 0..1

    explicit Engine(double sampleRate = 48000)
    {
        // The one low-pass both resamplers use: Kaiser-windowed sinc at the base rate's Nyquist, unity gain at DC.
        const double m = (firSize - 1) / 2.0, beta = 8.5, cut = 0.5 / oversampling, i0 = bessel0(beta);
        double sum = 0;
        for (int k = 0; k < firSize; ++k)
        {
            const double at = k - m, r = at / m;
            const double w = bessel0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / i0;
            const double s = 2 * k == firSize - 1 ? 2 * cut : std::sin(2 * pi * cut * at) / (pi * at);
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
        kComp = 1 - std::exp(-1 / (0.01 * sampleRate)); // fuel's compressor: the fast level
        kTone = 1 - std::exp(-1 / (0.03 * sampleRate)); // feedback: the tone's own level
        kGlide = 1 - std::exp(-tick / (0.04 * sampleRate)); // the resonator's pitch
        kDown = 1 - std::exp(-tick / (0.25 * sampleRate)); // the swell's fall
        holdDecay = std::exp(-tick / (4 * sampleRate));
        fadeStep = 1 / (fadeS * sampleRate), mkDecay = std::exp(-tick / (mkS * sampleRate)), mkG = 1 - std::exp(-2 * pi * mkHz / (oversampling * sampleRate)); // type: the crossfade, and the level match's way home
        fbHpG = pole(fbHpHz);
        {
            const double g = std::tan(pi * std::min(fbLpHz, 0.45 * sampleRate) / sampleRate), k = 1.4142135623730951;
            z1 = 1 / (1 + g * (g + k)), z2 = g * z1, z3 = g * z2;
        }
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
        dryAt = 0, pFat = 0, pFatSlow = 0;
        fbHp = 0, zi1 = 0, zi2 = 0, ri1 = 0, ri2 = 0, pZ = 0, pTone = 0, pUnit = 0;
        armed = false, since = 0, fEst = 220, fc = 440, hold = 0, swell = 0, toneT = 0, tone = 0, roomT = 1, room = 1;
        type = 0, typeOld = 0, fade = 1, mk = 1, lm = 0, fadeN = 0, fsA = 0, fqA = 0, fsB = 0, fqB = 0;
        feed = {};
    }
    // input, output: 1 or 2 channels of n samples; output may be the input. T: float or double.
    template <typename T>
    void process(const T* const* input, T* const* output, int channels, int n)
    {
        const int nch = std::min(2, channels);
        double wet[2] {}, late[2] {};
        for (int i = 0; i < n; ++i)
        {
            if (clock == 0)
                control();
            clock = (clock + 1) % tick;
            gain += kGain * (gainT - gain), blend += kGain * (blendT - blend);
            trim += kGain * (trimT - trim), out += kGain * (outT - out);
            fuel += kGain * (fuelT - fuel), gDry += kGain * (dryT - gDry), gWet += kGain * (wetT - gWet);
            tone += kGain * (toneT - tone), room += kGain * (roomT - room);
            const bool fat = fuel > 0;
            const double fatMix = fatMixMax * fuel, shelf = shelfA;
            const double m = blend;
            // type 0 at rest is 0.2.1's own code, sample for sample; anything else (another type, a change under way, the level
            // match still on its way home) goes through the curves below
            const bool plain = type == 0 && fade >= 1 && exactly(mk, 1), fading = fade < 1;
            const int ns = fading ? 2 : 1;
            double fb, small;
            if (plain)
            {
                fb = (1 - m) * tanhBias + m * bias;
                small = gain * ((1 - m) * (1 - tanhBias * tanhBias) + m); // the chain's gain for a signal too small to bend
            }
            else
            {
                fb = 0, small = 0; // each curve takes its own rest value off
                double wNew = 1;
                if (fading)
                {
                    // the first fadePre of a change only measures; then a raised cosine. The new curve is held at the old one's
                    // level (both measured since the change began, under mkHz, their means taken off)
                    const double at = (fade - fadePre) / (1 - fadePre);
                    wNew = at <= 0 ? 0 : 0.5 - 0.5 * std::cos(pi * at);
                    if (fadeN > 0)
                    {
                        const double va = fqA / fadeN - (fsA / fadeN) * (fsA / fadeN), vb = fqB / fadeN - (fsB / fadeN) * (fsB / fadeN);
                        mk = std::min(mkMax, std::max(mkMin, std::sqrt((std::max(0.0, va) + mkEps) / (std::max(0.0, vb) + mkEps))));
                    }
                }
                for (int s = 0; s < ns; ++s)
                {
                    const int k = s == 0 ? type : typeOld;
                    const double tg = lawGain(k, gain), rest = lawBias(k, tg), w = s == 0 ? wNew * mk : 1 - wNew;
                    sk[s] = k, srel[s] = tg / gain, sbias[s] = rest, sog[s] = lawOut(k, tg), sw[s] = w, sm[s] = lawAux(k, tg, m);
                    sdc[s] = k == 0 ? (1 - m) * tanhBias + m * bias : curve(k, rest, sm[s]);
                    small += w * lawSmall(k, tg, rest, m);
                }
            }
            double pin = 0, pwet = 0, mono = 0;
            for (int q = 0; q < nch; ++q)
            {
                auto& c = ch[q];
                double x = (double) input[q][i];
                if (!(x >= -64 && x <= 64))
                    x = x > 64 ? 64 : x < -64 ? -64 : 0; // NaN -> 0, absurd -> +-64
                pin += x * x;
                late[q] = c.dry[(size_t) dryAt], c.dry[(size_t) dryAt] = x, mono += late[q]; // the input, as late as the output will be
                double v = (x - c.hp) * hpG, lp = v + c.hp;
                c.hp = lp + v, x -= lp;
                if (fat) // fuel: the lows, into the fire
                {
                    v = (x - c.fl) * shelfG, lp = v + c.fl;
                    c.fl = lp + v, x += shelf * lp;
                }
                v = (x - c.pe) * peG, lp = v + c.pe;
                c.pe = lp + v, x += (peA - 1) * (x - lp);
                c.hist[(size_t) pos] = x * gain;
                for (int ph = 0; ph < oversampling; ++ph)
                {
                    double acc = 0;
                    for (int j = 0, k = ph; k < firSize; ++j, k += oversampling)
                        acc += h[(size_t) k] * c.hist[(size_t) ((pos - j) & (histSize - 1))];
                    const double u = acc * oversampling + bias;
                    double y;
                    if (plain)
                    {
                        const double l1 = lncosh(u), c1 = clipInt(u), du = u - c.u0;
                        if (std::abs(du) > eps)
                            y = ((1 - m) * (l1 - c.l0) + m * (c1 - c.c0)) / du;
                        else
                        {
                            const double mid = 0.5 * (u + c.u0);
                            y = (1 - m) * std::tanh(mid) + m * hard(mid);
                        }
                        c.u0 = u, c.l0 = l1, c.c0 = c1;
                    }
                    else
                    {
                        const double base = acc * oversampling;
                        y = 0;
                        for (int s = 0; s < ns; ++s)
                        {
                            const int k = sk[s];
                            double ys;
                            if (k == 0) // type 0: the lines above, on its own state
                            {
                                const double l1 = lncosh(u), c1 = clipInt(u);
                                if (c.new0)
                                    c.u0 = u, c.l0 = l1, c.c0 = c1, c.new0 = false;
                                const double du = u - c.u0;
                                if (std::abs(du) > eps)
                                    ys = ((1 - m) * (l1 - c.l0) + m * (c1 - c.c0)) / du;
                                else
                                {
                                    const double mid = 0.5 * (u + c.u0);
                                    ys = (1 - m) * std::tanh(mid) + m * hard(mid);
                                }
                                c.u0 = u, c.l0 = l1, c.c0 = c1;
                                ys -= sdc[s];
                            }
                            else
                            {
                                const double at = base * srel[s] + sbias[s], f1 = antiderivative(k, at, sm[s]);
                                if (c.sNew[s])
                                    c.su[s] = at, c.sf[s] = f1, c.sNew[s] = false;
                                const double dv = at - c.su[s];
                                ys = std::abs(dv) > eps ? (f1 - c.sf[s]) / dv : curve(k, 0.5 * (at + c.su[s]), sm[s]);
                                c.su[s] = at, c.sf[s] = f1;
                                ys = sog[s] * (ys - sdc[s]);
                            }
                            if (fading) // what the level match hears: under mkHz, about what the filters after the curve keep
                            {
                                const double low = c.sl[s] += mkG * (ys - c.sl[s]);
                                if (s == 0)
                                    fsB += low, fqB += low * low, ++fadeN;
                                else
                                    fsA += low, fqA += low * low;
                            }
                            y += sw[s] * ys;
                        }
                    }
                    if (fat) // fuel: a second clipper beside the first, 12 dB hotter and even-handed
                    {
                        const double w = fatGain * (u - bias), l2 = lncosh(w);
                        if (! c.fat)
                            c.u2 = w, c.l2 = l2, c.fat = true;
                        const double dw = w - c.u2;
                        y += fatMix * (std::abs(dw) > eps ? (l2 - c.l2) / dw : std::tanh(0.5 * (w + c.u2)));
                        c.u2 = w, c.l2 = l2;
                    }
                    else
                        c.fat = false;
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
                const double v3 = y - c.ic2, v1 = a1 * c.ic1 + a2 * v3;
                double v2 = c.ic2 + a2 * c.ic1 + a3 * v3;
                c.ic1 = 2 * v1 - c.ic1, c.ic2 = 2 * v2 - c.ic2;
                if (fat) // fuel: the input's own lows under it all, at the level the match will give the rest
                {
                    v = (late[q] - c.b1) * bodyG, lp = v + c.b1;
                    c.b1 = lp + v;
                    v = (lp - c.b2) * bodyG, lp = v + c.b2;
                    c.b2 = lp + v;
                    v2 += fuel * bodyMix * lp / agc;
                }
                wet[q] = v2, pwet += v2 * v2;
            }
            pin /= nch, pwet /= nch;
            dryAt = (dryAt + 1) % latency;
            if (fat)
            {
                // fuel: what is louder than the last 300 ms comes down, what is quieter comes up (both channels alike), before the match
                pFat += kComp * (pwet + tiny - pFat), pFatSlow += kRms * (pwet + tiny - pFatSlow);
                const double ratio = std::min(compMax, std::max(compMin, (pFat + powerFloor) / (pFatSlow + powerFloor)));
                const double squeeze = std::pow(ratio, -compSlope * fuel);
                for (int q = 0; q < nch; ++q)
                    wet[q] *= squeeze;
                pwet *= squeeze * squeeze;
            }
            pos = (pos + 1) & (histSize - 1), dpos = (dpos + oversampling) & (ringSize - 1);
            // Loudness match: the output's 300 ms RMS is held to the input's (as it was `latency` samples ago), less a
            // trim that grows with drive. Out of silence the gain is the one a small signal needs, so nothing starts loud;
            // it rises in half a millisecond and falls in three.
            const double was = power[(size_t) ppos];
            power[(size_t) ppos] = pin, ppos = (ppos + 1) % latency;
            pIn += kRms * (was + tiny - pIn), pWet += kRms * (pwet + tiny - pWet);
            double want = std::min(4.0, std::max(0.001, std::sqrt((pIn + powerFloor) / (pWet + powerFloor * small * small))));
            if (! plain)
            {
                // type: a curve that shuts on quiet signals would leave this gain at its top for the next hit; it is held to cap
                // times what a small signal needs, or to what brings a bent signal (rho or more) to the input's level, whichever is more
                want = std::min(want, std::max(cap / small, std::sqrt(pIn) / rho));
                if (fading && (fade += fadeStep) >= 1)
                {
                    fade = 1, lm = std::log(mk);
                    if (std::abs(lm) < mkSnap)
                        mk = 1, lm = 0;
                }
            }
            agc += (want > agc ? kRise : kAgc) * (want - agc);
            const double g = agc * trim * out * room;
            double sing = 0;
            if (fbOn)
            {
                // feedback: the late input, band-limited; its pitch from its zero crossings; rectified for the octave; a
                // resonator there; brought to one level whatever the note is doing; limited; then as loud as the swell
                // and the held level say
                double s = mono / nch;
                double v = (s - fbHp) * fbHpG, lp = v + fbHp;
                fbHp = lp + v, s -= lp;
                double v3 = s - zi2, v1 = z1 * zi1 + z2 * v3, v2 = zi2 + z2 * zi1 + z3 * v3;
                zi1 = 2 * v1 - zi1, zi2 = 2 * v2 - zi2;
                const double z = v2;
                pZ += kTone * (z * z + tiny - pZ);
                const double th = fbSchmitt * std::sqrt(pZ);
                ++since;
                if (z < -th)
                    armed = true;
                else if (armed && z > th)
                {
                    armed = false;
                    const double hz = fs / since;
                    since = 0;
                    if (hz >= fbMinHz && hz <= fbMaxHz)
                        fEst += fbTrack * (hz - fEst);
                }
                const double sh = std::abs(z) + fbFund * z;
                v3 = sh - ri2, v1 = r1 * ri1 + r2 * v3, v2 = ri2 + r2 * ri1 + r3 * v3;
                ri1 = 2 * v1 - ri1, ri2 = 2 * v2 - ri2;
                const double bp = v1 / fbQ;
                pTone += kTone * (bp * bp + tiny - pTone);
                const double unit = std::tanh(fbLimit * bp / (std::sqrt(pTone) + fbFloor * std::sqrt(hold) + 1e-9)) / fbLimit;
                pUnit += kTone * (unit * unit + tiny - pUnit);
                sing = unit * tone * trim * out;
            }
            const double gw = gWet, gd = gDry * out;
            for (int q = 0; q < nch; ++q)
            {
                const double y = (wet[q] * g + sing) * gw + late[q] * gd;
                output[q][i] = (T) y;
                feed.peak = std::max(feed.peak, std::abs(y));
            }
            pFast += kFast * (pin + tiny - pFast), pSlow += kSlow * (pin + tiny - pSlow), pEnv += kEnv * (pin + tiny - pEnv);
        }
    }

    // For the tests: the curve in use as the engine has it (type 1..6, settled: shaperAt's numbers), and whether type 0 is
    // on 0.2.1's own lines.
    Shaper shaper() const { return { type, srel[0] * gain, sbias[0], sog[0], sm[0], sdc[0] }; }
    bool plain() const { return type == 0 && fade >= 1 && exactly(mk, 1); }

private:
    struct Channel
    {
        std::array<double, histSize> hist {};
        std::array<double, ringSize> down {};
        double hp = 0, pe = 0, dc = 0, de = 0, tilt = 0, ic1 = 0, ic2 = 0;
        double u0 = bias, l0 = lncosh(bias), c0 = clipInt(bias);
        std::array<double, latency> dry {};
        double fl = 0, b1 = 0, b2 = 0, u2 = 0, l2 = lncosh(0);
        bool fat = false;
        // type: the anti-aliasing's last point for the curve in use [0] and the one being left [1] (types 1..6; type 0 keeps u0, l0, c0)
        double su[2] { 0, 0 }, sf[2] { 0, 0 }, sl[2] { 0, 0 }; // sl: each curve's output, low-passed, for the level match
        bool sNew[2] { true, true }, new0 = false;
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
        const double bT = std::min(1.0, std::max(0.0, p[3] / 100)), fT = std::min(1.0, std::max(0.0, p[4] / 100)), mT = std::min(1.0, std::max(0.0, p[5] / 100));
        const int kT = typeOf(p[6]);
        if (first)
            d = dT, t = tT, o = oT, b = bT, f = fT, mx = mT, type = kT;
        else
        {
            d += kParam * (dT - d), t += kParam * (tT - t), o += kParam * (oT - o);
            b += kParam * (bT - b), f += kParam * (fT - f), mx += kParam * (mT - mx);
            // the ends are reached, not only approached: the neutral values switch their stages off
            if (std::abs(bT - b) < 1e-5)
                b = bT;
            if (std::abs(fT - f) < 1e-5)
                f = fT;
            if (std::abs(mT - mx) < 1e-5)
                mx = mT;
        }
        gainT = db(3 + 39 * std::pow(d, 1.3));
        blendT = 0.5 * d * d;
        trimT = db(-2 * d);
        outT = db(o);
        hpG = pole(20 + 90 * d * (1 - fuelHp * f));
        peG = pole(700), peA = db(5 * d * (1 - fuelPre * f)), deA = db(-3.5 * d - fuelDeDb * f);
        tiltG = pole(1500), tiltA = db(10 * (t - 0.5));
        double lpHz = t < 0.5 ? 1400 * std::pow(9000.0 / 1400, 2 * t) : 9000 * std::pow(20000.0 / 9000, 2 * t - 1);
        lpHz = std::min({ 20000.0, 0.45 * fs, lpHz * std::pow(2.0, 0.8 * (1 - d)) });
        const double g = std::tan(pi * lpHz / fs), k = 1.4142135623730951;
        a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        fuelT = f, shelfG = pole(fuelShelfHz), shelfA = db(fuelShelfDb * f) - 1, bodyG = pole(bodyHz);
        dryT = (1 - mx) * (1 + mixK * mx), wetT = mx * (1 + mixK * (1 - mx));
        if (first)
        {
            gain = gainT, blend = blendT, trim = trimT, out = outT, first = false, agc = 1 / (gain * ((1 - blend) * (1 - tanhBias * tanhBias) + blend));
            fuel = fuelT, gDry = dryT, gWet = wetT;
            if (type != 0)
            {
                const double tg = lawGain(type, gain);
                agc = 1 / lawSmall(type, tg, lawBias(type, tg), blend);
            }
        }
        else if (fade >= 1)
        {
            if (! exactly(mk, 1))
            {
                // type: after a change the new curve's level match goes home to 1; the loudness match's gain and memory are
                // scaled the other way each step, so the output does not move
                lm *= mkDecay;
                const double next = std::abs(lm) < mkSnap ? 1 : std::exp(lm), r = next / mk;
                mk = next, agc /= r, pWet *= r * r, pFat *= r * r, pFatSlow *= r * r;
            }
            else if (kT != type)
            {
                // type: a change. The curve in use becomes the one being left; the new one starts from where the signal is.
                typeOld = type, type = kT, fade = 0, fadeN = 0, fsA = 0, fqA = 0, fsB = 0, fqB = 0;
                for (auto& c : ch)
                    c.su[1] = c.su[0], c.sf[1] = c.sf[0], c.sNew[1] = c.sNew[0], c.sNew[0] = true, c.new0 = kT == 0, c.sl[0] = 0, c.sl[1] = 0;
            }
        }
        if (exactly(fuelT, 0) && fuel < 1e-7)
            fuel = 0;
        if (exactly(dryT, 0) && gDry < 1e-9)
            gDry = 0;
        if (exactly(wetT, 1) && 1 - gWet < 1e-9)
            gWet = 1;
        pFat = flush(pFat), pFatSlow = flush(pFatSlow);
        for (auto& c : ch)
        {
            c.hp = flush(c.hp), c.pe = flush(c.pe), c.dc = flush(c.dc), c.de = flush(c.de), c.tilt = flush(c.tilt), c.ic1 = flush(c.ic1), c.ic2 = flush(c.ic2);
            c.fl = flush(c.fl), c.b1 = flush(c.b1), c.b2 = flush(c.b2);
        }
        // The picture's feed, from the input: level, level against its recent top, onsets.
        const double env = std::sqrt(pEnv);
        ref = std::max({ env, ref * refDecay, 1e-3 });
        const double rise = 10 * std::log10((pFast + 1e-9) / (pSlow + 1e-9));
        const double on = pFast > 1e-6 ? std::min(1.0, std::max(0.0, (rise - 3) / 6)) : 0;
        hit = std::max(on, hit * hitDecay);
        feed.env = env, feed.energy = std::min(1.0, env / ref), feed.hit = hit, feed.flare = std::max(feed.flare, hit);
        // feedback: the level it holds (the input's 300 ms level, slow to fall), the swell (in while something sounds, each
        // onset knocks it back, out when the input is gone) and where the resonator sits (an octave over the tracked pitch)
        fbOn = b > 0 || tone > 1e-9;
        if (fbOn)
        {
            hold = std::max(pIn, hold * holdDecay);
            const double level = std::sqrt(hold);
            const bool open = env > std::max(fbGate * level, fbGateAbs);
            swell += open ? (1 - std::exp(-tick / ((0.9 - 0.55 * b) * fs))) * (1 - swell) : -kDown * swell;
            swell *= std::exp(-on * tick / (fbDuckS * fs));
            if (swell < 1e-6)
                swell = 0;
            // as the tone comes in, everything makes room for it: a held note keeps its loudness, and the tone is what stays
            const double share = b * fbLevel * swell;
            roomT = 1 / std::sqrt(1 + fbRoom * share * share), toneT = share * level * roomT;
            if (exactly(toneT, 0) && tone < 1e-9)
                tone = 0, room = 1;
            fc += kGlide * (std::min(fbHiHz, std::max(fbLoHz, 2 * fEst)) - fc);
            const double rg = std::tan(pi * std::min(fc, 0.45 * fs) / fs), rk = 1 / fbQ;
            r1 = 1 / (1 + rg * (rg + rk)), r2 = rg * r1, r3 = rg * r2;
            fbHp = flush(fbHp), zi1 = flush(zi1), zi2 = flush(zi2), ri1 = flush(ri1), ri2 = flush(ri2);
            pZ = flush(pZ), pTone = flush(pTone), pUnit = flush(pUnit);
            feed.swell = std::min(1.0, swell * std::sqrt(pUnit) / fbFull);
        }
        else
            swell = 0, hold = 0, toneT = 0, tone = 0, roomT = 1, room = 1, feed.swell = 0;
    }

    std::array<double, firSize> h {};
    Channel ch[2];
    std::array<double, histSize> power {};
    double fs = 48000, kParam = 0, kGain = 0, kRms = 0, kAgc = 0, kRise = 0, kFast = 0, kSlow = 0, kEnv = 0, hitDecay = 0, refDecay = 0, dcG = 0;
    double d = 0, t = 0, o = 0, gainT = 1, blendT = 0, trimT = 1, outT = 1, gain = 1, blend = 0, trim = 1, out = 1;
    double hpG = 0, peG = 0, peA = 1, deA = 1, tiltG = 0, tiltA = 1, a1 = 0, a2 = 0, a3 = 0;
    double pIn = 0, pWet = 0, agc = 1, pFast = 0, pSlow = 0, pEnv = 0, ref = 0, hit = 0;
    // 0.2.0
    double kComp = 0, kTone = 0, kGlide = 0, kDown = 0, holdDecay = 0, fbHpG = 0, z1 = 0, z2 = 0, z3 = 0, r1 = 0, r2 = 0, r3 = 0;
    double b = 0, f = 0, mx = 1, fuelT = 0, fuel = 0, dryT = 0, gDry = 0, wetT = 1, gWet = 1, shelfG = 0, shelfA = 0, bodyG = 0;
    double pFat = 0, pFatSlow = 0, fbHp = 0, zi1 = 0, zi2 = 0, ri1 = 0, ri2 = 0, pZ = 0, pTone = 0, pUnit = 0;
    double fEst = 220, fc = 440, hold = 0, swell = 0, toneT = 0, tone = 0, roomT = 1, room = 1;
    // 0.3.0: type. Slot 0 is the curve in use, slot 1 the one being left.
    double fadeStep = 0, mkDecay = 0, mkG = 0, fade = 1, mk = 1, lm = 0, fsA = 0, fqA = 0, fsB = 0, fqB = 0;
    double srel[2] {}, sbias[2] {}, sdc[2] {}, sog[2] {}, sw[2] {}, sm[2] {};
    int sk[2] {}, type = 0, typeOld = 0, fadeN = 0;
    int pos = 0, dpos = 0, ppos = 0, clock = 0, dryAt = 0, since = 0;
    bool first = true, armed = false, fbOn = false;
};
} // namespace arsonist

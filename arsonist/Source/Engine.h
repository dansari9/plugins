#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

// arsonist 0.4.2: the distortion engine. No JUCE, no allocation after construction, plain doubles; the site's
// public/dsp/arsonist-core.js is this file line for line, and both are held to the same reference vectors
// (Tests/vectors*.json). The algorithm is described in DSP.md.
//
// Parameters (index order, frozen IDs):
//   0 drive     0..100 %     how hard the signal drives the oversampled clipper (with subtle tube rail sag, dynamic cathode bias,
//                            and subtle drive-scaled zero-EQ-boost low-end & high-end analog harmonic saturation)
//   1 tone      0..100 %     coupled pre-clipper voicing + post-clipper Baxandall tilt, dynamic cab/presence bell, damped speaker LPF
//   2 output   -24..+12 dB   output trim
//   3 feedback  0..100 %     closed-loop pitch-tracked resonant saturator feedback (hard-limited, input-excited bloom gate)
//   4 fuel      0..100 %     ("Fat") pre-thump + low-band transformer flux hysteresis + 8x asymmetric Triode ADAA +
//                            mono-safe sub/chest weight & quadratic bass exciter + parallel NY density + mono-safe width
//   5 mix       0..100 %     latency-aligned (32 samples) wet/dry blend
//   6 type      0..6         clipper curve: soft, tube, hard, fuzz, fold, rectify, crush (30 ms level-matched crossfade)
//   7 trash     0..100 %     (0.4.0) analog degradation (post-AGC, deterministic Mulberry32 PRNG): wow/flutter, dying-battery
//                            voltage sag & velcro sputter, torn speaker cone rattle, media wear EQ, signal-gated tape hiss
//                            & damped oxide crackle (0.4.1: magnetic dropouts and loose-jack scratch removed, hiss at 1/4)
namespace arsonist
{
inline constexpr int oversampling = 8, taps = 32, latency = taps; // FIR taps per phase; the engine's delay in samples
inline constexpr int firSize = oversampling * taps + 1, ringSize = 512, histSize = 64, tick = 16;
inline constexpr int fbRingSize = 8192, wfRingSize = 2048;
inline constexpr double bias = 0.2, eps = 1e-6, powerFloor = 1e-8, tiny = 1e-30, pi = 3.141592653589793, twoPi = 6.283185307179586, ln2 = 0.6931471805599453;
inline constexpr double tanhBias = 0.197375320224904; // tanh(bias)
// mix
inline constexpr double mixK = 0.3;
// type & trash indexes
inline constexpr int numTypes = 7, typeIndex = 6, trashIndex = 7;
inline constexpr const char* typeIds[numTypes] { "soft", "tube", "hard", "fuzz", "fold", "rect", "crush" };
inline constexpr const char* typeNames[numTypes] { "soft", "tube", "hard", "fuzz", "fold", "rectify", "crush" };
inline constexpr double tubeK = 0.6, tubeGain = 1.5, tubePow = 0.7, tubeBias = 0.25, hardGain = 2, fuzzGain = 2, fuzzBias = 0.04, fuzzFloor = 0.5;
inline constexpr double foldGain = 1.25, rectGain = 2.5, rectPow = 0.45, rectFlip = 0.6, rectSmall = 0.4;
inline constexpr double crushGain = 15.0, crushPow = -0.28, crushOut = 2.2;
inline constexpr double fadeS = 0.03, fadePre = 0.15, mkMin = 0.125, mkMax = 8, mkS = 0.04, mkSnap = 1e-3, mkEps = 1e-9, mkHz = 4000, rho = 0.05, cap = 2;
// fat (0.4.0)
inline constexpr double triPos = 2.4, triNeg = 0.75, triDrive = 1.65, triMix = 0.76, triEven = 1.05;
inline constexpr double triBiasL = 0.48, triBiasR = 0.52;
inline constexpr double xfmrDrive = 1.75, xfmrBias = 0.42;
// subtle analog band-edge saturation (0.4.2: zero-linear-gain harmonic residuals, 1x low-band flux hysteresis + 8x high-band sheen)
inline constexpr double anaLoHz = 240.0, anaLoPostHz = 60.0, anaLoK = 1.55, anaLoOdd = 0.16, anaLoEven = 0.15, anaLoFlux = 0.30;
inline constexpr double anaHiHz = 2200.0, anaHiLpHz = 16000.0, anaHiK = 1.45, anaHiOdd = 0.07, anaHiEven = 0.14;
// safety ceiling (Stage 10)
inline constexpr double ceilThresh = 0.88, ceilKnee = 0.26;
// deterministic PRNG seed for Trash
inline constexpr uint32_t rngSeed = 0xA4501731u;
// Trash hiss level against 0.4.0's (0.4.1: a quarter, -12 dB)
inline constexpr double hissLevel = 0.25;

inline uint32_t nextU32(uint32_t& s)
{
    s += 0x6D2B79F5u;
    uint32_t t = s;
    t = (t ^ (t >> 15)) * (t | 1u);
    t ^= t + (t ^ (t >> 7)) * (t | 61u);
    return t ^ (t >> 14);
}
inline double next01(uint32_t& s) { return nextU32(s) * (1.0 / 4294967296.0); }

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
inline bool exactly(double a, double b) { return ! (a < b) && ! (a > b); }
inline double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
inline double smoothstep(double a, double b, double x)
{
    const double u = clampd((x - a) / (b - a), 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}
inline double softCeil(double y)
{
    const double a = std::abs(y);
    if (a <= ceilThresh)
        return y;
    const double s = ceilThresh + ceilKnee * std::tanh((a - ceilThresh) / ceilKnee);
    return y >= 0 ? s : -s;
}
// Zero-linear-gain (f(0)=0, f'(0)=0) odd + even harmonic residuals for subtle analog low/high saturation
inline double anaLoSat(double u, double k, double odd, double even)
{
    if (exactly(u, 0.0))
        return 0.0;
    const double ku = k * u, th = std::tanh(ku);
    return odd * ((th - ku) / k) - even * th * th;
}
inline double anaHiSat(double u, double k, double odd, double even)
{
    const double ku = k * u, q = ku * ku, inv = 1.0 / (1.0 + q);
    return odd * u * (std::sqrt(inv) - 1.0) - even * q * inv;
}
// Fat 8x asymmetric Class-A Triode + pure even-order tanh^2 curve & closed-form continuous antiderivative
inline double triCurve(double w) { return w >= 0 ? std::tanh(triPos * w) / triPos : std::tanh(triNeg * w) / triNeg; }
inline double triAd(double w) { return w >= 0 ? lncosh(triPos * w) / (triPos * triPos) : lncosh(triNeg * w) / (triNeg * triNeg); }
inline double fatTriCurve(double w0, double bTri)
{
    const double th = std::tanh(w0);
    return triCurve(w0 + bTri) - triEven * th * th;
}
inline double fatTriAd(double w0, double bTri) { return triAd(w0 + bTri) - triEven * (w0 - std::tanh(w0)); }

// ---------------------------------------------------------------- the types' curves
inline double curve(int k, double u, double m)
{
    switch (k)
    {
        case 0: return (1 - m) * std::tanh(u) + m * hard(u);
        case 1: return u >= 0 ? std::tanh(u) : std::tanh(tubeK * u) / tubeK;
        case 2: return hard(u);
        case 3: return u >= 0 ? std::tanh(u) : u < -fuzzFloor ? -fuzzFloor : u;
        case 4: return std::sin(u);
        case 5:
        {
            const double t = std::tanh(u);
            return u >= 0 ? t : -rectFlip * t;
        }
        default:
        {
            const double q = std::floor(u + 0.5);
            return q > m ? m : q < -m ? -m : q;
        }
    }
}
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
        default: return crushGain * std::pow(g, crushPow);
    }
}
inline double lawBias(int k, double tg) { return k == 0 ? bias : k == 1 ? tubeBias * std::sqrt(tg) : k == 3 ? fuzzBias * tg : 0; }
inline double lawOut(int k, double tg) { return k == 6 ? crushOut / tg : 1; }
inline double lawAux(int k, double tg, double m) { return k == 0 ? m : k == 6 ? std::max(1.0, std::floor(tg / crushOut + 0.5)) : 0; }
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
inline int typeOf(double v) { return v >= 0 ? (int) std::min(numTypes - 1.0, std::floor(v + 0.5)) : 0; }
inline double driveGain(double d) { return db(3 + 39 * std::pow(d, 1.3)); }

struct Shaper
{
    int type;
    double gain, bias, out, aux, dc;
};
inline Shaper shaperAt(double type, double drive01)
{
    const int k = typeOf(type);
    const double d = clampd(drive01, 0.0, 1.0), m = 0.5 * d * d;
    const double gain = lawGain(k, driveGain(d)), rest = lawBias(k, gain), aux = lawAux(k, gain, m);
    return { k, gain, rest, lawOut(k, gain), aux, curve(k, rest, aux) };
}
inline double transferCurve(double type, double drive01, double x)
{
    if (exactly(x, 0.0))
        return 0.0;
    const auto s = shaperAt(type, drive01);
    return s.out * (curve(s.type, s.gain * x + s.bias, s.aux) - s.dc);
}
inline void curvePoints(double type, double drive01, double* y, int n = 129, double span = 1)
{
    const auto s = shaperAt(type, drive01);
    for (int i = 0; i < n; ++i)
    {
        const double x = span * (2.0 * i / (n - 1) - 1);
        y[i] = exactly(x, 0.0) ? 0.0 : s.out * (curve(s.type, s.gain * x + s.bias, s.aux) - s.dc);
    }
}

// Audio thread -> editor telemetry (relaxed atomics).
struct Feed
{
    std::atomic<float> env { 0 }, energy { 0 }, hit { 0 }, peak { 0 }, swell { 0 };
    std::atomic<float> fbFreq { 0 }, dropout { 0 }, crackle { 0 }, sag { 0 };
};

class Engine
{
public:
    double p[8] { 25, 50, 0, 0, 0, 100, 0, 0 }; // drive %, tone %, output dB, feedback %, fuel %, mix %, type 0..6, trash %
    struct
    {
        double env = 0, energy = 0, hit = 0, peak = 0, flare = 0, swell = 0;
        double fbFreq = 0, dropout = 0, crackle = 0, sag = 0; // dropout: always 0 since 0.4.1 (kept for the vector format)
        double dropPeak = 0, cracklePeak = 0;                 // dropPeak: likewise always 0
    } feed;

    explicit Engine(double sampleRate = 48000)
    {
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
        triRest[0] = triCurve(triBiasL), triRest[1] = triCurve(triBiasR);
        tanhXfmr = std::tanh(xfmrBias);
        tanhFbExc = std::tanh(0.24);
        prepare(sampleRate);
    }

    void prepare(double sampleRate)
    {
        fs = sampleRate;
        kParam = 1 - std::exp(-tick / (0.03 * fs));
        kGain = 1 - std::exp(-1 / (0.002 * fs));
        kRms = 1 - std::exp(-1 / (0.3 * fs));
        kRise = 1 - std::exp(-1 / (0.015 * fs)); // Stage 8 K-weighted AGC: 15 ms rise
        kAgc = 1 - std::exp(-1 / (0.005 * fs));  // Stage 8 K-weighted AGC: 5 ms fall
        kFast = 1 - std::exp(-1 / (0.004 * fs));
        kSlow = 1 - std::exp(-1 / (0.08 * fs));
        kEnv = 1 - std::exp(-1 / (0.03 * fs));
        hitDecay = std::exp(-tick / (0.09 * fs));
        refDecay = std::exp(-tick / (4 * fs));
        holdDecay = std::exp(-tick / (2.5 * fs));
        dcG = pole(12);
        dc14G = pole(14);
        // Stage 2 & 3: Drive tube dynamics & pre/de-emphasis
        peG = pole(900);
        kSatAtt = 1 - std::exp(-1 / (0.010 * fs));
        kSatRel = 1 - std::exp(-1 / (0.075 * fs));
        // Stage 2 Fat pre-thump & transformer flux hysteresis
        thumpG = pole(120);
        xfLpG[0] = pole(260), xfLpG[1] = pole(290);
        alphaHyst = std::exp(-1 / (0.0018 * fs));
        // Stage 4b Subtle analog band-edge saturation (1x low-band flux hysteresis + 8x high-band sheen)
        anaLoG = pole(anaLoHz), anaLoPostG = pole(anaLoPostHz);
        alphaAnaFlux = std::exp(-1.0 / (0.0014 * fs));
        {
            const double fs8 = oversampling * fs;
            const double gHi = std::tan(pi * std::min(anaHiHz, 0.45 * fs) / fs8);
            anaHiG = gHi / (1.0 + gHi);
            const double gHiLp = std::tan(pi * std::min(anaHiLpHz, 0.45 * fs) / fs8);
            anaHiLpG = gHiLp / (1.0 + gHiLp);
        }
        // Stage 5 Feedback
        fbCentHpG = pole(65), fbCentLpG = pole(360);
        kCent = 1 - std::exp(-1 / (0.180 * fs));
        kEst = 1 - std::exp(-tick / (0.220 * fs));
        kGlideUp = 1 - std::exp(-tick / (0.650 * fs));
        kGlideDown = 1 - std::exp(-tick / (0.450 * fs));
        fbLoopHpG = pole(135), fbLoopLpG = pole(2100), fbDryLoG = pole(135);
        kFbGateAtt = 1 - std::exp(-1 / (0.012 * fs));
        kFbGateRel = 1 - std::exp(-1 / (0.035 * fs));
        kFbEnv = 1 - std::exp(-1 / (0.030 * fs));
        // Stage 6 Tone
        loShG = pole(380), hiShG = pole(3200);
        svfCoeffs(250.0, 0.85, cabA1, cabA2, cabA3, cabK);
        svfCoeffs(2400.0, 1.0, presA1, presA2, presA3, presK);
        // Stage 7 Fat post
        subHpG = pole(28), fatLoG = pole(180), dryLoG = pole(145);
        excHpG = pole(75), excLpG = pole(340);
        svfCoeffs(230.0, 0.75, chestA1, chestA2, chestA3, chestK);
        fatAirG = pole(8000);
        kNyAtt = 1 - std::exp(-1 / (0.0030 * fs));
        kNyRel = 1 - std::exp(-1 / (0.075 * fs));
        kNySlow = 1 - std::exp(-1 / (0.350 * fs));
        ellipG = pole(150), apHpG = pole(320), apG = pole(650);
        // Stage 8 Loudness match detector: 340 Hz HPF blended by Fat so Fat's 80-350 Hz chest/low weight stays huge & highs stay open while fat=0 stays exact broadband RMS
        kwHpG = pole(340);
        // Stage 9 Trash
        srNorm = std::sqrt(fs / 48000.0);
        kWowDrift = 1 - std::exp(-tick / (0.60 * fs));
        wowDriftGain = std::sqrt(2.0 * kWowDrift);
        kFlutJit = 1 - std::exp(-tick / (0.04 * fs));
        flutJitGain = std::sqrt(2.0 * kFlutJit);
        kDrawAtt = 1 - std::exp(-1 / (0.010 * fs));
        kDrawRel = 1 - std::exp(-1 / (0.085 * fs));
        coneLpG = pole(180);
        svfCoeffs(1450.0, 3.5, coneA1, coneA2, coneA3, coneK);
        kFlap = 1 - std::exp(-1 / (0.004 * fs));
        svfCoeffs(1300.0, 1.4, wearBellA1, wearBellA2, wearBellA3, wearBellK);
        kNgOpen = 1 - std::exp(-tick / (0.040 * fs));
        kNgClose = 1 - std::exp(-tick / (0.100 * fs));
        hissHpG = pole(320), hissLpG = pole(7500);
        svfCoeffs(2400.0, 1.8, crA1, crA2, crA3, crK);
        crackleDecay = std::exp(-tick / (0.090 * fs));
        // type crossfade
        fadeStep = 1 / (fadeS * fs);
        mkDecay = std::exp(-tick / (mkS * fs));
        mkG = 1 - std::exp(-2 * pi * mkHz / (oversampling * fs));
        reset();
    }

    void reset()
    {
        for (auto& c : ch)
            c = Channel();
        pos = 0, dpos = 0, clock = 0, dryAt = 0, fbPos = 0, wfPos = 0, first = true;
        satEnv = 0, anaT = 0, ana = 0;
        pIn = 0, pInHold = 0, pInHoldK = 0, pInK = 0, pWetK = 0, agc = 1;
        pFast = 0, pSlow = 0, pEnv = 0, ref = 0, hit = 0;
        // feedback state
        fbCentHp = 0, fbCentLp = 0, fbCentLp2 = 0, zPrev = 0, pCentZ = 0, pCentD = 0;
        fbDryHp = 0, fbDryLo = 0;
        fEst = 180, fcFb = 360, bloomHold = 0, fbGateT = 0, fbGate = 0, pFb = 0;
        fbAmt = 0, fbOn = false;
        // fat mono/NY/M-S state
        drySubHp = 0, dryLoS = 0, loM1 = 0, loM2 = 0, excHp = 0, excLp = 0;
        envNY = 0, envSlow = 0, ellipS = 0, apHpS = 0, fatAp = 0;
        // type state
        type = 0, typeOld = 0, fade = 1, mk = 1, lm = 0, fadeN = 0, fsA = 0, fqA = 0, fsB = 0, fqB = 0;
        // trash state
        rng = rngSeed;
        trAmt = 0, trOn = false;
        phWow = 0, phFlut = 0, phAzim = 0, wowDrift = 0, flutJit = 0;
        iDraw = 0, sagNow = 0;
        noiseGate = 0, ngSm = 0, crackleHold = 0, crackleNow = 0;
        feed = {};
    }

    template <typename T>
    void process(const T* const* input, T* const* output, int channels, int n)
    {
        const int nch = std::min(2, channels);
        double pre[2] {}, wet[2] {}, late[2] {}, ydc[2] {}, sig[2] {};
        for (int i = 0; i < n; ++i)
        {
            if (clock == 0)
                control();
            clock = (clock + 1) % tick;
            gain += kGain * (gainT - gain), blend += kGain * (blendT - blend);
            trim += kGain * (trimT - trim), out += kGain * (outT - out);
            fuel += kGain * (fuelT - fuel), gDry += kGain * (dryT - gDry), gWet += kGain * (wetT - gWet);
            fbAmt += kGain * (b - fbAmt), trAmt += kGain * (tr - trAmt);
            ngSm += kGain * (noiseGate - ngSm), ana += kGain * (anaT - ana);
            fbGate += (fbGateT > fbGate ? kFbGateAtt : kFbGateRel) * (fbGateT - fbGate);
            if (exactly(fbGateT, 0.0) && fbGate < 1e-6)
                fbGate = 0;

            const bool fat = fuel > 0;
            const double fEff = fat ? fuel * (1.45 - 0.45 * fuel) : 0.0;
            const bool activeFb = fbOn;
            const bool activeTr = trAmt > 0;
            const bool activeAna = ana > 0;
            const double m = blend;
            const bool plain = type == 0 && fade >= 1 && exactly(mk, 1), fading = fade < 1;
            const int ns = fading ? 2 : 1;
            double fbRest, small, fbScale = 1.0;
            if (plain)
            {
                fbRest = (1 - m) * tanhBias + m * bias;
                small = gain * ((1 - m) * (1 - tanhBias * tanhBias) + m);
            }
            else
            {
                fbRest = 0, small = 0;
                double wNew = 1;
                if (fading)
                {
                    const double at = (fade - fadePre) / (1 - fadePre);
                    wNew = at <= 0 ? 0 : 0.5 - 0.5 * std::cos(pi * at);
                    if (fadeN > 0)
                    {
                        const double va = fqA / fadeN - (fsA / fadeN) * (fsA / fadeN), vb = fqB / fadeN - (fsB / fadeN) * (fsB / fadeN);
                        mk = clampd(std::sqrt((std::max(0.0, va) + mkEps) / (std::max(0.0, vb) + mkEps)), mkMin, mkMax);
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
                fbScale = 1.0 / clampd(srel[0], 0.25, 2.0);
            }
            if (fat)
                small *= 1.0 + 1.5 * fEff;

            // Stage 0, 1 & 2: Input guard, late dry, pre-clipper interactive shaping
            double pin = 0, pinLate = 0, monoLate = 0, prePow = 0;
            for (int q = 0; q < nch; ++q)
            {
                auto& c = ch[q];
                double x = (double) input[q][i];
                if (! (x >= -64 && x <= 64))
                    x = x > 64 ? 64 : x < -64 ? -64 : 0;
                pin += x * x;
                late[q] = c.dry[(size_t) dryAt], c.dry[(size_t) dryAt] = x;
                pinLate += late[q] * late[q], monoLate += late[q];
                // Pre-HPF (Tone + Fat + Drive coupled)
                double v = (x - c.hp) * hpG, lp = v + c.hp;
                c.hp = lp + v, x -= lp;
                if (fat)
                {
                    // Fat pre-thump low shelf at 120 Hz
                    v = (x - c.fl) * thumpG, lp = v + c.fl;
                    c.fl = lp + v, x += thumpA * lp;
                    // Low-band transformer flux-memory hysteresis (260 Hz L / 290 Hz R)
                    v = (x - c.xfLp) * xfLpG[q], lp = v + c.xfLp;
                    c.xfLp = lp + v;
                    c.flux = alphaHyst * c.flux + (1.0 - alphaHyst) * lp;
                    const double yXf = (std::tanh(xfmrDrive * (lp + 0.38 * c.flux) + xfmrBias) - tanhXfmr) / xfmrDrive;
                    x += 0.62 * fEff * (yXf - lp);
                }
                // Tone-interactive pre-emphasis (900 Hz high shelf)
                v = (x - c.pe) * peG, lp = v + c.pe;
                c.pe = lp + v, x += (peA - 1) * (x - lp);
                pre[q] = x, prePow += x * x;
            }
            pin /= nch, pinLate /= nch, prePow /= nch;
            dryAt = (dryAt + 1) % latency;

            // Stage 1: Feedback continuous Hjorth spectral centroid estimator (2-pole 440 Hz LPF rejects snare noise & vocal formants)
            if (activeFb)
            {
                double s = monoLate / nch;
                double v = (s - fbCentHp) * fbCentHpG, lp = v + fbCentHp;
                fbCentHp = lp + v, s -= lp;
                v = (s - fbCentLp) * fbCentLpG, lp = v + fbCentLp;
                fbCentLp = lp + v;
                v = (lp - fbCentLp2) * fbCentLpG, lp = v + fbCentLp2;
                fbCentLp2 = lp + v;
                const double z = lp, dz = z - zPrev;
                zPrev = z;
                pCentZ += kCent * (z * z + tiny - pCentZ);
                pCentD += kCent * (dz * dz + tiny - pCentD);
            }

            // Stage 3: Tube rail sag & dynamic cathode bias shift
            const double preRms = std::sqrt(prePow);
            satEnv += (preRms > satEnv ? kSatAtt : kSatRel) * (preRms - satEnv);
            const double sqrtGain = std::sqrt(gain);
            const double rail = 1.0 / (1.0 + 0.14 * d * d * std::min(2.5, satEnv * sqrtGain * 0.5));
            const double dynBias = 0.28 * d * std::tanh(0.65 * satEnv * sqrtGain);
            const double effGain = gain * rail;
            const double triScale = triDrive / (1.0 + 1.15 * satEnv * effGain);

            // Stage 3b, 4, 5a, 6: Clipper (8x OS + ADAA + Fat Triode ADAA), DC block, De-emphasis, Tone stack
            for (int q = 0; q < nch; ++q)
            {
                auto& c = ch[q];
                c.hist[(size_t) pos] = pre[q] * effGain + (activeFb ? c.fbInject * fbScale : 0.0);
                const double bTri = q == 0 ? triBiasL : triBiasR;
                const double rTri = triRest[q];
                for (int ph = 0; ph < oversampling; ++ph)
                {
                    double acc = 0;
                    for (int j = 0, k = ph; k < firSize; ++j, k += oversampling)
                        acc += h[(size_t) k] * c.hist[(size_t) ((pos - j) & (histSize - 1))];
                    const double base = acc * oversampling;
                    const double u = base + bias + dynBias;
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
                        y = 0;
                        for (int s = 0; s < ns; ++s)
                        {
                            const int k = sk[s];
                            double ys;
                            if (k == 0)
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
                                const double dbias = (k == 1 || k == 3) ? dynBias : 0.0;
                                const double at = base * srel[s] + sbias[s] + dbias, f1 = antiderivative(k, at, sm[s]);
                                if (c.sNew[s])
                                    c.su[s] = at, c.sf[s] = f1, c.sNew[s] = false;
                                const double dv = at - c.su[s];
                                ys = std::abs(dv) > eps ? (f1 - c.sf[s]) / dv : curve(k, 0.5 * (at + c.su[s]), sm[s]);
                                c.su[s] = at, c.sf[s] = f1;
                                ys = sog[s] * (ys - sdc[s]);
                            }
                            if (fading)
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
                    if (fat)
                    {
                        // Fat 8x Class-A asymmetric Triode + pure even-order tanh^2 ADAA stage (operating-point calibrated)
                        const double w0 = triScale * base, f1 = fatTriAd(w0, bTri);
                        if (! c.fat)
                            c.u2 = w0, c.l2 = f1, c.fat = true;
                        const double dw = w0 - c.u2;
                        const double yTri = (std::abs(dw) > eps ? (f1 - c.l2) / dw : fatTriCurve(0.5 * (w0 + c.u2), bTri)) - rTri;
                        c.u2 = w0, c.l2 = f1;
                        y += triMix * fEff * yTri;
                    }
                    else
                        c.fat = false;
                    double yOut = y - fbRest;
                    if (activeAna)
                    {
                        // Stage 4b (high end): 8x phase-aligned 2.2-16 kHz zero-linear-gain harmonic sheen
                        double vHi = (yOut - c.anaHi1) * anaHiG, lpHi = vHi + c.anaHi1;
                        c.anaHi1 = lpHi + vHi;
                        const double hiHp = yOut - lpHi;
                        vHi = (hiHp - c.anaHi2) * anaHiLpG, lpHi = vHi + c.anaHi2;
                        c.anaHi2 = lpHi + vHi;
                        double hHi = anaHiSat(lpHi, anaHiK, anaHiOdd, anaHiEven);
                        vHi = (hHi - c.anaHiPost) * anaHiG, lpHi = vHi + c.anaHiPost;
                        c.anaHiPost = lpHi + vHi, hHi -= lpHi;
                        yOut += ana * hHi;
                    }
                    else
                        c.anaHi1 = 0, c.anaHi2 = 0, c.anaHiPost = 0;
                    c.down[(size_t) ((dpos + ph) & (ringSize - 1))] = yOut;
                }
                double acc = 0;
                const int top = dpos;
                for (int k = 0; k < firSize; ++k)
                    acc += h[(size_t) k] * c.down[(size_t) ((top - k) & (ringSize - 1))];
                double y = acc;
                // Stage 4b (low end): 1x 240 Hz flux-memory zero-linear-gain harmonic warmth (zero EQ boost)
                if (activeAna)
                {
                    double vLo = (y - c.anaLo1) * anaLoG, lpLo = vLo + c.anaLo1;
                    c.anaLo1 = lpLo + vLo;
                    c.anaFlux = alphaAnaFlux * c.anaFlux + (1.0 - alphaAnaFlux) * lpLo;
                    double hLo = anaLoSat(lpLo + anaLoFlux * c.anaFlux, anaLoK, anaLoOdd, anaLoEven);
                    vLo = (hLo - c.anaLoPost) * anaLoPostG, lpLo = vLo + c.anaLoPost;
                    c.anaLoPost = lpLo + vLo, hLo -= lpLo;
                    y += ana * hLo;
                }
                else
                    c.anaLo1 = 0, c.anaFlux = 0, c.anaLoPost = 0;
                // Stage 5a: 12 Hz DC block
                double v = (y - c.dc) * dcG, lp = v + c.dc;
                c.dc = lp + v, y -= lp;
                ydc[q] = y;
                // Stage 6: De-emphasis (900 Hz high shelf) + Damped speaker-style SVF low-pass
                v = (y - c.de) * peG, lp = v + c.de;
                c.de = lp + v, y += (deA - 1) * (y - lp);
                {
                    const double v3 = y - c.ic2, v1 = a1 * c.ic1 + a2 * v3, v2 = c.ic2 + a2 * c.ic1 + a3 * v3;
                    c.ic1 = 2 * v1 - c.ic1, c.ic2 = 2 * v2 - c.ic2;
                    wet[q] = v2;
                }
            }
            pos = (pos + 1) & (histSize - 1), dpos = (dpos + oversampling) & (ringSize - 1);

            // Stage 5b: Closed-loop resonant saturator feedback (feeds next sample's Stage 3)
            double fbAnchor = 0;
            if (activeFb)
            {
                const double gLoop = (1.26 * fbAmt + 0.16 * fbAmt * fbAmt) * (0.85 + 0.35 * d);
                const double mixBp = 0.32 + 0.26 * fbAmt;
                const double fbCeil = clampd(std::sqrt(pInHold) * effGain * 0.74, 0.05, 0.76);
                const double fbKnee = 0.56 * fbCeil;
                const double delS = clampd(2.0 * fs / fcFb - (latency + 1), 2.0, (double) (fbRingSize - 4));
                const int i0 = (int) std::floor(delS);
                const double frac = delS - i0;
                double fbPow = 0;
                for (int q = 0; q < nch; ++q)
                {
                    auto& c = ch[q];
                    double s = nch == 2 ? (0.82 * ydc[q] + 0.18 * ydc[1 - q]) : ydc[q];
                    // Loop band-limit (135 Hz HPF + 2100 Hz LPF — warm roaring amp loop)
                    double v = (s - c.fbLpHp) * fbLoopHpG, lp = v + c.fbLpHp;
                    c.fbLpHp = lp + v, s -= lp;
                    v = (s - c.fbLpLp) * fbLoopLpG, lp = v + c.fbLpLp;
                    c.fbLpLp = lp + v, s = lp;
                    // Asymmetric harmonic exciter
                    const double exc = std::tanh(1.65 * s + 0.24) - tanhFbExc;
                    // Sample-rate-invariant 2-cycle fractional comb delay (identical L/R pitch -> mono-safe lows)
                    c.fbRing[(size_t) fbPos] = exc;
                    const double d0 = c.fbRing[(size_t) ((fbPos - i0) & (fbRingSize - 1))];
                    const double d1 = c.fbRing[(size_t) ((fbPos - i0 - 1) & (fbRingSize - 1))];
                    const double del = d0 + frac * (d1 - d0);
                    // Zero-phase-at-fcFb resonant SVF bandpass (Q <= 3.2, thick harmonic roar)
                    const double v3 = del - c.fbSvf2, v1 = fbR1 * c.fbSvf1 + fbR2 * v3, v2 = c.fbSvf2 + fbR2 * c.fbSvf1 + fbR3 * v3;
                    c.fbSvf1 = 2 * v1 - c.fbSvf1, c.fbSvf2 = 2 * v2 - c.fbSvf2;
                    const double bp = fbRk * v1;
                    const double r = (1.0 - mixBp) * del + mixBp * bp;
                    c.fbInject = fbGate * gLoop * (fbCeil * std::tanh(r / fbKnee));
                    fbPow += c.fbInject * c.fbInject;
                }
                fbPos = (fbPos + 1) & (fbRingSize - 1);
                pFb += kFbEnv * (fbPow / nch + tiny - pFb);
                // Clean mono-safe <135 Hz low-end punch anchor (applied post-AGC before Tone stack so kick/bass stay solid)
                double fbLow = monoLate / nch;
                double v = (fbLow - fbDryHp) * subHpG, lp = v + fbDryHp;
                fbDryHp = lp + v, fbLow -= lp;
                v = (fbLow - fbDryLo) * fbDryLoG, lp = v + fbDryLo;
                fbDryLo = lp + v, fbLow = lp;
                fbAnchor = 0.62 * fbAmt * fbLow;
            }
            else
                ch[0].fbInject = 0, ch[1].fbInject = 0;

            // Stage 7: Fat post-stage (weight, quadratic bass exciter, chest bell, linear NY RMS density, silky air, mono-safe width, 14 Hz DC block)
            if (fat)
            {
                // 1. Subsonic 28 Hz protection HPF on wet[q] and lateMono
                for (int q = 0; q < nch; ++q)
                {
                    auto& c = ch[q];
                    const double v = (wet[q] - c.subHp) * subHpG, lp = v + c.subHp;
                    c.subHp = lp + v, wet[q] -= lp;
                }
                const double wetMono = nch == 2 ? 0.5 * (wet[0] + wet[1]) : wet[0];
                double dryM = monoLate / nch;
                {
                    double v = (dryM - drySubHp) * subHpG, lp = v + drySubHp;
                    drySubHp = lp + v, dryM -= lp;
                    v = (dryM - dryLoS) * dryLoG, lp = v + dryLoS;
                    dryLoS = lp + v, dryM = lp;
                }
                // 2. Mono-safe low-end weight (180 Hz) & quadratic even-harmonic bass exciter (75-340 Hz)
                double loM;
                {
                    double v = (wetMono - loM1) * fatLoG, lp = v + loM1;
                    loM1 = lp + v;
                    v = (lp - loM2) * fatLoG, lp = v + loM2;
                    loM2 = lp + v, loM = lp;
                }
                const double drySoft = std::tanh(1.8 * dryM) / 1.8;
                const double loSoft = std::tanh(1.6 * loM) / 1.6;
                const double weight = 0.54 * fEff * loSoft + 0.30 * fEff * (drySoft / std::max(0.65, agc));
                const double hT = std::tanh(2.5 * loM);
                double hBass = hT * hT * 1.6;
                {
                    double v = (hBass - excHp) * excHpG, lp = v + excHp;
                    excHp = lp + v, hBass -= lp;
                    v = (hBass - excLp) * excLpG, lp = v + excLp;
                    excLp = lp + v, hBass = lp;
                }
                const double monoBody = weight - 0.58 * fEff * hBass;
                // Warm chest bell at 230 Hz (Q=0.75, +5.2 dB * fEff) & silky HG-2 Air sheen AFTER NY sum (8.0 kHz, +4.2 dB * fEff)
                const double chestGain = db(5.2 * fEff) - 1.0;
                const double fatAirGain = db(4.2 * fEff) - 1.0;
                double nyIn[2] {}, nyPow = 0;
                for (int q = 0; q < nch; ++q)
                {
                    auto& c = ch[q];
                    const double v3 = wet[q] - c.ch2, v1 = chestA1 * c.ch1 + chestA2 * v3, v2 = c.ch2 + chestA2 * c.ch1 + chestA3 * v3;
                    c.ch1 = 2 * v1 - c.ch1, c.ch2 = 2 * v2 - c.ch2;
                    wet[q] += chestGain * (chestK * v1);
                    nyIn[q] = wet[q] + 0.40 * loM;
                    nyPow += nyIn[q] * nyIn[q];
                }
                // 3. Parallel New-York linear VCA RMS density path (downward peak crush, zero 1x clipping -> alias-free)
                const double nyP = nyPow / nch;
                envNY += (nyP > envNY ? kNyAtt : kNyRel) * (nyP - envNY);
                envSlow += kNySlow * (nyP - envSlow);
                const double gNy = clampd(std::pow((std::sqrt(envNY) + 1e-4) / (std::sqrt(envSlow) + 1e-4), -0.68), 0.16, 1.05);
                const double norm = 1.0 / (1.0 + 0.42 * fEff);
                for (int q = 0; q < nch; ++q)
                {
                    auto& c = ch[q];
                    const double nyOut = nyIn[q] * gNy;
                    const double y = (wet[q] + 0.68 * fEff * nyOut + monoBody) * norm;
                    // Silky HG-2 Air sheen AFTER NY sum (7.2 kHz, +1.2 dB * fEff)
                    const double va = (y - c.fatAir) * fatAirG, lpa = va + c.fatAir;
                    c.fatAir = lpa + va;
                    wet[q] = y + fatAirGain * (y - lpa);
                }
                // 4. Mono-safe stereo dimension (nch == 2)
                if (nch == 2)
                {
                    const double mid = 0.5 * (wet[0] + wet[1]);
                    double side = 0.5 * (wet[0] - wet[1]);
                    double v = (side - ellipS) * ellipG, lp = v + ellipS;
                    ellipS = lp + v;
                    const double sideHi = side - lp;
                    side = side - 0.85 * fEff * (side - sideHi) + 0.35 * fEff * sideHi;
                    v = (mid - apHpS) * apHpG, lp = v + apHpS;
                    apHpS = lp + v;
                    const double mHi = mid - lp;
                    v = (mHi - fatAp) * apG, lp = v + fatAp;
                    fatAp = lp + v;
                    const double apM = 2.0 * lp - mHi;
                    side += 0.14 * fEff * apM;
                    wet[0] = mid + side, wet[1] = mid - side;
                }
                // 5. Post-Fat 14 Hz DC block
                for (int q = 0; q < nch; ++q)
                {
                    auto& c = ch[q];
                    const double v = (wet[q] - c.fatDc) * dc14G, lp = v + c.fatDc;
                    c.fatDc = lp + v, wet[q] -= lp;
                }
            }

            // Stage 8: Fat-aware loudness match (broadband RMS at fat=0; blends 340 Hz HPF with fat so low/chest girth stays huge & highs stay open)
            const double kwBlend = 0.76 * fEff;
            double pinK = 0, pwetK = 0;
            for (int q = 0; q < nch; ++q)
            {
                auto& c = ch[q];
                double xi = late[q];
                double v = (xi - c.kwInHp) * kwHpG, lp = v + c.kwInHp;
                c.kwInHp = lp + v, xi -= kwBlend * lp;
                pinK += xi * xi;

                double xw = wet[q];
                v = (xw - c.kwWetHp) * kwHpG, lp = v + c.kwWetHp;
                c.kwWetHp = lp + v, xw -= kwBlend * lp;
                pwetK += xw * xw;
            }
            pinK /= nch, pwetK /= nch;
            pIn += kRms * (pinLate + tiny - pIn);
            pInK += kRms * (pinK + tiny - pInK), pWetK += kRms * (pwetK + tiny - pWetK);
            const double pInRef = std::max(pInK, 0.50 * fbAmt * fbGate * fbGate * pInHoldK);
            double want = clampd(std::sqrt((pInRef + powerFloor) / (pWetK + powerFloor * small * small)), 0.001, 4.0);
            if (! plain)
            {
                want = std::min(want, std::max(cap / small, std::sqrt(pInRef) / rho));
                if (fading && (fade += fadeStep) >= 1)
                {
                    fade = 1, lm = std::log(mk);
                    if (std::abs(lm) < mkSnap)
                        mk = 1, lm = 0;
                }
            }
            agc += (want > agc ? kRise : kAgc) * (want - agc);
            const double gMain = agc * trim;
            const double fbLowPost = fbAnchor * trim;
            for (int q = 0; q < nch; ++q)
            {
                auto& c = ch[q];
                double y = wet[q] * gMain + fbLowPost;
                // Stage 8b: Post-AGC Baxandall tilt shelves (380 Hz lo, 3200 Hz hi) & dynamic character bells (250 Hz cab, 2.4 kHz presence)
                double v = (y - c.tLo) * loShG, lp = v + c.tLo;
                c.tLo = lp + v, y += (loShA - 1) * lp;
                v = (y - c.tHi) * hiShG, lp = v + c.tHi;
                c.tHi = lp + v, y += (hiShA - 1) * (y - lp);
                {
                    const double v3 = y - c.cab2, v1 = cabA1 * c.cab1 + cabA2 * v3, v2 = c.cab2 + cabA2 * c.cab1 + cabA3 * v3;
                    c.cab1 = 2 * v1 - c.cab1, c.cab2 = 2 * v2 - c.cab2;
                    y += cabGain * (cabK * v1);
                }
                {
                    const double v3 = y - c.pr2, v1 = presA1 * c.pr1 + presA2 * v3, v2 = c.pr2 + presA2 * c.pr1 + presA3 * v3;
                    c.pr1 = 2 * v1 - c.pr1, c.pr2 = 2 * v2 - c.pr2;
                    y += presGain * (presK * v1);
                }
                sig[q] = y;
            }

            // Stage 9: TRASH — Analog degradation engine (post-AGC, strictly skipped when trAmt == 0)
            if (activeTr)
            {
                const double ta = trAmt;
                // 9a. Tape transport wow & flutter
                const double wowHz = 0.55 + 0.65 * ta, flutHz = 6.2 + 5.8 * ta;
                phWow += twoPi * wowHz / fs;
                if (phWow >= twoPi)
                    phWow -= twoPi;
                phFlut += twoPi * flutHz / fs;
                if (phFlut >= twoPi)
                    phFlut -= twoPi;
                phAzim += twoPi * (0.73 * wowHz) / fs;
                if (phAzim >= twoPi)
                    phAzim -= twoPi;
                const double wMs = (0.18 * ta + 1.65 * ta * ta) * (0.5 + 0.35 * std::sin(phWow) + 0.15 * wowDrift);
                const double fMs = (0.04 * ta + 0.24 * ta * ta) * (0.5 + 0.35 * std::sin(phFlut) + 0.15 * flutJit);
                double absSum = 0;
                for (int q = 0; q < nch; ++q)
                {
                    auto& c = ch[q];
                    c.wfRing[(size_t) wfPos] = sig[q];
                    const double azMs = q == 1 ? 0.022 * ta * (1.0 + std::sin(phAzim)) : 0.0;
                    const double dS = clampd((wMs + fMs + azMs) * 0.001 * fs, 0.0, (double) (wfRingSize - 4));
                    double y;
                    if (dS < 1.0)
                    {
                        const double y0 = c.wfRing[(size_t) wfPos];
                        const double y1 = c.wfRing[(size_t) ((wfPos - 1) & (wfRingSize - 1))];
                        const double y2 = c.wfRing[(size_t) ((wfPos - 2) & (wfRingSize - 1))];
                        const double y3 = c.wfRing[(size_t) ((wfPos - 3) & (wfRingSize - 1))];
                        const double u = dS;
                        const double c0 = (u - 1.0) * (u - 2.0) * (u - 3.0) * (-1.0 / 6.0);
                        const double c1 = u * (u - 2.0) * (u - 3.0) * 0.5;
                        const double c2 = u * (u - 1.0) * (u - 3.0) * (-0.5);
                        const double c3 = u * (u - 1.0) * (u - 2.0) * (1.0 / 6.0);
                        y = c0 * y0 + c1 * y1 + c2 * y2 + c3 * y3;
                    }
                    else
                    {
                        const int idx = (int) std::floor(dS);
                        const double u = dS - idx;
                        const double ym1 = c.wfRing[(size_t) ((wfPos - (idx - 1)) & (wfRingSize - 1))];
                        const double y0 = c.wfRing[(size_t) ((wfPos - idx) & (wfRingSize - 1))];
                        const double y1 = c.wfRing[(size_t) ((wfPos - (idx + 1)) & (wfRingSize - 1))];
                        const double y2 = c.wfRing[(size_t) ((wfPos - (idx + 2)) & (wfRingSize - 1))];
                        const double c0 = y0;
                        const double c1 = 0.5 * (y1 - ym1);
                        const double c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2;
                        const double c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
                        y = ((c3 * u + c2) * u + c1) * u + c0;
                    }
                    sig[q] = y, absSum += std::abs(y);
                }
                wfPos = (wfPos + 1) & (wfRingSize - 1);

                // 9b. Dying-battery starved-bias fuzz sag & smooth velcro crossover sputter
                const double mag = absSum / nch;
                iDraw += (mag > iDraw ? kDrawAtt : kDrawRel) * (mag - iDraw);
                const double sAmt = smoothstep(0.15, 1.0, ta);
                const double vAmt = smoothstep(0.35, 1.0, ta);
                const double vSag = std::max(0.40, 1.0 - 0.58 * sAmt * std::min(1.5, 2.2 * iDraw));
                sagNow = clampd((1.0 - vSag) / 0.56, 0.0, 1.0);
                const double bStarve = 0.55 * sAmt * (1.25 - vSag);
                const double restStarve = std::tanh(bStarve / vSag);
                const double thDead = 0.036 * vAmt * vAmt * (1.3 - 0.5 * vSag);
                const double thDead2 = thDead * thDead;
                const double sagMake = std::min(1.60, 1.0 / (0.58 + 0.42 * vSag));

                // 9c, 9d, 9e, 9f, 9g per channel
                const double cAmt = smoothstep(0.25, 1.0, ta);
                const double thCone = 0.24 - 0.16 * cAmt;
                // 0.4.1: hiss at a quarter of 0.4.0's level (-12 dB); x0.25 is exact, so only the level changes
                const double gHiss = hissLevel * (ngSm * (0.0018 * ta + 0.022 * ta * ta) * std::max(0.12, std::sqrt(pInHold) / 0.25));
                const double pCr = (8.0 + 55.0 * ta * ta) / fs;
                const double gCr = ngSm * (0.018 * std::pow(ta, 1.6));
                const double trMake = db(1.6 * ta + 1.7 * ta * ta);
                for (int q = 0; q < nch; ++q)
                {
                    auto& c = ch[q];
                    double y = sig[q];
                    // 9b apply sag (1st-order ADAA) & velcro
                    if (sAmt > 0)
                    {
                        const double yIn = y;
                        const double uSag = (yIn + bStarve) / vSag;
                        const double fSag = lncosh(uSag);
                        if (! c.sagInit)
                            c.sagU = uSag, c.sagF = fSag, c.sagInit = true;
                        const double duSag = uSag - c.sagU;
                        const double thSag = std::abs(duSag) > eps ? (fSag - c.sagF) / duSag : std::tanh(0.5 * (uSag + c.sagU));
                        c.sagU = uSag, c.sagF = fSag;
                        const double ySag = vSag * (thSag - restStarve);
                        const double s2 = ySag * ySag;
                        const double gVel = s2 / (s2 + thDead2 + 1e-18);
                        const double yVel = ySag * (1.0 - 0.92 * vAmt * (1.0 - gVel));
                        y = yIn + sAmt * (yVel * sagMake - yIn);
                    }
                    else
                        c.sagInit = false;
                    // PRNG draws (branch-free stream per channel per sample)
                    const double nWhite = 2.0 * next01(rng) - 1.0;
                    const double uCr = next01(rng);
                    c.flap += kFlap * (nWhite - c.flap);
                    // 9c. Broken speaker cone cry & voice-coil rattle
                    if (cAmt > 0)
                    {
                        const double v = (y - c.coneLp) * coneLpG, lp = v + c.coneLp;
                        c.coneLp = lp + v;
                        const double exc = lp;
                        const double tear = std::max(0.0, std::abs(exc) - thCone);
                        const double flap = 0.6 + 0.8 * c.flap;
                        const double uRat = std::tanh(6.0 * tear * flap) * std::tanh(10.0 * exc) + 0.35 * tear * nWhite;
                        const double v3 = uRat - c.cone2, v1 = coneA1 * c.cone1 + coneA2 * v3, v2 = c.cone2 + coneA2 * c.cone1 + coneA3 * v3;
                        c.cone1 = 2 * v1 - c.cone1, c.cone2 = 2 * v2 - c.cone2;
                        y += (0.48 * cAmt * cAmt) * (coneK * v1);
                        crackleNow = std::max(crackleNow, clampd(tear * 4.0 * cAmt, 0.0, 1.0));
                    }
                    // 9d. Analog media wear EQ (oxide LPF, 1.3 kHz broken-cab bell, mild sub roll-off)
                    {
                        double v = (y - c.wearLp) * wearLpG, lp = v + c.wearLp;
                        c.wearLp = lp + v, y = lp;
                        const double v3 = y - c.wearB2, v1 = wearBellA1 * c.wearB1 + wearBellA2 * v3, v2 = c.wearB2 + wearBellA2 * c.wearB1 + wearBellA3 * v3;
                        c.wearB1 = 2 * v1 - c.wearB1, c.wearB2 = 2 * v2 - c.wearB2;
                        y += wearBellGain * (wearBellK * v1);
                        v = (y - c.wearHp) * wearHpG, lp = v + c.wearHp;
                        c.wearHp = lp + v, y -= lp;
                    }
                    // 9e. Trash loudness makeup (0.4.1: the magnetic dropouts that shared this stage are removed)
                    y *= trMake;
                    // 9f. Signal-gated tape hiss & warm damped oxide crackle
                    {
                        double hs = nWhite * srNorm;
                        double v = (hs - c.hissHp) * hissHpG, lp = v + c.hissHp;
                        c.hissHp = lp + v, hs -= lp;
                        v = (hs - c.hissLp) * hissLpG, lp = v + c.hissLp;
                        c.hissLp = lp + v, hs = lp;
                        const double imp = uCr < pCr ? (2.0 * (uCr / pCr) - 1.0) * srNorm : 0.0;
                        const double v3 = imp - c.cr2, v1 = crA1 * c.cr1 + crA2 * v3, v2 = c.cr2 + crA2 * c.cr1 + crA3 * v3;
                        c.cr1 = 2 * v1 - c.cr1, c.cr2 = 2 * v2 - c.cr2;
                        const double crOut = crK * v1;
                        y += gHiss * hs + gCr * crOut;
                        crackleNow = std::max(crackleNow, std::min(1.0, std::abs(gCr * crOut) * 18.0));
                    }
                    // 9g. Post-Trash 14 Hz DC block
                    {
                        const double v = (y - c.trDc) * dc14G, lp = v + c.trDc;
                        c.trDc = lp + v, y -= lp;
                    }
                    sig[q] = y;
                }
            }

            // Stage 10: Transparent soft safety ceiling, latency-aligned Mix, Output trim, protective guard
            const double gw = gWet, gd = gDry;
            for (int q = 0; q < nch; ++q)
            {
                const double ySafe = gw > 0 ? softCeil(sig[q]) : 0.0;
                const double y = clampd((ySafe * gw + late[q] * gd) * out, -4.0, 4.0);
                output[q][i] = (T) y;
                feed.peak = std::max(feed.peak, std::abs(y));
            }
            pFast += kFast * (pin + tiny - pFast), pSlow += kSlow * (pin + tiny - pSlow), pEnv += kEnv * (pin + tiny - pEnv);
        }
    }

    Shaper shaper() const { return { type, srel[0] * gain, sbias[0], sog[0], sm[0], sdc[0] }; }
    bool plain() const { return type == 0 && fade >= 1 && exactly(mk, 1); }

private:
    struct Channel
    {
        std::array<double, histSize> hist {};
        std::array<double, ringSize> down {};
        std::array<double, latency> dry {};
        std::array<double, fbRingSize> fbRing {};
        std::array<double, wfRingSize> wfRing {};
        double hp = 0, pe = 0, dc = 0, de = 0, tLo = 0, tHi = 0, cab1 = 0, cab2 = 0, pr1 = 0, pr2 = 0, ic1 = 0, ic2 = 0;
        double u0 = bias, l0 = lncosh(bias), c0 = clipInt(bias);
        // subtle analog band-edge saturation (0.4.2)
        double anaLo1 = 0, anaFlux = 0, anaLoPost = 0, anaHi1 = 0, anaHi2 = 0, anaHiPost = 0;
        // fat
        double fl = 0, xfLp = 0, flux = 0, u2 = 0, l2 = 0, subHp = 0, ch1 = 0, ch2 = 0, fatAir = 0, fatDc = 0;
        bool fat = false;
        // type
        double su[2] { 0, 0 }, sf[2] { 0, 0 }, sl[2] { 0, 0 };
        bool sNew[2] { true, true }, new0 = false;
        // feedback
        double fbLpHp = 0, fbLpLp = 0, fbSvf1 = 0, fbSvf2 = 0, fbInject = 0;
        // Perceptual loudness match weighting
        double kwInHp = 0, kwWetHp = 0;
        // trash
        double sagU = 0, sagF = 0;
        bool sagInit = false;
        double flap = 0, coneLp = 0, cone1 = 0, cone2 = 0, wearLp = 0, wearB1 = 0, wearB2 = 0, wearHp = 0;
        double hissHp = 0, hissLp = 0, cr1 = 0, cr2 = 0, trDc = 0;
    };

    double pole(double hz) const
    {
        const double g = std::tan(pi * std::min(hz, 0.45 * fs) / fs);
        return g / (1 + g);
    }
    void svfCoeffs(double hz, double q, double& ca1, double& ca2, double& ca3, double& ck) const
    {
        const double g = std::tan(pi * std::min(hz, 0.45 * fs) / fs);
        ck = 1.0 / q;
        ca1 = 1.0 / (1.0 + g * (g + ck));
        ca2 = g * ca1;
        ca3 = g * ca2;
    }

    void control()
    {
        const double dT = clampd(p[0] / 100.0, 0.0, 1.0), tT = clampd(p[1] / 100.0, 0.0, 1.0), oT = clampd(p[2], -24.0, 12.0);
        const double bT = clampd(p[3] / 100.0, 0.0, 1.0), fT = clampd(p[4] / 100.0, 0.0, 1.0), mT = clampd(p[5] / 100.0, 0.0, 1.0);
        const int kT = typeOf(p[6]);
        const double trT = clampd(p[7] / 100.0, 0.0, 1.0);
        if (first)
            d = dT, t = tT, o = oT, b = bT, f = fT, mx = mT, type = kT, tr = trT;
        else
        {
            d += kParam * (dT - d), t += kParam * (tT - t), o += kParam * (oT - o);
            b += kParam * (bT - b), f += kParam * (fT - f), mx += kParam * (mT - mx), tr += kParam * (trT - tr);
            if (std::abs(dT - d) < 1e-5)
                d = dT;
            if (std::abs(bT - b) < 1e-5)
                b = bT;
            if (std::abs(fT - f) < 1e-5)
                f = fT;
            if (std::abs(mT - mx) < 1e-5)
                mx = mT;
            if (std::abs(trT - tr) < 1e-5)
                tr = trT;
        }
        gainT = db(3 + 39 * std::pow(d, 1.3));
        blendT = 0.5 * d * d;
        anaT = d;
        const double fEffC = f * (1.45 - 0.45 * f);
        const double toneComp = t < 0.5 ? -1.60 * (1.0 - 2.0 * t) : -3.00 * (2.0 * t - 1.0);
        trimT = db(-1.5 * d + 0.45 * fEffC + toneComp);
        outT = db(o);
        // Stage 2: Pre-HPF & Tone-interactive pre-emphasis
        const double hpHz = clampd((20.0 + 90.0 * d * (1.0 - 0.85 * f)) * (0.72 + 0.73 * t), 18.0, 155.0);
        hpG = pole(hpHz);
        thumpA = db((4.5 + 3.0 * d) * fEffC) - 1.0;
        peA = db(5.0 * d * (1.0 - 0.15 * f) + 3.0 * (2.0 * t - 1.0) * (0.35 + 0.65 * d));
        // Stage 6 & 8b: De-emphasis, damped speaker LPF, post-AGC Baxandall tilt shelves & dynamic character bells
        deA = db(-3.5 * d);
        const double loDb = t < 0.5 ? 2.4 * (1.0 - 2.0 * t) : -3.8 * (2.0 * t - 1.0);
        loShA = db(loDb);
        const double hiDb = t < 0.5 ? -4.5 * (1.0 - 2.0 * t) : 2.8 * (2.0 * t - 1.0);
        hiShA = db(hiDb);
        cabGain = t < 0.5 ? db(2.1 * (1.0 - 2.0 * t)) - 1.0 : 0.0;
        presGain = t >= 0.5 ? db(6.5 * (2.0 * t - 1.0)) - 1.0 : 0.0;
        double lpHz = t < 0.5 ? 950.0 * std::pow(7500.0 / 950.0, 2.0 * t) : 7500.0 * std::pow(18500.0 / 7500.0, 2.0 * t - 1.0);
        lpHz = std::min({ 19500.0, 0.45 * fs, lpHz * std::pow(2.0, 0.75 * (1.0 - d)) });
        const double qLp = t > 0.15 ? 0.62 + 0.22 * std::sin(pi * std::min(1.0, (t - 0.15) / 0.85)) : 0.62;
        double lpK;
        svfCoeffs(lpHz, qLp, a1, a2, a3, lpK);
        // Fat & Mix targets
        fuelT = f;
        dryT = (1 - mx) * (1 + mixK * mx), wetT = mx * (1 + mixK * (1 - mx));
        // Trash wear EQ coefficients (when needed)
        if (tr > 0 || trAmt > 0)
        {
            const double fWear = 18500.0 * std::pow(3600.0 / 18500.0, std::pow(tr, 1.25));
            wearLpG = pole(fWear);
            wearBellGain = db(2.6 * std::pow(tr, 1.5)) - 1.0;
            wearHpG = pole(20.0 + 20.0 * tr * tr);
        }
        if (first)
        {
            gain = gainT, blend = blendT, trim = trimT, out = outT, ana = anaT, first = false;
            fuel = fuelT, gDry = dryT, gWet = wetT, fbAmt = b, trAmt = tr;
            agc = 1.0 / (gain * ((1 - blend) * (1 - tanhBias * tanhBias) + blend));
            if (type != 0)
            {
                const double tg = lawGain(type, gain);
                agc = 1.0 / lawSmall(type, tg, lawBias(type, tg), blend);
            }
            if (fuel > 0)
                agc /= (1.0 + 1.5 * fEffC);
        }
        else if (fade >= 1)
        {
            if (! exactly(mk, 1))
            {
                lm *= mkDecay;
                const double next = std::abs(lm) < mkSnap ? 1 : std::exp(lm), r = next / mk;
                mk = next, agc /= r, pWetK *= r * r;
            }
            else if (kT != type)
            {
                typeOld = type, type = kT, fade = 0, fadeN = 0, fsA = 0, fqA = 0, fsB = 0, fqB = 0;
                for (auto& c : ch)
                    c.su[1] = c.su[0], c.sf[1] = c.sf[0], c.sNew[1] = c.sNew[0], c.sNew[0] = true, c.new0 = kT == 0, c.sl[0] = 0, c.sl[1] = 0;
            }
        }
        if (exactly(anaT, 0.0) && ana < 1e-7)
            ana = 0;
        if (exactly(fuelT, 0.0) && fuel < 1e-7)
            fuel = 0;
        if (exactly(b, 0.0) && fbAmt < 1e-7)
            fbAmt = 0;
        if (exactly(tr, 0.0) && trAmt < 1e-7)
            trAmt = 0;
        if (exactly(dryT, 0.0) && gDry < 1e-9)
            gDry = 0;
        if (exactly(wetT, 1.0) && 1 - gWet < 1e-9)
            gWet = 1;

        // Denormal flush
        satEnv = flush(satEnv), pIn = flush(pIn), pInHold = flush(pInHold), pInHoldK = flush(pInHoldK), pInK = flush(pInK), pWetK = flush(pWetK);
        drySubHp = flush(drySubHp), dryLoS = flush(dryLoS), loM1 = flush(loM1), loM2 = flush(loM2);
        excHp = flush(excHp), excLp = flush(excLp), envNY = flush(envNY), envSlow = flush(envSlow);
        ellipS = flush(ellipS), apHpS = flush(apHpS), fatAp = flush(fatAp);
        for (auto& c : ch)
        {
            c.hp = flush(c.hp), c.pe = flush(c.pe), c.dc = flush(c.dc), c.de = flush(c.de);
            c.tLo = flush(c.tLo), c.tHi = flush(c.tHi), c.cab1 = flush(c.cab1), c.cab2 = flush(c.cab2);
            c.pr1 = flush(c.pr1), c.pr2 = flush(c.pr2), c.ic1 = flush(c.ic1), c.ic2 = flush(c.ic2);
            c.anaLo1 = flush(c.anaLo1), c.anaFlux = flush(c.anaFlux), c.anaLoPost = flush(c.anaLoPost);
            c.anaHi1 = flush(c.anaHi1), c.anaHi2 = flush(c.anaHi2), c.anaHiPost = flush(c.anaHiPost);
            c.fl = flush(c.fl), c.xfLp = flush(c.xfLp), c.flux = flush(c.flux);
            c.subHp = flush(c.subHp), c.ch1 = flush(c.ch1), c.ch2 = flush(c.ch2), c.fatAir = flush(c.fatAir), c.fatDc = flush(c.fatDc);
            c.kwInHp = flush(c.kwInHp), c.kwWetHp = flush(c.kwWetHp);
        }

        // Input telemetry (env, energy, hit, pInHold)
        const double env = std::sqrt(pEnv);
        ref = std::max({ env, ref * refDecay, 1e-3 });
        pInHold = std::max(pIn, pInHold * holdDecay);
        pInHoldK = std::max(pInK, pInHoldK * holdDecay);
        const double rise = 10 * std::log10((pFast + 1e-9) / (pSlow + 1e-9));
        const double on = pFast > 1e-6 ? clampd((rise - 3) / 6, 0.0, 1.0) : 0.0;
        hit = std::max(on, hit * hitDecay);
        feed.env = env, feed.energy = std::min(1.0, env / ref), feed.hit = hit, feed.flare = std::max(feed.flare, hit);

        // Feedback control: Hjorth spectral centroid, bloom gate, resonant SVF coeffs
        const bool wasFb = fbOn;
        fbOn = b > 0 || fbAmt > 0 || fbGate > 1e-6 || bloomHold > 1e-5;
        if (fbOn)
        {
            if (pCentZ > 1e-7)
            {
                const double ratio = std::sqrt(pCentD / (pCentZ + 1e-12));
                const double fRaw = clampd((fs / pi) * std::asin(std::min(0.99, 0.5 * ratio)), 70.0, 360.0);
                const double estRate = kEst * (1.0 - 0.96 * smoothstep(0.01, 0.15, hit));
                fEst += estRate * (fRaw - fEst);
            }
            const double fTarget = clampd(2.0 * fEst, 140.0, 720.0);
            fcFb += (fTarget > fcFb ? kGlideUp : kGlideDown) * (fTarget - fcFb);
            const double qFb = 1.4 + 1.8 * fbAmt;
            svfCoeffs(fcFb, qFb, fbR1, fbR2, fbR3, fbRk);
            if (env > 0.0020 && fbAmt > 0)
                bloomHold = 1.0;
            else
            {
                bloomHold *= std::exp(-tick / ((0.14 + 0.24 * fbAmt) * fs));
                if (bloomHold < 1e-5)
                    bloomHold = 0;
            }
            fbGateT = smoothstep(0.03, 0.72, bloomHold);
            fbCentHp = flush(fbCentHp), fbCentLp = flush(fbCentLp), fbCentLp2 = flush(fbCentLp2), zPrev = flush(zPrev);
            fbDryHp = flush(fbDryHp), fbDryLo = flush(fbDryLo);
            pCentZ = flush(pCentZ), pCentD = flush(pCentD), pFb = flush(pFb);
            for (auto& c : ch)
                c.fbLpHp = flush(c.fbLpHp), c.fbLpLp = flush(c.fbLpLp), c.fbSvf1 = flush(c.fbSvf1), c.fbSvf2 = flush(c.fbSvf2);
            feed.swell = fbAmt > 0 ? clampd(std::sqrt(pFb) / 0.55, 0.0, 1.0) : 0.0;
            feed.fbFreq = fbAmt > 0 ? clampd(std::log2(fcFb / 140.0) / std::log2(720.0 / 140.0), 0.0, 1.0) : 0.0;
        }
        else
        {
            if (wasFb)
            {
                fbCentHp = 0, fbCentLp = 0, fbCentLp2 = 0, zPrev = 0, pCentZ = 0, pCentD = 0, pFb = 0;
                fbDryHp = 0, fbDryLo = 0;
                for (auto& c : ch)
                    c.fbRing.fill(0), c.fbLpHp = 0, c.fbLpLp = 0, c.fbSvf1 = 0, c.fbSvf2 = 0, c.fbInject = 0;
            }
            bloomHold = 0, fbGateT = 0, fbGate = 0;
            feed.swell = 0, feed.fbFreq = 0;
        }

        // Trash control: PRNG drift, noise presence gate, crackle hold
        const bool wasTr = trOn;
        trOn = tr > 0 || trAmt > 0;
        if (trOn)
        {
            const double uW = 2.0 * next01(rng) - 1.0;
            const double uF = 2.0 * next01(rng) - 1.0;
            wowDrift = clampd(wowDrift * (1.0 - kWowDrift) + uW * wowDriftGain, -1.0, 1.0);
            flutJit = clampd(flutJit * (1.0 - kFlutJit) + uF * flutJitGain, -1.0, 1.0);
            const double ngTgt = env > 0.0012 ? 1.0 : 0.0;
            noiseGate += (ngTgt > noiseGate ? kNgOpen : kNgClose) * (ngTgt - noiseGate);
            if (exactly(ngTgt, 0.0) && noiseGate < 1e-5)
                noiseGate = 0;
            // 0.4.1: the magnetic dropouts (and their loose-jack bursts) are removed. Their four draws per tick stay, so the
            // PRNG stream, and with it the wow drift, flutter, cone flap, hiss and crackle, is the same as 0.4.0's.
            for (int k = 0; k < 4; ++k)
                (void) next01(rng);
            crackleHold = std::max(crackleNow, crackleHold * crackleDecay);
            if (crackleHold < 1e-5)
                crackleHold = 0;
            crackleNow = 0;
            iDraw = flush(iDraw);
            for (auto& c : ch)
            {
                c.flap = flush(c.flap), c.coneLp = flush(c.coneLp), c.cone1 = flush(c.cone1), c.cone2 = flush(c.cone2);
                c.wearLp = flush(c.wearLp), c.wearB1 = flush(c.wearB1), c.wearB2 = flush(c.wearB2), c.wearHp = flush(c.wearHp);
                c.hissHp = flush(c.hissHp), c.hissLp = flush(c.hissLp);
                c.cr1 = flush(c.cr1), c.cr2 = flush(c.cr2), c.trDc = flush(c.trDc);
            }
            feed.crackle = crackleHold;
            feed.cracklePeak = std::max(feed.cracklePeak, crackleHold);
            feed.sag = sagNow;
        }
        else
        {
            if (wasTr)
            {
                iDraw = 0, sagNow = 0, noiseGate = 0, ngSm = 0, crackleHold = 0, crackleNow = 0;
                for (auto& c : ch)
                {
                    c.wfRing.fill(0);
                    c.sagU = 0, c.sagF = 0, c.sagInit = false;
                    c.flap = 0, c.coneLp = 0, c.cone1 = 0, c.cone2 = 0, c.wearLp = 0, c.wearB1 = 0, c.wearB2 = 0, c.wearHp = 0;
                    c.hissHp = 0, c.hissLp = 0, c.cr1 = 0, c.cr2 = 0, c.trDc = 0;
                }
            }
            feed.dropout = 0, feed.crackle = 0, feed.sag = 0;
        }
    }

    std::array<double, firSize> h {};
    Channel ch[2];
    double triRest[2] {}, tanhXfmr = 0, tanhFbExc = 0;
    double fs = 48000, kParam = 0, kGain = 0, kRms = 0, kRise = 0, kAgc = 0, kFast = 0, kSlow = 0, kEnv = 0;
    double hitDecay = 0, refDecay = 0, holdDecay = 0, dcG = 0, dc14G = 0;
    double d = 0, t = 0, o = 0, b = 0, f = 0, mx = 1, tr = 0;
    double gainT = 1, blendT = 0, trimT = 1, outT = 1, gain = 1, blend = 0, trim = 1, out = 1;
    double fuelT = 0, fuel = 0, dryT = 0, gDry = 0, wetT = 1, gWet = 1, fbAmt = 0, trAmt = 0, anaT = 0, ana = 0;
    // Stage 2, 3 & 4b
    double hpG = 0, peG = 0, peA = 1, deA = 1, thumpG = 0, thumpA = 0, xfLpG[2] {}, alphaHyst = 0;
    double kSatAtt = 0, kSatRel = 0, satEnv = 0;
    double anaLoG = 0, anaLoPostG = 0, anaHiG = 0, anaHiLpG = 0, alphaAnaFlux = 0;
    // Stage 5 Feedback
    double fbCentHpG = 0, fbCentLpG = 0, kCent = 0, kEst = 0, kGlideUp = 0, kGlideDown = 0, fbLoopHpG = 0, fbLoopLpG = 0, fbDryLoG = 0;
    double kFbGateAtt = 0, kFbGateRel = 0, kFbEnv = 0;
    double fbR1 = 0, fbR2 = 0, fbR3 = 0, fbRk = 0;
    double fbCentHp = 0, fbCentLp = 0, fbCentLp2 = 0, zPrev = 0, pCentZ = 0, pCentD = 0, fbDryHp = 0, fbDryLo = 0;
    double fEst = 180, fcFb = 360, bloomHold = 0, fbGateT = 0, fbGate = 0, pFb = 0;
    // Stage 6 Tone
    double loShG = 0, loShA = 1, hiShG = 0, hiShA = 1;
    double cabA1 = 0, cabA2 = 0, cabA3 = 0, cabK = 0, cabGain = 0;
    double presA1 = 0, presA2 = 0, presA3 = 0, presK = 0, presGain = 0;
    double a1 = 0, a2 = 0, a3 = 0;
    // Stage 7 Fat post
    double subHpG = 0, fatLoG = 0, dryLoG = 0, excHpG = 0, excLpG = 0;
    double chestA1 = 0, chestA2 = 0, chestA3 = 0, chestK = 0, fatAirG = 0;
    double kNyAtt = 0, kNyRel = 0, kNySlow = 0, ellipG = 0, apHpG = 0, apG = 0;
    double drySubHp = 0, dryLoS = 0, loM1 = 0, loM2 = 0, excHp = 0, excLp = 0;
    double envNY = 0, envSlow = 0, ellipS = 0, apHpS = 0, fatAp = 0;
    // Stage 8 Fat-aware loudness match & input followers
    double kwHpG = 0;
    double pIn = 0, pInHold = 0, pInHoldK = 0, pInK = 0, pWetK = 0, agc = 1;
    double pFast = 0, pSlow = 0, pEnv = 0, ref = 0, hit = 0;
    // Stage 9 Trash
    uint32_t rng = rngSeed;
    double srNorm = 1, kWowDrift = 0, wowDriftGain = 0, kFlutJit = 0, flutJitGain = 0;
    double kDrawAtt = 0, kDrawRel = 0, coneLpG = 0, coneA1 = 0, coneA2 = 0, coneA3 = 0, coneK = 0, kFlap = 0;
    double wearLpG = 0, wearBellA1 = 0, wearBellA2 = 0, wearBellA3 = 0, wearBellK = 0, wearBellGain = 0, wearHpG = 0;
    double kNgOpen = 0, kNgClose = 0;
    double hissHpG = 0, hissLpG = 0, crA1 = 0, crA2 = 0, crA3 = 0, crK = 0, crackleDecay = 0;
    double phWow = 0, phFlut = 0, phAzim = 0, wowDrift = 0, flutJit = 0;
    double iDraw = 0, sagNow = 0;
    double noiseGate = 0, ngSm = 0, crackleHold = 0, crackleNow = 0;
    // Type crossfade
    double fadeStep = 0, mkDecay = 0, mkG = 0, fade = 1, mk = 1, lm = 0, fsA = 0, fqA = 0, fsB = 0, fqB = 0;
    double srel[2] {}, sbias[2] {}, sdc[2] {}, sog[2] {}, sw[2] {}, sm[2] {};
    int sk[2] {}, type = 0, typeOld = 0, fadeN = 0;
    int pos = 0, dpos = 0, clock = 0, dryAt = 0, fbPos = 0, wfPos = 0;
    bool first = true, fbOn = false, trOn = false;
};
} // namespace arsonist

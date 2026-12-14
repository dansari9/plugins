#pragma once
// Rust 0.2.1 shared macro -> engine mapping (mirrors site/public/js/rust-macros.js verbatim).
// Pure IEEE-754 double functions with zero JUCE/audio dependencies.
// Golden parity vectors in Tests/golden/mapping-vectors.json verify C++ matches JS within 1e-6 (exact for ints/choices).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace rust::macros
{

inline constexpr const char* macroVersion = "0.2.1";

// Locked curve constants (identical to CURVE in site/public/js/rust-macros.js)
struct Curve
{
    // Crush
    static constexpr int BITS_HI = 16;
    static constexpr int BITS_LO = 4;
    static constexpr double BITS_EXP = 1.25;
    static constexpr double RATE_HI = 44100.0;
    static constexpr double RATE_LO = 3000.0;
    static constexpr double RATE_EXP = 1.15;
    static constexpr double JITTER_START = 2.0 / 3.0;
    static constexpr double JITTER_MAX = 42.0;
    static constexpr double JITTER_EXP = 1.25;
    static constexpr double DITHER_PEAK = 45.0;
    static constexpr double DITHER_RISE = 0.10;
    static constexpr double DITHER_HOLD = 0.15;
    static constexpr double DITHER_END = 0.75;
    static constexpr double DITHER_EXP = 1.5;
    static constexpr double APPROX_OFF = 0.55;
    static constexpr double APPROX_EXP = 1.6;
    static constexpr double IMAGES_OFF = 0.60;
    static constexpr double IMAGES_EXP = 1.5;

    // Loss
    static constexpr double LOSS_MAX = 75.0;
    static constexpr double LOSS_SMEAR_MAX = 88.0;
    static constexpr double LOSS_EXP = 0.85;
    static constexpr double SPEED_LO = 25.0;
    static constexpr double SPEED_HI = 85.0;
    static constexpr double SPEED_SMEAR_START = 25.0;
    static constexpr double SPEED_SMEAR_EXP = 1.6;
    static constexpr double DROP_START = 0.40;
    static constexpr double DROP_EXP = 1.2;
    static constexpr double DROP_REPEAT_MAX = 48.0;
    static constexpr double DROP_SILENCE_MAX = 38.0;
    static constexpr double DROP_SMEAR_MAX = 52.0;
    static constexpr double SMEAR_JITTER_MAX = 42.0;
    static constexpr double SMEAR_JITTER_EXP = 1.2;

    // DJ Filter
    static constexpr double FILTER_DEAD = 3.0;
    static constexpr double LP_MAX = 16000.0;
    static constexpr double LP_MIN = 180.0;
    static constexpr double HP_MIN = 28.0;
    static constexpr double HP_MAX = 7000.0;
    static constexpr double RESO_BASE = 18.0;
    static constexpr double RESO_SPAN = 14.0;
    static constexpr double RESO_RAMP = 0.08;
    static constexpr int FILTER_SLOPE = 3; // 24 dB/oct

    // Drive auto-gain compensation (dB, smooth monotonic soft-saturation + gentle level-aware trim)
    static constexpr double DRIVE_COMP_MAX = 17.2;
    static constexpr double DRIVE_COMP_SCALE = 18.0;
    static constexpr double DRIVE_TRIM_MAX = 3.0;       // max level-aware trim in dB (+-3 dB)
    static constexpr double DRIVE_TRIM_SCALE = 14.0;    // preamp dB scale for level-aware trim engagement
    static constexpr double DRIVE_ENV_TAU = 0.5;        // s per stage (2 cascaded 1-pole stages -> 1.0 s critically damped)
    static constexpr double DRIVE_ENV_REF_DB = -16.5;   // nominal input RMS reference (dBFS)
    static constexpr double DRIVE_ENV_GATE_DB = -36.0;  // active-signal gate floor (dBFS; prevents silence drift & denormals)
};

namespace detail
{
inline double clamp(double x, double lo, double hi) noexcept
{
    return x < lo ? lo : x > hi ? hi : x;
}
inline int clampi(int x, int lo, int hi) noexcept
{
    return x < lo ? lo : x > hi ? hi : x;
}
inline double finite(double x, double fallback) noexcept
{
    return std::isfinite(x) ? x : fallback;
}
inline double smoothstep(double a, double b, double x) noexcept
{
    const double t = clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
// Matches JS Math.floor(x + 0.5) / Math.round for all finite values
inline int roundHalfUp(double x) noexcept
{
    return (int) std::floor(x + 0.5);
}
inline double snap01(double x, double lo, double hi) noexcept
{
    return clamp(std::floor(x * 10.0 + 0.5) / 10.0, lo, hi);
}
} // namespace detail

// Smooth monotonic output compensation (dB, <= 0) for Drive (preamp 0..48 dB).
// Applied to the wet path before dry/wet mix so perceived loudness stays roughly steady
// without ducking dry signal at Mix < 100%.
inline double driveCompDb(double preamp) noexcept
{
    using namespace detail;
    const double d = clamp(finite(preamp, 0.0), 0.0, 48.0);
    if (d <= 0.0)
        return 0.0;
    return -Curve::DRIVE_COMP_MAX * std::tanh(d / Curve::DRIVE_COMP_SCALE);
}

// Smooth monotonic [0, 1] engagement weight for the +-3 dB level-aware input trim.
// Exact 0.0 at preamp <= 0 so Drive 0% is bit-identical to uncompensated output.
inline double driveTrimWeight(double preamp) noexcept
{
    using namespace detail;
    const double d = clamp(finite(preamp, 0.0), 0.0, 48.0);
    if (d <= 0.0)
        return 0.0;
    const double t = std::tanh(d / Curve::DRIVE_TRIM_SCALE);
    return t * t;
}

struct MacroInput
{
    double preamp = 0.0;
    double stereo = 0.0;
    double crushAmt = 0.0;
    double lossAmt = 0.0;
    double lossStyle = 2.0; // default: smear
    double djFilter = 0.0;
    double mix = 100.0;
    double output = 0.0;
};

// Derived 31-parameter DSP engine map (exact mirror of rust-macros.js deriveParams output)
struct Derived
{
    double preamp = 0.0;
    int bits = 0;
    int dcShift = 0;
    double dither = 0.0;
    double rate = Curve::RATE_HI;
    double jitter = 0.0;
    int approxOn = 1;
    double approxDev = 0.0;
    int imagesOn = 0;
    double imagesShift = 0.0;
    int fType = 0;
    int fOrder = 1;
    double cutoff = 20000.0;
    double reso = 0.0;
    double mix = 100.0;
    double output = 0.0;
    int bypass = 0;
    int autoGain = 0;
    double loss = 0.0;
    double speed = 100.0;
    double drop = 0.0;
    int fill = 1;
    int keep = 0; // delta locked off
    int ear = 0;  // weighting locked perceptual
    double gate = -96.0;
    int stereo = 0;
    double lowCut = 20.0;
    double highCut = 20000.0;
    int slope = Curve::FILTER_SLOPE; // 24 dB/oct
    int invert = 0;
    double autoAmt = 100.0;
};

inline Derived deriveParams(const MacroInput& input) noexcept
{
    using namespace detail;

    const double preamp = clamp(finite(input.preamp, 0.0), 0.0, 48.0);
    const int stereo = clampi(roundHalfUp(clamp(finite(input.stereo, 0.0), 0.0, 2.0)), 0, 2);
    const double crushAmt = clamp(finite(input.crushAmt, 0.0), 0.0, 100.0);
    const double lossAmt = clamp(finite(input.lossAmt, 0.0), 0.0, 100.0);
    const int lossStyle = clampi(roundHalfUp(clamp(finite(input.lossStyle, 2.0), 0.0, 2.0)), 0, 2);
    const double djFilter = clamp(finite(input.djFilter, 0.0), -100.0, 100.0);
    const double mix = clamp(finite(input.mix, 100.0), 0.0, 100.0);
    const double output = clamp(finite(input.output, 0.0), -24.0, 12.0);

    const double c = crushAmt / 100.0;
    const double l = lossAmt / 100.0;

    // ---- 1. Crush macro (0% is strictly transparent)
    int bits = 0;
    double rate = Curve::RATE_HI;
    double crushJitter = 0.0;
    double dither = 0.0;
    int approxOn = 1;
    double approxDev = 0.0;
    int imagesOn = 0;
    double imagesShift = 0.0;

    if (c > 0.0)
    {
        bits = clampi(roundHalfUp((double) Curve::BITS_HI - (double) (Curve::BITS_HI - Curve::BITS_LO) * std::pow(c, Curve::BITS_EXP)),
                      Curve::BITS_LO, Curve::BITS_HI);
        rate = Curve::RATE_HI * std::pow(Curve::RATE_LO / Curve::RATE_HI, std::pow(c, Curve::RATE_EXP));
        if (c > Curve::JITTER_START)
        {
            const double jt = (c - Curve::JITTER_START) / (1.0 - Curve::JITTER_START);
            crushJitter = Curve::JITTER_MAX * std::pow(jt, Curve::JITTER_EXP);
        }
        if (c < Curve::DITHER_END)
        {
            const double rise = std::min(1.0, c / Curve::DITHER_RISE);
            const double fall = 1.0 - std::max(0.0, c - Curve::DITHER_HOLD) / (Curve::DITHER_END - Curve::DITHER_HOLD);
            dither = Curve::DITHER_PEAK * rise * std::pow(fall, Curve::DITHER_EXP);
        }
        if (c <= Curve::APPROX_OFF)
        {
            approxOn = 1;
            approxDev = 100.0 * std::pow(c / Curve::APPROX_OFF, Curve::APPROX_EXP);
        }
        else
        {
            approxOn = 0;
            approxDev = 100.0;
        }
        if (c <= Curve::IMAGES_OFF)
        {
            imagesOn = 1;
            imagesShift = 100.0 * std::pow(c / Curve::IMAGES_OFF, Curve::IMAGES_EXP);
        }
        else
        {
            imagesOn = 0;
            imagesShift = 100.0;
        }
    }

    // ---- 2. Loss macro + style (0=repeat, 1=silence, 2=smear; 0% is strictly transparent)
    double loss = 0.0;
    double speed = 100.0;
    double drop = 0.0;
    const int fill = lossStyle == 1 ? 0 : 1; // silence -> drop(0); repeat & smear -> repeat(1)
    double smearJitter = 0.0;

    if (l > 0.0)
    {
        if (lossStyle == 2)
        {
            loss = Curve::LOSS_SMEAR_MAX * std::pow(l, Curve::LOSS_EXP);
            speed = Curve::SPEED_SMEAR_START * std::pow(1.0 - l, Curve::SPEED_SMEAR_EXP);
            smearJitter = Curve::SMEAR_JITTER_MAX * std::pow(l, Curve::SMEAR_JITTER_EXP);
            if (l > Curve::DROP_START)
            {
                const double dt = (l - Curve::DROP_START) / (1.0 - Curve::DROP_START);
                drop = Curve::DROP_SMEAR_MAX * std::pow(dt, Curve::DROP_EXP);
            }
        }
        else
        {
            loss = Curve::LOSS_MAX * std::pow(l, Curve::LOSS_EXP);
            speed = Curve::SPEED_LO + (Curve::SPEED_HI - Curve::SPEED_LO) * l;
            if (l > Curve::DROP_START)
            {
                const double dt = (l - Curve::DROP_START) / (1.0 - Curve::DROP_START);
                const double maxDrop = lossStyle == 1 ? Curve::DROP_SILENCE_MAX : Curve::DROP_REPEAT_MAX;
                drop = maxDrop * std::pow(dt, Curve::DROP_EXP);
            }
        }
    }

    const double jitter = std::min(100.0, std::max(crushJitter, smearJitter));

    // ---- 3. Pioneer DJM-style bipolar filter (-100..+100, +-3% dead zone, 24 dB/oct post)
    double lowCut = 20.0;
    double highCut = 20000.0;
    double reso = 0.0;

    if (std::abs(djFilter) > Curve::FILTER_DEAD)
    {
        const double t = (std::abs(djFilter) - Curve::FILTER_DEAD) / (100.0 - Curve::FILTER_DEAD);
        reso = (Curve::RESO_BASE + Curve::RESO_SPAN * t) * smoothstep(0.0, Curve::RESO_RAMP, t);
        if (djFilter < 0.0)
            highCut = Curve::LP_MAX * std::pow(Curve::LP_MIN / Curve::LP_MAX, t);
        else
            lowCut = Curve::HP_MIN * std::pow(Curve::HP_MAX / Curve::HP_MIN, t);
    }

    Derived d;
    d.preamp = preamp;
    d.bits = bits;
    d.dcShift = 0;
    d.dither = dither;
    d.rate = rate;
    d.jitter = jitter;
    d.approxOn = approxOn;
    d.approxDev = approxDev;
    d.imagesOn = imagesOn;
    d.imagesShift = imagesShift;
    d.fType = 0;
    d.fOrder = 1;
    d.cutoff = 20000.0;
    d.reso = reso;
    d.mix = mix;
    d.output = output;
    d.bypass = 0;
    d.autoGain = 0;
    d.loss = loss;
    d.speed = speed;
    d.drop = drop;
    d.fill = fill;
    d.keep = 0;
    d.ear = 0;
    d.gate = -96.0;
    d.stereo = stereo;
    d.lowCut = lowCut;
    d.highCut = highCut;
    d.slope = Curve::FILTER_SLOPE;
    d.invert = 0;
    d.autoAmt = 100.0;
    return d;
}

inline std::string formatDjFilter(double djFilter)
{
    using namespace detail;
    const double f = clamp(finite(djFilter, 0.0), -100.0, 100.0);
    if (std::abs(f) <= Curve::FILTER_DEAD)
        return "off";
    const double t = (std::abs(f) - Curve::FILTER_DEAD) / (100.0 - Curve::FILTER_DEAD);
    const double hz = f < 0.0
        ? Curve::LP_MAX * std::pow(Curve::LP_MIN / Curve::LP_MAX, t)
        : Curve::HP_MIN * std::pow(Curve::HP_MAX / Curve::HP_MIN, t);
    char buf[32];
    if (hz >= 999.5)
        std::snprintf(buf, sizeof(buf), "%s%.1f kHz", f < 0.0 ? "lp " : "hp ", hz / 1000.0);
    else
        std::snprintf(buf, sizeof(buf), "%s%d Hz", f < 0.0 ? "lp " : "hp ", roundHalfUp(hz));
    return std::string(buf);
}

struct LegacyInput
{
    double bits = 0.0;
    double rate = Curve::RATE_HI;
    double loss = 0.0;
    double speed = 100.0;
    double drop = 0.0;
    double fill = 0.0;
    double fType = 0.0;
    double cutoff = 20000.0;
    double lowCut = 20.0;
    double highCut = 20000.0;
};

struct Migrated
{
    double crushAmt = 0.0;
    double lossAmt = 0.0;
    int lossStyle = 0;
    double djFilter = 0.0;
};

inline Migrated migrateLegacyParams(const LegacyInput& old) noexcept
{
    using namespace detail;

    const int bits = clampi(roundHalfUp(clamp(finite(old.bits, 0.0), 0.0, 24.0)), 0, 24);
    const double rate = clamp(finite(old.rate, Curve::RATE_HI), 44.0, Curve::RATE_HI);
    const double loss = clamp(finite(old.loss, 0.0), 0.0, 100.0);
    const double speed = clamp(finite(old.speed, 100.0), 0.0, 100.0);
    const double drop = clamp(finite(old.drop, 0.0), 0.0, 100.0);
    const int fill = clampi(roundHalfUp(clamp(finite(old.fill, 0.0), 0.0, 1.0)), 0, 1);
    const int fType = clampi(roundHalfUp(clamp(finite(old.fType, 0.0), 0.0, 4.0)), 0, 4);
    const double cutoff = clamp(finite(old.cutoff, 20000.0), 20.0, 20000.0);
    const double lowCut = clamp(finite(old.lowCut, 20.0), 20.0, 20000.0);
    const double highCut = clamp(finite(old.highCut, 20000.0), 20.0, 20000.0);

    // Infer crushAmt from bits & rate
    double cBits = 0.0;
    if (bits > 0 && bits <= Curve::BITS_HI)
    {
        const double uBits = clamp((double) (Curve::BITS_HI - bits) / (double) (Curve::BITS_HI - Curve::BITS_LO), 0.0, 1.0);
        cBits = uBits > 0.0 ? std::pow(uBits, 1.0 / Curve::BITS_EXP) : 0.0;
    }
    double cRate = 0.0;
    if (rate < 44050.0)
    {
        const double uRate = clamp(std::log(Curve::RATE_HI / rate) / std::log(Curve::RATE_HI / Curve::RATE_LO), 0.0, 1.0);
        cRate = uRate > 0.0 ? std::pow(uRate, 1.0 / Curve::RATE_EXP) : 0.0;
    }
    const double cNorm = (cBits > 0.0 && cRate > 0.0)
        ? 0.5 * (cBits + cRate)
        : 0.75 * std::max(cBits, cRate);
    const double crushAmt = snap01(cNorm * 100.0, 0.0, 100.0);

    // Infer lossStyle from fill (+ slow-smear heuristic)
    int lossStyle = fill >= 1 ? 0 : 1; // 0=repeat, 1=silence
    if (loss > 15.0 && speed <= 20.0 && drop <= 5.0)
        lossStyle = 2; // smear

    // Infer lossAmt from loss & drop
    double lossAmt = 0.0;
    if (loss > 0.0 || drop > 0.0)
    {
        const double lossMax = lossStyle == 2 ? Curve::LOSS_SMEAR_MAX : Curve::LOSS_MAX;
        const double lLoss = loss > 0.0 ? std::pow(clamp(loss / lossMax, 0.0, 1.0), 1.0 / Curve::LOSS_EXP) : 0.0;
        const double dropMax = lossStyle == 1 ? Curve::DROP_SILENCE_MAX : (lossStyle == 2 ? Curve::DROP_SMEAR_MAX : Curve::DROP_REPEAT_MAX);
        const double lDrop = drop > 0.0
            ? Curve::DROP_START + (1.0 - Curve::DROP_START) * std::pow(clamp(drop / dropMax, 0.0, 1.0), 1.0 / Curve::DROP_EXP)
            : 0.0;
        lossAmt = snap01(std::max(lLoss, lDrop) * 100.0, 0.0, 100.0);
    }

    // Infer djFilter from effective lowCut / highCut (respecting legacy fType/cutoff)
    const double effLow = fType == 0 ? lowCut : (fType == 1 ? 20.0 : cutoff);
    const double effHigh = fType == 0 ? highCut : (fType == 3 ? 20000.0 : cutoff);
    const bool lpActive = effHigh < 19900.0;
    const bool hpActive = effLow > 20.5;
    double djFilter = 0.0;
    if (lpActive || hpActive)
    {
        const double tLP = lpActive
            ? clamp(std::log(Curve::LP_MAX / std::max(Curve::LP_MIN, std::min(Curve::LP_MAX, effHigh))) / std::log(Curve::LP_MAX / Curve::LP_MIN), 0.0, 1.0)
            : 0.0;
        const double tHP = hpActive
            ? clamp(std::log(std::max(Curve::HP_MIN, std::min(Curve::HP_MAX, effLow)) / Curve::HP_MIN) / std::log(Curve::HP_MAX / Curve::HP_MIN), 0.0, 1.0)
            : 0.0;
        if (lpActive && (!hpActive || tLP >= tHP))
            djFilter = snap01(-(Curve::FILTER_DEAD + (100.0 - Curve::FILTER_DEAD) * tLP), -100.0, 0.0);
        else if (hpActive)
            djFilter = snap01(Curve::FILTER_DEAD + (100.0 - Curve::FILTER_DEAD) * tHP, 0.0, 100.0);
    }

    return { crushAmt, lossAmt, lossStyle, djFilter };
}

} // namespace rust::macros

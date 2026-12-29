#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace liven
{
enum Lane { pitch, pan, delay, phase, side, mix, numControls };
using Controls = std::array<double, numControls>;
inline constexpr Controls defaults { 0.30, 0.40, 0.30, 0.15, 0.25, 1.0 };
inline constexpr std::array<const char*, numControls + 1> ids { "pitch", "pan", "delay", "phase", "side", "mix", "bypass" };
inline constexpr double pi = 3.14159265358979323846;
inline constexpr std::array<double, 11> rates { 1.30, 1.78, 14.0, 19.2, 3.1, 11.0, 0.19, 0.27, 0.41, 0.53, 0.17 };

inline double snapZero(double value)
{
    return std::abs(value) < 1e-20 ? 0.0 : value;
}

// Two doubles worked on together. Each lane has the scalar's IEEE result, so the same bits.
#if defined(__GNUC__) || defined(__clang__)
using Pair = double __attribute__((vector_size(16)));

inline Pair snapZero(Pair value)
{
    using Mask = long long __attribute__((vector_size(16)));
    const Mask small = (value < 1e-20) & (value > -1e-20);
    return reinterpret_cast<Pair>(reinterpret_cast<Mask>(value) & ~small);
}
#else
struct Pair
{
    double a, b;
    double operator[](int i) const { return i == 0 ? a : b; }
    friend Pair operator+(Pair x, Pair y) { return { x.a + y.a, x.b + y.b }; }
    friend Pair operator-(Pair x, Pair y) { return { x.a - y.a, x.b - y.b }; }
    friend Pair operator*(Pair x, Pair y) { return { x.a * y.a, x.b * y.b }; }
    friend Pair operator/(Pair x, Pair y) { return { x.a / y.a, x.b / y.b }; }
    friend Pair operator+(double x, Pair y) { return { x + y.a, x + y.b }; }
    friend Pair operator*(double x, Pair y) { return { x * y.a, x * y.b }; }
    friend Pair operator*(Pair x, double y) { return { x.a * y, x.b * y }; }
    friend Pair operator/(Pair x, double y) { return { x.a / y, x.b / y }; }
};

inline Pair snapZero(Pair value)
{
    return { snapZero(value.a), snapZero(value.b) };
}
#endif

template <typename T>
T tanSmall(T x)
{
    // Taylor through x^9. All arguments are below 0.34 radians at the lowest rate.
    const T xx = x * x;
    return x + x * xx * (1.0 / 3 + xx * (2.0 / 15 + xx * (17.0 / 315 + xx * (62.0 / 2835))));
}

template <typename T>
T pow2Small(T x)
{
    // exp(x * log(2)), through x^11 for a maximum exponent of ±1.5 (relative error under 4e-9).
    const T t = x * 0.69314718055994530942;
    return 1.0 + t * (1.0 + t * (1.0 / 2 + t * (1.0 / 6 + t * (1.0 / 24
        + t * (1.0 / 120 + t * (1.0 / 720 + t * (1.0 / 5040
        + t * (1.0 / 40320 + t * (1.0 / 362880 + t * (1.0 / 3628800 + t / 39916800.0))))))))));
}

// Fixed independent streams, selected to avoid chance correlation over the first 120 seconds.
inline constexpr std::array<uint32_t, rates.size()> seeds {
    0xa511e9b3u, 0x2afdb42au, 0xb0e97ea1u, 0x36d54918u, 0xbcc1138fu, 0x42acde06u,
    0xa34e3f80u, 0x41734c5eu, 0x7b4d81ddu, 0xe241b397u, 0xae8afce8u
};

class Spline
{
public:
    void reset(int index, double sampleRate)
    {
        seed = seeds[static_cast<std::size_t>(index)];
        increment = rates[static_cast<std::size_t>(index)] / sampleRate;
        fraction = 0;
        knot = 0;
        for (std::size_t i = 0; i < points.size(); ++i)
            points[i] = point(static_cast<uint32_t>(i));
        coefficients();
    }

    double next()
    {
        const double value = ((a * fraction + b) * fraction + c) * fraction + d;
        fraction += increment;
        if (fraction >= 1.0)
        {
            fraction -= 1.0;
            nextKnot();
        }
        return value;
    }

    void nextKnot()
    {
        ++knot;
        points = { points[1], points[2], points[3], point(knot + 3u) };
        coefficients();
    }

    double rate() const { return increment; }
    std::array<double, 4> cubic() const { return { a, b, c, d }; }

private:
    double uniform(uint32_t at) const
    {
        uint32_t x = seed + at * 0x9E3779B1u;
        x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
        x = (x ^ (x >> 13)) * 0xC2B2AE35u;
        return static_cast<double>(x ^ (x >> 16)) * (2.0 / 4294967296.0) - 1.0;
    }

    double point(uint32_t at) const { return (uniform(at) - 0.6 * uniform(at - 1u)) / 1.6; }

    void coefficients()
    {
        const auto [p0, p1, p2, p3] = points;
        a = ((p3 - p0) + 3.0 * (p1 - p2)) / 6.0;
        b = (p0 - 2.0 * p1 + p2) * 0.5;
        c = (p2 - p0) * 0.5;
        d = (p0 + 4.0 * p1 + p2) / 6.0;
    }

    std::array<double, 4> points {};
    uint32_t seed = 0, knot = 0;
    double fraction = 0, increment = 0, a = 0, b = 0, c = 0, d = 0;
};

// Every modulator in step, laid out so the compiler evaluates them in pairs. The same arithmetic as Spline::next,
// in the same order, so the same bits.
class SplineBank
{
public:
    static constexpr std::size_t count = rates.size(), padded = (count + 1) / 2 * 2;
    using Values = std::array<double, padded>;

    void reset(double sampleRate)
    {
        fraction = {};
        for (std::size_t i = 0; i < count; ++i)
        {
            splines[i].reset(static_cast<int>(i), sampleRate);
            increment[i] = splines[i].rate();
            load(i);
        }
        until = 0;
    }

    void next(Values& values)
    {
        for (std::size_t i = 0; i < padded; ++i)
        {
            values[i] = ((a[i] * fraction[i] + b[i]) * fraction[i] + c[i]) * fraction[i] + d[i];
            fraction[i] += increment[i];
        }
        if (--until < 0)
            wrap();
    }

private:
    void load(std::size_t i)
    {
        const auto cubic = splines[i].cubic();
        a[i] = cubic[0];
        b[i] = cubic[1];
        c[i] = cubic[2];
        d[i] = cubic[3];
    }

    // Looks for a passed knot, then counts the samples no modulator can reach one in (two short, for rounding).
    void wrap()
    {
        double least = 1e6;
        for (std::size_t i = 0; i < count; ++i)
        {
            if (fraction[i] >= 1.0)
            {
                fraction[i] -= 1.0;
                splines[i].nextKnot();
                load(i);
            }
            least = std::min(least, (1.0 - fraction[i]) / increment[i]);
        }
        until = std::max(0, static_cast<int>(least) - 2);
    }

    std::array<Spline, count> splines;
    Values a {}, b {}, c {}, d {}, fraction {}, increment {};
    int until = 0;
};

template <std::size_t Size>
struct Ramp
{
    using Values = std::array<double, Size>;
    Values current {}, target {}, step {};
    int remaining = 0;

    void reset(const Values& values)
    {
        current = target = values;
        remaining = 0;
    }

    void set(const Values& values, int length)
    {
        if (target == values)
            return;
        target = values;
        remaining = length;
        for (std::size_t i = 0; i < Size; ++i)
            step[i] = (target[i] - current[i]) / static_cast<double>(length);
    }

    void advance()
    {
        if (remaining == 0)
            return;
        if (--remaining == 0)
            current = target;
        else
            for (std::size_t i = 0; i < Size; ++i)
                current[i] += step[i];
    }
};

struct Stereo { float left, right; };

struct Sample
{
    double mid, input;
    Stereo out;
    Controls terms;
    double pitch1, pitch2, panGain, delay1, delay2, phase1, phase2;
    unsigned enabled;
    double mixGain;
    double detune, chorus; // the two background voices as they enter the side signal, before mix (0.4.4)
};

struct IgnoreSample { void operator()(const Sample&) const {} };

class Engine
{
public:
    static constexpr unsigned allLanes = (1u << mix) - 1u;

    void prepare(double sampleRate, const Controls& controls = defaults, bool bypass = false)
    {
        fs = sampleRate;
        gainLength = std::max(1, static_cast<int>(std::round(0.030 * fs)));
        depthLength = std::max(1, static_cast<int>(std::round(0.250 * fs)));
        int size = 4;
        while (size < 0.064 * fs) // the detune voices read up to 22 ms back; 0.4.3 held 16 ms
            size *= 2;
        line.resize(static_cast<std::size_t>(size));
        lineMask = static_cast<unsigned>(size - 1);
        const double g = tanSmall(pi * 160.0 / fs);
        hp1 = 1.0 / (1.0 + g * (g + damping));
        hp2 = g * hp1;
        hp3 = g * hp2;
        phaseScale = pi * 800.0 / fs;
        for (std::size_t i = 0; i < sideTaps.size(); ++i)
            sideTaps[i] = static_cast<unsigned>(std::round(fs * sideSeconds[i]));
        detuneSpan = detuneWindow * fs;
        detuneStep = detuneCents * (0.69314718055994530942 / 1200.0) / detuneSpan;
        detuneTurn = turn(pi * detuneStep);
        for (std::size_t i = 0; i < chorusTurn.size(); ++i)
        {
            chorusTurn[i] = turn(2.0 * pi * chorusHz[i] / fs);
            chorusBase[i] = 1.0 + fs * chorusCentre[i];
            chorusSwing[i] = fs * chorusDepth[i];
        }
        const double warm = tanSmall(pi * chorusWarmHz / fs), low = tanSmall(pi * backgroundLowHz / fs);
        chorusWarm = warm / (1.0 + warm);
        backgroundLow = low / (1.0 + low);
        reset(controls, bypass);
    }

    void reset(const Controls& controls = defaults, bool bypass = false)
    {
        std::fill(line.begin(), line.end(), 0.0);
        cursor = 0;
        hpIc1 = hpIc2 = 0;
        phaseState = {};
        phaseActive = false;
        detunePhase = 0;
        detuneWave = { 0.0, 1.0 };
        chorusWave = { Wave { 0.0, 1.0 }, Wave { 0.0, 1.0 } };
        chorusState = backgroundState = 0;
        backgroundActive = false;
        modulators.reset(fs);
        gain.reset(gains(controls, bypass));
        depth.reset(depths(controls));
    }

    void setControls(const Controls& controls, bool bypass = false)
    {
        gain.set(gains(controls, bypass), gainLength);
        depth.set(depths(controls), depthLength);
    }

    template <unsigned lanes = allLanes, typename Observer = IgnoreSample>
    Stereo process(float left, float right, const Observer& observe = {})
    {
        gain.advance();
        depth.advance();
        const auto& g = gain.current;
        const auto& d = depth.current;

        const double middle = (static_cast<double>(left) + right) * 0.5;
        const double input = std::isfinite(middle) ? middle : 0.0;
        const double v3 = input - hpIc2;
        const double v1 = hp1 * hpIc1 + hp2 * v3;
        const double v2 = hpIc2 + hp2 * hpIc1 + hp3 * v3;
        hpIc1 = snapZero(2.0 * v1 - hpIc1);
        hpIc2 = snapZero(2.0 * v2 - hpIc2);
        const double x = input - damping * v1 - v2;
        line[cursor] = x;

        SplineBank::Values n;
        modulators.next(n);

        double p = 0, a = 0, dl = 0, h = 0, s = 0;
        double pitch1 = 0, pitch2 = 0, panGain = 0, delay1 = 0, delay2 = 0, phase1 = 0, phase2 = 0;
        if constexpr ((lanes & (1u << pitch)) != 0)
            if (g[pitch] > 0)
            {
                pitch1 = 1.0 + fs * (pitchCentre + d[pitchDepth] * n[0] * (wanderCents / (3462.0 * rates[0]))
                                                                 + d[pitchDepth] * n[2] * (flutterCents / (3462.0 * rates[2])));
                pitch2 = 1.0 + fs * (pitchCentre + d[pitchDepth] * n[1] * (wanderCents / (3462.0 * rates[1]))
                                                                 + d[pitchDepth] * n[3] * (flutterCents / (3462.0 * rates[3])));
                p = g[pitch] * (tap(pitch1) - tap(pitch2));
            }
        if constexpr ((lanes & (1u << pan)) != 0)
            if (g[pan] > 0)
            {
                panGain = g[pan] * ((n[4] + 0.35 * n[5]) / 1.35);
                a = panGain * x;
            }
        if constexpr ((lanes & (1u << delay)) != 0)
            if (g[delay] > 0)
            {
                delay1 = 1.0 + fs * d[delayDepth] * (1.0 + n[6]);
                delay2 = 1.0 + fs * d[delayDepth] * (1.0 + n[7]);
                dl = g[delay] * (tap(delay1) - tap(delay2));
            }

        if constexpr ((lanes & (1u << phase)) != 0)
        {
            if (g[phase] > 0)
            {
                phaseActive = true;
                const Pair factors = pow2Small(Pair { d[phaseDepth] * n[8], d[phaseDepth] * n[9] });
                phase1 = 800.0 * factors[0];
                phase2 = 800.0 * factors[1];
                h = 0.5 * g[phase] * chains(x, factors * phaseScale);
            }
            else if (phaseActive)
            {
                phaseState = {};
                phaseActive = false;
            }
        }
        if constexpr ((lanes & (1u << side)) != 0)
            if (g[side] > 0)
            {
                double diffuse = 0;
                for (std::size_t i = 0; i < sideTaps.size(); ++i)
                    diffuse += sideWeights[i] * line[(cursor - sideTaps[i]) & lineMask];
                s = g[side] * (0.8 + 0.2 * n[10]) * diffuse;
            }

        // 0.4.4, no controls of their own: a ±4 cent detune pair and a two-tap chorus, both driven by how far the five
        // lanes are open (0 with every lane at 0, 1 with every lane at 100 %) and, as every lane, by mix.
        double drive = 0;
        if constexpr ((lanes & (1u << pitch)) != 0) drive += g[pitch];
        if constexpr ((lanes & (1u << pan)) != 0) drive += g[pan];
        if constexpr ((lanes & (1u << delay)) != 0) drive += g[delay];
        if constexpr ((lanes & (1u << phase)) != 0) drive += g[phase];
        if constexpr ((lanes & (1u << side)) != 0) drive += g[side];
        drive *= driveScale;

        double detune = 0, chorus = 0;
        if (drive > 0 && g[mix] > 0)
        {
            backgroundActive = true;
            // Two Hann grains half a window apart per voice: sin² and cos² of the same angle, so each pair sums to one
            // and a grain is silent where its delay jumps. The up voice's delay falls, the down voice's rises, a
            // quarter window on.
            const double sine = detuneWave[0], cosine = detuneWave[1], cross = sine * cosine;
            const double at = detunePhase;
            const double half = at < 0.5 ? at + 0.5 : at - 0.5;
            const double quarter = at < 0.75 ? at + 0.25 : at - 0.75;
            const double third = at < 0.25 ? at + 0.75 : at - 0.25;
            const double up = sine * sine * tap(1.0 + detuneSpan * (1.0 - at))
                            + cosine * cosine * tap(1.0 + detuneSpan * (1.0 - half));
            const double down = (0.5 + cross) * tap(1.0 + detuneSpan * quarter)
                              + (0.5 - cross) * tap(1.0 + detuneSpan * third);
            const double pair = detuneLevel * (up - down);

            const double swept = tap(chorusBase[0] + chorusSwing[0] * chorusWave[0][0])
                               - tap(chorusBase[1] + chorusSwing[1] * chorusWave[1][1]);
            const double v = (swept - chorusState) * chorusWarm;
            const double warmed = chorusState + v;
            chorusState = snapZero(warmed + v);
            const double taps = chorusLevel * warmed;

            // Both stay out of the bass: one pole at 250 Hz under their sum, shared in proportion.
            const double sum = pair + taps;
            const double w = (sum - backgroundState) * backgroundLow;
            const double lows = backgroundState + w;
            backgroundState = snapZero(lows + w);
            const double share = drive * 0.5;
            detune = drive * pair - share * lows;
            chorus = drive * taps - share * lows;
        }
        else if (backgroundActive)
        {
            chorusState = backgroundState = 0;
            backgroundActive = false;
        }
        advance();

        cursor = (cursor + 1u) & lineMask;
        const double q = g[mix] * (intensity * (p + a + dl + h + s) + (detune + chorus));
        Stereo out { left, right };
        if (std::abs(q) > 0.0)
        {
            out.left = static_cast<float>(left + q);
            out.right = static_cast<float>(right - q);
        }
        unsigned enabled = 0;
        for (unsigned lane = 0; lane < numControls; ++lane)
            if (g[lane] > 0)
                enabled |= (1u << lane);
        observe({ input, x, out, { p, a, dl, h, s, q }, pitch1, pitch2, panGain, delay1, delay2, phase1, phase2,
                  enabled & (lanes | (1u << mix)), g[mix], detune, chorus });
        return out;
    }

    // At 100 %: each pitch voice wanders 11.25 c with 1.25 c of flutter, around a 2.8 ms centre that keeps the deepest
    // read 0.27 ms in the past (0.2.0: 1.25 times 0.1.0's 9 + 1 c, which sat around 2.3 ms).
    static constexpr double wanderCents = 11.25, flutterCents = 1.25, pitchCentre = 0.0028;

    // The five lanes' sum is 1.5625 times as strong at every setting (1.25 * 1.25: another 1.25x on top of 0.4.4's 1.25x).
    static constexpr double intensity = 1.5625;
    // 0.4.4, internal only (levels scaled 1.25x with intensity). Detune: one voice 4 cents up and one 4 cents down, each
    // two grains crossfading over a 22 ms delay window (a grain lasts 22 ms / 0.00231 = 9.5 s), up minus down at 12.5 % of the centre.
    static constexpr double detuneCents = 4.0, detuneWindow = 0.022, detuneLevel = 0.125;
    // Chorus: taps at 8.5 ± 1.7 ms (0.37 Hz sine) and 11.5 ± 2.1 ms (0.53 Hz cosine), first minus second through one
    // 5.5 kHz low-pass pole, at 11.25 % of the centre.
    static constexpr std::array<double, 2> chorusCentre { 0.0085, 0.0115 }, chorusDepth { 0.0017, 0.0021 }, chorusHz { 0.37, 0.53 };
    static constexpr double chorusWarmHz = 5500.0, chorusLevel = 0.1125, backgroundLowHz = 250.0;
    // One over the five lane gains at 100 %: 0.20 + 0.21257 + 0.22 + 0.30 + 0.35.
    static constexpr double driveScale = 1.0 / 1.28257;

    static Controls gains(const Controls& c, bool bypass)
    {
        return { 0.20 * std::sqrt(c[pitch]), 0.21257 * c[pan], 0.22 * std::sqrt(c[delay]),
                 0.30 * c[phase], 0.35 * c[side], bypass ? 0.0 : c[mix] };
    }

    static std::array<double, 3> depths(const Controls& c)
    {
        // Stored in pitch, delay, phase order. The pitch voice constants are part of the taps.
        return { c[pitch], 0.001875 * c[delay] * std::sqrt(c[delay]), 0.75 + 0.75 * c[phase] };
    }

private:
    using Wave = std::array<double, 2>; // sine, cosine

    // Sine and cosine of one sample's step. The angles are under 1e-4 radians, so three terms are exact in a double.
    static Wave turn(double x)
    {
        const double xx = x * x;
        return { x - x * xx * (1.0 / 6 - xx / 120.0), 1.0 - xx * (0.5 - xx / 24.0) };
    }

    static Wave rotate(Wave wave, Wave by)
    {
        return { wave[0] * by[1] + wave[1] * by[0], wave[1] * by[1] - wave[0] * by[0] };
    }

    // The background oscillators run whether or not they are heard, so their place depends only on the time since reset.
    void advance()
    {
        chorusWave[0] = rotate(chorusWave[0], chorusTurn[0]);
        chorusWave[1] = rotate(chorusWave[1], chorusTurn[1]);
        detuneWave = rotate(detuneWave, detuneTurn);
        detunePhase += detuneStep;
        if (detunePhase >= 1.0)
        {
            // Half a turn done: the squares repeat, so restart the pair from the phase and it cannot drift.
            detunePhase -= 1.0;
            detuneWave = turn(pi * detunePhase);
        }
    }

    double tap(double distance) const
    {
        // Third-order Lagrange with the two central samples bracketing the read pointer.
        const auto whole = static_cast<unsigned>(distance);
        const double t = distance - static_cast<double>(whole);
        const double u = 1.0 - t;
        const unsigned at = cursor - whole;
        const double inner = (t + 1.0) * (2.0 - t) * 0.5;
        const double outer = t * u / 6.0;
        return inner * (u * line[at & lineMask] + t * line[(at - 1u) & lineMask])
             - outer * ((2.0 - t) * line[(at + 1u) & lineMask] + (t + 1.0) * line[(at - 2u) & lineMask]);
    }

    // Two four-stage allpass chains side by side; the first minus the second.
    double chains(double x, Pair frequency)
    {
        constexpr std::array<double, 4> ratios { 0.5, 0.84, 1.3, 2.1 };
        Pair y { x, x };
        for (std::size_t i = 0; i < ratios.size(); ++i)
        {
            const Pair g = tanSmall(frequency * ratios[i]);
            const Pair v = (y - phaseState[i]) * (g / (1.0 + g));
            const Pair low = phaseState[i] + v;
            phaseState[i] = snapZero(low + v);
            y = y - 2.0 * low;
        }
        return y[0] - y[1];
    }

    static constexpr std::array<double, 8> sideSeconds { .0009, .0017, .0029, .0043, .0059, .0077, .0098, .0119 };
    // Signed exp(-t / 5 ms), last tap balances DC, then all taps normalized to unit squared sum.
    static constexpr std::array<double, 8> sideWeights {
        0.6123163047452082, -0.521781535971371, -0.41044789358518047, 0.31020984468642915,
        0.2252585800098297, -0.1571575785172354, -0.1032598871745846, 0.04486216580690451
    };
    std::array<unsigned, 8> sideTaps {};
    double phaseScale = 0;
    std::array<Pair, 4> phaseState {};
    bool phaseActive = false;
    double detuneSpan = 0, detuneStep = 0, detunePhase = 0;
    Wave detuneTurn {}, detuneWave { 0.0, 1.0 };
    std::array<Wave, 2> chorusTurn {}, chorusWave { Wave { 0.0, 1.0 }, Wave { 0.0, 1.0 } };
    std::array<double, 2> chorusBase {}, chorusSwing {};
    double chorusWarm = 0, backgroundLow = 0, chorusState = 0, backgroundState = 0;
    bool backgroundActive = false;

    static constexpr double damping = 1.41421356237309504880;
    double fs = 48000;
    double hp1 = 0, hp2 = 0, hp3 = 0, hpIc1 = 0, hpIc2 = 0;
    unsigned cursor = 0, lineMask = 0;
    int gainLength = 1440, depthLength = 12000;
    std::vector<double> line;
    SplineBank modulators;
    Ramp<numControls> gain;
    enum Depth { pitchDepth, delayDepth, phaseDepth, numDepths };
    Ramp<numDepths> depth;
};
} // namespace liven

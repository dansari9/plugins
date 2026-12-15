#include "PitchEngine.h"
#include "RealFFT.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#endif

namespace pitch {
namespace {

using Complex = RealFFT::Complex;
constexpr double twoPi = 6.283185307179586476925286766559;

struct ScopedDenormalFlush {
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
    unsigned int saved = _mm_getcsr();
    ScopedDenormalFlush() { _mm_setcsr(saved | 0x8040u); }
    ~ScopedDenormalFlush() { _mm_setcsr(saved); }
#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
    std::uint64_t saved;
    ScopedDenormalFlush() {
        asm volatile("mrs %0, fpcr" : "=r" (saved));
        const auto ftz = saved | (std::uint64_t(1) << 24);
        asm volatile("msr fpcr, %0" :: "r" (ftz));
    }
    ~ScopedDenormalFlush() { asm volatile("msr fpcr, %0" :: "r" (saved)); }
#endif
};

float clampf(float x, float low, float high) {
    return std::isfinite(x) ? std::clamp(x, low, high) : 0.0f;
}

float clean(float x) {
    const float a = std::abs(x);
    return a > 1.0e-20f && a < 1.0e10f ? x : 0.0f;
}

double wrap(double cycles) {
    return cycles - std::floor(cycles + 0.5);
}

float norm(Complex z) {
    return z.re * z.re + z.im * z.im;
}

void correlate(Complex& result, Complex a, Complex b) {
    result.re += a.re * b.re + a.im * b.im;
    result.im += a.im * b.re - a.re * b.im;
}

// Exact-to-float-ULP exp(x) for x clamped to [-4.50, 4.50] (max rel err ~1.2e-7).
inline float fastExpBounded(float x) {
    static constexpr float pow2[15] = {
        0.0078125f, 0.015625f, 0.03125f, 0.0625f, 0.125f, 0.25f, 0.5f,
        1.0f,
        2.0f, 4.0f, 8.0f, 16.0f, 32.0f, 64.0f, 128.0f
    };
    x = std::clamp(x, -4.5f, 4.5f);
    const int k = static_cast<int>(x * 1.4426950408889634f + 7.5f) - 7;
    const float r = x - static_cast<float>(k) * 0.6931471805599453f;
    const float p = 1.0f + r * (1.0f + r * (0.5f + r * (0.16666667f
        + r * (0.041666668f + r * (0.008333334f + r * 0.0013888889f)))));
    return p * pow2[k + 7];
}

// Exact-to-float-ULP ln(x) for positive finite x (max abs err < 3e-8, bit-exact across platforms).
inline float fastLog(float x) {
    uint32_t bits;
    std::memcpy(&bits, &x, sizeof(bits));
    int e = int((bits >> 23) & 0xFFu) - 127;
    bits = (bits & 0x007FFFFFu) | 0x3F800000u;
    if (bits >= 0x3FB504F3u) {
        bits -= 0x00800000u;
        ++e;
    }
    float m;
    std::memcpy(&m, &bits, sizeof(m));
    const float u = (m - 1.0f) / (m + 1.0f);
    const float u2 = u * u;
    const float poly = u * (2.0f + u2 * (0.66666667f + u2 * (0.4f + u2 * 0.2857143f)));
    return float(e) * 0.6931471805599453f + poly;
}

// C1-smooth asymmetric soft clamp: exact identity inside [lo + knee, hi - knee].
inline float softClamp(float x, float lo, float hi, float knee = 0.5f) {
    if (x > hi - knee) {
        const float d = x - (hi - knee);
        return (hi - knee) + knee * d / (knee + d);
    }
    if (x < lo + knee) {
        const float d = (lo + knee) - x;
        return (lo + knee) - knee * d / (knee + d);
    }
    return x;
}

// Cascaded low passes in semitones keep the slope continuous even if
// the host retargets every callback. 98% of a step in six time constants.
struct Ramp {
    double value = 0, intermediate = 0, target = 0, rate = 0;

    void prepare(double samples) {
        rate = 1.0 - std::exp(-6.0 / samples);
    }

    void set(double x, bool first) {
        target = x;
        if (first) intermediate = value = target;
    }

    double step() {
        if (target != value || target != intermediate) {
            intermediate += rate * (target - intermediate);
            value += rate * (intermediate - value);
            if (std::abs(value - target) + std::abs(intermediate - target) < 1.0e-9)
                intermediate = value = target;
        }
        return value;
    }
};

// Pitch-adaptive iterative cepstral true-envelope estimator (Röbel & Rodet).
// Grid scales with sample rate for constant ~93.75 Hz resolution across 44.1..192 kHz.
class Envelope {
    int size = 0;
    int half = 0;
    double sampleRate = 48000.0;
    float maxOrderCap = 60.0f;
    float smoothOrder = 48.0f;
    RealFFT fft;
    std::vector<Complex> logSpectrum;
    std::vector<float> cepstrum, lifter, work;

public:
    int numBins() const { return half + 1; }
    int halfSize() const { return half; }

    void prepare(double sr, int nFFT, int synthesisHalf) {
        sampleRate = sr;
        const int scale = sr > 112000.0 ? 4 : sr > 56000.0 ? 2 : 1;
        const int targetSize = (nFFT <= 1024 * scale ? 256 : 512) * scale;
        size = std::min(nFFT, targetSize);
        half = size / 2;
        // Bound cepstral impulse support within the synthesis half-window to avoid wraparound.
        maxOrderCap = float(std::min({double(half - 4), sampleRate * 0.00125, double(synthesisHalf) * 0.45}));
        fft.prepare(size);
        logSpectrum.assign(size_t(half + 1), Complex{});
        cepstrum.assign(size_t(size), 0.0f);
        lifter.assign(size_t(half + 1), 0.0f);
        work.assign(size_t(half + 1), 0.0f);
        reset();
    }

    void reset() {
        smoothOrder = std::clamp(float(sampleRate * 0.00085), 10.0f, std::max(10.0f, maxOrderCap));
        std::fill(logSpectrum.begin(), logSpectrum.end(), Complex{});
    }

    void compute(const float* power, int nyquist, float maximum,
                 float f0Hz, float voicing, float orderAlpha,
                 int validNyquist = -1) {
        const float maxOrder = std::max(10.0f, maxOrderCap);
        const float minOrder = float(std::clamp(sampleRate * 0.00035, 8.0, double(maxOrder)));
        const float unvoicedOrder = std::clamp(float(sampleRate * 0.00085), minOrder, maxOrder);

        float targetOrder = unvoicedOrder;
        if (voicing > 0.30f && f0Hz > 50.0f) {
            const float f0Order = std::clamp(float(sampleRate / (2.0 * double(f0Hz))), minOrder, maxOrder);
            const float v = std::clamp((voicing - 0.30f) / 0.30f, 0.0f, 1.0f);
            targetOrder = unvoicedOrder + v * (f0Order - unvoicedOrder);
        }
        smoothOrder += orderAlpha * (targetOrder - smoothOrder);

        const float cutoff = smoothOrder;
        const float flatEnd = 0.5f * cutoff;
        const float invSpan = 1.0f / std::max(1.0f, cutoff - flatEnd);
        for (int q = 0; q <= half; ++q) {
            if (float(q) <= flatEnd) {
                lifter[q] = 1.0f;
            } else if (float(q) >= cutoff) {
                lifter[q] = 0.0f;
            } else {
                const float t = (float(q) - flatEnd) * invSpan;
                lifter[q] = 1.0f - t * t * (3.0f - 2.0f * t);
            }
        }

        const int stride = std::max(1, nyquist / half);
        const float floorP = std::max(1.0e-26f, maximum * 1.0e-14f);
        if (stride == 1) {
            for (int i = 0; i <= half; ++i)
                work[i] = 0.5f * fastLog(std::max(floorP, power[i]));
        } else {
            const int rad = stride >> 1;
            for (int i = 0; i <= half; ++i) {
                const int k0 = std::max(0, i * stride - rad);
                const int k1 = std::min(nyquist, i * stride + rad);
                float sum = 0.0f;
                for (int k = k0; k <= k1; ++k) sum += power[k];
                const float p = std::max(floorP, sum / float(k1 - k0 + 1));
                work[i] = 0.5f * fastLog(p);
            }
        }

        auto cepstralProject = [&]() {
            for (int k = 0; k <= half; ++k)
                logSpectrum[k] = {work[k], 0.0f};
            fft.inverse(logSpectrum.data(), cepstrum.data());
            cepstrum[0] *= lifter[0];
            cepstrum[half] *= lifter[half];
            for (int q = 1; q < half; ++q) {
                const float w = lifter[q];
                cepstrum[q] *= w;
                cepstrum[size - q] *= w;
            }
            fft.forward(cepstrum.data(), logSpectrum.data());
        };

        // Mirror symmetrically past the shifted Nyquist boundary so pitch-down
        // never introduces an artificial cliff or Gibbs sag into the cepstrum.
        if (validNyquist >= 0 && validNyquist < nyquist) {
            const int vBin = std::clamp(validNyquist / stride, 1, half);
            for (int i = vBin + 1; i <= half; ++i)
                work[i] = work[std::max(0, 2 * vBin - i)];
        }

        // True-envelope iteration: lift inter-harmonic valleys then project.
        cepstralProject();
        for (int k = 0; k <= half; ++k)
            work[k] = std::max(work[k], logSpectrum[k].re);
        cepstralProject();
    }

    float at(float normalized) const {
        const float bin = std::clamp(normalized * float(half), 0.0f, float(half));
        const int i = std::min(half - 1, int(bin));
        return logSpectrum[i].re + (bin - float(i)) * (logSpectrum[i + 1].re - logSpectrum[i].re);
    }

    float bin(int i) const {
        return logSpectrum[i].re;
    }
};

struct Config {
    int fft, window, hop, overlap, delay, lookahead;
};

// One time grid for input, controls, and output. Delays include the analysis
// lookahead, the left half of synthesis, and a hop for scheduling the work.
constexpr Config settings[] = {
    { 512,  512,  32, 4,  288, 192}, // Low
    {1024,  768,  48, 4,  432, 288}, // Medium
    {2048, 1664, 160, 4, 1440, 832}, // High
    {4096, 2816, 128, 4, 1824, 1408}  // Ultra
};

int indexOf(Quality q) {
    return unsigned(q) < 4 ? int(q) : 3;
}

struct Channel {
    std::vector<float> in, out;
    std::vector<Complex> spectrum, previous, shifted;
};

struct Control {
    double pitch, formant;
    bool returning;
};

struct Peak {
    int bin, end;
    double offset, phase, energy;
    float gain;
};

// A shift of a region of the zero-phase spectrum is modulation about the
// frame centre. Interpolation is shared by the entire region and both ears.
// Six-point Lagrange is accurate near the centre used by the synthesis window.
struct Translation {
    int first;
    float tap[6];
    explicit Translation(double offset) {
        const int base = int(std::floor(offset));
        first = base - 2;
        const double x = offset - base;
        const double a = (x + 2) * (x + 1);
        const double b = x * (x - 1);
        const double c = (x - 2) * (x - 3);
        tap[0] = float(-(x+1) * b * c / 120);
        tap[1] = float( (x+2) * b * c / 24);
        tap[2] = float(-a * (x-1) * c / 12);
        tap[3] = float( a * x * c / 12);
        tap[4] = float(-a * b * (x-3) / 24);
        tap[5] = float( a * b * (x-2) / 120);
    }
};

class Vocoder {
    int n = 0, half = 0, radius = 0, synthesis = 0, hop = 0;
    int lookahead = 0, mask = 0, cursor = 0, stage = 0, stageIndex = 0, nextStage = 0, center = 0, channels = 0;
    int count = 0, activeCount = 0;
    float maximum = 0, strength = 0, binHz = 0;
    float estF0 = 0, estVoicing = 0;
    float envSmoothAlpha = 0.2f, orderSmoothAlpha = 0.15f;
    double ratio = 1, meanRatio = 1, formantRatio = 1, targetFormantRatio = 1;
    double returnRate = 0, settle = 0;
    bool formantGainInit = false, formantActive = false;
    int modified = 0;
    RealFFT fft;
    Envelope envelope, shiftedEnvelope;
    std::vector<Channel> audio;
    std::vector<Control> controls;
    std::vector<float> window, synthesisWindow, synWeight, time, power, previousPower, shiftedPower, binGain;
    std::vector<float> smoothLogGain, formantGain;
    std::vector<double> phase;
    std::vector<Peak> peaks;
    std::vector<float> weight;
    int age = 0, distance = 0, detectorLag = 0, feather = 0;
    std::vector<float> level;
    int transition = 0;
    float decayedPeak = 0, decay = 0;
    bool split = false, attack = false;

    float support(int i) const {
        if (!split) return 1;
        const int d = distance + i;
        if (feather == 0 || std::abs(d) >= feather)
            return (d < 0) == (distance < 0) ? 1.0f : 0.0f;
        const float t = 0.5f + 0.5f * d / feather;
        const float up = t * t * (3 - 2*t);
        return distance < 0 ? 1 - up : up;
    }

    void analyseInit() {
        center = (cursor + 1 - lookahead) & mask;
        // Split the analysis at isolated, sharp attacks. Every frame
        // contributing to an attack knows its location before analysis.
        distance = age - lookahead + 1;
        feather = transition;
        split = distance < 2 * radius - lookahead;
        attack = split && distance >= 0 && distance < hop * 2;
        const Control now = controls[center];
        const Control last = controls[(center - hop) & mask];
        ratio = std::exp2(now.pitch / 12.0);
        meanRatio = std::exp2((now.pitch + last.pitch) / 24.0);
        formantRatio = std::exp2((now.pitch - now.formant) / 12.0);
        targetFormantRatio = std::exp2(now.formant / 12.0);
        settle = now.returning ? returnRate * std::max(0.0, 1 - 5 * std::abs(now.pitch)) : 0;
    }

    void analyseChannels(int cBegin, int cEnd) {
        const int winLen = 2 * radius;
        const int iStart = lookahead - winLen;
        const int zeroEnd = n + iStart;
        const float* win = window.data();
        float* dst = time.data();
        for (int c = cBegin; c < cEnd; ++c) {
            auto& a = audio[c];
            if (lookahead < zeroEnd)
                std::fill(dst + lookahead, dst + zeroEnd, 0.0f);
            const float* inBuf = a.in.data();
            if (!split) {
                const int negLen = -iStart;
                int srcPos = (center + iStart) & mask;
                const float* wPtr = win;
                float* dPtr = dst + (n + iStart);
                int rem = negLen;
                while (rem > 0) {
                    const int chunk = std::min(rem, (mask + 1) - srcPos);
                    for (int k = 0; k < chunk; ++k) dPtr[k] = inBuf[srcPos + k] * wPtr[k];
                    srcPos = (srcPos + chunk) & mask;
                    wPtr += chunk;
                    dPtr += chunk;
                    rem -= chunk;
                }
                srcPos = center;
                wPtr = win + negLen;
                dPtr = dst;
                rem = lookahead;
                while (rem > 0) {
                    const int chunk = std::min(rem, (mask + 1) - srcPos);
                    for (int k = 0; k < chunk; ++k) dPtr[k] = inBuf[srcPos + k] * wPtr[k];
                    srcPos = (srcPos + chunk) & mask;
                    wPtr += chunk;
                    dPtr += chunk;
                    rem -= chunk;
                }
            } else {
                for (int i = iStart; i < lookahead; ++i) {
                    const float value = inBuf[(center + i) & mask] * win[i - iStart];
                    dst[i & (n - 1)] = value * support(i);
                }
            }
            a.previous.swap(a.spectrum);
            fft.forward(dst, a.spectrum.data());
        }
    }

    void estimateF0() {
        estF0 = 0.0f;
        estVoicing = 0.0f;
        if (count < 2 || maximum < 1.0e-20f) return;
        const int minK = std::max(1, int(65.0f / binHz));
        const int maxK = std::min(half - 1, int(4500.0f / binHz));
        float pMaxLow = 0.0f;
        for (int i = 0; i < count; ++i) {
            const int k = peaks[i].bin;
            if (k >= minK && k <= maxK) pMaxLow = std::max(pMaxLow, power[k]);
        }
        if (pMaxLow < 1.0e-20f) return;
        const float floorLow = pMaxLow * 3.0e-4f;
        struct TopPeak { float power; float freq; float weight; };
        constexpr int kMaxTop = 14;
        TopPeak top[kMaxTop];
        int nTop = 0;
        for (int i = 0; i < count; ++i) {
            const int k = peaks[i].bin;
            if (k < minK || k > maxK) continue;
            const float v = power[k];
            if (v < floorLow) continue;
            float delta = 0.0f;
            if (k > 0 && k < half) {
                const float la = fastLog(power[k - 1] + 1.0e-30f);
                const float lb = fastLog(v + 1.0e-30f);
                const float lc = fastLog(power[k + 1] + 1.0e-30f);
                const float denom = la - 2.0f * lb + lc;
                if (std::abs(denom) > 1.0e-12f)
                    delta = std::clamp(0.5f * (la - lc) / denom, -0.5f, 0.5f);
            }
            const TopPeak tp{v, (float(k) + delta) * binHz, std::sqrt(v)};
            int pos = nTop;
            if (nTop < kMaxTop) {
                ++nTop;
            } else if (v <= top[kMaxTop - 1].power) {
                continue;
            } else {
                pos = kMaxTop - 1;
            }
            while (pos > 0 && top[pos - 1].power < v) {
                top[pos] = top[pos - 1];
                --pos;
            }
            top[pos] = tp;
        }
        if (nTop < 2) return;
        float totalW = 0.0f;
        for (int i = 0; i < nTop; ++i) totalW += top[i].weight;
        const int nSeed = std::min(4, nTop);
        float bestF0 = 0.0f, bestScore = 0.0f;
        for (int s = 0; s < nSeed; ++s) {
            for (int d = 1; d <= 5; ++d) {
                const float f0 = top[s].freq / float(d);
                if (f0 < 75.0f || f0 > 1200.0f) continue;
                const float invF0 = 1.0f / f0;
                uint32_t usedMask = 0;
                float score = 0.0f;
                for (int i = 0; i < nTop; ++i) {
                    const float ratioH = top[i].freq * invF0;
                    const int h = int(ratioH + 0.5f);
                    if (h >= 1 && h <= 16) {
                        const uint32_t bit = 1u << h;
                        if (!(usedMask & bit)) {
                            const float err = std::abs(ratioH - float(h));
                            if (err < 0.06f) {
                                score += top[i].weight * (1.0f - err * (1.0f / 0.06f)) / (1.0f + 0.04f * float(h - 1));
                                usedMask |= bit;
                            }
                        }
                    }
                }
                if ((usedMask & 6u) == 0u) score *= 0.6f; // neither h=1 nor h=2 present
                if (score > bestScore) {
                    bestScore = score;
                    bestF0 = f0;
                }
            }
        }
        estF0 = bestF0;
        estVoicing = bestScore / (totalW + 1.0e-20f);
    }

    void measure() {
        previousPower.swap(power);
        maximum = 0;
        for (int k = 0; k <= half; ++k) {
            float p = 0;
            for (int c = 0; c < channels; ++c)
                p += norm(audio[c].spectrum[k]);
            power[k] = p;
            maximum = std::max(maximum, p);
        }
        // Boundaries lie in valleys. Do not split a partial at its shoulders.
        count = 0;
        int valley = 0;
        const float floor = std::max(maximum * 1.0e-16f, 1.0e-26f);
        for (int k = 0; k <= half; ++k) {
            if (power[k] < power[valley]) valley = k;
            if (power[k] < floor ||
                (k > 0 && power[k] <= power[k - 1]) ||
                (k < half && power[k] < power[k + 1])) continue;
            if (count) peaks[count - 1].end = valley + 1;
            peaks[count++].bin = k;
            valley = k;
        }
        if (count) peaks[count - 1].end = half + 1;
        {
            // A lone partial does not define a vocal-tract envelope.
            // Compute spectral richness from true valley-segmented peaks before attack expansion.
            double total = 0, largest = 0;
            int start = 0;
            for (int i = 0; i < count; ++i) {
                double sum = 0;
                while (start < peaks[i].end) sum += power[start++];
                peaks[i].energy = sum;
                largest = std::max(largest, sum);
                total += sum;
            }
            strength = float(std::min(1.0, 200.0 * (total - largest) / (total + 1.0e-24)));
        }
        const bool needFormant = std::abs(formantRatio - 1.0) > 1.0e-6;
        if (needFormant && maximum > 1.0e-22f) {
            if (!attack) {
                estimateF0();
            } else {
                estF0 = 0.0f;
                estVoicing = 0.0f;
            }
            envelope.compute(power.data(), half, maximum, estF0, estVoicing, orderSmoothAlpha);
        }
        if (attack) {
            count = half + 1;
            for (int i = 0; i < count; ++i) {
                peaks[i].bin = i;
                peaks[i].end = i + 1;
                peaks[i].energy = power[i];
            }
        }
    }

    void propagate() {
        bool neutral = ratio == 1 && meanRatio == 1 && formantRatio == 1;
        activeCount = 0;
        const double hopBins = double(hop) / n;
        const bool guardNyquist = ratio > 1;
        const float nyqDepth = guardNyquist ? float(std::min(1.0, (ratio - 1) * 100.0)) : 0.0f;
        int start = 0;
        if (attack) {
            const double distOverN = double(distance) / double(n);
            const double oneMinusSettle = 1.0 - settle;
            const double ratioMinus1 = ratio - 1.0;
            for (int i = 0; i < count; ++i) {
                auto& p = peaks[i];
                const double frequency = double(i);
                const double offset = frequency * ratioMinus1;
                p.offset = offset;
                double rotation = wrap(offset * distOverN) * oneMinusSettle;
                if (ratio == 1 && std::abs(rotation) < 1.0e-7) rotation = 0;
                if (rotation != 0) neutral = false;
                p.phase = rotation;
                phase[i] = rotation;
                float gain = 1.0f;
                if (guardNyquist && frequency * ratio > half - 8) {
                    const float t = float(std::clamp((half - frequency * ratio) / 8, 0.0, 1.0));
                    gain *= 1 - nyqDepth * (1 - t*t*(3-2*t));
                }
                p.gain = gain;
                if (gain != 0.0f) activeCount = i + 1;
            }
        } else {
            for (int i = 0; i < count; ++i) {
                auto& p = peaks[i];
                const int k = p.bin;
                // Summing cross spectra estimates a common phase advance without
                // switching the phase reference when channel levels cross.
                Complex cross{};
                for (int c = 0; c < channels; ++c)
                    correlate(cross, audio[c].spectrum[k], audio[c].previous[k]);
                const double advance = k * hopBins;
                const double error = wrap(std::atan2(double(cross.im), double(cross.re)) / twoPi - advance);
                const double frequency = std::clamp(k + error / hopBins, 0.0, double(half));
                p.offset = frequency * (ratio - 1);
                double rotation;
                if (previousPower[k] < power[k] * 0.1f) {
                    // New energy has no reliable horizontal phase. Anchor to the
                    // local group delay, retaining the attack's position in time.
                    Complex gradient{};
                    for (int c = 0; c < channels; ++c) {
                        const auto& x = audio[c].spectrum;
                        if (k > 0) correlate(gradient, x[k], x[k - 1]);
                        if (k < half) correlate(gradient, x[k + 1], x[k]);
                    }
                    rotation = wrap(p.offset * std::atan2(double(gradient.im), double(gradient.re)) / twoPi);
                } else {
                    rotation = wrap(phase[k] + frequency * hopBins * (meanRatio - 1));
                }
                // Recover absolute phase gradually on a return to unity.
                rotation *= 1 - settle;
                if (ratio == 1 && std::abs(rotation) < 1.0e-7) rotation = 0;
                if (rotation != 0) neutral = false;
                p.phase = rotation;
                float gain = 1.0f;
                std::fill(phase.begin() + start, phase.begin() + p.end, rotation);
                start = p.end;
                // Reject the whole lobe when its centre crosses Nyquist.
                // Ease into the guard at unity.
                if (guardNyquist && frequency * ratio > half - 8) {
                    const float t = float(std::clamp((half - frequency * ratio) / 8, 0.0, 1.0));
                    gain *= 1 - nyqDepth * (1 - t*t*(3-2*t));
                }
                p.gain = gain;
                if (gain != 0.0f) activeCount = i + 1;
            }
        }
        // During neutral playback the dry ring is exact. Keep all overlap
        // and phase history live and wait until the last edited frame drains.
        if (!neutral) modified = (center + delay + synthesis - cursor) & mask;
        // Suppress window sidelobes on isolated tones (strength ~ 0) while
        // preserving full dynamic range on rich harmonic/broadband spectra.
        const float relFloor = (1.0f - strength) * 2.5e-8f;
        const float noise = maximum * relFloor * float(std::min(1.0, 100.0 * std::abs(ratio - 1)));
        const float floorEps = noise + 1.0e-30f;
        for (int k = 0; k <= half; ++k)
            binGain[k] = power[k] / (power[k] + floorEps);
    }

    void translateRange(int beginIdx, int endIdx, bool clearOutput) {
        if (clearOutput) {
            for (int c = 0; c < channels; ++c) {
                auto& y = audio[c].shifted;
                std::fill(y.begin(), y.end(), Complex{});
            }
        }
        if (beginIdx >= endIdx) return;
        const bool linearPhase = attack && settle == 0;
        double phRe = 1.0, phIm = 0.0, rotRe = 1.0, rotIm = 0.0;
        bool phValid = false;
        if (linearPhase) {
            const double delta = twoPi * (ratio - 1.0) * double(distance) / double(n);
            rotRe = std::cos(delta);
            rotIm = std::sin(delta);
        }
        int start = beginIdx > 0 ? peaks[beginIdx - 1].end : 0;
        const float* bg = binGain.data();
        for (int i = beginIdx; i < endIdx; ++i) {
            const auto& p = peaks[i];
            if (p.gain == 0) {
                phValid = false;
                start = p.end;
                continue;
            }
            const Translation shift(p.offset);
            const float gain = p.gain;
            float re, im;
            if (linearPhase) {
                if (!phValid || ((i - beginIdx) & 63) == 0) {
                    const double ang = twoPi * p.phase;
                    phRe = std::cos(ang);
                    phIm = std::sin(ang);
                    phValid = true;
                } else {
                    const double nr = phRe * rotRe - phIm * rotIm;
                    const double ni = phRe * rotIm + phIm * rotRe;
                    phRe = nr;
                    phIm = ni;
                }
                re = gain * float(phRe);
                im = gain * float(phIm);
            } else {
                const double ang = twoPi * p.phase;
                re = gain * float(std::cos(ang));
                im = gain * float(std::sin(ang));
            }
            const int dest0 = start + shift.first;
            if (dest0 > half) {
                start = p.end;
                continue;
            }
            const int destLast = (p.end - 1) + shift.first;
            const float t0 = shift.tap[0], t1 = shift.tap[1], t2 = shift.tap[2];
            const float t3 = shift.tap[3], t4 = shift.tap[4], t5 = shift.tap[5];
            const bool interior = dest0 >= 0 && destLast + 5 <= half && start > 0 && p.end <= half;
            for (int c = 0; c < channels; ++c) {
                const Complex* x = audio[c].spectrum.data();
                Complex* y = audio[c].shifted.data();
                if (interior) {
                    for (int j = start; j < p.end; ++j) {
                        const int dest = j + shift.first;
                        const float scale = bg[j];
                        const float r = (x[j].re * re - x[j].im * im) * scale;
                        const float s = (x[j].re * im + x[j].im * re) * scale;
                        y[dest + 0].re += r * t0; y[dest + 0].im += s * t0;
                        y[dest + 1].re += r * t1; y[dest + 1].im += s * t1;
                        y[dest + 2].re += r * t2; y[dest + 2].im += s * t2;
                        y[dest + 3].re += r * t3; y[dest + 3].im += s * t3;
                        y[dest + 4].re += r * t4; y[dest + 4].im += s * t4;
                        y[dest + 5].re += r * t5; y[dest + 5].im += s * t5;
                    }
                } else {
                    for (int j = start; j < p.end; ++j) {
                        const int dest = j + shift.first;
                        if (dest > half) break;  // reject, never wrap across Nyquist
                        const float scale = bg[j] * ((j == 0 || j == half) ? 0.5f : 1.0f);
                        const float r = (x[j].re * re - x[j].im * im) * scale;
                        const float s = (x[j].re * im + x[j].im * re) * scale;
                        if (dest >= 0 && dest + 5 <= half) {
                            y[dest + 0].re += r * t0; y[dest + 0].im += s * t0;
                            y[dest + 1].re += r * t1; y[dest + 1].im += s * t1;
                            y[dest + 2].re += r * t2; y[dest + 2].im += s * t2;
                            y[dest + 3].re += r * t3; y[dest + 3].im += s * t3;
                            y[dest + 4].re += r * t4; y[dest + 4].im += s * t4;
                            y[dest + 5].re += r * t5; y[dest + 5].im += s * t5;
                        } else {
                            for (int t = 0; t < 6; ++t) {
                                const int k = dest + t;
                                if (std::abs(k) > half) continue;
                                y[std::abs(k)].re += r * shift.tap[t];
                                y[std::abs(k)].im += (k < 0 ? -s : s) * shift.tap[t];
                            }
                        }
                    }
                }
            }
            start = p.end;
        }
    }

    void applyFormant() {
        const bool needFormant = std::abs(formantRatio - 1.0) > 1.0e-6;
        if (!needFormant && !formantActive) return;

        const int eHalf = envelope.halfSize();
        const float invEHalf = 1.0f / float(eHalf);
        const float invRf = float(1.0 / targetFormantRatio);
        const float alpha = (!formantGainInit) ? 1.0f : (attack ? std::max(envSmoothAlpha, 0.65f) : envSmoothAlpha);

        float shMax = 0.0f;
        for (int k = 0; k <= half; ++k) {
            float p = 0.0f;
            for (int c = 0; c < channels; ++c)
                p += norm(audio[c].shifted[k]);
            shiftedPower[k] = p;
            shMax = std::max(shMax, p);
        }

        float maxAbsLog = 0.0f;
        if (needFormant && maximum > 1.0e-22f) {
            const float shF0 = estF0 > 0.0f ? float(double(estF0) * ratio) : 0.0f;
            const int validNyq = ratio < 1.0 ? std::max(1, int(double(half) * ratio) - 4) : half;
            shiftedEnvelope.compute(shiftedPower.data(), half, shMax, shF0, estVoicing, orderSmoothAlpha, validNyq);
            const float fMaxValid = float(std::min(1.0, ratio));
            const float fTaperStart = fMaxValid * 0.94f;
            const float invTaperSpan = 1.0f / std::max(1.0e-4f, fMaxValid - fTaperStart);
            const bool guardSubF0 = ratio > 1.0 && estVoicing > 0.35f && estF0 > 60.0f;
            const float fCutSubF0 = guardSubF0 ? float(double(estF0) * ratio) * 0.85f : 0.0f;
            const float invFCut = guardSubF0 ? 1.0f / std::max(1.0f, fCutSubF0) : 0.0f;
            const float nyqHz = float(half) * binHz;
            for (int i = 0; i <= eHalf; ++i) {
                const float f = float(i) * invEHalf;
                const float fHz = f * nyqHz;
                float corr = envelope.at(f * invRf) - shiftedEnvelope.bin(i);
                if (guardSubF0 && corr > 0.0f && fHz < fCutSubF0) {
                    const float t = std::clamp(fHz * invFCut, 0.0f, 1.0f);
                    corr *= t * t * (3.0f - 2.0f * t);
                }
                if (ratio < 1.0 && f > fTaperStart) {
                    const float t = std::clamp((f - fTaperStart) * invTaperSpan, 0.0f, 1.0f);
                    corr *= 1.0f - t * t * (3.0f - 2.0f * t);
                }
                // Ease formant shaping off above the vocal-tract plane-wave cutoff (~11-17 kHz)
                // so ultra-high air / cymbal shimmer and 96-192 kHz ultrasonic bands stay natural.
                if (fHz > 11000.0f) {
                    const float t = std::clamp((fHz - 11000.0f) * (1.0f / 6000.0f), 0.0f, 1.0f);
                    corr *= 1.0f - t * t * (3.0f - 2.0f * t);
                }
                const float target = softClamp(strength * corr, -4.0f, 3.6f, 0.5f);
                smoothLogGain[i] += alpha * (target - smoothLogGain[i]);
                maxAbsLog = std::max(maxAbsLog, std::abs(smoothLogGain[i]));
            }
            formantGainInit = true;
            formantActive = maxAbsLog > 1.0e-6f;
        } else {
            for (int i = 0; i <= eHalf; ++i) {
                smoothLogGain[i] *= (1.0f - alpha);
                maxAbsLog = std::max(maxAbsLog, std::abs(smoothLogGain[i]));
            }
            if (maxAbsLog <= 1.0e-6f) {
                std::fill(smoothLogGain.begin(), smoothLogGain.end(), 0.0f);
                formantGainInit = false;
                formantActive = false;
                return;
            }
        }

        if (!formantActive) return;

        // Expand smooth log gain from envelope grid to full FFT bins via exact geometric step.
        const int stride = std::max(1, half / eHalf);
        if (stride == 1) {
            for (int k = 0; k <= half; ++k)
                formantGain[k] = fastExpBounded(smoothLogGain[k]);
        } else {
            const float invStride = 1.0f / float(stride);
            float gCur = fastExpBounded(smoothLogGain[0]);
            for (int i = 0; i < eHalf; ++i) {
                const float gNext = fastExpBounded(smoothLogGain[i + 1]);
                const float step = fastExpBounded((smoothLogGain[i + 1] - smoothLogGain[i]) * invStride);
                const int base = i * stride;
                float g = gCur;
                for (int s = 0; s < stride; ++s) {
                    formantGain[base + s] = g;
                    g *= step;
                }
                gCur = gNext;
            }
            formantGain[half] = gCur;
        }

        // Stereo-linked RMS energy conservation on surviving shifted spectrum.
        double ePre = 0.0, ePost = 0.0;
        const float* fg = formantGain.data();
        const float* sp = shiftedPower.data();
        for (int k = 1; k < half; ++k) {
            const float p = sp[k];
            const float g = fg[k];
            ePre += double(p);
            ePost += double(p) * double(g * g);
        }
        const float rmsScale = (ePre > 1.0e-20 && ePost > 1.0e-20)
            ? std::clamp(float(std::sqrt(ePre / ePost)), 0.25f, 4.0f)
            : 1.0f;
        for (int c = 0; c < channels; ++c) {
            Complex* y = audio[c].shifted.data();
            for (int k = 0; k <= half; ++k) {
                const float g = fg[k] * rmsScale;
                y[k].re *= g;
                y[k].im *= g;
            }
        }
    }

    void synthesizeChannels(int cBegin, int cEnd) {
        const float* sWin = synthesisWindow.data();
        const float* sWt = synWeight.data();
        float* src = time.data();
        float* wt = weight.data();
        for (int c = cBegin; c < cEnd; ++c) {
            auto& a = audio[c];
            // Shape the final lobe below Nyquist on upward shifts.
            if (ratio > 1) {
                const int width = std::max(8, n / 128);
                const float depth = float(std::min(1.0, (ratio - 1) * 100.0));
                for (int i = 0; i < width; ++i) {
                    const float t = float(i) / width;
                    const float g = 1 - depth * (1 - t*t*(3-2*t));
                    a.shifted[half - i].re *= g;
                    a.shifted[half - i].im *= g;
                }
            }
            a.shifted[0] = {2 * a.shifted[0].re, 0};
            a.shifted[half] = {2 * a.shifted[half].re, 0};
            fft.inverse(a.shifted.data(), src);
            float* outBuf = a.out.data();
            if (!split) {
                int dstPos = (center + delay - synthesis) & mask;
                const float* tPtr = src + (n - synthesis);
                const float* wPtr = sWin;
                const float* wtPtr = sWt;
                int rem = synthesis;
                while (rem > 0) {
                    const int chunk = std::min(rem, (mask + 1) - dstPos);
                    for (int k = 0; k < chunk; ++k) outBuf[dstPos + k] += tPtr[k] * wPtr[k];
                    if (c == 0)
                        for (int k = 0; k < chunk; ++k) wt[dstPos + k] += wtPtr[k];
                    dstPos = (dstPos + chunk) & mask;
                    tPtr += chunk;
                    wPtr += chunk;
                    wtPtr += chunk;
                    rem -= chunk;
                }
                dstPos = (center + delay) & mask;
                tPtr = src;
                wPtr = sWin + synthesis;
                wtPtr = sWt + synthesis;
                rem = synthesis;
                while (rem > 0) {
                    const int chunk = std::min(rem, (mask + 1) - dstPos);
                    for (int k = 0; k < chunk; ++k) outBuf[dstPos + k] += tPtr[k] * wPtr[k];
                    if (c == 0)
                        for (int k = 0; k < chunk; ++k) wt[dstPos + k] += wtPtr[k];
                    dstPos = (dstPos + chunk) & mask;
                    tPtr += chunk;
                    wPtr += chunk;
                    wtPtr += chunk;
                    rem -= chunk;
                }
            } else {
                for (int i = -synthesis; i < synthesis; ++i) {
                    const int dest = (center + delay + i) & mask;
                    const float side = support(i);
                    const float w = sWin[i + synthesis] * side;
                    outBuf[dest] += src[i & (n - 1)] * w;
                    if (c == 0) wt[dest] += w * side * window[2 * radius - lookahead + i];
                }
            }
        }
    }

public:
    int delay = 0;

    void prepare(double sr, int ch, Config cfg) {
        const int scale = sr > 112000 ? 4 : sr > 56000 ? 2 : 1;
        n = cfg.fft * scale;
        half = n / 2;
        binHz = float(sr / n);
        radius = cfg.window * scale / 2;
        hop = cfg.hop * scale;
        lookahead = cfg.lookahead * scale;
        synthesis = cfg.overlap * hop / 2;
        delay = cfg.delay * scale;
        mask = 2 * n - 1;
        window.resize(2 * radius);
        synthesisWindow.resize(2 * synthesis);
        synWeight.resize(2 * synthesis);
        // Four-term Blackman-Harris analysis, short complementary synthesis.
        for (int i = -radius; i < radius; ++i) {
            const double t = twoPi * i / (2 * radius);
            window[i + radius] = float(0.35875 + 0.48829 * std::cos(t)
                + 0.14128 * std::cos(2*t) + 0.01168 * std::cos(3*t));
        }
        for (int i = -synthesis; i < synthesis; ++i) {
            const double w = 0.5 + 0.5 * std::cos(twoPi * i / (2 * synthesis));
            const float winVal = window[i + 2 * radius - lookahead];
            const float synVal = float(w*w*w / (0.3125 * cfg.overlap * winVal));
            synthesisWindow[i + synthesis] = synVal;
            synWeight[i + synthesis] = synVal * winVal;
        }
        audio.resize(ch);
        for (auto& a : audio) {
            a.in.resize(mask + 1);
            a.out.resize(mask + 1);
            a.spectrum.resize(half + 1);
            a.previous.resize(half + 1);
            a.shifted.resize(half + 1);
        }
        fft.prepare(n);
        envelope.prepare(sr, n, synthesis);
        shiftedEnvelope.prepare(sr, n, synthesis);
        envSmoothAlpha = float(1.0 - std::exp(-double(hop) / (sr * 0.006)));
        orderSmoothAlpha = float(1.0 - std::exp(-double(hop) / (sr * 0.025)));
        time.resize(n);
        controls.resize(mask + 1);
        weight.resize(mask + 1);
        level.resize(mask + 1);
        detectorLag = std::min(lookahead - synthesis - 1, int(sr * 0.00075));
        decay = float(std::exp(-1.0 / (sr * 0.008)));
        returnRate = 1.0 - std::exp(-hop / (sr * 0.020));
        peaks.resize(half + 1);
        phase.resize(half + 1);
        power.resize(half + 1);
        previousPower.resize(half + 1);
        shiftedPower.resize(half + 1);
        binGain.resize(half + 1);
        smoothLogGain.resize(size_t(envelope.numBins()));
        formantGain.resize(half + 1);
        reset();
    }

    void reset() {
        stage = stageIndex = nextStage = cursor = channels = modified = count = activeCount = 0;
        age = n;
        feather = transition = 0;
        decayedPeak = 0;
        estF0 = estVoicing = 0;
        formantGainInit = formantActive = false;
        envelope.reset();
        shiftedEnvelope.reset();
        std::fill(smoothLogGain.begin(), smoothLogGain.end(), 0.0f);
        std::fill(formantGain.begin(), formantGain.end(), 1.0f);
        std::fill(level.begin(), level.end(), 0.0f);
        std::fill(weight.begin(), weight.end(), 0.0f);
        std::fill(power.begin(), power.end(), 0.0f);
        std::fill(phase.begin(), phase.end(), 0.0);
        for (auto& a : audio) {
            std::fill(a.in.begin(), a.in.end(), 0.0f);
            std::fill(a.out.begin(), a.out.end(), 0.0f);
            std::fill(a.spectrum.begin(), a.spectrum.end(), Complex{});
        }
    }

    void tick(float** io, int ch, int sample, Control control, float wet, float gain) {
        if (!channels) {
            channels = ch;
            std::fill(controls.begin(), controls.end(), control);
        }
        controls[cursor] = control;
        float peak = 0;
        for (int c = 0; c < ch; ++c) {
            const float v = clean(io[c][sample]);
            audio[c].in[cursor] = v;
            peak = std::max(peak, std::abs(v));
        }
        age = std::min(n, age + 1);
        // Compare against the peak before the leading edge. Feather
        // boundaries on attacks over an existing bed of audio.
        const float prior = level[(cursor - detectorLag) & mask];
        if (age == n && peak > 2.4f * prior + 0.0005f) {
            age = 0;
            transition = peak > decayedPeak * 8 ? 0 : detectorLag;
        }
        decayedPeak = std::max(peak, decay * decayedPeak);
        if (decayedPeak < 1.0e-18f) decayedPeak = 0;
        level[cursor] = decayedPeak;

        // Eight sub-hop units run on the audio clock, independent of callback size.
        if (stage == nextStage) {
            const int midCh = (channels + 1) >> 1;
            switch (stageIndex) {
                case 0: analyseInit(); analyseChannels(0, midCh); break;
                case 1: analyseChannels(midCh, channels); break;
                case 2: measure(); break;
                case 3: propagate(); break;
                case 4: translateRange(0, activeCount, true); break;
                case 5: applyFormant(); break;
                case 6: synthesizeChannels(0, midCh); break;
                case 7: synthesizeChannels(midCh, channels); break;
            }
            stageIndex = (stageIndex + 1) & 7;
            nextStage = stageIndex * (hop >> 3);
        }

        const float scale = wet / std::max(0.01f, weight[cursor]);
        weight[cursor] = 0;
        for (int c = 0; c < ch; ++c) {
            auto& a = audio[c];
            const float dry = a.in[(cursor - delay) & mask];
            const float value = modified ? (1.0f - wet) * dry + scale * a.out[cursor] : dry;
            io[c][sample] = clean(value * gain);
            a.out[cursor] = 0;
        }
        if (modified > 0) --modified;
        cursor = (cursor + 1) & mask;
        if (++stage == hop) stage = 0;
    }
};
} // namespace

struct PitchEngine::Impl {
    Parameters params{};
    std::array<Vocoder, 4> cores;
    Ramp pitch, formant, mix, volume;
    int active = -1, channels = 0, maxChannels = 0;
    bool first = true;

    void prepare(double sampleRate, int, int maxCh) {
        const double sr = sampleRate >= 8000 && sampleRate <= 768000 ? sampleRate : 48000;
        pitch.prepare(0.040 * sr);
        formant.prepare(0.040 * sr);
        mix.prepare(0.020 * sr);
        volume.prepare(0.020 * sr);
        maxChannels = std::clamp(maxCh, 1, 8);
        for (int i = 0; i < 4; ++i)
            cores[i].prepare(sr, maxChannels, settings[i]);
        reset();
    }

    void reset() {
        active = -1;
        first = true;
    }

    int reportedLatency() const {
        return cores[indexOf(params.quality)].delay;
    }

    void process(float** io, int numCh, int n) {
        const int ch = std::min(numCh, maxChannels);
        if (!io || ch <= 0 || n <= 0) return;
        for (int c = 0; c < ch; ++c)
            if (!io[c]) return;
        [[maybe_unused]] ScopedDenormalFlush guard;
        const int q = indexOf(params.quality);
        if (active != q || channels != ch) {
            active = q;
            channels = ch;
            cores[q].reset();
        }
        const double semis = params.semitones + params.cents * 0.01;
        pitch.set(semis, first);
        formant.set(params.formantShiftSemitones +
                    (params.formantMode == FormantMode::Free ? semis : 0), first);
        mix.set(params.mix, first);
        volume.set(std::pow(10.0, params.outputGainDb / 20.0), first);
        first = false;
        for (int i = 0; i < n; ++i)
            cores[q].tick(io, ch, i, {pitch.step(), formant.step(), semis == 0}, float(mix.step()), float(volume.step()));
    }
};

PitchEngine::PitchEngine() : impl_(std::make_unique<Impl>()) {}
PitchEngine::~PitchEngine() = default;
PitchEngine::PitchEngine(PitchEngine&&) noexcept = default;
PitchEngine& PitchEngine::operator=(PitchEngine&&) noexcept = default;

void PitchEngine::prepare(double sampleRate, int maxBlock, int maxChannels) {
    impl_->prepare(sampleRate, maxBlock, maxChannels);
}

void PitchEngine::reset() {
    impl_->reset();
}

void PitchEngine::setParameters(const Parameters& params) {
    impl_->params = params;
    impl_->params.semitones = std::max(-24, std::min(24, impl_->params.semitones));
    impl_->params.cents = clampf(impl_->params.cents, -50.0f, 50.0f);
    impl_->params.formantShiftSemitones = clampf(impl_->params.formantShiftSemitones, -24.0f, 24.0f);
    impl_->params.mix = clampf(impl_->params.mix, 0.0f, 1.0f);
    impl_->params.outputGainDb = clampf(impl_->params.outputGainDb, -24.0f, 12.0f);
}

const Parameters& PitchEngine::getParameters() const {
    return impl_->params;
}

void PitchEngine::setQuality(Quality level) {
    impl_->params.quality = level;
}

void PitchEngine::setSemitones(int semitones) {
    impl_->params.semitones = std::max(-24, std::min(24, semitones));
}

void PitchEngine::setCents(float cents) {
    impl_->params.cents = clampf(cents, -50.0f, 50.0f);
}

void PitchEngine::setFormant(float shiftSemitones, FormantMode mode) {
    impl_->params.formantShiftSemitones = clampf(shiftSemitones, -24.0f, 24.0f);
    impl_->params.formantMode = mode;
}

void PitchEngine::setFormantMode(FormantMode mode) {
    impl_->params.formantMode = mode;
}

void PitchEngine::setFormantShift(float semitones) {
    impl_->params.formantShiftSemitones = clampf(semitones, -24.0f, 24.0f);
}

void PitchEngine::setMix(float mix) {
    impl_->params.mix = clampf(mix, 0.0f, 1.0f);
}

void PitchEngine::setOutputGainDb(float gainDb) {
    impl_->params.outputGainDb = clampf(gainDb, -24.0f, 12.0f);
}

void PitchEngine::process(float** io, int numCh, int n) {
    impl_->process(io, numCh, n);
}

int PitchEngine::reportedLatencySamples() const {
    return impl_->reportedLatency();
}

} // namespace pitch

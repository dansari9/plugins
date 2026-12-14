#include "PitchEngine.h"
#include "RealFFT.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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

// Estimate the upper spectral envelope in log amplitude. Peak pooling
// bounds the cost independently of the main FFT size. Each iteration lifts
// valleys before the next low-quefrency projection.
class Envelope {
    static constexpr int size = 256;
    static constexpr int half = size / 2;
    RealFFT fft;
    std::array<Complex, half + 1> logSpectrum{};
    std::array<float, size> cepstrum{}, lifter{};
    std::array<float, half + 1> peaks{};
public:
    void prepare(double sr) {
        fft.prepare(size);
        const double cutoff = std::min(120.0, sr / 650.0);
        for (int i = 0; i < size; ++i) {
            const double x = std::min(i, size - i) / cutoff;
            lifter[i] = float(0.5 + 0.5 * std::cos(twoPi * std::clamp(x - 0.5, 0.0, 0.5)));
        }
    }

    void compute(const std::vector<float>& power, float maximum) {
        const int nyquist = int(power.size()) - 1;
        const int stride = nyquist / half;
        for (int i = 0; i <= half; ++i) {
            float p = std::max(1.0e-24f, maximum * 1.0e-5f);
            const int end = std::min(nyquist, i * stride + stride / 2);
            for (int k = std::max(0, i * stride - stride / 2); k <= end; ++k)
                p = std::max(p, power[k]);
            peaks[i] = 0.5f * std::log(p);
        }
        for (int pass = 0; pass < 3; ++pass) {
            for (int k = 0; k <= half; ++k)
                logSpectrum[k] = {peaks[k], 0};
            fft.inverse(logSpectrum.data(), cepstrum.data());
            for (int i = 0; i < size; ++i)
                cepstrum[i] *= lifter[i];
            fft.forward(cepstrum.data(), logSpectrum.data());
            for (int k = 0; k <= half; ++k)
                peaks[k] = std::max(peaks[k], logSpectrum[k].re);
        }
    }

    float at(float normalized) const {
        const float bin = std::clamp(normalized * half, 0.0f, float(half));
        const int i = std::min(half - 1, int(bin));
        return logSpectrum[i].re + (bin - i) * (logSpectrum[i + 1].re - logSpectrum[i].re);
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
    int lookahead = 0, mask = 0, cursor = 0, stage = 0, center = 0, channels = 0;
    int count = 0;
    float maximum = 0, normalization = 1, strength = 0, binHz = 0;
    double ratio = 1, meanRatio = 1, formantRatio = 1;
    double returnRate = 0, settle = 0;
    int modified = 0;
    RealFFT fft;
    Envelope envelope;
    std::vector<Channel> audio;
    std::vector<Control> controls;
    std::vector<float> window, synthesisWindow, time, power, previousPower, binGain;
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

    void analyse() {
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
        settle = now.returning ? returnRate * std::max(0.0, 1 - 5 * std::abs(now.pitch)) : 0;
        for (int c = 0; c < channels; ++c) {
            auto& a = audio[c];
            std::fill(time.begin() + lookahead, time.begin() + (n + lookahead - 2 * radius), 0.0f);
            for (int i = lookahead - 2 * radius; i < lookahead; ++i) {
                float value = a.in[(center + i) & mask] * window[i + 2 * radius - lookahead];
                time[i & (n - 1)] = value * support(i);
            }
            a.previous.swap(a.spectrum);
            fft.forward(time.data(), a.spectrum.data());
        }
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
        const float floor = std::max(maximum * 1.0e-10f, 1.0e-24f);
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
        if (attack) {
            count = half + 1;
            for (int i = 0; i < count; ++i) {
                peaks[i].bin = i;
                peaks[i].end = i + 1;
            }
        }
        {
            // A lone partial does not define a vocal-tract envelope.
            // Taper the correction if there is little evidence outside it.
            double total = 0, largest = 0;
            int start = 0;
            for (int i = 0; i < count; ++i) {
                double sum = 0;
                while (start < peaks[i].end) sum += power[start++];
                peaks[i].energy = sum;
                largest = std::max(largest, sum);
                total += sum;
            }
            strength = float(std::min(1.0, 8.0 * (total - largest) / (total + 1.0e-24)));
            if (formantRatio != 1) envelope.compute(power, maximum);
        }
    }

    void propagate() {
        bool neutral = ratio == 1 && meanRatio == 1 && formantRatio == 1;
        double before = 0, after = 0;
        const double hopBins = double(hop) / n;
        int start = 0;
        for (int i = 0; i < count; ++i) {
            auto& p = peaks[i];
            const int k = p.bin;
            // Summing cross spectra estimates a common phase advance without
            // switching the phase reference when channel levels cross.
            double frequency = k;
            if (!attack) {
                Complex cross{};
                for (int c = 0; c < channels; ++c)
                    correlate(cross, audio[c].spectrum[k], audio[c].previous[k]);
                const double advance = k * hopBins;
                const double error = wrap(std::atan2(double(cross.im), double(cross.re)) / twoPi - advance);
                frequency = std::clamp(k + error / hopBins, 0.0, double(half));
            }
            p.offset = frequency * (ratio - 1);
            double rotation = wrap(phase[k] + frequency * hopBins * (meanRatio - 1));
            if (attack) {
                rotation = wrap(p.offset * distance / n);
            } else if (previousPower[k] < power[k] * 0.1f) {
                // New energy has no reliable horizontal phase. Anchor to the
                // local group delay, retaining the attack's position in time.
                Complex gradient{};
                for (int c = 0; c < channels; ++c) {
                    const auto& x = audio[c].spectrum;
                    if (k > 0) correlate(gradient, x[k], x[k - 1]);
                    if (k < half) correlate(gradient, x[k + 1], x[k]);
                }
                rotation = wrap(p.offset * std::atan2(double(gradient.im), double(gradient.re)) / twoPi);
            }
            // Recover absolute phase gradually on a return to unity.
            rotation *= 1 - settle;
            if (ratio == 1 && std::abs(rotation) < 1.0e-7) rotation = 0;
            if (rotation != 0) neutral = false;
            p.phase = rotation;
            float gain = 1;
            if (formantRatio != 1) {
                const float f = float(frequency / half);
                const float correction = envelope.at(f * float(formantRatio)) - envelope.at(f);
                // Sparse low harmonics give a poor estimate of the vocal
                // tract. Gradually apply more correction in the upper bands.
                const float depth = 0.55f + 0.35f * std::min(1.0f, float(frequency) * binHz / 4800);
                gain = std::exp(std::clamp(depth * strength * correction, -1.80f, 1.20f));
            }
            std::fill(phase.begin() + start, phase.begin() + p.end, rotation);
            start = p.end;
            before += p.energy;
            after += p.energy * gain * gain;
            // Reject the whole lobe when its centre crosses Nyquist.
            // Apply after the energy estimate so normalization cannot
            // restore a filtered partial. Ease into the guard at unity.
            if (ratio > 1 && frequency * ratio > half - 8) {
                const float t = float(std::clamp((half - frequency * ratio) / 8, 0.0, 1.0));
                const float depth = float(std::min(1.0, (ratio - 1) * 100.0));
                gain *= 1 - depth * (1 - t*t*(3-2*t));
            }
            p.gain = gain;
        }
        // During neutral playback the dry ring is exact. Keep all overlap
        // and phase history live and wait until the last edited frame drains.
        if (!neutral) modified = (center + delay + synthesis - cursor) & mask;
        normalization = after > 0 ? float(std::sqrt(before / after)) : 1.0f;
        // Far below a strong peak the phase measurement follows sidelobes
        // and quantization noise. Regularize these bins before translating,
        // especially when the envelope correction would boost them.
        const float noise = maximum * 2.5e-8f * float(std::min(1.0, 100.0 * std::abs(ratio - 1)));
        for (int k = 0; k <= half; ++k)
            binGain[k] = power[k] / (power[k] + noise + 1.0e-30f);
    }

    void translate() {
        for (int c = 0; c < channels; ++c) {
            auto& y = audio[c].shifted;
            std::fill(y.begin(), y.end(), Complex{});
        }
        int start = 0;
        for (int i = 0; i < count; ++i) {
            const auto& p = peaks[i];
            if (p.gain == 0) {
                start = p.end;
                continue;
            }
            const Translation shift(p.offset);
            const float gain = p.gain * normalization;
            const float re = gain * float(std::cos(twoPi * p.phase));
            const float im = gain * float(std::sin(twoPi * p.phase));
            for (int c = 0; c < channels; ++c) {
                const Complex* x = audio[c].spectrum.data();
                Complex* y = audio[c].shifted.data();
                for (int j = start; j < p.end; ++j) {
                    const int dest = j + shift.first;
                    if (dest > half) break;  // reject, never wrap across Nyquist
                    const float scale = binGain[j] * ((j == 0 || j == half) ? 0.5f : 1.0f);
                    const float r = (x[j].re * re - x[j].im * im) * scale;
                    const float s = (x[j].re * im + x[j].im * re) * scale;
                    if (dest >= 0 && dest + 5 <= half) {
                        for (int t = 0; t < 6; ++t) {
                            y[dest + t].re += r * shift.tap[t];
                            y[dest + t].im += s * shift.tap[t];
                        }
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
            start = p.end;
        }
    }

    void synthesize() {
        for (int c = 0; c < channels; ++c) {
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
            fft.inverse(a.shifted.data(), time.data());
            for (int i = -synthesis; i < synthesis; ++i) {
                const int dest = (center + delay + i) & mask;
                const float side = support(i);
                const float w = synthesisWindow[i + synthesis] * side;
                a.out[dest] += time[i & (n - 1)] * w;
                if (c == 0) weight[dest] += w * side * window[2 * radius - lookahead + i];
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
        // Four-term Blackman-Harris analysis, short complementary synthesis.
        for (int i = -radius; i < radius; ++i) {
            const double t = twoPi * i / (2 * radius);
            window[i + radius] = float(0.35875 + 0.48829 * std::cos(t)
                + 0.14128 * std::cos(2*t) + 0.01168 * std::cos(3*t));
        }
        for (int i = -synthesis; i < synthesis; ++i) {
            const double w = 0.5 + 0.5 * std::cos(twoPi * i / (2 * synthesis));
            synthesisWindow[i + synthesis] = float(w*w*w / (0.3125 * cfg.overlap * window[i + 2 * radius - lookahead]));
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
        envelope.prepare(sr);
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
        binGain.resize(half + 1);
        reset();
    }

    void reset() {
        stage = cursor = channels = modified = 0;
        age = n;
        feather = transition = 0;
        decayedPeak = 0;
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

        // The four units run on the audio clock, independent of callback size.
        if (stage == 0) analyse();
        if (stage == hop / 4) { measure(); propagate(); }
        if (stage == hop / 2) translate();
        if (stage == 3 * hop / 4) synthesize();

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

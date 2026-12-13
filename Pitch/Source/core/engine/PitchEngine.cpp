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
#define PITCH_HAS_SSE 1
#else
#define PITCH_HAS_SSE 0
#endif

namespace pitch {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kPiF = 3.14159265358979323846f;
constexpr float kTwoPiF = 6.28318530717958647692f;
constexpr float kInvTwoPiF = 0.15915494309189533577f;

struct ScopedDenormalFlush {
#if PITCH_HAS_SSE
    unsigned int prevCsr = 0;
    ScopedDenormalFlush() {
        prevCsr = _mm_getcsr();
        // FTZ (bit 15 = 0x8000) | DAZ (bit 6 = 0x0040)
        _mm_setcsr(prevCsr | 0x8040u);
    }
    ~ScopedDenormalFlush() {
        _mm_setcsr(prevCsr);
    }
#else
    ScopedDenormalFlush() = default;
    ~ScopedDenormalFlush() = default;
#endif
};

inline float flushDenormal(float x) {
    return (std::fabs(x) < 1.0e-24f) ? 0.0f : x;
}

inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline double clampd(double v, double lo, double hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float wrapPhase(float x) {
    return x - kTwoPiF * std::floor((x + kPiF) * kInvTwoPiF);
}

inline float catmullRom(float y0, float y1, float y2, float y3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * y1) +
                   (-y0 + y2) * t +
                   (2.0f * y0 - 5.0f * y1 + 4.0f * y2 - y3) * t2 +
                   (-y0 + 3.0f * y1 - 3.0f * y2 + y3) * t3);
}

inline float parabolicPeakOffset(float yMinus, float y0, float yPlus) {
    const float denom = yMinus - 2.0f * y0 + yPlus;
    if (std::fabs(denom) < 1.0e-12f) {
        return 0.0f;
    }
    return clampf(0.5f * (yMinus - yPlus) / denom, -0.5f, 0.5f);
}

inline int nextPow2(int v) {
    int p = 1;
    while (p < v) {
        p <<= 1;
    }
    return p;
}

// -----------------------------------------------------------------------------
// Lightweight 4th-order Butterworth Lowpass (2 cascaded DF2T biquads, 0 latency)
// Used as pitch-up anti-aliasing pre-filter in ZeroLatency mode.
// -----------------------------------------------------------------------------
struct ButterworthLP4 {
    struct Stage {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void reset() { z1 = 0.0f; z2 = 0.0f; }

        void setLowpass(double fc, double sr, double Q) {
            const double w0 = kTwoPi * clampd(fc, 20.0, 0.47 * sr) / sr;
            const double c = std::cos(w0);
            const double s = std::sin(w0);
            const double alpha = s / (2.0 * Q);
            const double invA0 = 1.0 / (1.0 + alpha);
            b0 = static_cast<float>(((1.0 - c) * 0.5) * invA0);
            b1 = static_cast<float>((1.0 - c) * invA0);
            b2 = b0;
            a1 = static_cast<float>((-2.0 * c) * invA0);
            a2 = static_cast<float>((1.0 - alpha) * invA0);
        }

        inline float process(float x) {
            const float y = b0 * x + z1;
            z1 = flushDenormal(b1 * x - a1 * y + z2);
            z2 = flushDenormal(b2 * x - a2 * y);
            return y;
        }
    };

    Stage s1, s2;

    void reset() {
        s1.reset();
        s2.reset();
    }

    void setCutoff(double fc, double sr) {
        // 4th-order Butterworth Q values: 1/(2*cos(pi/8)), 1/(2*cos(3*pi/8))
        s1.setLowpass(fc, sr, 0.541196100146197);
        s2.setLowpass(fc, sr, 1.3065629648763766);
    }

    inline float process(float x) {
        return s2.process(s1.process(x));
    }
};

// -----------------------------------------------------------------------------
// True-Envelope Cepstral Spectral Envelope Estimator (zero allocations in run)
// Operates on a fixed 512-point symmetric frequency grid (257 bins).
// -----------------------------------------------------------------------------
class TrueEnvelopeEstimator {
public:
    static constexpr int kFFTSize = 512;
    static constexpr int kNumBins = kFFTSize / 2 + 1;

    void prepare(double sampleRate) {
        fft_.prepare(kFFTSize);
        // Vocal-tract formant quefrency order (~1.8-2.0 ms cutoff resolves 250-400 Hz
        // spaced formants F1/F2/F3 while smoothing out harmonics below ~450 Hz).
        quefrencyOrder_ = std::max(40, std::min(120, static_cast<int>(std::lround(sampleRate / 520.0))));
        const int flatEnd = static_cast<int>(std::lround(0.55 * static_cast<double>(quefrencyOrder_)));
        lifter_.assign(static_cast<size_t>(kFFTSize), 0.0f);
        lifter_[0] = 1.0f;
        for (int q = 1; q <= quefrencyOrder_; ++q) {
            float w = 1.0f;
            if (q > flatEnd) {
                const float t = static_cast<float>(q - flatEnd) / static_cast<float>(std::max(1, quefrencyOrder_ - flatEnd + 1));
                w = 0.5f * (1.0f + std::cos(kPiF * t));
            }
            lifter_[static_cast<size_t>(q)] = w;
            lifter_[static_cast<size_t>(kFFTSize - q)] = w;
        }
        customLifter_.assign(static_cast<size_t>(kFFTSize), 0.0f);
        work_.assign(static_cast<size_t>(kNumBins), 0.0f);
        cep_.assign(static_cast<size_t>(kFFTSize), 0.0f);
        spec_.assign(static_cast<size_t>(kNumBins), RealFFT::Complex{0.0f, 0.0f});
    }

    // Input: logMag[0..256], Output: envOut[0..256]
    // Optional customOrder > 0 enables pitch-adaptive cepstral liftering (WORLD/True-Envelope hybrid).
    void compute(const float* logMag, float* envOut, int iterations = 3, int customOrder = 0) {
        const float* activeLifter = lifter_.data();
        if (customOrder > 0 && customOrder < quefrencyOrder_) {
            const int ord = std::max(14, std::min(quefrencyOrder_, customOrder));
            const int flatEnd = static_cast<int>(std::lround(0.55 * static_cast<double>(ord)));
            std::fill(customLifter_.begin(), customLifter_.end(), 0.0f);
            customLifter_[0] = 1.0f;
            for (int q = 1; q <= ord; ++q) {
                float w = 1.0f;
                if (q > flatEnd) {
                    const float t = static_cast<float>(q - flatEnd) / static_cast<float>(std::max(1, ord - flatEnd + 1));
                    w = 0.5f * (1.0f + std::cos(kPiF * t));
                }
                customLifter_[static_cast<size_t>(q)] = w;
                customLifter_[static_cast<size_t>(kFFTSize - q)] = w;
            }
            activeLifter = customLifter_.data();
        }

        for (int k = 0; k < kNumBins; ++k) {
            work_[static_cast<size_t>(k)] = logMag[k];
        }

        for (int it = 0; it < iterations; ++it) {
            for (int k = 0; k < kNumBins; ++k) {
                spec_[static_cast<size_t>(k)].re = work_[static_cast<size_t>(k)];
                spec_[static_cast<size_t>(k)].im = 0.0f;
            }
            fft_.inverse(spec_.data(), cep_.data());
            for (int q = 0; q < kFFTSize; ++q) {
                cep_[static_cast<size_t>(q)] *= activeLifter[q];
            }
            fft_.forward(cep_.data(), spec_.data());
            for (int k = 0; k < kNumBins; ++k) {
                const float e = spec_[static_cast<size_t>(k)].re;
                envOut[k] = e;
                if (e > work_[static_cast<size_t>(k)]) {
                    work_[static_cast<size_t>(k)] = e;
                }
            }
        }

        // One final smooth pass on the lifted work curve
        for (int k = 0; k < kNumBins; ++k) {
            spec_[static_cast<size_t>(k)].re = work_[static_cast<size_t>(k)];
            spec_[static_cast<size_t>(k)].im = 0.0f;
        }
        fft_.inverse(spec_.data(), cep_.data());
        for (int q = 0; q < kFFTSize; ++q) {
            cep_[static_cast<size_t>(q)] *= activeLifter[q];
        }
        fft_.forward(cep_.data(), spec_.data());
        for (int k = 0; k < kNumBins; ++k) {
            envOut[k] = spec_[static_cast<size_t>(k)].re;
        }
    }

    int defaultOrder() const { return quefrencyOrder_; }

private:
    RealFFT fft_;
    int quefrencyOrder_ = 30;
    std::vector<float> lifter_;
    std::vector<float> customLifter_;
    std::vector<float> work_;
    std::vector<float> cep_;
    std::vector<RealFFT::Complex> spec_;
};

// -----------------------------------------------------------------------------
// Fast Causal Pitch Tracker (4x-decimated FFT-YIN + full-rate sub-sample refine)
// -----------------------------------------------------------------------------
class CausalPitchTracker {
public:
    static constexpr int kDecim = 4;
    static constexpr int kFFTSize = 512;
    static constexpr int kWin4 = 256;
    static constexpr int kUpdateHop = 128; // full-rate samples

    void prepare(double sampleRate) {
        sr_ = sampleRate;
        fft_.prepare(kFFTSize);

        minLag4_ = std::max(3, static_cast<int>(std::floor(sr_ / (kDecim * 1800.0))));
        maxLag4_ = std::min(kWin4 - 2, static_cast<int>(std::ceil(sr_ / (kDecim * 45.0))));

        decimRing_.assign(static_cast<size_t>(kFFTSize), 0.0f);
        bufA_.assign(static_cast<size_t>(kFFTSize), 0.0f);
        bufB_.assign(static_cast<size_t>(kFFTSize), 0.0f);
        specA_.assign(static_cast<size_t>(kFFTSize / 2 + 1), RealFFT::Complex{0.0f, 0.0f});
        specB_.assign(static_cast<size_t>(kFFTSize / 2 + 1), RealFFT::Complex{0.0f, 0.0f});
        corr_.assign(static_cast<size_t>(kFFTSize), 0.0f);
        sqPrefix_.assign(static_cast<size_t>(kFFTSize + 1), 0.0f);
        diff_.assign(static_cast<size_t>(kWin4), 0.0f);
        cmndf_.assign(static_cast<size_t>(kWin4), 1.0f);

        reset();
    }

    void reset() {
        std::fill(decimRing_.begin(), decimRing_.end(), 0.0f);
        decimWrite_ = 0;
        decimAcc_ = 0.0f;
        decimCount_ = 0;
        hopCount_ = 0;
        totalSamples_ = 0;
        period_ = static_cast<float>(sr_ / 220.0);
        confidence_ = 0.0f;
    }

    // Push mono sample; when update fires, refines period against full-rate ring buffer.
    void pushSample(float monoSample, const float* fullRing, int fullMask, int64_t fullWritePos) {
        decimAcc_ += monoSample;
        if (++decimCount_ >= kDecim) {
            decimRing_[static_cast<size_t>(decimWrite_)] = decimAcc_ * (1.0f / static_cast<float>(kDecim));
            decimWrite_ = (decimWrite_ + 1) & (kFFTSize - 1);
            decimAcc_ = 0.0f;
            decimCount_ = 0;
        }
        ++totalSamples_;
        if (++hopCount_ >= kUpdateHop) {
            hopCount_ = 0;
            if (totalSamples_ >= kFFTSize * kDecim) {
                analyze(fullRing, fullMask, fullWritePos);
            }
        }
    }

    float periodSamples() const { return period_; }
    float confidence() const { return confidence_; }

private:
    void analyze(const float* fullRing, int fullMask, int64_t fullWritePos) {
        // Linearize decimRing into bufB[0..511] (oldest -> newest)
        sqPrefix_[0] = 0.0f;
        for (int i = 0; i < kFFTSize; ++i) {
            const float s = decimRing_[static_cast<size_t>((decimWrite_ + i) & (kFFTSize - 1))];
            bufB_[static_cast<size_t>(i)] = s;
            sqPrefix_[static_cast<size_t>(i + 1)] = sqPrefix_[static_cast<size_t>(i)] + s * s;
        }

        const float energyA = sqPrefix_[kFFTSize] - sqPrefix_[kWin4];
        if (energyA < 1.0e-7f) {
            confidence_ *= 0.5f;
            return;
        }

        // bufA = [bufB[256..511], 0..0]
        for (int i = 0; i < kWin4; ++i) {
            bufA_[static_cast<size_t>(i)] = bufB_[static_cast<size_t>(kWin4 + i)];
            bufA_[static_cast<size_t>(kWin4 + i)] = 0.0f;
        }

        fft_.forward(bufA_.data(), specA_.data());
        fft_.forward(bufB_.data(), specB_.data());

        // Cross-correlation spectrum: FA * conj(FB)
        const int nBins = kFFTSize / 2 + 1;
        for (int k = 0; k < nBins; ++k) {
            const float ar = specA_[static_cast<size_t>(k)].re;
            const float ai = specA_[static_cast<size_t>(k)].im;
            const float br = specB_[static_cast<size_t>(k)].re;
            const float bi = specB_[static_cast<size_t>(k)].im;
            specA_[static_cast<size_t>(k)].re = ar * br + ai * bi;
            specA_[static_cast<size_t>(k)].im = ai * br - ar * bi;
        }
        fft_.inverse(specA_.data(), corr_.data());

        // YIN difference & CMNDF
        diff_[0] = 0.0f;
        cmndf_[0] = 1.0f;
        float runningSum = 0.0f;
        for (int tau = 1; tau <= maxLag4_; ++tau) {
            const float energyB = sqPrefix_[static_cast<size_t>(kFFTSize - tau)] -
                                  sqPrefix_[static_cast<size_t>(kWin4 - tau)];
            // RealFFT::inverse is already normalized by 1/N, giving exact sum_j A[j]*B[j - m]
            const float r = corr_[static_cast<size_t>((kWin4 + tau) & (kFFTSize - 1))];
            const float d = std::max(0.0f, energyA + energyB - 2.0f * r);
            diff_[static_cast<size_t>(tau)] = d;
            runningSum += d;
            cmndf_[static_cast<size_t>(tau)] = (runningSum > 1.0e-12f) ? (d * static_cast<float>(tau) / runningSum) : 1.0f;
        }

        // First local minimum below strict threshold 0.12 (avoids false locks on polyphonic chords)
        constexpr float kThreshold = 0.12f;
        int bestTau4 = -1;
        float bestVal = 1.0f;

        // Check continuity preference near previous period first if valid
        const int prevTau4 = static_cast<int>(std::lround(period_ / static_cast<float>(kDecim)));
        if (confidence_ > 0.65f && prevTau4 >= minLag4_ + 2 && prevTau4 <= maxLag4_ - 2) {
            int localBest = prevTau4;
            float localMin = cmndf_[static_cast<size_t>(prevTau4)];
            for (int t = std::max(minLag4_, prevTau4 - 3); t <= std::min(maxLag4_, prevTau4 + 3); ++t) {
                if (cmndf_[static_cast<size_t>(t)] < localMin) {
                    localMin = cmndf_[static_cast<size_t>(t)];
                    localBest = t;
                }
            }
            if (localMin < 0.10f) {
                bestTau4 = localBest;
                bestVal = localMin;
            }
        }

        if (bestTau4 < 0) {
            for (int tau = minLag4_; tau <= maxLag4_ - 1; ++tau) {
                if (cmndf_[static_cast<size_t>(tau)] < kThreshold) {
                    while (tau + 1 <= maxLag4_ && cmndf_[static_cast<size_t>(tau + 1)] < cmndf_[static_cast<size_t>(tau)]) {
                        ++tau;
                    }
                    bestTau4 = tau;
                    bestVal = cmndf_[static_cast<size_t>(tau)];
                    break;
                }
            }
        }

        if (bestTau4 < 0) {
            for (int tau = minLag4_; tau <= maxLag4_; ++tau) {
                if (cmndf_[static_cast<size_t>(tau)] < bestVal) {
                    bestVal = cmndf_[static_cast<size_t>(tau)];
                    bestTau4 = tau;
                }
            }
        }

        if (bestTau4 < minLag4_ || bestVal > 0.42f) {
            confidence_ = clampf(1.0f - 2.2f * bestVal, 0.0f, 1.0f);
            return;
        }

        // Full-rate refinement around 4 * bestTau4 (+/- 6 samples)
        const int centerFull = bestTau4 * kDecim;
        const int minFull = std::max(16, centerFull - 6);
        const int maxFull = std::min(static_cast<int>(sr_ / 42.0), centerFull + 6);
        const int refWin = std::min(320, std::max(64, centerFull));

        int bestFull = centerFull;
        float bestFullD = 1.0e30f;
        float fullVals[16];
        const int count = maxFull - minFull + 1;
        for (int i = 0; i < count; ++i) {
            const int lag = minFull + i;
            float sum = 0.0f;
            for (int j = 0; j < refWin; ++j) {
                const float a = fullRing[(fullWritePos - j) & fullMask];
                const float b = fullRing[(fullWritePos - j - lag) & fullMask];
                const float df = a - b;
                sum += df * df;
            }
            fullVals[i] = sum;
            if (sum < bestFullD) {
                bestFullD = sum;
                bestFull = lag;
            }
        }

        float refined = static_cast<float>(bestFull);
        const int bestIdx = bestFull - minFull;
        if (bestIdx > 0 && bestIdx + 1 < count) {
            // Minimum parabolic fit (negate values to reuse peak offset)
            refined += parabolicPeakOffset(-fullVals[bestIdx - 1], -fullVals[bestIdx], -fullVals[bestIdx + 1]);
        }

        period_ = clampf(refined, 16.0f, static_cast<float>(sr_ / 40.0));
        confidence_ = clampf(1.0f - 2.2f * bestVal, 0.0f, 1.0f);
    }

    double sr_ = 48000.0;
    RealFFT fft_;
    int minLag4_ = 6;
    int maxLag4_ = 250;

    std::vector<float> decimRing_;
    int decimWrite_ = 0;
    float decimAcc_ = 0.0f;
    int decimCount_ = 0;
    int hopCount_ = 0;
    int64_t totalSamples_ = 0;

    std::vector<float> bufA_;
    std::vector<float> bufB_;
    std::vector<RealFFT::Complex> specA_;
    std::vector<RealFFT::Complex> specB_;
    std::vector<float> corr_;
    std::vector<float> sqPrefix_;
    std::vector<float> diff_;
    std::vector<float> cmndf_;

    float period_ = 218.0f;
    float confidence_ = 0.0f;
};

// -----------------------------------------------------------------------------
// Causal Zero-Latency True-Envelope Pole-Zero Lattice Formant Filter
// Realizes H_corr(z) = sqrt(E+ / E-) * A_-(z) / A_+(z) with guaranteed BIBO
// stability under sample-by-sample reflection-coefficient interpolation.
// -----------------------------------------------------------------------------
class CausalFormantFilter {
public:
    static constexpr int kFFTSize = 512;
    static constexpr int kNumBins = kFFTSize / 2 + 1;
    static constexpr int kHop = 128;
    static constexpr int kMaxOrder = 40;

    void prepare(double sampleRate, int maxChannels) {
        sr_ = sampleRate;
        maxCh_ = maxChannels;
        order_ = std::max(20, std::min(kMaxOrder, static_cast<int>(std::lround(sr_ / 1500.0))));

        fft_.prepare(kFFTSize);
        trueEnv_.prepare(sr_);

        hann_.resize(kFFTSize);
        for (int i = 0; i < kFFTSize; ++i) {
            hann_[static_cast<size_t>(i)] = 0.5f * (1.0f - std::cos(kTwoPiF * static_cast<float>(i) / static_cast<float>(kFFTSize)));
        }

        // Mild lag window to keep poles smoothly damped inside unit circle
        lagWin_.resize(static_cast<size_t>(order_ + 1));
        lagWin_[0] = 1.003f; // white-noise floor for numerical conditioning
        for (int m = 1; m <= order_; ++m) {
            lagWin_[static_cast<size_t>(m)] = std::pow(0.985f, static_cast<float>(m));
        }

        analysisRing_.assign(kFFTSize, 0.0f);
        frame_.assign(kFFTSize, 0.0f);
        spec_.assign(kNumBins, RealFFT::Complex{0.0f, 0.0f});
        specA_.assign(kNumBins, RealFFT::Complex{0.0f, 0.0f});
        specB_.assign(kNumBins, RealFFT::Complex{0.0f, 0.0f});
        powerIn_.assign(kNumBins, 0.0f);
        logMag_.assign(kNumBins, 0.0f);
        envLog_.assign(kNumBins, 0.0f);
        acorr_.assign(kFFTSize, 0.0f);
        polyBuf_.assign(kFFTSize, 0.0f);

        firState_.assign(static_cast<size_t>(maxCh_), std::array<float, kMaxOrder + 1>{});
        iirState_.assign(static_cast<size_t>(maxCh_), std::array<float, kMaxOrder + 1>{});

        reset();
    }

    void reset() {
        std::fill(analysisRing_.begin(), analysisRing_.end(), 0.0f);
        ringWrite_ = 0;
        hopCounter_ = 0;
        for (auto& st : firState_) st.fill(0.0f);
        for (auto& st : iirState_) st.fill(0.0f);

        curKPlus_.fill(0.0f);
        curKMinus_.fill(0.0f);
        targetKPlus_.fill(0.0f);
        targetKMinus_.fill(0.0f);
        stepKPlus_.fill(0.0f);
        stepKMinus_.fill(0.0f);
        curGain_ = 1.0f;
        targetGain_ = 1.0f;
        stepGain_ = 0.0f;
        interpRemaining_ = 0;
    }

    // Feed raw causal mono input sample to keep envelope analysis updated.
    void pushAnalysisSample(float monoIn, float pitchRatio, float formantEnvRatio, bool active) {
        analysisRing_[static_cast<size_t>(ringWrite_)] = monoIn;
        ringWrite_ = (ringWrite_ + 1) & (kFFTSize - 1);

        if (++hopCounter_ >= kHop) {
            hopCounter_ = 0;
            updateFilter(pitchRatio, formantEnvRatio, active);
        }
    }

    // Filter one multi-channel sample in place (0 samples latency).
    void processSample(float* chSamples, int numCh) {
        if (interpRemaining_ > 0) {
            for (int m = 1; m <= order_; ++m) {
                curKPlus_[static_cast<size_t>(m)] += stepKPlus_[static_cast<size_t>(m)];
                curKMinus_[static_cast<size_t>(m)] += stepKMinus_[static_cast<size_t>(m)];
            }
            curGain_ += stepGain_;
            --interpRemaining_;
        }

        for (int ch = 0; ch < numCh; ++ch) {
            float x = chSamples[ch];

            // 1. All-zero FIR lattice A_-(z)
            auto& bFir = firState_[static_cast<size_t>(ch)];
            float f = x;
            float bPrev = x;
            for (int m = 1; m <= order_; ++m) {
                const float km = curKMinus_[static_cast<size_t>(m)];
                const float bOld = bFir[static_cast<size_t>(m - 1)];
                const float fNew = f + km * bOld;
                const float bNew = bOld + km * f;
                bFir[static_cast<size_t>(m - 1)] = flushDenormal(bPrev);
                f = fNew;
                bPrev = bNew;
            }
            bFir[static_cast<size_t>(order_)] = flushDenormal(bPrev);

            // 2. All-pole IIR lattice 1 / A_+(z)
            auto& bIir = iirState_[static_cast<size_t>(ch)];
            float y = f * curGain_;
            for (int m = order_; m >= 1; --m) {
                const float km = curKPlus_[static_cast<size_t>(m)];
                const float bOld = bIir[static_cast<size_t>(m - 1)];
                const float fBelow = y - km * bOld;
                bIir[static_cast<size_t>(m)] = flushDenormal(bOld + km * fBelow);
                y = fBelow;
            }
            bIir[0] = flushDenormal(y);

            chSamples[ch] = y;
        }
    }

private:
    static float levinsonDurbin(const float* r, int p, std::array<float, kMaxOrder + 1>& kOut, float* aOut) {
        float aPrev[kMaxOrder + 1]{};
        kOut.fill(0.0f);
        for (int m = 0; m <= p; ++m) aOut[m] = 0.0f;
        aOut[0] = 1.0f;

        float err = r[0];
        if (err <= 1.0e-12f) {
            return 1.0f;
        }

        for (int m = 1; m <= p; ++m) {
            float acc = r[m];
            for (int j = 1; j < m; ++j) {
                acc += aOut[j] * r[m - j];
            }
            float km = -acc / err;
            km = clampf(km, -0.92f, 0.92f);
            kOut[static_cast<size_t>(m)] = km;

            for (int j = 1; j < m; ++j) {
                aPrev[j] = aOut[j];
            }
            aOut[m] = km;
            for (int j = 1; j < m; ++j) {
                aOut[j] = aPrev[j] + km * aPrev[m - j];
            }
            err *= (1.0f - km * km);
            if (err <= 1.0e-12f) {
                err = 1.0e-12f;
                break;
            }
        }
        return err;
    }

    static float sampleEnv(const std::vector<float>& env, float binIdx) {
        if (binIdx <= 0.0f) return env[0];
        if (binIdx >= static_cast<float>(kNumBins - 1)) return env[kNumBins - 1];
        const int i0 = static_cast<int>(binIdx);
        const float frac = binIdx - static_cast<float>(i0);
        return env[static_cast<size_t>(i0)] * (1.0f - frac) + env[static_cast<size_t>(i0 + 1)] * frac;
    }

    void updateFilter(float pitchRatio, float formantEnvRatio, bool active) {
        const bool needCorrection = active && (std::fabs(formantEnvRatio / pitchRatio - 1.0f) > 0.005f);
        if (!needCorrection) {
            setIdentityTarget();
            return;
        }

        // Window last 512 samples
        float energy = 0.0f;
        for (int i = 0; i < kFFTSize; ++i) {
            const float s = analysisRing_[static_cast<size_t>((ringWrite_ + i) & (kFFTSize - 1))];
            energy += s * s;
            frame_[static_cast<size_t>(i)] = s * hann_[static_cast<size_t>(i)];
        }
        if (energy < 1.0e-7f) {
            setIdentityTarget();
            return;
        }

        fft_.forward(frame_.data(), spec_.data());

        float peakLog = -100.0f;
        for (int k = 0; k < kNumBins; ++k) {
            const float m2 = spec_[static_cast<size_t>(k)].re * spec_[static_cast<size_t>(k)].re +
                             spec_[static_cast<size_t>(k)].im * spec_[static_cast<size_t>(k)].im;
            powerIn_[static_cast<size_t>(k)] = m2;
            const float lm = 0.5f * std::log(m2 + 1.0e-12f);
            logMag_[static_cast<size_t>(k)] = lm;
            if (lm > peakLog) peakLog = lm;
        }
        const float floorLog = peakLog - 5.5f; // -47.8 dB floor
        for (int k = 0; k < kNumBins; ++k) {
            if (logMag_[static_cast<size_t>(k)] < floorLog) {
                logMag_[static_cast<size_t>(k)] = floorLog;
            }
        }

        trueEnv_.compute(logMag_.data(), envLog_.data(), 4);

        // Compute split desired log transfer D(w) = D+(w) - D-(w)
        // Clamped to [-1.8, +1.5] nepers (-15.6 dB cut to +13.0 dB boost)
        const float invF = 1.0f / clampf(formantEnvRatio, 0.2f, 5.0f);
        const float invP = 1.0f / clampf(pitchRatio, 0.2f, 5.0f);

        float aPlus[kMaxOrder + 1]{};
        float aMinus[kMaxOrder + 1]{};

        // 1. Positive boost part -> all-pole A_+(z)
        for (int k = 0; k < kNumBins; ++k) {
            const float fk = static_cast<float>(k);
            const float d = clampf(sampleEnv(envLog_, fk * invF) - sampleEnv(envLog_, fk * invP), -1.8f, 1.5f);
            const float dPlus = (d > 0.0f) ? d : 0.0f;
            spec_[static_cast<size_t>(k)].re = std::exp(2.0f * dPlus);
            spec_[static_cast<size_t>(k)].im = 0.0f;
        }
        fft_.inverse(spec_.data(), acorr_.data());
        for (int m = 0; m <= order_; ++m) {
            acorr_[static_cast<size_t>(m)] *= lagWin_[static_cast<size_t>(m)];
        }
        const float errPlus = levinsonDurbin(acorr_.data(), order_, targetKPlus_, aPlus);

        // 2. Negative cut part -> all-zero A_-(z)
        for (int k = 0; k < kNumBins; ++k) {
            const float fk = static_cast<float>(k);
            const float d = clampf(sampleEnv(envLog_, fk * invF) - sampleEnv(envLog_, fk * invP), -1.8f, 1.5f);
            const float dMinus = (d < 0.0f) ? -d : 0.0f;
            spec_[static_cast<size_t>(k)].re = std::exp(2.0f * dMinus);
            spec_[static_cast<size_t>(k)].im = 0.0f;
        }
        fft_.inverse(spec_.data(), acorr_.data());
        for (int m = 0; m <= order_; ++m) {
            acorr_[static_cast<size_t>(m)] *= lagWin_[static_cast<size_t>(m)];
        }
        const float errMinus = levinsonDurbin(acorr_.data(), order_, targetKMinus_, aMinus);

        float rawGain = clampf(std::sqrt(errPlus / std::max(errMinus, 1.0e-12f)), 0.12f, 6.0f);

        // Exact frequency-domain power conservation check: evaluate |A_-(w)|^2 / |A_+(w)|^2
        // weighted by the pitch-shifted input power spectrum so overall RMS stays natural
        // (prevents +12 dB clipping on pure tones at -24 st while preserving relative formant shape).
        std::fill(polyBuf_.begin(), polyBuf_.end(), 0.0f);
        for (int m = 0; m <= order_; ++m) polyBuf_[static_cast<size_t>(m)] = aPlus[m];
        fft_.forward(polyBuf_.data(), specA_.data());

        std::fill(polyBuf_.begin(), polyBuf_.end(), 0.0f);
        for (int m = 0; m <= order_; ++m) polyBuf_[static_cast<size_t>(m)] = aMinus[m];
        fft_.forward(polyBuf_.data(), specB_.data());

        double eShift = 0.0;
        double eFilt = 0.0;
        const float rawG2 = rawGain * rawGain;
        for (int k = 1; k < kNumBins - 1; ++k) {
            const float srcIdx = static_cast<float>(k) * invP;
            if (srcIdx >= static_cast<float>(kNumBins - 1)) continue;
            const int i0 = static_cast<int>(srcIdx);
            const float fr = srcIdx - static_cast<float>(i0);
            const float pSh = powerIn_[static_cast<size_t>(i0)] * (1.0f - fr) + powerIn_[static_cast<size_t>(i0 + 1)] * fr;
            const float magA2 = specA_[static_cast<size_t>(k)].re * specA_[static_cast<size_t>(k)].re +
                                specA_[static_cast<size_t>(k)].im * specA_[static_cast<size_t>(k)].im + 1.0e-8f;
            const float magB2 = specB_[static_cast<size_t>(k)].re * specB_[static_cast<size_t>(k)].re +
                                specB_[static_cast<size_t>(k)].im * specB_[static_cast<size_t>(k)].im;
            eShift += static_cast<double>(pSh);
            eFilt += static_cast<double>(pSh * rawG2 * (magB2 / magA2));
        }

        if (eShift > 1.0e-12 && eFilt > 1.0e-12) {
            const float rmsRatio = static_cast<float>(std::sqrt(eShift / eFilt));
            rawGain *= clampf(rmsRatio, 0.25f, 2.5f);
        }

        targetGain_ = clampf(rawGain, 0.15f, 4.0f);
        startInterp();
    }

    void setIdentityTarget() {
        targetKPlus_.fill(0.0f);
        targetKMinus_.fill(0.0f);
        targetGain_ = 1.0f;
        startInterp();
    }

    void startInterp() {
        const float invHop = 1.0f / static_cast<float>(kHop);
        for (int m = 1; m <= order_; ++m) {
            stepKPlus_[static_cast<size_t>(m)] = (targetKPlus_[static_cast<size_t>(m)] - curKPlus_[static_cast<size_t>(m)]) * invHop;
            stepKMinus_[static_cast<size_t>(m)] = (targetKMinus_[static_cast<size_t>(m)] - curKMinus_[static_cast<size_t>(m)]) * invHop;
        }
        stepGain_ = (targetGain_ - curGain_) * invHop;
        interpRemaining_ = kHop;
    }

    double sr_ = 48000.0;
    int maxCh_ = 2;
    int order_ = 24;

    RealFFT fft_;
    TrueEnvelopeEstimator trueEnv_;
    std::vector<float> hann_;
    std::vector<float> lagWin_;
    std::vector<float> analysisRing_;
    std::vector<float> frame_;
    std::vector<RealFFT::Complex> spec_;
    std::vector<RealFFT::Complex> specA_;
    std::vector<RealFFT::Complex> specB_;
    std::vector<float> powerIn_;
    std::vector<float> logMag_;
    std::vector<float> envLog_;
    std::vector<float> acorr_;
    std::vector<float> polyBuf_;
    int ringWrite_ = 0;
    int hopCounter_ = 0;

    std::vector<std::array<float, kMaxOrder + 1>> firState_;
    std::vector<std::array<float, kMaxOrder + 1>> iirState_;

    std::array<float, kMaxOrder + 1> curKPlus_{};
    std::array<float, kMaxOrder + 1> curKMinus_{};
    std::array<float, kMaxOrder + 1> targetKPlus_{};
    std::array<float, kMaxOrder + 1> targetKMinus_{};
    std::array<float, kMaxOrder + 1> stepKPlus_{};
    std::array<float, kMaxOrder + 1> stepKMinus_{};
    float curGain_ = 1.0f;
    float targetGain_ = 1.0f;
    float stepGain_ = 0.0f;
    int interpRemaining_ = 0;
};

// -----------------------------------------------------------------------------
// Mode A: Zero-Latency Engine (0 samples reported latency)
// Causal Stereo-Linked Pitch-Synchronous WSOLA + Causal Lattice Formant Filter
// -----------------------------------------------------------------------------
class ZeroLatencyCore {
public:
    static constexpr double kMinDelay = 2.0;

    void prepare(double sampleRate, int maxChannels) {
        sr_ = sampleRate;
        maxCh_ = maxChannels;
        bufSize_ = nextPow2(std::max(16384, static_cast<int>(std::ceil(0.35 * sr_))));
        bufMask_ = bufSize_ - 1;

        ring_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(bufSize_), 0.0f));
        monoRing_.assign(static_cast<size_t>(bufSize_), 0.0f);
        aaFilter_.assign(static_cast<size_t>(maxCh_), ButterworthLP4{});

        pitchTracker_.prepare(sr_);
        formantFilter_.prepare(sr_, maxCh_);

        fastEnvCoeff_ = static_cast<float>(std::exp(-1.0 / (0.001 * sr_)));
        slowEnvCoeff_ = static_cast<float>(std::exp(-1.0 / (0.020 * sr_)));
        bypassRampRate_ = static_cast<float>(1.0 / (0.004 * sr_));

        reset();
    }

    void reset() {
        for (auto& ch : ring_) std::fill(ch.begin(), ch.end(), 0.0f);
        std::fill(monoRing_.begin(), monoRing_.end(), 0.0f);
        for (auto& f : aaFilter_) f.reset();
        pitchTracker_.reset();
        formantFilter_.reset();

        writePos_ = 0;
        delayA_ = kMinDelay;
        delayB_ = kMinDelay;
        xfading_ = false;
        xfadePos_ = 0;
        xfadeLen_ = 128;
        xfadeCorr_ = 1.0f;
        aaUpdateCount_ = 0;
        lastAaPitch_ = 1.0f;
        fastEnv_ = 0.0f;
        slowEnv_ = 1.0e-5f;
        bypassMix_ = 0.0f;
        initialized_ = false;
    }

    void processSample(float* ioSample, int numCh, float pitchRatio, float formantEnvRatio, bool formantActive) {
        const float P = clampf(pitchRatio, 0.25f, 4.0f);
        const bool isPitchUnity = std::fabs(P - 1.0f) < 1.0e-4f;

        if (!initialized_) {
            initialized_ = true;
            bypassMix_ = isPitchUnity ? 1.0f : 0.0f;
            if (P > 1.0f) {
                delayA_ = kMinDelay + std::min(static_cast<double>(sr_ * 0.015), 256.0 * static_cast<double>(P - 1.0f) + 64.0);
            } else {
                delayA_ = kMinDelay;
            }
        }

        // Update anti-aliasing filter cutoff periodically when shifting up
        if (P > 1.005f) {
            if (aaUpdateCount_ <= 0 || std::fabs(P - lastAaPitch_) > 0.01f) {
                const double fc = std::min(0.45 * sr_, 0.43 * sr_ / static_cast<double>(P));
                for (int ch = 0; ch < numCh; ++ch) {
                    aaFilter_[static_cast<size_t>(ch)].setCutoff(fc, sr_);
                }
                lastAaPitch_ = P;
                aaUpdateCount_ = 32;
            } else {
                --aaUpdateCount_;
            }
        }

        // Compute stereo-linked mono signal for pitch tracker, correlation, and formant analysis
        float monoRaw = 0.0f;
        if (numCh == 1) {
            monoRaw = ioSample[0];
        } else {
            monoRaw = 0.5f * (ioSample[0] + ioSample[1]);
            // Guard against exact L = -R cancellation
            if (std::fabs(monoRaw) < 0.1f * std::fabs(ioSample[0] - ioSample[1])) {
                monoRaw = 0.5f * (ioSample[0] - ioSample[1]);
            }
        }

        // Update causal transient envelope detector
        const float absMono = std::fabs(monoRaw);
        fastEnv_ = flushDenormal(fastEnvCoeff_ * fastEnv_ + (1.0f - fastEnvCoeff_) * absMono);
        slowEnv_ = flushDenormal(slowEnvCoeff_ * slowEnv_ + (1.0f - slowEnvCoeff_) * absMono);
        const bool isTransient = (fastEnv_ > 3.2f * (slowEnv_ + 1.0e-5f)) && (fastEnv_ > 1.0e-3f);

        // Write input into circular buffer (with pitch-up anti-aliasing pre-filter)
        const int wIdx = static_cast<int>(writePos_ & bufMask_);
        float dryCopy[2] = {0.0f, 0.0f};
        for (int ch = 0; ch < numCh; ++ch) {
            dryCopy[ch] = ioSample[ch];
            const float s = (P > 1.005f) ? aaFilter_[static_cast<size_t>(ch)].process(ioSample[ch]) : ioSample[ch];
            ring_[static_cast<size_t>(ch)][static_cast<size_t>(wIdx)] = s;
        }
        monoRing_[static_cast<size_t>(wIdx)] = monoRaw;

        pitchTracker_.pushSample(monoRaw, monoRing_.data(), bufMask_, writePos_);
        formantFilter_.pushAnalysisSample(monoRaw, P, formantEnvRatio, formantActive);

        // Smoothly ramp bypassMix when pitch is unity
        const float targetBypass = isPitchUnity ? 1.0f : 0.0f;
        if (bypassMix_ < targetBypass) {
            bypassMix_ = std::min(targetBypass, bypassMix_ + bypassRampRate_);
        } else if (bypassMix_ > targetBypass) {
            bypassMix_ = std::max(targetBypass, bypassMix_ - bypassRampRate_);
        }

        // Check splice triggers when not currently crossfading and not fully bypassed
        if (!xfading_ && bypassMix_ < 0.999f && !isPitchUnity) {
            maybeTriggerSplice(P, isTransient);
        }

        // Safety clamp against sudden pitch-ratio jumps
        const double maxSafeDelay = static_cast<double>(bufSize_ - 16);
        if (delayA_ < kMinDelay) {
            if (!xfading_ && P > 1.0f) {
                forceEmergencySplice(P);
            }
            delayA_ = kMinDelay;
        } else if (delayA_ > maxSafeDelay) {
            delayA_ = maxSafeDelay;
        }

        // Read samples from Head A (and Head B during crossfade)
        float shifted[2] = {0.0f, 0.0f};
        if (!xfading_) {
            for (int ch = 0; ch < numCh; ++ch) {
                shifted[ch] = readCubic(ring_[static_cast<size_t>(ch)], delayA_);
            }
        } else {
            delayB_ = clampd(delayB_, kMinDelay, maxSafeDelay);
            const float u = static_cast<float>(xfadePos_) / static_cast<float>(std::max(1, xfadeLen_));
            const float gB = 0.5f * (1.0f - std::cos(kPiF * u));
            const float gA = 1.0f - gB;
            const float sigma = std::sqrt(std::max(1.0e-8f, gA * gA + gB * gB + 2.0f * xfadeCorr_ * gA * gB));
            const float wA = gA / sigma;
            const float wB = gB / sigma;

            for (int ch = 0; ch < numCh; ++ch) {
                const float sA = readCubic(ring_[static_cast<size_t>(ch)], delayA_);
                const float sB = readCubic(ring_[static_cast<size_t>(ch)], delayB_);
                shifted[ch] = wA * sA + wB * sB;
            }

            if (++xfadePos_ >= xfadeLen_) {
                delayA_ = delayB_;
                xfading_ = false;
            }
        }

        // Blend unity bypass cleanly
        for (int ch = 0; ch < numCh; ++ch) {
            ioSample[ch] = bypassMix_ * dryCopy[ch] + (1.0f - bypassMix_) * shifted[ch];
        }

        // Apply causal formant correction filter (0 latency, exact identity when inactive)
        formantFilter_.processSample(ioSample, numCh);

        // Advance delays for next sample: d[n+1] = d[n] + (1 - P)
        const double dStep = 1.0 - static_cast<double>(P);
        delayA_ += dStep;
        if (xfading_) {
            delayB_ += dStep;
        }
        ++writePos_;
    }

private:
    inline float readCubic(const std::vector<float>& buf, double delay) const {
        const double readPos = static_cast<double>(writePos_) - delay;
        const int64_t i1 = static_cast<int64_t>(std::floor(readPos));
        const float frac = static_cast<float>(readPos - static_cast<double>(i1));
        const float y0 = buf[static_cast<size_t>((i1 - 1) & bufMask_)];
        const float y1 = buf[static_cast<size_t>(i1 & bufMask_)];
        const float y2 = buf[static_cast<size_t>((i1 + 1) & bufMask_)];
        const float y3 = buf[static_cast<size_t>((i1 + 2) & bufMask_)];
        return catmullRom(y0, y1, y2, y3, frac);
    }

    // Strictly causal Hann-windowed normalized cross-correlation on past segments immediately preceding baseA and baseB.
    // Hann weighting over integer multiples of T0 eliminates 2*phi phase-bias sidebands on high-pitched tones.
    float causalCorrelation(int64_t posA, int64_t posB, int corrLen) const {
        float dot = 0.0f;
        float eA = 0.0f;
        float eB = 0.0f;
        const float wStep = kTwoPiF / static_cast<float>(std::max(1, corrLen));
        const float cStep = std::cos(wStep);
        const float sStep = std::sin(wStep);
        float cVal = std::cos(0.5f * wStep);
        float sVal = std::sin(0.5f * wStep);
        for (int j = 0; j < corrLen; ++j) {
            const float w = 0.5f * (1.0f - cVal);
            const float a = monoRing_[static_cast<size_t>((posA - j) & bufMask_)];
            const float b = monoRing_[static_cast<size_t>((posB - j) & bufMask_)];
            dot += w * a * b;
            eA += w * a * a;
            eB += w * b * b;
            const float nextC = cVal * cStep - sVal * sStep;
            sVal = cVal * sStep + sVal * cStep;
            cVal = nextC;
        }
        const float denom = std::sqrt(eA * eB) + 1.0e-12f;
        return dot / denom;
    }

    // Search best strictly causal offset delta in [minDelta, maxDelta] maximizing waveform match.
    double findBestJump(double baseDelay, double nomDelta, int searchRadius, int corrLen, bool jumpBackwardInTime, float& outCorr) const {
        const int64_t posA = static_cast<int64_t>(std::llround(static_cast<double>(writePos_) - baseDelay));
        const int stride = (searchRadius > 48) ? 4 : 1;

        const int center = static_cast<int>(std::lround(nomDelta));
        const int lo = std::max(16, center - searchRadius);
        int hi = center + searchRadius;
        if (!jumpBackwardInTime) {
            // Jumping forward: new delay = baseDelay - delta >= kMinDelay
            const int maxFwd = static_cast<int>(std::floor(baseDelay - kMinDelay - 1.0));
            hi = std::min(hi, maxFwd);
        } else {
            const int maxBack = bufSize_ - 64 - static_cast<int>(std::ceil(baseDelay)) - corrLen;
            hi = std::min(hi, maxBack);
        }

        if (hi <= lo) {
            outCorr = 0.5f;
            return static_cast<double>(std::max(16, hi));
        }

        int bestLag = center;
        float bestC = -2.0f;
        for (int d = lo; d <= hi; d += stride) {
            const int64_t posB = jumpBackwardInTime ? (posA - d) : (posA + d);
            const float c = causalCorrelation(posA, posB, corrLen);
            if (c > bestC) {
                bestC = c;
                bestLag = d;
            }
        }

        // Fine search around coarse winner
        if (stride > 1) {
            const int fLo = std::max(lo, bestLag - stride);
            const int fHi = std::min(hi, bestLag + stride);
            for (int d = fLo; d <= fHi; ++d) {
                const int64_t posB = jumpBackwardInTime ? (posA - d) : (posA + d);
                const float c = causalCorrelation(posA, posB, corrLen);
                if (c > bestC) {
                    bestC = c;
                    bestLag = d;
                }
            }
        }

        // Sub-sample parabolic refinement
        double refined = static_cast<double>(bestLag);
        if (bestLag > lo && bestLag < hi) {
            const float cM = causalCorrelation(posA, jumpBackwardInTime ? (posA - (bestLag - 1)) : (posA + (bestLag - 1)), corrLen);
            const float cP = causalCorrelation(posA, jumpBackwardInTime ? (posA - (bestLag + 1)) : (posA + (bestLag + 1)), corrLen);
            refined += static_cast<double>(parabolicPeakOffset(cM, bestC, cP));
        }

        outCorr = clampf(bestC, 0.0f, 1.0f);
        return refined;
    }

    void maybeTriggerSplice(float P, bool isTransient) {
        const float conf = pitchTracker_.confidence();
        const float T0 = pitchTracker_.periodSamples();
        const bool pitched = (conf > 0.65f) && (writePos_ > 2048);

        if (P > 1.0f) {
            // Pitch UP: delayA shrinks by (P - 1) per sample.
            const double rate = static_cast<double>(P - 1.0f);
            int xfade = 0;
            double nomJump = 0.0;
            int searchRad = 0;
            int corrLen = 0;

            if (pitched) {
                xfade = static_cast<int>(clampf(0.65f * T0, static_cast<float>(0.0012 * sr_), static_cast<float>(0.008 * sr_)));
                const double minRunwayJump = (1.45 * static_cast<double>(xfade) + 16.0) * rate;
                const int m = std::max(1, static_cast<int>(std::ceil(minRunwayJump / static_cast<double>(T0))));
                nomJump = static_cast<double>(m) * static_cast<double>(T0);
                const int t0Int = std::max(16, static_cast<int>(std::lround(T0)));
                const int kPer = std::max(1, static_cast<int>(std::ceil(64.0f / static_cast<float>(t0Int))));
                searchRad = std::min(32, std::max(6, static_cast<int>(0.15f * T0)));
                corrLen = std::min(256, std::max(t0Int, kPer * t0Int));
            } else {
                nomJump = clampd(0.024 * sr_ * std::max(1.0, 0.85 * rate), 0.016 * sr_, 0.045 * sr_);
                xfade = static_cast<int>(clampd(std::min(0.010 * sr_, 0.38 * nomJump / rate), 0.002 * sr_, 0.012 * sr_));
                searchRad = static_cast<int>(0.006 * sr_);
                corrLen = static_cast<int>(0.006 * sr_);
            }

            const double safetyMargin = isTransient ? 2.5 : 10.0;
            const double trigDelay = kMinDelay + static_cast<double>(xfade) * rate + safetyMargin;

            if (delayA_ <= trigDelay) {
                // Ensure xfade fits within remaining delay headroom
                const double avail = std::max(0.0, delayA_ - kMinDelay);
                const int maxXfade = std::max(16, static_cast<int>(std::floor(avail / rate)));
                xfade = std::min(xfade, maxXfade);

                float corr = 0.5f;
                const double bestJump = findBestJump(delayA_, nomJump, searchRad, corrLen, true, corr);
                delayB_ = delayA_ + bestJump;
                xfadeLen_ = std::max(16, xfade);
                xfadePos_ = 0;
                xfadeCorr_ = corr;
                xfading_ = true;
            }
        } else {
            // Pitch DOWN: delayA grows by (1 - P) per sample.
            const double rate = static_cast<double>(1.0f - P);
            int xfade = 0;
            double nomJump = 0.0;
            int searchRad = 0;
            int corrLen = 0;

            if (pitched) {
                xfade = static_cast<int>(clampf(0.65f * T0, static_cast<float>(0.0012 * sr_), static_cast<float>(0.008 * sr_)));
                const double minRunwayJump = (1.45 * static_cast<double>(xfade) + 16.0) * rate;
                const int m = std::max(1, static_cast<int>(std::ceil(minRunwayJump / static_cast<double>(T0))));
                nomJump = static_cast<double>(m) * static_cast<double>(T0);
                const int t0Int = std::max(16, static_cast<int>(std::lround(T0)));
                const int kPer = std::max(1, static_cast<int>(std::ceil(64.0f / static_cast<float>(t0Int))));
                searchRad = std::min(32, std::max(6, static_cast<int>(0.15f * T0)));
                corrLen = std::min(256, std::max(t0Int, kPer * t0Int));
            } else {
                nomJump = 0.025 * sr_;
                xfade = static_cast<int>(0.010 * sr_);
                searchRad = static_cast<int>(0.006 * sr_);
                corrLen = static_cast<int>(0.006 * sr_);
            }

            // On a transient, allow delayA to drift slightly further before splicing
            const double transientPad = isTransient ? (0.004 * sr_) : 0.0;
            const double trigDelay = kMinDelay + nomJump + static_cast<double>(searchRad) + 4.0 + transientPad;

            if (delayA_ >= trigDelay) {
                float corr = 0.5f;
                const double bestJump = findBestJump(delayA_, nomJump, searchRad, corrLen, false, corr);
                double candB = std::max(kMinDelay, delayA_ - bestJump);

                // Pitch-down transient skip guard: never jump right over an unplayed sharp impulse
                // sitting inside the skipped region [candB .. delayA_ - 8].
                const int dStart = static_cast<int>(std::ceil(candB));
                const int dEnd = static_cast<int>(std::floor(delayA_ - 8.0));
                const float peakThresh = std::max(0.06f, 4.0f * slowEnv_);
                int oldestTransientDelay = -1;
                float maxSkippedAbs = 0.0f;
                for (int d = dEnd; d >= dStart; --d) {
                    const float a = std::fabs(monoRing_[static_cast<size_t>((writePos_ - d) & bufMask_)]);
                    if (a > peakThresh && a > maxSkippedAbs) {
                        maxSkippedAbs = a;
                        oldestTransientDelay = d;
                    }
                }

                if (oldestTransientDelay >= 0) {
                    // Jump only up to just BEFORE the unplayed transient (leaving 48-sample margin)
                    // so Head A plays the transient completely intact, then jumps after it.
                    const double safeStop = static_cast<double>(oldestTransientDelay) + 48.0;
                    if (delayA_ - safeStop >= 32.0) {
                        candB = safeStop;
                        xfade = std::min(xfade, 48);
                        corr = 1.0f;
                    } else if (delayA_ < static_cast<double>(bufSize_ - 512)) {
                        // Head A is right on top of the transient; wait briefly until it passes!
                        return;
                    }
                }

                delayB_ = candB;
                xfadeLen_ = std::max(16, xfade);
                xfadePos_ = 0;
                xfadeCorr_ = corr;
                xfading_ = true;
            }
        }
    }

    void forceEmergencySplice(float P) {
        const double jump = std::max(128.0, 0.018 * sr_ * static_cast<double>(std::max(0.5f, P - 1.0f)));
        delayB_ = kMinDelay + jump;
        xfadeLen_ = 32;
        xfadePos_ = 0;
        xfadeCorr_ = 0.0f;
        xfading_ = true;
    }

    double sr_ = 48000.0;
    int maxCh_ = 2;
    int bufSize_ = 16384;
    int bufMask_ = 16383;

    std::vector<std::vector<float>> ring_;
    std::vector<float> monoRing_;
    std::vector<ButterworthLP4> aaFilter_;
    CausalPitchTracker pitchTracker_;
    CausalFormantFilter formantFilter_;

    int64_t writePos_ = 0;
    double delayA_ = kMinDelay;
    double delayB_ = kMinDelay;
    bool xfading_ = false;
    int xfadePos_ = 0;
    int xfadeLen_ = 128;
    float xfadeCorr_ = 1.0f;
    int aaUpdateCount_ = 0;
    float lastAaPitch_ = 1.0f;

    float fastEnvCoeff_ = 0.98f;
    float slowEnvCoeff_ = 0.999f;
    float fastEnv_ = 0.0f;
    float slowEnv_ = 1.0e-5f;

    float bypassMix_ = 0.0f;
    float bypassRampRate_ = 0.005f;
    bool initialized_ = false;
};

// -----------------------------------------------------------------------------
// Mode B: High-Quality Low-Latency Engine (<= 10 ms)
// Asymmetric C-inf Warped Low-Delay 2x-Zero-Padded Direct Phase Vocoder
// with Fractional-Bin Peak Phase Locking, Transient Group-Delay Reset,
// Stereo Coherence, and True-Envelope Formant Warping.
// -----------------------------------------------------------------------------
class HQCore {
public:
    struct PeakState {
        float kOut;
        float psi;
        float omegaOut;
    };

    void prepare(double sampleRate, int maxChannels) {
        sr_ = sampleRate;
        maxCh_ = maxChannels;

        // Scale STFT dimensions with sample rate to keep exact latency 9.0-9.8 ms
        int scale = 1;
        if (sr_ > 112000.0) {
            scale = 4;
        } else if (sr_ > 56000.0) {
            scale = 2;
        }

        nWin_ = 2048 * scale;   // 42.67 ms causal analysis history for crisp chord/bass separation
        nFFT_ = 2048 * scale;
        nBins_ = nFFT_ / 2 + 1;
        synLen_ = 432 * scale;  // Exact reported latency: 432 @ 44.1/48 kHz (9.80 / 9.00 ms)
        hop_ = 108 * scale;     // 4x synthesis COLA overlap

        ringSize_ = nextPow2(std::max(nWin_, synLen_) * 2);
        ringMask_ = ringSize_ - 1;

        fft_.prepare(nFFT_);
        trueEnv_.prepare(sr_);

        // Build wide asymmetric Tukey-Hann analysis window (full ~47 Hz resolution @ 48 kHz)
        // with exact 4x-overlap sin^4 COLA synthesis window on newest synLen_ samples.
        wa_.resize(static_cast<size_t>(nWin_));
        ws_.resize(static_cast<size_t>(synLen_));

        const int nFall = synLen_ / 2;         // 216 * scale
        const int nRise = 1300 * scale;        // smooth raised-cosine rise
        const int nFlat = nWin_ - nRise - nFall; // 532 * scale full-weight plateau
        double sumW = 0.0;
        double sumNW = 0.0;
        for (int n = 0; n < nWin_; ++n) {
            double w = 1.0;
            if (n < nRise) {
                const double s = std::sin(0.5 * kPi * static_cast<double>(n) / static_cast<double>(nRise));
                w = s * s;
            } else if (n >= nRise + nFlat) {
                const int k = n - (nRise + nFlat);
                const double s = std::sin(0.5 * kPi * static_cast<double>(nFall - k) / static_cast<double>(nFall));
                w = s * s;
            }
            wa_[static_cast<size_t>(n)] = static_cast<float>(w);
            sumW += w;
            sumNW += static_cast<double>(n) * w;
        }
        nCom_ = static_cast<int>(std::lround(sumNW / std::max(sumW, 1.0e-12)));

        for (int m = 0; m < synLen_; ++m) {
            const double s = std::sin(kPi * static_cast<double>(m) / static_cast<double>(synLen_));
            const double s4 = (s * s) * (s * s);
            const double waVal = static_cast<double>(wa_[static_cast<size_t>(nWin_ - synLen_ + m)]);
            ws_[static_cast<size_t>(m)] = (waVal > 1.0e-12) ? static_cast<float>((2.0 / 3.0) * s4 / waVal) : 0.0f;
        }

        // Precompute circular unshift indices for synthesis region [nWin - synLen .. nWin - 1]
        synIdx_.resize(static_cast<size_t>(synLen_));
        for (int m = 0; m < synLen_; ++m) {
            int idx = (nWin_ - synLen_ + m - nCom_) % nFFT_;
            if (idx < 0) idx += nFFT_;
            synIdx_[static_cast<size_t>(m)] = idx;
        }

        // Precompute bin angular frequencies
        omegaBin_.resize(static_cast<size_t>(nBins_));
        for (int k = 0; k < nBins_; ++k) {
            omegaBin_[static_cast<size_t>(k)] = kTwoPiF * static_cast<float>(k) / static_cast<float>(nFFT_);
        }

        // Allocate all per-channel and scratch buffers
        inRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(ringSize_), 0.0f));
        outRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(ringSize_), 0.0f));

        timeBuf_.assign(static_cast<size_t>(nFFT_), 0.0f);
        specIn_.assign(static_cast<size_t>(maxCh_), std::vector<RealFFT::Complex>(static_cast<size_t>(nBins_)));
        specOut_.assign(static_cast<size_t>(maxCh_), std::vector<RealFFT::Complex>(static_cast<size_t>(nBins_)));
        phiIn_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(nBins_), 0.0f));
        prevPhi_.assign(static_cast<size_t>(nBins_), 0.0f);
        prevMag_.assign(static_cast<size_t>(nBins_), 0.0f);
        jointMag_.assign(static_cast<size_t>(nBins_), 0.0f);
        omegaInst_.assign(static_cast<size_t>(nBins_), 0.0f);

        peaks_.reserve(static_cast<size_t>(nBins_ / 2));
        prevPeaks_.reserve(static_cast<size_t>(nBins_ / 2));
        curPeaks_.reserve(static_cast<size_t>(nBins_ / 2));

        envPooled_.assign(TrueEnvelopeEstimator::kNumBins, 0.0f);
        envSmoothed_.assign(TrueEnvelopeEstimator::kNumBins, 0.0f);
        formantGain_.assign(static_cast<size_t>(nBins_), 1.0f);
        smoothFormantGain_.assign(static_cast<size_t>(nBins_), 1.0f);
        formantGainInit_ = false;

        reset();
    }

    void reset() {
        for (auto& r : inRing_) std::fill(r.begin(), r.end(), 0.0f);
        for (auto& r : outRing_) std::fill(r.begin(), r.end(), 0.0f);
        std::fill(prevPhi_.begin(), prevPhi_.end(), 0.0f);
        std::fill(prevMag_.begin(), prevMag_.end(), 0.0f);
        std::fill(smoothFormantGain_.begin(), smoothFormantGain_.end(), 1.0f);
        formantGainInit_ = false;
        prevPeaks_.clear();
        curPeaks_.clear();

        inWrite_ = 0;
        outRead_ = 0;
        hopCounter_ = 0;
        fluxEma_ = 0.0f;
        energyEma_ = 0.0f;
        transientHold_ = 0;
        frameCount_ = 0;
    }

    int latencySamples() const { return synLen_; }

    void processSample(float* ioSample, int numCh, float pitchRatio, float formantEnvRatio, bool formantActive) {
        for (int ch = 0; ch < numCh; ++ch) {
            inRing_[static_cast<size_t>(ch)][static_cast<size_t>(inWrite_)] = ioSample[ch];
            ioSample[ch] = outRing_[static_cast<size_t>(ch)][static_cast<size_t>(outRead_)];
            outRing_[static_cast<size_t>(ch)][static_cast<size_t>(outRead_)] = 0.0f;
        }

        inWrite_ = (inWrite_ + 1) & ringMask_;
        outRead_ = (outRead_ + 1) & ringMask_;

        if (++hopCounter_ >= hop_) {
            hopCounter_ = 0;
            processFrame(numCh, pitchRatio, formantEnvRatio, formantActive);
        }
    }

private:
    static inline RealFFT::Complex interpComplex(const std::vector<RealFFT::Complex>& X, int i0, float f) {
        const float f2 = f * f;
        const float f3 = f2 * f;
        const auto& c0 = X[static_cast<size_t>(i0 - 1)];
        const auto& c1 = X[static_cast<size_t>(i0)];
        const auto& c2 = X[static_cast<size_t>(i0 + 1)];
        const auto& c3 = X[static_cast<size_t>(i0 + 2)];
        return {
            0.5f * ((2.0f * c1.re) + (-c0.re + c2.re) * f + (2.0f * c0.re - 5.0f * c1.re + 4.0f * c2.re - c3.re) * f2 + (-c0.re + 3.0f * c1.re - 3.0f * c2.re + c3.re) * f3),
            0.5f * ((2.0f * c1.im) + (-c0.im + c2.im) * f + (2.0f * c0.im - 5.0f * c1.im + 4.0f * c2.im - c3.im) * f2 + (-c0.im + 3.0f * c1.im - 3.0f * c2.im + c3.im) * f3)
        };
    }

    static float sampleEnvPooled(const std::vector<float>& env, float pos) {
        constexpr float maxIdx = static_cast<float>(TrueEnvelopeEstimator::kNumBins - 1);
        if (pos <= 0.0f) return env[0];
        if (pos >= maxIdx) return env[TrueEnvelopeEstimator::kNumBins - 1];
        const int i0 = static_cast<int>(pos);
        const float frac = pos - static_cast<float>(i0);
        return env[static_cast<size_t>(i0)] * (1.0f - frac) + env[static_cast<size_t>(i0 + 1)] * frac;
    }

    void computeFormantGains(float P, float formantEnvRatio, bool formantActive, float maxMag) {
        const bool needFormant = formantActive && (std::fabs(formantEnvRatio / P - 1.0f) > 0.005f) && (maxMag > 1.0e-7f);
        if (!needFormant) {
            std::fill(formantGain_.begin(), formantGain_.end(), 1.0f);
            std::fill(smoothFormantGain_.begin(), smoothFormantGain_.end(), 1.0f);
            formantGainInit_ = false;
            return;
        }

        // Peak-pool jointMag_[0..nBins-1] onto 257-bin grid for fast True-Envelope
        const int poolBins = TrueEnvelopeEstimator::kNumBins;
        const float scale = static_cast<float>(nBins_ - 1) / static_cast<float>(poolBins - 1);
        const float floorMag = maxMag * 0.002f; // -54 dB floor

        for (int b = 0; b < poolBins; ++b) {
            const int kStart = std::max(0, static_cast<int>(std::floor((static_cast<float>(b) - 0.5f) * scale)));
            const int kEnd = std::min(nBins_ - 1, static_cast<int>(std::ceil((static_cast<float>(b) + 0.5f) * scale)));
            float mMax = floorMag;
            for (int k = kStart; k <= kEnd; ++k) {
                if (jointMag_[static_cast<size_t>(k)] > mMax) {
                    mMax = jointMag_[static_cast<size_t>(k)];
                }
            }
            envPooled_[static_cast<size_t>(b)] = std::log(mMax);
        }

        // Use a slightly moderated cepstral lifter order in non-zero-padded HQCore to curb
        // circular impulse wraparound into the 432-sample synthesis edge while preserving F1-F4 formants.
        const int medOrder = std::min(72, trueEnv_.defaultOrder());
        trueEnv_.compute(envPooled_.data(), envSmoothed_.data(), 4, medOrder);

        const float binToPool = static_cast<float>(poolBins - 1) / static_cast<float>(nBins_ - 1);
        const float invF = binToPool / clampf(formantEnvRatio, 0.2f, 5.0f);
        const float invP = binToPool / clampf(P, 0.2f, 5.0f);

        for (int q = 0; q < nBins_; ++q) {
            const float fq = static_cast<float>(q);
            const float dLog = clampf(sampleEnvPooled(envSmoothed_, fq * invF) - sampleEnvPooled(envSmoothed_, fq * invP), -1.75f, 1.55f);
            const float gTarget = std::exp(dLog);
            if (!formantGainInit_) {
                smoothFormantGain_[static_cast<size_t>(q)] = gTarget;
            } else {
                smoothFormantGain_[static_cast<size_t>(q)] += 0.25f * (gTarget - smoothFormantGain_[static_cast<size_t>(q)]);
            }
            formantGain_[static_cast<size_t>(q)] = smoothFormantGain_[static_cast<size_t>(q)];
        }
        formantGainInit_ = true;
    }

    void processFrame(int numCh, float pitchRatio, float formantEnvRatio, bool formantActive) {
        const float P = clampf(pitchRatio, 0.25f, 4.0f);
        const bool isIdentity = (std::fabs(P - 1.0f) < 1.0e-5f) &&
                                (!formantActive || std::fabs(formantEnvRatio - 1.0f) < 1.0e-4f);

        // 1. Window & center-of-mass circularly shift each channel, then forward Real FFT
        for (int ch = 0; ch < numCh; ++ch) {
            std::fill(timeBuf_.begin(), timeBuf_.end(), 0.0f);
            const auto& ring = inRing_[static_cast<size_t>(ch)];
            const int base = (inWrite_ - nWin_) & ringMask_;

            // seg[nCom .. nWin-1] -> timeBuf[0 .. nWin-nCom-1]
            for (int n = nCom_; n < nWin_; ++n) {
                timeBuf_[static_cast<size_t>(n - nCom_)] = ring[static_cast<size_t>((base + n) & ringMask_)] * wa_[static_cast<size_t>(n)];
            }
            // seg[0 .. nCom-1] -> timeBuf[nFFT-nCom .. nFFT-1]
            for (int n = 0; n < nCom_; ++n) {
                timeBuf_[static_cast<size_t>(nFFT_ - nCom_ + n)] = ring[static_cast<size_t>((base + n) & ringMask_)] * wa_[static_cast<size_t>(n)];
            }

            fft_.forward(timeBuf_.data(), specIn_[static_cast<size_t>(ch)].data());
        }

        // Fast transparent identity path when pitch=1 and formant=1
        if (isIdentity) {
            for (int ch = 0; ch < numCh; ++ch) {
                fft_.inverse(specIn_[static_cast<size_t>(ch)].data(), timeBuf_.data());
                overlapAdd(ch);
            }
            // Keep prevPhi/prevMag warm for click-free transition when pitch starts moving
            updateAnalysisStateOnly(numCh);
            ++frameCount_;
            return;
        }

        // 2. Compute joint magnitude, per-channel phase, and instantaneous frequency
        float maxMag = 0.0f;
        float frameEnergy = 0.0f;
        float posFlux = 0.0f;
        float geomLogSum = 0.0f;
        int hfCount = 0;
        const int hfStart = nBins_ / 8;

        for (int k = 0; k < nBins_; ++k) {
            float m2 = 0.0f;
            int domCh = 0;
            float domM2 = -1.0f;
            for (int ch = 0; ch < numCh; ++ch) {
                const auto& c = specIn_[static_cast<size_t>(ch)][static_cast<size_t>(k)];
                const float cm2 = c.re * c.re + c.im * c.im;
                phiIn_[static_cast<size_t>(ch)][static_cast<size_t>(k)] = std::atan2(c.im, c.re);
                m2 += cm2;
                if (cm2 > domM2) {
                    domM2 = cm2;
                    domCh = ch;
                }
            }
            const float mag = std::sqrt(m2);
            jointMag_[static_cast<size_t>(k)] = mag;
            if (mag > maxMag) maxMag = mag;
            frameEnergy += m2;

            // High-frequency weighted positive spectral flux for transient detection
            const float diff = mag - prevMag_[static_cast<size_t>(k)];
            if (diff > 0.0f && k >= 4) {
                const float w = (k >= hfStart) ? 1.5f : 0.7f;
                posFlux += w * diff;
            }
            if (k >= hfStart && k < nBins_ - 4) {
                geomLogSum += std::log(mag + 1.0e-9f);
                ++hfCount;
            }
            prevMag_[static_cast<size_t>(k)] = mag;

            // Instantaneous frequency from dominant channel (or mono sum phase)
            const float curPhi = phiIn_[static_cast<size_t>(domCh)][static_cast<size_t>(k)];
            const float dphi = wrapPhase(curPhi - prevPhi_[static_cast<size_t>(k)] - omegaBin_[static_cast<size_t>(k)] * static_cast<float>(hop_));
            omegaInst_[static_cast<size_t>(k)] = omegaBin_[static_cast<size_t>(k)] + dphi / static_cast<float>(hop_);
            prevPhi_[static_cast<size_t>(k)] = curPhi;
        }

        // 3. Transient detection (spectral flux spike + broadband flatness check)
        const float hfFlatness = (hfCount > 0 && frameEnergy > 1.0e-10f)
            ? std::exp(geomLogSum / static_cast<float>(hfCount)) / (std::sqrt(frameEnergy / static_cast<float>(nBins_)) + 1.0e-9f)
            : 0.0f;

        bool triggerTransient = false;
        if (frameCount_ > 2 && maxMag > 1.0e-4f) {
            const bool fluxSpike = (posFlux > 3.2f * (fluxEma_ + 1.0e-5f)) && (posFlux > 0.05f * std::sqrt(frameEnergy + 1.0e-12f));
            const bool energySpike = (frameEnergy > 2.5f * (energyEma_ + 1.0e-9f));
            if (fluxSpike && (hfFlatness > 0.18f || energySpike)) {
                triggerTransient = true;
            }
        }
        fluxEma_ = flushDenormal(0.85f * fluxEma_ + 0.15f * posFlux);
        energyEma_ = flushDenormal(0.85f * energyEma_ + 0.15f * frameEnergy);

        if (triggerTransient) {
            transientHold_ = 4; // Hold across full 4-hop synthesis window (synLen / hop = 4)
        }
        const bool isTransientFrame = (transientHold_ > 0);
        if (transientHold_ > 0) {
            --transientHold_;
        }

        // 4. Compute True-Envelope formant correction gains if needed
        computeFormantGains(P, formantEnvRatio, formantActive, maxMag);

        // Zero output spectra
        for (int ch = 0; ch < numCh; ++ch) {
            std::fill(specOut_[static_cast<size_t>(ch)].begin(), specOut_[static_cast<size_t>(ch)].end(), RealFFT::Complex{0.0f, 0.0f});
        }

        if (isTransientFrame && hfFlatness > 0.25f) {
            // 5a. Broadband Transient Path: Group-Delay-Preserving Phase Reset
            // Preserves exact arrival time tau and polarity across all shifted frequencies!
            synthesizeTransientFrame(numCh, P);
            prevPeaks_.clear();
        } else {
            // 5b. Tonal / Polyphonic Path: Fractional-Bin Peak Phase-Locked Shifting
            synthesizeTonalFrame(numCh, P, maxMag, isTransientFrame);
        }

        // 6. Apply formant gain (with gentle frame RMS conservation guard) & enforce real DC/Nyquist
        float rmsScale = 1.0f;
        if (formantActive && std::fabs(formantEnvRatio / P - 1.0f) > 0.005f) {
            double ePre = 0.0;
            double ePost = 0.0;
            for (int ch = 0; ch < numCh; ++ch) {
                const auto& Y = specOut_[static_cast<size_t>(ch)];
                for (int q = 1; q < nBins_ - 1; ++q) {
                    const float m2 = Y[static_cast<size_t>(q)].re * Y[static_cast<size_t>(q)].re +
                                     Y[static_cast<size_t>(q)].im * Y[static_cast<size_t>(q)].im;
                    const float g = formantGain_[static_cast<size_t>(q)];
                    ePre += static_cast<double>(m2);
                    ePost += static_cast<double>(m2 * g * g);
                }
            }
            if (ePre > 1.0e-10 && ePost > 1.0e-10) {
                rmsScale = clampf(static_cast<float>(std::sqrt(ePre / ePost)), 0.35f, 4.0f);
            }
        }

        for (int ch = 0; ch < numCh; ++ch) {
            auto& Y = specOut_[static_cast<size_t>(ch)];
            for (int q = 0; q < nBins_; ++q) {
                const float g = formantGain_[static_cast<size_t>(q)] * rmsScale;
                Y[static_cast<size_t>(q)].re *= g;
                Y[static_cast<size_t>(q)].im *= g;
            }
            Y[0].im = 0.0f;
            Y[static_cast<size_t>(nBins_ - 1)].im = 0.0f;

            fft_.inverse(Y.data(), timeBuf_.data());
            overlapAdd(ch);
        }

        ++frameCount_;
    }

    void updateAnalysisStateOnly(int numCh) {
        for (int k = 0; k < nBins_; ++k) {
            float m2 = 0.0f;
            int domCh = 0;
            float domM2 = -1.0f;
            for (int ch = 0; ch < numCh; ++ch) {
                const auto& c = specIn_[static_cast<size_t>(ch)][static_cast<size_t>(k)];
                const float cm2 = c.re * c.re + c.im * c.im;
                m2 += cm2;
                if (cm2 > domM2) {
                    domM2 = cm2;
                    domCh = ch;
                }
            }
            prevMag_[static_cast<size_t>(k)] = std::sqrt(m2);
            const auto& dc = specIn_[static_cast<size_t>(domCh)][static_cast<size_t>(k)];
            prevPhi_[static_cast<size_t>(k)] = std::atan2(dc.im, dc.re);
        }
        prevPeaks_.clear();
    }

    void synthesizeTransientFrame(int numCh, float P) {
        const float invP = 1.0f / P;
        for (int ch = 0; ch < numCh; ++ch) {
            const auto& X = specIn_[static_cast<size_t>(ch)];
            auto& Y = specOut_[static_cast<size_t>(ch)];

            // Estimate arrival group delay tau from sum_k X[k] * conj(X[k+1])
            double accRe = 0.0;
            double accIm = 0.0;
            for (int k = 2; k < nBins_ - 3; ++k) {
                const auto& a = X[static_cast<size_t>(k)];
                const auto& b = X[static_cast<size_t>(k + 1)];
                accRe += static_cast<double>(a.re * b.re + a.im * b.im);
                accIm += static_cast<double>(a.im * b.re - a.re * b.im);
            }
            const float dPhiPerBin = static_cast<float>(std::atan2(accIm, accRe));
            const float tau = dPhiPerBin * static_cast<float>(nFFT_) * kInvTwoPiF;

            // Recover coherent polarity phase phiRef = arg(sum_k X[k] * exp(+j * omega_k * tau))
            // and phase coherence index cCoh in [0, 1] (1.0 for Dirac clicks, ~0.05 for snare/hat noise).
            double polRe = 0.0;
            double polIm = 0.0;
            double magSum = 0.0;
            double eIn = 0.0;
            for (int k = 2; k < nBins_ - 2; ++k) {
                const float ang = omegaBin_[static_cast<size_t>(k)] * tau;
                const float c = std::cos(ang);
                const float s = std::sin(ang);
                const auto& xk = X[static_cast<size_t>(k)];
                polRe += static_cast<double>(xk.re * c - xk.im * s);
                polIm += static_cast<double>(xk.re * s + xk.im * c);
                const double m2 = static_cast<double>(xk.re) * xk.re + static_cast<double>(xk.im) * xk.im;
                magSum += std::sqrt(m2);
                eIn += m2;
            }
            const float phiRef = static_cast<float>(std::atan2(polIm, polRe));
            const float coh = (magSum > 1.0e-12) ? static_cast<float>(std::hypot(polRe, polIm) / magSum) : 0.0f;

            // Only apply full coherent linear-phase reset on genuinely coherent impulses (clicks/beaters);
            // on noisy broadband drum bursts (snare/hi-hat, low coherence), preserve natural input phase
            // to prevent collapsing random noise into an artificial clipping spike.
            const bool useCoherentPhase = (coh > 0.45f);
            double eOut = 0.0;
            for (int q = 0; q < nBins_; ++q) {
                const float srcBin = static_cast<float>(q) * invP;
                float mag = 0.0f;
                float srcPhase = 0.0f;
                if (srcBin >= 0.0f && srcBin < static_cast<float>(nBins_ - 1)) {
                    const int i0 = static_cast<int>(srcBin);
                    const float frac = srcBin - static_cast<float>(i0);
                    const auto& x0 = X[static_cast<size_t>(i0)];
                    const auto& x1 = X[static_cast<size_t>(i0 + 1)];
                    const float m0 = std::sqrt(x0.re * x0.re + x0.im * x0.im);
                    const float m1 = std::sqrt(x1.re * x1.re + x1.im * x1.im);
                    mag = m0 * (1.0f - frac) + m1 * frac;
                    if (!useCoherentPhase) {
                        const auto& xn = (frac < 0.5f) ? x0 : x1;
                        srcPhase = std::atan2(xn.im, xn.re);
                    }
                }
                const float phase = useCoherentPhase ? (phiRef - omegaBin_[static_cast<size_t>(q)] * tau) : srcPhase;
                Y[static_cast<size_t>(q)].re = mag * std::cos(phase);
                Y[static_cast<size_t>(q)].im = mag * std::sin(phase);
                eOut += static_cast<double>(mag) * mag;
            }
            // Parseval energy conservation on noisy bursts (prevents +3 dB blowup when P > 1)
            if (!useCoherentPhase && eIn > 1.0e-12 && eOut > eIn) {
                const float sc = static_cast<float>(std::sqrt(eIn / eOut));
                for (int q = 0; q < nBins_; ++q) {
                    Y[static_cast<size_t>(q)].re *= sc;
                    Y[static_cast<size_t>(q)].im *= sc;
                }
            }
        }
    }

    void synthesizeTonalFrame(int numCh, float P, float maxMag, bool resetPhase) {
        peaks_.clear();
        curPeaks_.clear();

        if (maxMag <= 1.0e-8f) {
            prevPeaks_.clear();
            return;
        }

        // 1. Detect prominent spectral peaks (supports closely spaced chord notes 2.5 bins apart
        // while suppressing Tukey window sidelobes within +-4 bins)
        const float absFloor = maxMag * 1.0e-4f; // -80 dB
        for (int k = 2; k < nBins_ - 2; ++k) {
            const float mk = jointMag_[static_cast<size_t>(k)];
            if (mk <= absFloor) continue;
            if (mk > jointMag_[static_cast<size_t>(k - 1)] && mk >= jointMag_[static_cast<size_t>(k + 1)]) {
                const int nbLo = std::max(1, k - 4);
                const int nbHi = std::min(nBins_ - 2, k + 4);
                float nbMax = mk;
                for (int j = nbLo; j <= nbHi; ++j) {
                    if (jointMag_[static_cast<size_t>(j)] > nbMax) {
                        nbMax = jointMag_[static_cast<size_t>(j)];
                    }
                }
                if (mk >= 0.16f * nbMax) {
                    peaks_.push_back(k);
                }
            }
        }

        if (peaks_.empty()) {
            prevPeaks_.clear();
            return;
        }

        const int numPeaks = static_cast<int>(peaks_.size());
        const float binScale = static_cast<float>(nFFT_) * kInvTwoPiF;
        const float invBinScale = kTwoPiF / static_cast<float>(nFFT_);

        // 2. Shift each peak's region of influence with exact fractional-bin resampling & phase locking
        for (int idx = 0; idx < numPeaks; ++idx) {
            const int p = peaks_[static_cast<size_t>(idx)];

            // Region boundaries at spectral minima between adjacent peaks
            int lo = 0;
            if (idx > 0) {
                const int pPrev = peaks_[static_cast<size_t>(idx - 1)];
                int minBin = pPrev;
                float minVal = jointMag_[static_cast<size_t>(pPrev)];
                for (int b = pPrev + 1; b <= p; ++b) {
                    if (jointMag_[static_cast<size_t>(b)] < minVal) {
                        minVal = jointMag_[static_cast<size_t>(b)];
                        minBin = b;
                    }
                }
                lo = minBin;
            }

            int hi = nBins_ - 1;
            if (idx + 1 < numPeaks) {
                const int pNext = peaks_[static_cast<size_t>(idx + 1)];
                int minBin = p;
                float minVal = jointMag_[static_cast<size_t>(p)];
                for (int b = p + 1; b <= pNext; ++b) {
                    if (jointMag_[static_cast<size_t>(b)] < minVal) {
                        minVal = jointMag_[static_cast<size_t>(b)];
                        minBin = b;
                    }
                }
                hi = minBin;
            }

            // Refine peak bin from instantaneous frequency (fallback to parabolic mag peak)
            float kIn = omegaInst_[static_cast<size_t>(p)] * binScale;
            if (std::fabs(kIn - static_cast<float>(p)) > 1.5f) {
                kIn = static_cast<float>(p) + parabolicPeakOffset(
                    jointMag_[static_cast<size_t>(p - 1)],
                    jointMag_[static_cast<size_t>(p)],
                    jointMag_[static_cast<size_t>(p + 1)]);
            }

            const float kOut = kIn * P;
            if (kOut < 0.2f || kOut >= static_cast<float>(nBins_ - 2)) {
                continue;
            }
            const float omegaOut = kOut * invBinScale;

            // Match closest previous peak for smooth trapezoidal phase integration
            // Use dominant channel's phase at peak p so hard-panned stereo tracks cleanly
            int domCh = 0;
            if (numCh > 1) {
                float bestM2 = -1.0f;
                for (int ch = 0; ch < numCh; ++ch) {
                    const auto& c = specIn_[static_cast<size_t>(ch)][static_cast<size_t>(p)];
                    const float m2 = c.re * c.re + c.im * c.im;
                    if (m2 > bestM2) {
                        bestM2 = m2;
                        domCh = ch;
                    }
                }
            }
            const float phiMasterIn = phiIn_[static_cast<size_t>(domCh)][static_cast<size_t>(p)];
            float psiMaster = phiMasterIn;
            if (!resetPhase && !prevPeaks_.empty()) {
                int bestIdx = -1;
                float bestDist = 3.5f;
                for (int j = 0; j < static_cast<int>(prevPeaks_.size()); ++j) {
                    const float dist = std::fabs(prevPeaks_[static_cast<size_t>(j)].kOut - kOut);
                    if (dist < bestDist) {
                        bestDist = dist;
                        bestIdx = j;
                    }
                }
                if (bestIdx >= 0) {
                    const auto& pp = prevPeaks_[static_cast<size_t>(bestIdx)];
                    psiMaster = wrapPhase(pp.psi + 0.5f * (pp.omegaOut + omegaOut) * static_cast<float>(hop_));
                }
            }
            curPeaks_.push_back(PeakState{kOut, psiMaster, omegaOut});

            const float dk = kOut - kIn;
            const int qLo = static_cast<int>(std::ceil(static_cast<float>(lo) + dk));
            const int qHi = std::min(nBins_ - 2, static_cast<int>(std::floor(static_cast<float>(hi) + dk)));
            if (qHi < qLo) continue;

            // For stereo coherence: channel 0 uses psiMaster; channel c>0 locks IPD (phi_c[p] - phi_0[p])
            // Notice: psi_c - phi_c[p] = (psiMaster + phi_c[p] - phi_0[p]) - phi_c[p] = psiMaster - phi_0[p]!!
            // That means ALL channels share the EXACT SAME phase rotation dRot = psiMaster - phiMasterIn!
            const float rotAngle = psiMaster - phiMasterIn;
            const float rotRe = std::cos(rotAngle);
            const float rotIm = std::sin(rotAngle);

            for (int ch = 0; ch < numCh; ++ch) {
                const auto& X = specIn_[static_cast<size_t>(ch)];
                auto& Y = specOut_[static_cast<size_t>(ch)];

                // Compute source region energy so Catmull-Rom fractional passband droop (~1 dB) is compensated exactly
                float eSrc = 0.0f;
                for (int b = std::max(1, lo); b <= std::min(nBins_ - 2, hi); ++b) {
                    eSrc += X[static_cast<size_t>(b)].re * X[static_cast<size_t>(b)].re +
                            X[static_cast<size_t>(b)].im * X[static_cast<size_t>(b)].im;
                }
                float eDst = 0.0f;
                for (int q = qLo; q <= qHi; ++q) {
                    const float u = static_cast<float>(q) - dk;
                    const int i0 = static_cast<int>(std::floor(u));
                    if (i0 < 1 || i0 + 2 >= nBins_) continue;
                    const float f = u - static_cast<float>(i0);
                    const RealFFT::Complex v = interpComplex(X, i0, f);
                    eDst += v.re * v.re + v.im * v.im;
                }
                const float gainFix = (eDst > 1.0e-12f && eSrc > 1.0e-12f)
                    ? clampf(std::sqrt(eSrc / eDst), 0.85f, 1.30f)
                    : 1.0f;

                for (int q = qLo; q <= qHi; ++q) {
                    const float u = static_cast<float>(q) - dk;
                    const int i0 = static_cast<int>(std::floor(u));
                    if (i0 < 1 || i0 + 2 >= nBins_) continue;
                    const float f = u - static_cast<float>(i0);
                    const RealFFT::Complex v = interpComplex(X, i0, f);
                    const float rRe = (v.re * rotRe - v.im * rotIm) * gainFix;
                    const float rIm = (v.re * rotIm + v.im * rotRe) * gainFix;

                    if (q >= 0 && q < nBins_) {
                        Y[static_cast<size_t>(q)].re += rRe;
                        Y[static_cast<size_t>(q)].im += rIm;
                    } else if (q < 0 && -q < nBins_) {
                        // Mirror negative-frequency tail via complex conjugate
                        Y[static_cast<size_t>(-q)].re += rRe;
                        Y[static_cast<size_t>(-q)].im -= rIm;
                    }
                }
            }
        }

        prevPeaks_.swap(curPeaks_);
    }

    void overlapAdd(int ch) {
        auto& outR = outRing_[static_cast<size_t>(ch)];
        for (int m = 0; m < synLen_; ++m) {
            outR[static_cast<size_t>((outRead_ + m) & ringMask_)] += timeBuf_[static_cast<size_t>(synIdx_[static_cast<size_t>(m)])] * ws_[static_cast<size_t>(m)];
        }
    }

    double sr_ = 48000.0;
    int maxCh_ = 2;
    int nWin_ = 1024;
    int nFFT_ = 2048;
    int nBins_ = 1025;
    int synLen_ = 432;
    int hop_ = 108;
    int nCom_ = 642;
    int ringSize_ = 2048;
    int ringMask_ = 2047;

    RealFFT fft_;
    TrueEnvelopeEstimator trueEnv_;
    std::vector<float> wa_;
    std::vector<float> ws_;
    std::vector<int> synIdx_;
    std::vector<float> omegaBin_;

    std::vector<std::vector<float>> inRing_;
    std::vector<std::vector<float>> outRing_;
    int inWrite_ = 0;
    int outRead_ = 0;
    int hopCounter_ = 0;

    std::vector<float> timeBuf_;
    std::vector<std::vector<RealFFT::Complex>> specIn_;
    std::vector<std::vector<RealFFT::Complex>> specOut_;
    std::vector<std::vector<float>> phiIn_;
    std::vector<float> prevPhi_;
    std::vector<float> prevMag_;
    std::vector<float> jointMag_;
    std::vector<float> omegaInst_;

    std::vector<int> peaks_;
    std::vector<PeakState> prevPeaks_;
    std::vector<PeakState> curPeaks_;

    std::vector<float> envPooled_;
    std::vector<float> envSmoothed_;
    std::vector<float> formantGain_;
    std::vector<float> smoothFormantGain_;
    bool formantGainInit_ = false;

    float fluxEma_ = 0.0f;
    float energyEma_ = 0.0f;
    int transientHold_ = 0;
    int64_t frameCount_ = 0;
};

// -----------------------------------------------------------------------------
// Precomputed 8-tap, 256-phase Kaiser-Windowed Sinc Interpolation Table
// (>80 dB stopband rejection, zero allocations during process()).
// -----------------------------------------------------------------------------
class KaiserSincTable {
public:
    static constexpr int kTaps = 8;
    static constexpr int kHalfTaps = 4; // offsets -3..+4
    static constexpr int kPhases = 256;

    void prepare(double beta = 6.5) {
        const double invI0Beta = 1.0 / besselI0(beta);
        for (int p = 0; p <= kPhases; ++p) {
            const double frac = static_cast<double>(p) / static_cast<double>(kPhases);
            double sum = 0.0;
            double taps[kTaps];
            for (int t = 0; t < kTaps; ++t) {
                const int offset = t - (kHalfTaps - 1); // -3 .. +4
                const double x = frac - static_cast<double>(offset);
                double s = 1.0;
                if (std::fabs(x) > 1.0e-12) {
                    const double px = kPi * x;
                    s = std::sin(px) / px;
                }
                const double r = x / static_cast<double>(kHalfTaps);
                const double r2 = r * r;
                const double w = (r2 < 1.0) ? (besselI0(beta * std::sqrt(1.0 - r2)) * invI0Beta) : 0.0;
                taps[t] = s * w;
                sum += taps[t];
            }
            const double invSum = (std::fabs(sum) > 1.0e-12) ? (1.0 / sum) : 1.0;
            for (int t = 0; t < kTaps; ++t) {
                table_[static_cast<size_t>(p)][static_cast<size_t>(t)] = static_cast<float>(taps[t] * invSum);
            }
        }
        prepared_ = true;
    }

    inline float read(const std::vector<float>& ring, int ringMask, double pos) const {
        const int64_t i0 = static_cast<int64_t>(std::floor(pos));
        const float frac = static_cast<float>(pos - static_cast<double>(i0));
        const float pF = clampf(frac, 0.0f, 0.999999f) * static_cast<float>(kPhases);
        const int p0 = static_cast<int>(pF);
        const float a = pF - static_cast<float>(p0);
        const float b = 1.0f - a;
        const auto& row0 = table_[static_cast<size_t>(p0)];
        const auto& row1 = table_[static_cast<size_t>(p0 + 1)];

        float acc = 0.0f;
        for (int t = 0; t < kTaps; ++t) {
            const float c = b * row0[static_cast<size_t>(t)] + a * row1[static_cast<size_t>(t)];
            acc += c * ring[static_cast<size_t>((i0 + (t - (kHalfTaps - 1))) & ringMask)];
        }
        return acc;
    }

private:
    static double besselI0(double x) {
        double sum = 1.0;
        double term = 1.0;
        const double halfX = 0.5 * x;
        for (int k = 1; k <= 20; ++k) {
            const double r = halfX / static_cast<double>(k);
            term *= r * r;
            sum += term;
            if (term < 1.0e-15 * sum) break;
        }
        return sum;
    }

    std::array<std::array<float, kTaps>, kPhases + 1> table_{};
    bool prepared_ = false;
};

// -----------------------------------------------------------------------------
// Reusable Stereo-Coherent PVDR-PGHI Band Engine
// Implements Prusa & Holighaus (2022) Phase Gradient Heap Integration TSM
// + Pre-Resample True-Envelope Formant Warping + Brickwall Anti-Aliasing
// + Continuous Fractional-Hop Exact-COLA Synthesis + 8-pt Kaiser Sinc Resample.
// Powers both Quality::High (Fullband) and Quality::Ultra (Low + High bands).
// -----------------------------------------------------------------------------
class PGHIBand {
public:
    enum class BandMode {
        Full = 0,
        Low = 1,
        High = 2
    };

    struct Config {
        int nWin = 1024;
        int nFFT = 2048;
        int synLenBase = 1024;
        int latencySamples = 1056;
        BandMode bandMode = BandMode::Full;
        float xoverLoHz = 950.0f;
        float xoverHiHz = 1450.0f;
    };

    struct HeapItem {
        float mag;
        int bin;
        uint8_t isCur;
    };

    void prepare(double sampleRate, int maxChannels, const Config& cfg, const KaiserSincTable* sincTable) {
        sr_ = sampleRate;
        maxCh_ = maxChannels;
        sincTable_ = sincTable;

        nWin_ = cfg.nWin;
        halfWin_ = nWin_ / 2;
        nFFT_ = cfg.nFFT;
        nBins_ = nFFT_ / 2 + 1;
        synLenBase_ = cfg.synLenBase;
        latency_ = cfg.latencySamples;
        bandMode_ = cfg.bandMode;
        xoverLoHz_ = cfg.xoverLoHz;
        xoverHiHz_ = cfg.xoverHiHz;

        inSize_ = nextPow2(std::max(latency_ + nWin_ + 128, nWin_ * 4));
        inMask_ = inSize_ - 1;
        synSize_ = nextPow2(std::max(synLenBase_ * 8, 4096));
        synMask_ = synSize_ - 1;

        fft_.prepare(nFFT_);
        trueEnv_.prepare(sr_);

        // Symmetric window centered at halfWin_: Blackman (-58 dB sidelobes) when analysis window
        // has >= 2x margin over synthesis window (Ultra low band), Hann otherwise.
        useBlackman_ = (nWin_ >= 2 * synLenBase_);
        wa_.resize(static_cast<size_t>(nWin_));
        for (int n = 0; n < nWin_; ++n) {
            const double t = static_cast<double>(n) / static_cast<double>(nWin_);
            if (useBlackman_) {
                wa_[static_cast<size_t>(n)] = static_cast<float>(0.42 - 0.5 * std::cos(kTwoPi * t) + 0.08 * std::cos(2.0 * kTwoPi * t));
            } else {
                const double s = std::sin(kPi * t);
                wa_[static_cast<size_t>(n)] = static_cast<float>(s * s);
            }
        }

        omegaBin_.resize(static_cast<size_t>(nBins_));
        for (int k = 0; k < nBins_; ++k) {
            omegaBin_[static_cast<size_t>(k)] = kTwoPiF * static_cast<float>(k) / static_cast<float>(nFFT_);
        }

        inRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(inSize_), 0.0f));
        synRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(synSize_), 0.0f));

        timeBuf_.assign(static_cast<size_t>(nFFT_), 0.0f);
        specIn_.assign(static_cast<size_t>(maxCh_), std::vector<RealFFT::Complex>(static_cast<size_t>(nBins_)));
        specOut_.assign(static_cast<size_t>(maxCh_), std::vector<RealFFT::Complex>(static_cast<size_t>(nBins_)));

        jointMag_.assign(static_cast<size_t>(nBins_), 0.0f);
        prevMag_.assign(static_cast<size_t>(nBins_), 0.0f);
        phiDom_.assign(static_cast<size_t>(nBins_), 0.0f);
        prevPhiDom_.assign(static_cast<size_t>(nBins_), 0.0f);
        dtCur_.assign(static_cast<size_t>(nBins_), 0.0f);
        dtPrev_.assign(static_cast<size_t>(nBins_), 0.0f);
        dfCur_.assign(static_cast<size_t>(nBins_), 0.0f);
        psiCur_.assign(static_cast<size_t>(nBins_), 0.0f);
        psiPrev_.assign(static_cast<size_t>(nBins_), 0.0f);
        done_.assign(static_cast<size_t>(nBins_), 0u);
        heap_.assign(static_cast<size_t>(nBins_ * 2 + 16), HeapItem{0.0f, 0, 0});

        envPooled_.assign(TrueEnvelopeEstimator::kNumBins, 0.0f);
        envSmoothed_.assign(TrueEnvelopeEstimator::kNumBins, 0.0f);
        formantGain_.assign(static_cast<size_t>(nBins_), 1.0f);

        reset();
    }

    void reset() {
        for (auto& r : inRing_) std::fill(r.begin(), r.end(), 0.0f);
        for (auto& r : synRing_) std::fill(r.begin(), r.end(), 0.0f);
        std::fill(prevMag_.begin(), prevMag_.end(), 0.0f);
        std::fill(prevPhiDom_.begin(), prevPhiDom_.end(), 0.0f);
        std::fill(dtPrev_.begin(), dtPrev_.end(), 0.0f);
        std::fill(psiPrev_.begin(), psiPrev_.end(), 0.0f);

        inWrite_ = 0;
        tTarget_ = -static_cast<double>(latency_);
        uRead_ = 0.0;
        nextFrameU_ = 0.0;
        nextFrameT_ = -static_cast<double>(latency_);
        const double baseHop = static_cast<double>(synLenBase_) * 0.25;
        prevFrameT_ = nextFrameT_ - baseHop;
        prevFrameU_ = -baseHop;
        clearedU_ = -16;
        frameCount_ = 0;
        prevMaxMag_ = 0.0f;
    }

    int latencySamples() const { return latency_; }

    void processSample(float* ioSample, int numCh, float pitchRatio, float formantEnvRatio,
                       bool formantActive, int customLifterOrder = 0) {
        const float P = clampf(pitchRatio, 0.25f, 4.0f);
        const int wIdx = static_cast<int>(inWrite_ & inMask_);
        for (int ch = 0; ch < numCh; ++ch) {
            inRing_[static_cast<size_t>(ch)][static_cast<size_t>(wIdx)] = ioSample[ch];
        }

        const double synLen = (P >= 1.0f)
            ? static_cast<double>(synLenBase_)
            : clampd(static_cast<double>(P) * static_cast<double>(synLenBase_), 32.0, static_cast<double>(synLenBase_));
        const double halfSyn = 0.5 * synLen;
        const double baseHop = static_cast<double>(synLenBase_) * 0.25;

        int guard = 0;
        while (nextFrameU_ - halfSyn <= uRead_ + 8.0 && guard < 8) {
            double tCenter = nextFrameT_;
            const double maxAllowedT = static_cast<double>(inWrite_) - static_cast<double>(halfWin_) - 3.0;
            if (tCenter > maxAllowedT) {
                tCenter = maxAllowedT;
            }
            const double anaHop = (frameCount_ > 0 && (tCenter - prevFrameT_) > 0.5)
                ? (tCenter - prevFrameT_)
                : (baseHop / static_cast<double>(P));
            const double synHop = (frameCount_ > 0 && (nextFrameU_ - prevFrameU_) > 0.5)
                ? (nextFrameU_ - prevFrameU_)
                : ((P >= 1.0f) ? baseHop : std::max(8.0, baseHop * static_cast<double>(P)));

            processFrame(numCh, tCenter, nextFrameU_, static_cast<float>(anaHop), static_cast<float>(synHop),
                         synLen, P, formantEnvRatio, formantActive, customLifterOrder);

            prevFrameT_ = tCenter;
            prevFrameU_ = nextFrameU_;

            const double stepSyn = (P >= 1.0f)
                ? baseHop
                : std::max(8.0, baseHop * static_cast<double>(P));
            nextFrameU_ += stepSyn;
            nextFrameT_ = tTarget_ + (nextFrameU_ - uRead_) / static_cast<double>(P);
            ++guard;
        }

        for (int ch = 0; ch < numCh; ++ch) {
            ioSample[ch] = sincTable_->read(synRing_[static_cast<size_t>(ch)], synMask_, uRead_);
        }

        // Zero spent synthesis ring slots safely behind the sinc kernel
        const int64_t clearUpTo = static_cast<int64_t>(std::floor(uRead_)) - 12;
        while (clearedU_ < clearUpTo) {
            const size_t idx = static_cast<size_t>(clearedU_ & synMask_);
            for (int ch = 0; ch < numCh; ++ch) {
                synRing_[static_cast<size_t>(ch)][idx] = 0.0f;
            }
            ++clearedU_;
        }

        ++inWrite_;
        tTarget_ += 1.0;
        uRead_ += static_cast<double>(P);
    }

private:
    inline void heapPush(int& heapSize, float mag, int bin, uint8_t isCur) {
        int idx = heapSize++;
        heap_[static_cast<size_t>(idx)] = HeapItem{mag, bin, isCur};
        while (idx > 0) {
            const int parent = (idx - 1) >> 1;
            if (heap_[static_cast<size_t>(parent)].mag >= heap_[static_cast<size_t>(idx)].mag) break;
            std::swap(heap_[static_cast<size_t>(parent)], heap_[static_cast<size_t>(idx)]);
            idx = parent;
        }
    }

    inline HeapItem heapPop(int& heapSize) {
        const HeapItem top = heap_[0];
        --heapSize;
        if (heapSize > 0) {
            heap_[0] = heap_[static_cast<size_t>(heapSize)];
            int idx = 0;
            while (true) {
                const int left = (idx << 1) + 1;
                if (left >= heapSize) break;
                int best = left;
                const int right = left + 1;
                if (right < heapSize && heap_[static_cast<size_t>(right)].mag > heap_[static_cast<size_t>(left)].mag) {
                    best = right;
                }
                if (heap_[static_cast<size_t>(idx)].mag >= heap_[static_cast<size_t>(best)].mag) break;
                std::swap(heap_[static_cast<size_t>(idx)], heap_[static_cast<size_t>(best)]);
                idx = best;
            }
        }
        return top;
    }

    inline float readInputCubic(const std::vector<float>& ring, double tPos) const {
        if (tPos < 0.0) return 0.0f;
        const int64_t i1 = static_cast<int64_t>(std::floor(tPos));
        const float frac = static_cast<float>(tPos - static_cast<double>(i1));
        const float y0 = (i1 - 1 >= 0) ? ring[static_cast<size_t>((i1 - 1) & inMask_)] : 0.0f;
        const float y1 = ring[static_cast<size_t>(i1 & inMask_)];
        const float y2 = (i1 + 1 <= inWrite_) ? ring[static_cast<size_t>((i1 + 1) & inMask_)] : 0.0f;
        const float y3 = (i1 + 2 <= inWrite_) ? ring[static_cast<size_t>((i1 + 2) & inMask_)] : 0.0f;
        return catmullRom(y0, y1, y2, y3, frac);
    }

    inline float bandMaskGain(float freqOutHz) const {
        if (bandMode_ == BandMode::Full) return 1.0f;
        if (freqOutHz <= xoverLoHz_) return (bandMode_ == BandMode::Low) ? 1.0f : 0.0f;
        if (freqOutHz >= xoverHiHz_) return (bandMode_ == BandMode::Low) ? 0.0f : 1.0f;
        const float u = (freqOutHz - xoverLoHz_) / std::max(1.0f, xoverHiHz_ - xoverLoHz_);
        const float loW = 0.5f * (1.0f + std::cos(kPiF * u));
        return (bandMode_ == BandMode::Low) ? loW : (1.0f - loW);
    }

    static float sampleEnvPooled(const std::vector<float>& env, float pos) {
        constexpr float maxIdx = static_cast<float>(TrueEnvelopeEstimator::kNumBins - 1);
        if (pos <= 0.0f) return env[0];
        if (pos >= maxIdx) return env[TrueEnvelopeEstimator::kNumBins - 1];
        const int i0 = static_cast<int>(pos);
        const float frac = pos - static_cast<float>(i0);
        return env[static_cast<size_t>(i0)] * (1.0f - frac) + env[static_cast<size_t>(i0 + 1)] * frac;
    }

    void computeFormantGains(float P, float formantEnvRatio, bool formantActive, float maxMag, int customLifterOrder) {
        const bool needFormant = formantActive && (std::fabs(formantEnvRatio / P - 1.0f) > 0.005f) && (maxMag > 1.0e-7f);
        if (!needFormant) {
            std::fill(formantGain_.begin(), formantGain_.end(), 1.0f);
            return;
        }

        const int poolBins = TrueEnvelopeEstimator::kNumBins;
        const float scale = static_cast<float>(nBins_ - 1) / static_cast<float>(poolBins - 1);
        const float floorMag = maxMag * 0.002f;

        for (int b = 0; b < poolBins; ++b) {
            const int kStart = std::max(0, static_cast<int>(std::floor((static_cast<float>(b) - 0.5f) * scale)));
            const int kEnd = std::min(nBins_ - 1, static_cast<int>(std::ceil((static_cast<float>(b) + 0.5f) * scale)));
            float mMax = floorMag;
            for (int k = kStart; k <= kEnd; ++k) {
                if (jointMag_[static_cast<size_t>(k)] > mMax) {
                    mMax = jointMag_[static_cast<size_t>(k)];
                }
            }
            envPooled_[static_cast<size_t>(b)] = std::log(mMax);
        }

        trueEnv_.compute(envPooled_.data(), envSmoothed_.data(), 4, customLifterOrder);

        // Pre-resample formant warping: resampling by P scales f_pre -> P * f_pre.
        // Multiplying by E(P / F_env * f_pre) / E(f_pre) yields final envelope E(f_out / F_env).
        const float binToPool = static_cast<float>(poolBins - 1) / static_cast<float>(nBins_ - 1);
        const float ratio = clampf(P / clampf(formantEnvRatio, 0.2f, 5.0f), 0.2f, 5.0f);

        for (int k = 0; k < nBins_; ++k) {
            const float fk = static_cast<float>(k) * binToPool;
            const float dLog = clampf(sampleEnvPooled(envSmoothed_, fk * ratio) - sampleEnvPooled(envSmoothed_, fk), -2.0f, 1.8f);
            formantGain_[static_cast<size_t>(k)] = std::exp(dLog);
        }
    }

    void processFrame(int numCh, double tCenter, double uCenter, float anaHop, float synHop,
                      double synLen, float P, float formantEnvRatio, bool formantActive, int customLifterOrder) {
        const bool isIdentity = (std::fabs(P - 1.0f) < 1.0e-5f) &&
                                (!formantActive || std::fabs(formantEnvRatio - 1.0f) < 1.0e-4f);

        // 1. Extract zero-phase symmetric Hann windowed frame (2x zero-padded) per channel
        for (int ch = 0; ch < numCh; ++ch) {
            std::fill(timeBuf_.begin(), timeBuf_.end(), 0.0f);
            const auto& ring = inRing_[static_cast<size_t>(ch)];
            if (tCenter + static_cast<double>(halfWin_) >= 0.0) {
                for (int n = halfWin_; n < nWin_; ++n) {
                    const int d = n - halfWin_;
                    timeBuf_[static_cast<size_t>(d)] = readInputCubic(ring, tCenter + static_cast<double>(d)) * wa_[static_cast<size_t>(n)];
                }
                for (int n = 0; n < halfWin_; ++n) {
                    const int d = n - halfWin_;
                    timeBuf_[static_cast<size_t>(nFFT_ + d)] = readInputCubic(ring, tCenter + static_cast<double>(d)) * wa_[static_cast<size_t>(n)];
                }
            }
            fft_.forward(timeBuf_.data(), specIn_[static_cast<size_t>(ch)].data());
        }

        // 2. Compute joint magnitude, dominant-channel phase, and partial phase gradients
        float maxMag = 0.0f;
        const float invAnaHop = 1.0f / std::max(0.5f, anaHop);
        for (int k = 0; k < nBins_; ++k) {
            float m2 = 0.0f;
            int domCh = 0;
            float domM2 = -1.0f;
            for (int ch = 0; ch < numCh; ++ch) {
                const auto& c = specIn_[static_cast<size_t>(ch)][static_cast<size_t>(k)];
                const float cm2 = c.re * c.re + c.im * c.im;
                m2 += cm2;
                if (cm2 > domM2) {
                    domM2 = cm2;
                    domCh = ch;
                }
            }
            const float mag = std::sqrt(m2);
            jointMag_[static_cast<size_t>(k)] = mag;
            if (mag > maxMag) maxMag = mag;

            const auto& dc = specIn_[static_cast<size_t>(domCh)][static_cast<size_t>(k)];
            const float phi = std::atan2(dc.im, dc.re);
            phiDom_[static_cast<size_t>(k)] = phi;

            if (frameCount_ > 0) {
                const float dphiT = wrapPhase(phi - prevPhiDom_[static_cast<size_t>(k)] - omegaBin_[static_cast<size_t>(k)] * anaHop);
                dtCur_[static_cast<size_t>(k)] = omegaBin_[static_cast<size_t>(k)] + dphiT * invAnaHop;
            } else {
                dtCur_[static_cast<size_t>(k)] = omegaBin_[static_cast<size_t>(k)];
            }
        }

        // Centered vertical phase gradient dfCur_[k] (negative local group delay per bin)
        dfCur_[0] = wrapPhase(phiDom_[1] - phiDom_[0]);
        for (int k = 1; k < nBins_ - 1; ++k) {
            const float fwd = wrapPhase(phiDom_[static_cast<size_t>(k + 1)] - phiDom_[static_cast<size_t>(k)]);
            const float bwd = wrapPhase(phiDom_[static_cast<size_t>(k)] - phiDom_[static_cast<size_t>(k - 1)]);
            dfCur_[static_cast<size_t>(k)] = 0.5f * (fwd + bwd);
        }
        dfCur_[static_cast<size_t>(nBins_ - 1)] = wrapPhase(phiDom_[static_cast<size_t>(nBins_ - 1)] - phiDom_[static_cast<size_t>(nBins_ - 2)]);

        // 3. Fast identity path (exact COLA transparent pass-through while keeping gradients warm)
        if (isIdentity) {
            const float binHz = static_cast<float>(sr_) / static_cast<float>(nFFT_);
            for (int ch = 0; ch < numCh; ++ch) {
                auto& Y = specOut_[static_cast<size_t>(ch)];
                const auto& X = specIn_[static_cast<size_t>(ch)];
                for (int k = 0; k < nBins_; ++k) {
                    const float m = bandMaskGain(static_cast<float>(k) * binHz);
                    Y[static_cast<size_t>(k)].re = X[static_cast<size_t>(k)].re * m;
                    Y[static_cast<size_t>(k)].im = X[static_cast<size_t>(k)].im * m;
                }
                Y[0].im = 0.0f;
                Y[static_cast<size_t>(nBins_ - 1)].im = 0.0f;
                fft_.inverse(Y.data(), timeBuf_.data());
                overlapAddStretched(ch, uCenter, synLen);
            }
            std::copy(jointMag_.begin(), jointMag_.end(), prevMag_.begin());
            std::copy(phiDom_.begin(), phiDom_.end(), prevPhiDom_.begin());
            std::copy(phiDom_.begin(), phiDom_.end(), psiPrev_.begin());
            std::copy(dtCur_.begin(), dtCur_.end(), dtPrev_.begin());
            prevMaxMag_ = maxMag;
            ++frameCount_;
            return;
        }

        // 4. Prusa & Holighaus Algorithm 1: Real-Time Phase Gradient Heap Integration (RTPGHI)
        if (frameCount_ == 0 || maxMag <= 1.0e-10f) {
            std::copy(phiDom_.begin(), phiDom_.end(), psiCur_.begin());
        } else {
            const float abstol = 1.0e-6f * std::max(maxMag, prevMaxMag_);
            int remaining = 0;
            int peakCurBin = 0;
            float peakCurMag = -1.0f;
            for (int k = 0; k < nBins_; ++k) {
                if (jointMag_[static_cast<size_t>(k)] > abstol) {
                    done_[static_cast<size_t>(k)] = 0u;
                    ++remaining;
                    if (jointMag_[static_cast<size_t>(k)] > peakCurMag) {
                        peakCurMag = jointMag_[static_cast<size_t>(k)];
                        peakCurBin = k;
                    }
                } else {
                    done_[static_cast<size_t>(k)] = 1u;
                    psiCur_[static_cast<size_t>(k)] = phiDom_[static_cast<size_t>(k)];
                }
            }

            if (remaining > 0) {
                int heapSize = 0;
                const bool freshOnset = (prevMaxMag_ < 1.0e-4f * maxMag);
                const bool useSingleDt = (frameCount_ == 1);

                if (freshOnset) {
                    // Anchor fresh onset cleanly from silence at its real peak phase
                    psiCur_[static_cast<size_t>(peakCurBin)] = phiDom_[static_cast<size_t>(peakCurBin)];
                    done_[static_cast<size_t>(peakCurBin)] = 1u;
                    --remaining;
                    heapPush(heapSize, jointMag_[static_cast<size_t>(peakCurBin)], peakCurBin, 1u);
                } else {
                    // Continuing-peak horizontal barrier: pre-anchor continuing tonal spectral peaks
                    // horizontally in time so closely spaced polyphonic chord notes cannot overwrite
                    // one another during vertical heap propagation (transients have prevMag << curMag
                    // so they bypass this barrier and flood vertically via pure PGHI!).
                    for (int k = 1; k < nBins_ - 1; ++k) {
                        if (done_[static_cast<size_t>(k)]) continue;
                        const float mk = jointMag_[static_cast<size_t>(k)];
                        if (mk >= jointMag_[static_cast<size_t>(k - 1)] &&
                            mk >= jointMag_[static_cast<size_t>(k + 1)] &&
                            prevMag_[static_cast<size_t>(k)] > 0.25f * mk) {
                            const float dtAvg = useSingleDt
                                ? dtCur_[static_cast<size_t>(k)]
                                : (0.5f * (dtPrev_[static_cast<size_t>(k)] + dtCur_[static_cast<size_t>(k)]));
                            psiCur_[static_cast<size_t>(k)] = wrapPhase(psiPrev_[static_cast<size_t>(k)] + synHop * dtAvg);
                            done_[static_cast<size_t>(k)] = 1u;
                            --remaining;
                            heapPush(heapSize, mk, k, 1u);
                        }
                    }

                    for (int k = 0; k < nBins_; ++k) {
                        if (!done_[static_cast<size_t>(k)]) {
                            heapPush(heapSize, prevMag_[static_cast<size_t>(k)], k, 0u);
                        }
                    }
                }

                while (remaining > 0 && heapSize > 0) {
                    const HeapItem top = heapPop(heapSize);
                    const int m = top.bin;
                    if (top.isCur == 0u) {
                        if (!done_[static_cast<size_t>(m)]) {
                            const float dtAvg = useSingleDt
                                ? dtCur_[static_cast<size_t>(m)]
                                : (0.5f * (dtPrev_[static_cast<size_t>(m)] + dtCur_[static_cast<size_t>(m)]));
                            psiCur_[static_cast<size_t>(m)] = wrapPhase(psiPrev_[static_cast<size_t>(m)] + synHop * dtAvg);
                            done_[static_cast<size_t>(m)] = 1u;
                            --remaining;
                            heapPush(heapSize, jointMag_[static_cast<size_t>(m)], m, 1u);
                        }
                    } else {
                        // Exact vertical phase difference preserves both impulse group delay and
                        // exact pi-radian window sidelobe sign flips without centered-difference blur.
                        if (m + 1 < nBins_ && !done_[static_cast<size_t>(m + 1)]) {
                            psiCur_[static_cast<size_t>(m + 1)] = wrapPhase(
                                psiCur_[static_cast<size_t>(m)] + (phiDom_[static_cast<size_t>(m + 1)] - phiDom_[static_cast<size_t>(m)]));
                            done_[static_cast<size_t>(m + 1)] = 1u;
                            --remaining;
                            heapPush(heapSize, jointMag_[static_cast<size_t>(m + 1)], m + 1, 1u);
                        }
                        if (m - 1 >= 0 && !done_[static_cast<size_t>(m - 1)]) {
                            psiCur_[static_cast<size_t>(m - 1)] = wrapPhase(
                                psiCur_[static_cast<size_t>(m)] + (phiDom_[static_cast<size_t>(m - 1)] - phiDom_[static_cast<size_t>(m)]));
                            done_[static_cast<size_t>(m - 1)] = 1u;
                            --remaining;
                            heapPush(heapSize, jointMag_[static_cast<size_t>(m - 1)], m - 1, 1u);
                        }
                    }
                }
            }
        }

        // 5. Compute True-Envelope formant gains (pre-resample) & RMS conservation guard
        computeFormantGains(P, formantEnvRatio, formantActive, maxMag, customLifterOrder);

        float rmsScale = 1.0f;
        const bool applyFormant = formantActive && (std::fabs(formantEnvRatio / P - 1.0f) > 0.005f) && (maxMag > 1.0e-7f);
        if (applyFormant) {
            double ePre = 0.0;
            double ePost = 0.0;
            const int aaCutoffBin = (P > 1.005f) ? std::min(nBins_ - 1, static_cast<int>(std::floor(0.465f * static_cast<float>(nFFT_) / P))) : (nBins_ - 1);
            for (int k = 1; k < aaCutoffBin; ++k) {
                const float m2 = jointMag_[static_cast<size_t>(k)] * jointMag_[static_cast<size_t>(k)];
                const float g = formantGain_[static_cast<size_t>(k)];
                ePre += static_cast<double>(m2);
                ePost += static_cast<double>(m2 * g * g);
            }
            if (ePre > 1.0e-10 && ePost > 1.0e-10) {
                rmsScale = clampf(static_cast<float>(std::sqrt(ePre / ePost)), 0.35f, 4.0f);
            }
        }

        // 6. Apply unified stereo-coherent phase rotation, formant gain, crossover mask, and brickwall AA
        const float binOutHz = P * static_cast<float>(sr_) / static_cast<float>(nFFT_);
        const float aaStartBin = (P > 1.005f) ? (0.44f * static_cast<float>(nFFT_) / P) : static_cast<float>(nBins_);
        const float aaEndBin = (P > 1.005f) ? (0.475f * static_cast<float>(nFFT_) / P) : static_cast<float>(nBins_);

        for (int k = 0; k < nBins_; ++k) {
            const float dRot = psiCur_[static_cast<size_t>(k)] - phiDom_[static_cast<size_t>(k)];
            const float rotRe = std::cos(dRot);
            const float rotIm = std::sin(dRot);

            float aaGain = 1.0f;
            if (P > 1.005f && static_cast<float>(k) >= aaStartBin) {
                if (static_cast<float>(k) >= aaEndBin) {
                    aaGain = 0.0f;
                } else {
                    const float u = (static_cast<float>(k) - aaStartBin) / std::max(1.0f, aaEndBin - aaStartBin);
                    aaGain = 0.5f * (1.0f + std::cos(kPiF * u));
                }
            }

            const float totalGain = formantGain_[static_cast<size_t>(k)] * rmsScale * bandMaskGain(static_cast<float>(k) * binOutHz) * aaGain;
            for (int ch = 0; ch < numCh; ++ch) {
                const auto& xk = specIn_[static_cast<size_t>(ch)][static_cast<size_t>(k)];
                auto& yk = specOut_[static_cast<size_t>(ch)][static_cast<size_t>(k)];
                yk.re = (xk.re * rotRe - xk.im * rotIm) * totalGain;
                yk.im = (xk.re * rotIm + xk.im * rotRe) * totalGain;
            }
        }

        for (int ch = 0; ch < numCh; ++ch) {
            auto& Y = specOut_[static_cast<size_t>(ch)];
            Y[0].im = 0.0f;
            Y[static_cast<size_t>(nBins_ - 1)].im = 0.0f;
            fft_.inverse(Y.data(), timeBuf_.data());
            overlapAddStretched(ch, uCenter, synLen);
        }

        std::copy(jointMag_.begin(), jointMag_.end(), prevMag_.begin());
        std::copy(phiDom_.begin(), phiDom_.end(), prevPhiDom_.begin());
        std::copy(psiCur_.begin(), psiCur_.end(), psiPrev_.begin());
        std::copy(dtCur_.begin(), dtCur_.end(), dtPrev_.begin());
        prevMaxMag_ = maxMag;
        ++frameCount_;
    }

    void overlapAddStretched(int ch, double uCenter, double synLen) {
        auto& synR = synRing_[static_cast<size_t>(ch)];
        const double halfSyn = 0.5 * synLen;
        const int64_t uStart = static_cast<int64_t>(std::ceil(uCenter - halfSyn));
        const int64_t uEnd = static_cast<int64_t>(std::floor(uCenter + halfSyn));
        const double invSynLen = 1.0 / synLen;
        const double invNWin = 1.0 / static_cast<double>(nWin_);
        const int fftMask = nFFT_ - 1;

        for (int64_t u = uStart; u <= uEnd; ++u) {
            const double d = static_cast<double>(u) - uCenter;
            const double xi = d * invSynLen + 0.5;
            if (xi <= 1.0e-6 || xi >= 1.0 - 1.0e-6) continue;

            const double s = std::sin(kPi * xi);
            const double s2 = s * s;
            const double s4 = s2 * s2;

            const double aArg = 0.5 + d * invNWin;
            if (aArg <= 1.0e-6 || aArg >= 1.0 - 1.0e-6) continue;
            double waVal = 0.0;
            if (useBlackman_) {
                waVal = 0.42 - 0.5 * std::cos(kTwoPi * aArg) + 0.08 * std::cos(2.0 * kTwoPi * aArg);
            } else {
                const double sa = std::sin(kPi * aArg);
                waVal = sa * sa;
            }
            if (waVal < 1.0e-7) continue;

            const float ws = static_cast<float>((2.0 / 3.0) * s4 / waVal);

            double wrapIdx = d;
            if (wrapIdx < 0.0) wrapIdx += static_cast<double>(nFFT_);
            const int i0 = static_cast<int>(std::floor(wrapIdx));
            const float frac = static_cast<float>(wrapIdx - static_cast<double>(i0));
            const float v0 = timeBuf_[static_cast<size_t>(i0 & fftMask)];
            const float v1 = timeBuf_[static_cast<size_t>((i0 + 1) & fftMask)];
            const float val = v0 + frac * (v1 - v0);

            synR[static_cast<size_t>(u & synMask_)] += val * ws;
        }
    }

    double sr_ = 48000.0;
    int maxCh_ = 2;
    const KaiserSincTable* sincTable_ = nullptr;

    int nWin_ = 1024;
    int halfWin_ = 512;
    int nFFT_ = 2048;
    int nBins_ = 1025;
    int synLenBase_ = 1024;
    int latency_ = 1056;
    bool useBlackman_ = false;
    BandMode bandMode_ = BandMode::Full;
    float xoverLoHz_ = 950.0f;
    float xoverHiHz_ = 1450.0f;

    int inSize_ = 4096;
    int inMask_ = 4095;
    int synSize_ = 8192;
    int synMask_ = 8191;

    RealFFT fft_;
    TrueEnvelopeEstimator trueEnv_;
    std::vector<float> wa_;
    std::vector<float> omegaBin_;

    std::vector<std::vector<float>> inRing_;
    std::vector<std::vector<float>> synRing_;

    std::vector<float> timeBuf_;
    std::vector<std::vector<RealFFT::Complex>> specIn_;
    std::vector<std::vector<RealFFT::Complex>> specOut_;

    std::vector<float> jointMag_;
    std::vector<float> prevMag_;
    std::vector<float> phiDom_;
    std::vector<float> prevPhiDom_;
    std::vector<float> dtCur_;
    std::vector<float> dtPrev_;
    std::vector<float> dfCur_;
    std::vector<float> psiCur_;
    std::vector<float> psiPrev_;
    std::vector<uint8_t> done_;
    std::vector<HeapItem> heap_;

    std::vector<float> envPooled_;
    std::vector<float> envSmoothed_;
    std::vector<float> formantGain_;
    std::vector<float> smoothFormantGain_;
    bool formantGainInit_ = false;

    int64_t inWrite_ = 0;
    double tTarget_ = -1056.0;
    double uRead_ = 0.0;
    double nextFrameU_ = 0.0;
    double nextFrameT_ = -1056.0;
    double prevFrameT_ = -1312.0;
    double prevFrameU_ = -256.0;
    int64_t clearedU_ = -16;
    int64_t frameCount_ = 0;
    float prevMaxMag_ = 0.0f;
};

// -----------------------------------------------------------------------------
// Quality::High — Single-Resolution Stereo-Coherent PVDR-PGHI Core
// Exact latency: 1056 * scale (22.00 ms @ 48 kHz / 23.95 ms @ 44.1 kHz).
// -----------------------------------------------------------------------------
class PGHICore {
public:
    void prepare(double sampleRate, int maxChannels, const KaiserSincTable* sincTable) {
        int scale = 1;
        if (sampleRate > 112000.0) scale = 4;
        else if (sampleRate > 56000.0) scale = 2;

        PGHIBand::Config cfg;
        cfg.nWin = 2048 * scale;
        cfg.nFFT = 2048 * scale;
        cfg.synLenBase = 768 * scale;
        cfg.latencySamples = 1440 * scale; // 1024 + 384 + 32 = 1440 (30.00 ms @ 48 kHz / 32.65 ms @ 44.1 kHz)
        cfg.bandMode = PGHIBand::BandMode::Full;
        band_.prepare(sampleRate, maxChannels, cfg, sincTable);
    }

    void reset() { band_.reset(); }
    int latencySamples() const { return band_.latencySamples(); }

    void processSample(float* ioSample, int numCh, float pitchRatio, float formantEnvRatio, bool formantActive) {
        band_.processSample(ioSample, numCh, pitchRatio, formantEnvRatio, formantActive, 0);
    }

private:
    PGHIBand band_;
};

// -----------------------------------------------------------------------------
// Linear-Phase Pitch-Adaptive True-Envelope Formant EQ (exact 640*scale latency)
// Uses analysis-only 4x-COLA Hann windowing + strictly FIR-windowed zero-phase
// convolution (halfIR = 128*scale -> 257-tap linear-phase FIR, 768 <= 1024 FFT)
// with unwindowed synthesis OLA, eliminating circular wraparound and hop-rate AM.
// -----------------------------------------------------------------------------
class LinearPhaseFormantEQ {
public:
    void prepare(double sampleRate, int maxChannels) {
        sr_ = sampleRate;
        maxCh_ = maxChannels;
        int scale = 1;
        if (sr_ > 112000.0) scale = 4;
        else if (sr_ > 56000.0) scale = 2;

        nWin_ = 512 * scale;
        halfIR_ = 128 * scale; // 257-tap zero-phase FIR: 512 + 257 - 1 = 768 <= 1024 (zero circular aliasing!)
        nFFT_ = 1024 * scale;
        nBins_ = nFFT_ / 2 + 1;
        hop_ = 128 * scale;
        ringSize_ = nextPow2(nWin_ * 4);
        ringMask_ = ringSize_ - 1;

        fft_.prepare(nFFT_);
        trueEnv_.prepare(sr_);

        // Exact 4x-COLA analysis-only periodic Hann window: sum_m wa[n - m*hop] == 1.0 identically!
        // With unwindowed synthesis OLA over full linear convolution support [-halfIR .. nWin+halfIR-1],
        // any time-invariant FIR h[n] produces exact (x * h)[n] with zero hop-rate sidebands.
        wa_.resize(static_cast<size_t>(nWin_));
        for (int n = 0; n < nWin_; ++n) {
            wa_[static_cast<size_t>(n)] = 0.25f * (1.0f - std::cos(kTwoPiF * static_cast<float>(n) / static_cast<float>(nWin_)));
        }

        // Hann window for truncating symmetric zero-phase FIR impulse response to [-halfIR_, +halfIR_]
        irWin_.resize(static_cast<size_t>(halfIR_ + 1));
        for (int k = 0; k <= halfIR_; ++k) {
            irWin_[static_cast<size_t>(k)] = 0.5f * (1.0f + std::cos(kPiF * static_cast<float>(k) / static_cast<float>(halfIR_)));
        }

        inRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(ringSize_), 0.0f));
        refRing_.assign(static_cast<size_t>(ringSize_), 0.0f);
        outRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(ringSize_), 0.0f));

        timeBuf_.assign(static_cast<size_t>(nFFT_), 0.0f);
        irBuf_.assign(static_cast<size_t>(nFFT_), 0.0f);
        specRef_.assign(static_cast<size_t>(nBins_), RealFFT::Complex{0.0f, 0.0f});
        specFir_.assign(static_cast<size_t>(nBins_), RealFFT::Complex{0.0f, 0.0f});
        specSig_.assign(static_cast<size_t>(maxCh_), std::vector<RealFFT::Complex>(static_cast<size_t>(nBins_)));
        refMag_.assign(static_cast<size_t>(nBins_), 0.0f);
        envPooled_.assign(TrueEnvelopeEstimator::kNumBins, 0.0f);
        envSmoothed_.assign(TrueEnvelopeEstimator::kNumBins, 0.0f);
        gain_.assign(static_cast<size_t>(nBins_), 1.0f);
        smoothGain_.assign(static_cast<size_t>(nBins_), 1.0f);

        reset();
    }

    void reset() {
        for (auto& r : inRing_) std::fill(r.begin(), r.end(), 0.0f);
        std::fill(refRing_.begin(), refRing_.end(), 0.0f);
        for (auto& r : outRing_) std::fill(r.begin(), r.end(), 0.0f);
        std::fill(smoothGain_.begin(), smoothGain_.end(), 1.0f);
        smoothRmsScale_ = 1.0f;
        gainInit_ = false;
        inWrite_ = 0;
        outRead_ = 0;
        hopCounter_ = 0;
    }

    int latencySamples() const { return nWin_ + halfIR_; }

    void processSample(float* ioSample, int numCh, float unshiftedMonoRef,
                       float pitchRatio, float formantEnvRatio, bool formantActive, int customLifterOrder) {
        const bool needEQ = formantActive && (std::fabs(formantEnvRatio / pitchRatio - 1.0f) > 0.005f);

        for (int ch = 0; ch < numCh; ++ch) {
            inRing_[static_cast<size_t>(ch)][static_cast<size_t>(inWrite_)] = ioSample[ch];
        }
        refRing_[static_cast<size_t>(inWrite_)] = unshiftedMonoRef;

        if (!needEQ) {
            // Exact 0-CPU-overhead delay pass-through while keeping rings synchronized
            const int rIdx = (inWrite_ - (nWin_ + halfIR_)) & ringMask_;
            for (int ch = 0; ch < numCh; ++ch) {
                ioSample[ch] = inRing_[static_cast<size_t>(ch)][static_cast<size_t>(rIdx)];
                outRing_[static_cast<size_t>(ch)][static_cast<size_t>(outRead_)] = 0.0f;
            }
        } else {
            for (int ch = 0; ch < numCh; ++ch) {
                ioSample[ch] = outRing_[static_cast<size_t>(ch)][static_cast<size_t>(outRead_)];
                outRing_[static_cast<size_t>(ch)][static_cast<size_t>(outRead_)] = 0.0f;
            }
        }

        inWrite_ = (inWrite_ + 1) & ringMask_;
        outRead_ = (outRead_ + 1) & ringMask_;

        if (++hopCounter_ >= hop_) {
            hopCounter_ = 0;
            if (needEQ) {
                processFrame(numCh, pitchRatio, formantEnvRatio, customLifterOrder);
            }
        }
    }

private:
    static float sampleEnvPooled(const std::vector<float>& env, float pos) {
        constexpr float maxIdx = static_cast<float>(TrueEnvelopeEstimator::kNumBins - 1);
        if (pos <= 0.0f) return env[0];
        if (pos >= maxIdx) return env[TrueEnvelopeEstimator::kNumBins - 1];
        const int i0 = static_cast<int>(pos);
        const float frac = pos - static_cast<float>(i0);
        return env[static_cast<size_t>(i0)] * (1.0f - frac) + env[static_cast<size_t>(i0 + 1)] * frac;
    }

    void processFrame(int numCh, float P, float formantEnvRatio, int customLifterOrder) {
        const int base = (inWrite_ - nWin_) & ringMask_;

        // Analyze unshifted reference (zero-padded 2x) for True Envelope
        std::fill(timeBuf_.begin(), timeBuf_.end(), 0.0f);
        for (int n = 0; n < nWin_; ++n) {
            timeBuf_[static_cast<size_t>(n)] = refRing_[static_cast<size_t>((base + n) & ringMask_)] * wa_[static_cast<size_t>(n)];
        }
        fft_.forward(timeBuf_.data(), specRef_.data());

        float maxMag = 0.0f;
        for (int k = 0; k < nBins_; ++k) {
            const float m = std::sqrt(specRef_[static_cast<size_t>(k)].re * specRef_[static_cast<size_t>(k)].re +
                                      specRef_[static_cast<size_t>(k)].im * specRef_[static_cast<size_t>(k)].im);
            refMag_[static_cast<size_t>(k)] = m;
            if (m > maxMag) maxMag = m;
        }

        if (maxMag > 1.0e-7f) {
            const int poolBins = TrueEnvelopeEstimator::kNumBins;
            const float scale = static_cast<float>(nBins_ - 1) / static_cast<float>(poolBins - 1);
            const float floorMag = maxMag * 0.002f;
            for (int b = 0; b < poolBins; ++b) {
                const int k0 = std::max(0, static_cast<int>(std::floor((static_cast<float>(b) - 0.5f) * scale)));
                const int k1 = std::min(nBins_ - 1, static_cast<int>(std::ceil((static_cast<float>(b) + 0.5f) * scale)));
                float mMax = floorMag;
                for (int k = k0; k <= k1; ++k) {
                    if (refMag_[static_cast<size_t>(k)] > mMax) mMax = refMag_[static_cast<size_t>(k)];
                }
                envPooled_[static_cast<size_t>(b)] = std::log(mMax);
            }
            trueEnv_.compute(envPooled_.data(), envSmoothed_.data(), 4, customLifterOrder);

            const float binToPool = static_cast<float>(poolBins - 1) / static_cast<float>(nBins_ - 1);
            const float invF = binToPool / clampf(formantEnvRatio, 0.2f, 5.0f);
            const float invP = binToPool / clampf(P, 0.2f, 5.0f);
            for (int q = 0; q < nBins_; ++q) {
                const float fq = static_cast<float>(q);
                const float dLog = clampf(sampleEnvPooled(envSmoothed_, fq * invF) - sampleEnvPooled(envSmoothed_, fq * invP), -2.0f, 1.8f);
                gain_[static_cast<size_t>(q)] = std::exp(dLog);
            }
        } else {
            std::fill(gain_.begin(), gain_.end(), 1.0f);
        }

        // Forward FFT of pitch-shifted signal channels (2x zero-padded)
        double ePre = 0.0;
        double ePost = 0.0;
        for (int ch = 0; ch < numCh; ++ch) {
            std::fill(timeBuf_.begin(), timeBuf_.end(), 0.0f);
            const auto& ring = inRing_[static_cast<size_t>(ch)];
            for (int n = 0; n < nWin_; ++n) {
                timeBuf_[static_cast<size_t>(n)] = ring[static_cast<size_t>((base + n) & ringMask_)] * wa_[static_cast<size_t>(n)];
            }
            fft_.forward(timeBuf_.data(), specSig_[static_cast<size_t>(ch)].data());
            const auto& Y = specSig_[static_cast<size_t>(ch)];
            for (int q = 1; q < nBins_ - 1; ++q) {
                const float m2 = Y[static_cast<size_t>(q)].re * Y[static_cast<size_t>(q)].re +
                                 Y[static_cast<size_t>(q)].im * Y[static_cast<size_t>(q)].im;
                const float g = gain_[static_cast<size_t>(q)];
                ePre += static_cast<double>(m2);
                ePost += static_cast<double>(m2 * g * g);
            }
        }

        float targetRmsScale = 1.0f;
        if (ePre > 1.0e-10 && ePost > 1.0e-10) {
            targetRmsScale = clampf(static_cast<float>(std::sqrt(ePre / ePost)), 0.35f, 4.0f);
        }

        // Smooth formant gain & RMS guard over ~12 ms (eliminates hop-rate AM sidebands on steady tones)
        if (!gainInit_) {
            for (int q = 0; q < nBins_; ++q) {
                smoothGain_[static_cast<size_t>(q)] = gain_[static_cast<size_t>(q)];
            }
            smoothRmsScale_ = targetRmsScale;
            gainInit_ = true;
        } else {
            constexpr float a = 0.20f;
            for (int q = 0; q < nBins_; ++q) {
                smoothGain_[static_cast<size_t>(q)] += a * (gain_[static_cast<size_t>(q)] - smoothGain_[static_cast<size_t>(q)]);
            }
            smoothRmsScale_ += a * (targetRmsScale - smoothRmsScale_);
        }

        // Build strictly band-limited 257-tap zero-phase FIR filter H_fir(w) supported on [-halfIR_, +halfIR_]
        for (int q = 0; q < nBins_; ++q) {
            specFir_[static_cast<size_t>(q)].re = smoothGain_[static_cast<size_t>(q)] * smoothRmsScale_;
            specFir_[static_cast<size_t>(q)].im = 0.0f;
        }
        fft_.inverse(specFir_.data(), irBuf_.data());
        irBuf_[0] *= irWin_[0];
        for (int k = 1; k <= halfIR_; ++k) {
            const float w = irWin_[static_cast<size_t>(k)];
            irBuf_[static_cast<size_t>(k)] *= w;
            irBuf_[static_cast<size_t>(nFFT_ - k)] *= w;
        }
        for (int k = halfIR_ + 1; k < nFFT_ - halfIR_; ++k) {
            irBuf_[static_cast<size_t>(k)] = 0.0f;
        }
        fft_.forward(irBuf_.data(), specFir_.data());

        // Exact linear convolution via FFT + unwindowed overlap-add over full [-halfIR_, nWin_+halfIR_-1]
        for (int ch = 0; ch < numCh; ++ch) {
            auto& Y = specSig_[static_cast<size_t>(ch)];
            for (int q = 0; q < nBins_; ++q) {
                const float g = specFir_[static_cast<size_t>(q)].re;
                Y[static_cast<size_t>(q)].re *= g;
                Y[static_cast<size_t>(q)].im *= g;
            }
            Y[0].im = 0.0f;
            Y[static_cast<size_t>(nBins_ - 1)].im = 0.0f;
            fft_.inverse(Y.data(), timeBuf_.data());

            auto& outR = outRing_[static_cast<size_t>(ch)];
            // Negative-time FIR tail [-halfIR_ .. -1] stored at timeBuf_[nFFT_-halfIR_ .. nFFT_-1]
            for (int k = 0; k < halfIR_; ++k) {
                outR[static_cast<size_t>((outRead_ + k) & ringMask_)] += timeBuf_[static_cast<size_t>(nFFT_ - halfIR_ + k)];
            }
            // Non-negative linear convolution [0 .. nWin_+halfIR_-1]
            const int posLen = nWin_ + halfIR_;
            for (int n = 0; n < posLen; ++n) {
                outR[static_cast<size_t>((outRead_ + halfIR_ + n) & ringMask_)] += timeBuf_[static_cast<size_t>(n)];
            }
        }
    }

    double sr_ = 48000.0;
    int maxCh_ = 2;
    int nWin_ = 512;
    int halfIR_ = 128;
    int nFFT_ = 1024;
    int nBins_ = 513;
    int hop_ = 128;
    int ringSize_ = 2048;
    int ringMask_ = 2047;

    RealFFT fft_;
    TrueEnvelopeEstimator trueEnv_;
    std::vector<float> wa_;
    std::vector<float> irWin_;
    std::vector<std::vector<float>> inRing_;
    std::vector<float> refRing_;
    std::vector<std::vector<float>> outRing_;
    std::vector<float> timeBuf_;
    std::vector<float> irBuf_;
    std::vector<RealFFT::Complex> specRef_;
    std::vector<RealFFT::Complex> specFir_;
    std::vector<std::vector<RealFFT::Complex>> specSig_;
    std::vector<float> refMag_;
    std::vector<float> envPooled_;
    std::vector<float> envSmoothed_;
    std::vector<float> gain_;
    std::vector<float> smoothGain_;
    float smoothRmsScale_ = 1.0f;
    bool gainInit_ = false;

    int inWrite_ = 0;
    int outRead_ = 0;
    int hopCounter_ = 0;
};

// -----------------------------------------------------------------------------
// Lookahead Monophonic Pitch-Synchronous Resampler (Path 3 of Quality::Ultra)
// Uses bidirectional centered correlation around nominal delay dNom_ = L - L_eq
// and 8-pt Kaiser sinc interpolation + LinearPhaseFormantEQ for exact latency L.
// -----------------------------------------------------------------------------
class LookaheadMonoPSCore {
public:
    void prepare(double sampleRate, int maxChannels, int totalLatency, const KaiserSincTable* sincTable) {
        sr_ = sampleRate;
        maxCh_ = maxChannels;
        sincTable_ = sincTable;

        formantEQ_.prepare(sr_, maxCh_);
        nomDelay_ = static_cast<double>(totalLatency - formantEQ_.latencySamples());
        minDelay_ = std::max(64.0, nomDelay_ - 0.55 * nomDelay_);
        maxDelay_ = nomDelay_ + 0.55 * nomDelay_;

        bufSize_ = nextPow2(std::max(16384, static_cast<int>(std::ceil(0.35 * sr_)) + totalLatency));
        bufMask_ = bufSize_ - 1;

        ring_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(bufSize_), 0.0f));
        monoRing_.assign(static_cast<size_t>(bufSize_), 0.0f);
        aaFilter_.assign(static_cast<size_t>(maxCh_), ButterworthLP4{});

        reset();
    }

    void reset() {
        for (auto& r : ring_) std::fill(r.begin(), r.end(), 0.0f);
        std::fill(monoRing_.begin(), monoRing_.end(), 0.0f);
        for (auto& f : aaFilter_) f.reset();
        formantEQ_.reset();

        writePos_ = 0;
        delayA_ = nomDelay_;
        delayB_ = nomDelay_;
        xfading_ = false;
        xfadePos_ = 0;
        xfadeLen_ = 128;
        xfadeCorr_ = 1.0f;
        aaUpdateCount_ = 0;
        lastAaPitch_ = 1.0f;
    }

    void processSample(float* ioSample, int numCh, float monoRaw, float pitchRatio,
                       float formantEnvRatio, bool formantActive, float periodT0, int customLifterOrder) {
        const float P = clampf(pitchRatio, 0.25f, 4.0f);

        if (P > 1.005f) {
            if (aaUpdateCount_ <= 0 || std::fabs(P - lastAaPitch_) > 0.01f) {
                const double fc = std::min(0.45 * sr_, 0.43 * sr_ / static_cast<double>(P));
                for (int ch = 0; ch < numCh; ++ch) {
                    aaFilter_[static_cast<size_t>(ch)].setCutoff(fc, sr_);
                }
                lastAaPitch_ = P;
                aaUpdateCount_ = 32;
            } else {
                --aaUpdateCount_;
            }
        }

        const int wIdx = static_cast<int>(writePos_ & bufMask_);
        for (int ch = 0; ch < numCh; ++ch) {
            const float s = (P > 1.005f) ? aaFilter_[static_cast<size_t>(ch)].process(ioSample[ch]) : ioSample[ch];
            ring_[static_cast<size_t>(ch)][static_cast<size_t>(wIdx)] = s;
        }
        monoRing_[static_cast<size_t>(wIdx)] = monoRaw;

        const bool isPitchUnity = std::fabs(P - 1.0f) < 1.0e-4f;
        if (!xfading_ && !isPitchUnity && writePos_ > static_cast<int64_t>(nomDelay_)) {
            maybeSpliceCentered(P, periodT0);
        }

        const double maxSafe = static_cast<double>(bufSize_ - 32);
        delayA_ = clampd(delayA_, 16.0, maxSafe);

        float shifted[2] = {0.0f, 0.0f};
        if (isPitchUnity) {
            delayA_ = nomDelay_;
            xfading_ = false;
            for (int ch = 0; ch < numCh; ++ch) {
                shifted[ch] = readSinc(ring_[static_cast<size_t>(ch)], nomDelay_);
            }
        } else if (!xfading_) {
            for (int ch = 0; ch < numCh; ++ch) {
                shifted[ch] = readSinc(ring_[static_cast<size_t>(ch)], delayA_);
            }
        } else {
            delayB_ = clampd(delayB_, 16.0, maxSafe);
            const float u = static_cast<float>(xfadePos_) / static_cast<float>(std::max(1, xfadeLen_));
            const float gB = 0.5f * (1.0f - std::cos(kPiF * u));
            const float gA = 1.0f - gB;
            const float sigma = std::sqrt(std::max(1.0e-8f, gA * gA + gB * gB + 2.0f * xfadeCorr_ * gA * gB));
            const float wA = gA / sigma;
            const float wB = gB / sigma;
            for (int ch = 0; ch < numCh; ++ch) {
                const float sA = readSinc(ring_[static_cast<size_t>(ch)], delayA_);
                const float sB = readSinc(ring_[static_cast<size_t>(ch)], delayB_);
                shifted[ch] = wA * sA + wB * sB;
            }
            if (++xfadePos_ >= xfadeLen_) {
                delayA_ = delayB_;
                xfading_ = false;
            }
        }

        // Time-aligned unshifted reference at nomDelay_ feeds the linear-phase True-Envelope formant EQ
        const int refIdx = static_cast<int>((writePos_ - static_cast<int64_t>(std::llround(nomDelay_))) & bufMask_);
        const float unshiftedRef = (writePos_ >= static_cast<int64_t>(nomDelay_)) ? monoRing_[static_cast<size_t>(refIdx)] : 0.0f;

        for (int ch = 0; ch < numCh; ++ch) {
            ioSample[ch] = shifted[ch];
        }
        formantEQ_.processSample(ioSample, numCh, unshiftedRef, P, formantEnvRatio, formantActive, customLifterOrder);

        const double dStep = 1.0 - static_cast<double>(P);
        delayA_ += dStep;
        if (xfading_) {
            delayB_ += dStep;
        }
        ++writePos_;
    }

private:
    inline float readSinc(const std::vector<float>& buf, double delay) const {
        const double pos = static_cast<double>(writePos_) - delay;
        if (pos < 4.0) return 0.0f;
        return sincTable_->read(buf, bufMask_, pos);
    }

    float centeredCorrelation(int64_t posA, int64_t posB, int halfLen) const {
        float dot = 0.0f;
        float eA = 0.0f;
        float eB = 0.0f;
        // Hann-weighted centered correlation eliminates 2*phi phase-bias sidebands on high-pitched tones
        const float wStep = kPiF / static_cast<float>(std::max(1, halfLen));
        const float cStep = std::cos(wStep);
        const float sStep = std::sin(wStep);
        // j = 0 term (w = 1.0)
        {
            const float a0 = monoRing_[static_cast<size_t>(posA & bufMask_)];
            const float b0 = monoRing_[static_cast<size_t>(posB & bufMask_)];
            dot += a0 * b0;
            eA += a0 * a0;
            eB += b0 * b0;
        }
        float cVal = cStep;
        float sVal = sStep;
        for (int j = 1; j < halfLen; ++j) {
            const float w = 0.5f * (1.0f + cVal);
            const float aP = monoRing_[static_cast<size_t>((posA + j) & bufMask_)];
            const float bP = monoRing_[static_cast<size_t>((posB + j) & bufMask_)];
            const float aM = monoRing_[static_cast<size_t>((posA - j) & bufMask_)];
            const float bM = monoRing_[static_cast<size_t>((posB - j) & bufMask_)];
            dot += w * (aP * bP + aM * bM);
            eA += w * (aP * aP + aM * aM);
            eB += w * (bP * bP + bM * bM);
            const float nextC = cVal * cStep - sVal * sStep;
            sVal = cVal * sStep + sVal * cStep;
            cVal = nextC;
        }
        return dot / (std::sqrt(eA * eB) + 1.0e-12f);
    }

    void maybeSpliceCentered(float P, float T0) {
        const float safeT0 = clampf(T0, 16.0f, static_cast<float>(sr_ / 42.0));
        const int xfade = static_cast<int>(clampf(0.65f * safeT0, static_cast<float>(0.0015 * sr_), static_cast<float>(0.008 * sr_)));
        const double rate = std::fabs(static_cast<double>(P - 1.0f));
        const double minRunway = (1.5 * static_cast<double>(xfade) + 20.0) * rate;
        const int m = std::max(1, static_cast<int>(std::ceil(minRunway / static_cast<double>(safeT0))));
        const double nomJump = static_cast<double>(m) * static_cast<double>(safeT0);

        const bool triggerUp = (P > 1.0f) && (delayA_ <= std::max(minDelay_ + static_cast<double>(xfade) * rate, nomDelay_ - 0.45 * nomJump));
        const bool triggerDown = (P < 1.0f) && (delayA_ >= std::min(maxDelay_, nomDelay_ + 0.45 * nomJump));
        if (!triggerUp && !triggerDown) return;

        const int t0Int = std::max(16, static_cast<int>(std::lround(safeT0)));
        const int kHalf = std::max(1, static_cast<int>(std::ceil(48.0f / static_cast<float>(t0Int))));
        const int searchRad = std::min(24, std::max(6, static_cast<int>(0.14f * safeT0)));
        const int halfCorr = std::min(128, std::max(t0Int, kHalf * t0Int));
        const int64_t posA = static_cast<int64_t>(std::llround(static_cast<double>(writePos_) - delayA_));
        const int center = static_cast<int>(std::lround(nomJump));
        const int lo = std::max(16, center - searchRad);
        int hi = center + searchRad;

        if (triggerDown) {
            const int maxFwd = static_cast<int>(std::floor(delayA_ - static_cast<double>(halfCorr) - 20.0));
            hi = std::min(hi, maxFwd);
        }
        if (hi <= lo) return;

        int bestLag = center;
        float bestC = -2.0f;
        for (int d = lo; d <= hi; ++d) {
            const int64_t posB = triggerUp ? (posA - d) : (posA + d);
            const float c = centeredCorrelation(posA, posB, halfCorr);
            if (c > bestC) {
                bestC = c;
                bestLag = d;
            }
        }

        double refined = static_cast<double>(bestLag);
        if (bestLag > lo && bestLag < hi) {
            const float cM = centeredCorrelation(posA, triggerUp ? (posA - (bestLag - 1)) : (posA + (bestLag - 1)), halfCorr);
            const float cP = centeredCorrelation(posA, triggerUp ? (posA - (bestLag + 1)) : (posA + (bestLag + 1)), halfCorr);
            refined += static_cast<double>(parabolicPeakOffset(cM, bestC, cP));
        }

        delayB_ = triggerUp ? (delayA_ + refined) : std::max(16.0, delayA_ - refined);
        xfadeLen_ = std::max(16, xfade);
        xfadePos_ = 0;
        xfadeCorr_ = clampf(bestC, 0.0f, 1.0f);
        xfading_ = true;
    }

    double sr_ = 48000.0;
    int maxCh_ = 2;
    const KaiserSincTable* sincTable_ = nullptr;
    LinearPhaseFormantEQ formantEQ_;

    double nomDelay_ = 1056.0;
    double minDelay_ = 480.0;
    double maxDelay_ = 1600.0;
    int bufSize_ = 16384;
    int bufMask_ = 16383;

    std::vector<std::vector<float>> ring_;
    std::vector<float> monoRing_;
    std::vector<ButterworthLP4> aaFilter_;

    int64_t writePos_ = 0;
    double delayA_ = 1056.0;
    double delayB_ = 1056.0;
    bool xfading_ = false;
    int xfadePos_ = 0;
    int xfadeLen_ = 128;
    float xfadeCorr_ = 1.0f;
    int aaUpdateCount_ = 0;
    float lastAaPitch_ = 1.0f;
};

// -----------------------------------------------------------------------------
// Quality::Ultra (Default) — Original 3-Path Signal-Adaptive Multi-Res Hybrid
//   Path 1: Causal Multi-Scale Transient Separator -> Unshifted Exact-Latency Pass-Through
//   Path 2: Dual-Resolution PVDR-PGHI (Low 2048/4096 + High 512/1024, aligned)
//   Path 3: Monophonic Confidence-Gated Lookahead PS-WSOLA + Linear-Phase Formant EQ
// Exact latency: 1568 * scale (32.67 ms @ 48 kHz / 35.56 ms @ 44.1 kHz).
// -----------------------------------------------------------------------------
class UltraHybridCore {
public:
    void prepare(double sampleRate, int maxChannels, const KaiserSincTable* sincTable) {
        sr_ = sampleRate;
        maxCh_ = maxChannels;

        int scale = 1;
        if (sr_ > 112000.0) scale = 4;
        else if (sr_ > 56000.0) scale = 2;

        latency_ = 1824 * scale; // 1280 + 512 + 32 = 1824 (38.00 ms @ 48 kHz / 41.36 ms @ 44.1 kHz, < RB3 2048!)

        // Path 2a: Low-band PGHI (2560 symmetric Blackman -58 dB sidelobes / 4096 FFT, centered 1024 synthesis)
        PGHIBand::Config lowCfg;
        lowCfg.nWin = 2560 * scale;
        lowCfg.nFFT = 4096 * scale;
        lowCfg.synLenBase = 1024 * scale;
        lowCfg.latencySamples = latency_;
        lowCfg.bandMode = PGHIBand::BandMode::Low;
        lowCfg.xoverLoHz = 2200.0f;
        lowCfg.xoverHiHz = 2900.0f;
        lowBand_.prepare(sr_, maxCh_, lowCfg, sincTable);

        // Path 2b: High-band PGHI (512 symmetric Hann / 1024 2x-padded FFT, exact-aligned to latency_)
        PGHIBand::Config highCfg;
        highCfg.nWin = 512 * scale;
        highCfg.nFFT = 1024 * scale;
        highCfg.synLenBase = 512 * scale;
        highCfg.latencySamples = latency_;
        highCfg.bandMode = PGHIBand::BandMode::High;
        highCfg.xoverLoHz = 2200.0f;
        highCfg.xoverHiHz = 2900.0f;
        highBand_.prepare(sr_, maxCh_, highCfg, sincTable);

        // Path 3: Lookahead Monophonic Pitch-Synchronous Resampler + Linear-Phase Formant EQ
        monoPS_.prepare(sr_, maxCh_, latency_, sincTable);

        // Shared causal pitch tracker for monophonic gate & pitch-adaptive True Envelope
        pitchRingSize_ = nextPow2(std::max(4096, static_cast<int>(std::ceil(0.12 * sr_))));
        pitchRingMask_ = pitchRingSize_ - 1;
        pitchRing_.assign(static_cast<size_t>(pitchRingSize_), 0.0f);
        pitchTracker_.prepare(sr_);

        // Path 1: Transient unshifted delay ring (exact latency_) + raw identity delay ring
        trDelaySize_ = nextPow2(latency_ + 32);
        trDelayMask_ = trDelaySize_ - 1;
        trDelayRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(trDelaySize_), 0.0f));
        rawDelayRing_.assign(static_cast<size_t>(maxCh_), std::vector<float>(static_cast<size_t>(trDelaySize_), 0.0f));

        // Transient separator time constants
        fastCoeff_ = static_cast<float>(std::exp(-1.0 / (0.00025 * sr_)));
        slowCoeff_ = static_cast<float>(std::exp(-1.0 / (0.012 * sr_)));
        trAtkCoeff_ = static_cast<float>(std::exp(-1.0 / (0.00010 * sr_)));
        trRelCoeff_ = static_cast<float>(std::exp(-1.0 / (0.0035 * sr_)));
        trHoldSamples_ = std::max(16, static_cast<int>(std::lround(0.0015 * sr_)));

        // Monophonic gate smoothers (~25 ms blend slew, ~16 ms hold requirement)
        monoSlewRate_ = static_cast<float>(1.0 / (0.025 * sr_));
        monoConfirmNeeded_ = std::max(64, static_cast<int>(std::lround(0.016 * sr_)));
        defaultLifterOrder_ = std::max(40, std::min(120, static_cast<int>(std::lround(sr_ / 520.0))));

        reset();
    }

    void reset() {
        lowBand_.reset();
        highBand_.reset();
        monoPS_.reset();
        pitchTracker_.reset();
        std::fill(pitchRing_.begin(), pitchRing_.end(), 0.0f);
        for (auto& r : trDelayRing_) std::fill(r.begin(), r.end(), 0.0f);
        for (auto& r : rawDelayRing_) std::fill(r.begin(), r.end(), 0.0f);

        pitchWrite_ = 0;
        trWrite_ = 0;
        prevMono1_ = 0.0f;
        prevMono2_ = 0.0f;
        fastEnv_ = 0.0f;
        slowEnv_ = 1.0e-5f;
        trMask_ = 0.0f;
        trHold_ = 0;
        monoConfirmCount_ = 0;
        monoBlend_ = 0.0f;
        f0CheckCount_ = 0;
        f0EnergyRatio_ = 0.0f;
    }

    int latencySamples() const { return latency_; }

    void processSample(float* ioSample, int numCh, float pitchRatio, float formantEnvRatio, bool formantActive) {
        const float P = clampf(pitchRatio, 0.25f, 4.0f);
        const bool isIdentity = (std::fabs(P - 1.0f) < 1.0e-5f) &&
                                (!formantActive || std::fabs(formantEnvRatio - 1.0f) < 1.0e-4f);

        // Stereo-linked mono sum for transient & pitch analysis
        float monoRaw = ioSample[0];
        if (numCh > 1) {
            monoRaw = 0.5f * (ioSample[0] + ioSample[1]);
            if (std::fabs(monoRaw) < 0.1f * std::fabs(ioSample[0] - ioSample[1])) {
                monoRaw = 0.5f * (ioSample[0] - ioSample[1]);
            }
        }

        // Store raw input for bit-clean identity bypass
        for (int ch = 0; ch < numCh; ++ch) {
            rawDelayRing_[static_cast<size_t>(ch)][static_cast<size_t>(trWrite_)] = ioSample[ch];
        }

        // 1. Causal Multi-Scale Transient Separator (envelope spike + 2nd-difference broadband sharpness)
        const float absM = std::fabs(monoRaw);
        const float d2 = std::fabs(monoRaw - 2.0f * prevMono1_ + prevMono2_);
        prevMono2_ = prevMono1_;
        prevMono1_ = monoRaw;

        fastEnv_ = flushDenormal(fastCoeff_ * fastEnv_ + (1.0f - fastCoeff_) * absM);
        slowEnv_ = flushDenormal(slowCoeff_ * slowEnv_ + (1.0f - slowCoeff_) * absM);

        const float sharpness = d2 / (fastEnv_ + 1.0e-5f);
        const bool isSharpTransient = (fastEnv_ > 3.5f * (slowEnv_ + 1.0e-4f)) &&
                                      (fastEnv_ > 2.0e-3f) &&
                                      (sharpness > 0.14f);
        if (isSharpTransient) {
            trHold_ = trHoldSamples_;
            trMask_ = 1.0f; // Instant attack capture so single-sample impulses pass 100% un-smeared
        } else if (trHold_ > 0) {
            --trHold_;
        }

        const float targetTr = (trHold_ > 0) ? 1.0f : 0.0f;
        if (!isSharpTransient) {
            const float trCoeff = (targetTr > trMask_) ? trAtkCoeff_ : trRelCoeff_;
            trMask_ = flushDenormal(trCoeff * trMask_ + (1.0f - trCoeff) * targetTr);
        }
        if (trMask_ < 1.0e-5f) trMask_ = 0.0f;

        // Complementary split: x_tr + x_tonal == x exactly
        float tonalLow[8]{};
        float tonalHigh[8]{};
        float tonalMono[8]{};
        const float tonalWeight = 1.0f - trMask_;
        for (int ch = 0; ch < numCh; ++ch) {
            trDelayRing_[static_cast<size_t>(ch)][static_cast<size_t>(trWrite_)] = ioSample[ch] * trMask_;
            const float tVal = ioSample[ch] * tonalWeight;
            tonalLow[ch] = tVal;
            tonalHigh[ch] = tVal;
            tonalMono[ch] = tVal;
        }

        // Update causal pitch tracker on tonal component
        const float monoTonal = monoRaw * tonalWeight;
        pitchRing_[static_cast<size_t>(pitchWrite_ & pitchRingMask_)] = monoTonal;
        pitchTracker_.pushSample(monoTonal, pitchRing_.data(), pitchRingMask_, pitchWrite_);
        ++pitchWrite_;

        const float conf = pitchTracker_.confidence();
        const float T0 = pitchTracker_.periodSamples();

        // Fundamental-presence check (updated every 128 samples): distinguishes true monophonic
        // tones/voice (which have real energy at f0 = sr / T0) from polyphonic chords whose beat
        // period equals a missing fundamental (e.g., C4-E4-G4 major triad -> missing 65.4 Hz f0!).
        if (++f0CheckCount_ >= 128) {
            f0CheckCount_ = 0;
            if (conf > 0.80f && T0 >= 16.0f && T0 <= static_cast<float>(sr_ / 42.0) && pitchWrite_ > 2048) {
                const int winLen = std::min(1024, std::max(128, static_cast<int>(std::lround(2.0f * T0))));
                const double w0 = kTwoPi / static_cast<double>(T0);
                double re = 0.0, im = 0.0, eTot = 0.0;
                const double cStep = std::cos(w0);
                const double sStep = std::sin(w0);
                double cVal = 1.0, sVal = 0.0;
                for (int j = 0; j < winLen; ++j) {
                    const float x = pitchRing_[static_cast<size_t>((pitchWrite_ - 1 - j) & pitchRingMask_)];
                    re += static_cast<double>(x) * cVal;
                    im += static_cast<double>(x) * sVal;
                    eTot += static_cast<double>(x) * static_cast<double>(x);
                    const double nextC = cVal * cStep - sVal * sStep;
                    sVal = cVal * sStep + sVal * cStep;
                    cVal = nextC;
                }
                const double f0Power = (2.0 / static_cast<double>(winLen)) * (re * re + im * im);
                f0EnergyRatio_ = (eTot > 1.0e-10) ? static_cast<float>(f0Power / eTot) : 0.0f;
            } else {
                f0EnergyRatio_ = 0.0f;
            }
        }

        // Sustained high periodicity + genuine fundamental energy -> monophonic harmonic confidence gate
        if (conf > 0.86f && f0EnergyRatio_ > 0.06f && slowEnv_ > 1.0e-4f && trMask_ < 0.05f) {
            if (monoConfirmCount_ < monoConfirmNeeded_) ++monoConfirmCount_;
        } else if (conf < 0.72f || f0EnergyRatio_ < 0.03f || trMask_ > 0.25f) {
            monoConfirmCount_ = std::max(0, monoConfirmCount_ - 4);
        }
        const float targetMono = (monoConfirmCount_ >= monoConfirmNeeded_) ? 1.0f : 0.0f;
        if (monoBlend_ < targetMono) {
            monoBlend_ = std::min(targetMono, monoBlend_ + monoSlewRate_);
        } else if (monoBlend_ > targetMono) {
            monoBlend_ = std::max(targetMono, monoBlend_ - monoSlewRate_);
        }

        // Pitch-adaptive True-Envelope cepstral lifter order (WORLD/True-Envelope hybrid)
        int adaptiveLifter = 0;
        if (conf > 0.70f && T0 > 18.0f) {
            const int pitchOrd = static_cast<int>(std::lround(0.75f * T0));
            if (pitchOrd < defaultLifterOrder_) {
                adaptiveLifter = std::max(14, pitchOrd);
            }
        }

        // 2. Run synchronized paths (exact latency_ samples each)
        lowBand_.processSample(tonalLow, numCh, P, formantEnvRatio, formantActive, adaptiveLifter);
        highBand_.processSample(tonalHigh, numCh, P, formantEnvRatio, formantActive, adaptiveLifter);
        monoPS_.processSample(tonalMono, numCh, monoTonal, P, formantEnvRatio, formantActive, T0, adaptiveLifter);

        // 3. Recombine at exact latency_ sample alignment
        const int rIdx = (trWrite_ - latency_) & trDelayMask_;
        trWrite_ = (trWrite_ + 1) & trDelayMask_;

        if (isIdentity) {
            for (int ch = 0; ch < numCh; ++ch) {
                ioSample[ch] = rawDelayRing_[static_cast<size_t>(ch)][static_cast<size_t>(rIdx)];
            }
            return;
        }

        // Constant-power crossfade between Dual-Res PGHI (polyphonic) and Lookahead PS-WSOLA (monophonic)
        const float wMono = std::sin(0.5f * kPiF * monoBlend_);
        const float wPoly = std::cos(0.5f * kPiF * monoBlend_);

        for (int ch = 0; ch < numCh; ++ch) {
            const float polyVal = tonalLow[ch] + tonalHigh[ch];
            const float trVal = trDelayRing_[static_cast<size_t>(ch)][static_cast<size_t>(rIdx)];
            ioSample[ch] = (wPoly * polyVal + wMono * tonalMono[ch]) + trVal;
        }
    }

private:
    double sr_ = 48000.0;
    int maxCh_ = 2;
    int latency_ = 1568;

    PGHIBand lowBand_;
    PGHIBand highBand_;
    LookaheadMonoPSCore monoPS_;

    int pitchRingSize_ = 8192;
    int pitchRingMask_ = 8191;
    int64_t pitchWrite_ = 0;
    std::vector<float> pitchRing_;
    CausalPitchTracker pitchTracker_;

    int trDelaySize_ = 2048;
    int trDelayMask_ = 2047;
    int trWrite_ = 0;
    std::vector<std::vector<float>> trDelayRing_;
    std::vector<std::vector<float>> rawDelayRing_;

    float fastCoeff_ = 0.9f;
    float slowCoeff_ = 0.998f;
    float trAtkCoeff_ = 0.8f;
    float trRelCoeff_ = 0.994f;
    int trHoldSamples_ = 72;
    float prevMono1_ = 0.0f;
    float prevMono2_ = 0.0f;
    float fastEnv_ = 0.0f;
    float slowEnv_ = 1.0e-5f;
    float trMask_ = 0.0f;
    int trHold_ = 0;

    float monoSlewRate_ = 0.001f;
    int monoConfirmNeeded_ = 768;
    int monoConfirmCount_ = 0;
    float monoBlend_ = 0.0f;
    int f0CheckCount_ = 0;
    float f0EnergyRatio_ = 0.0f;
    int defaultLifterOrder_ = 92;
};

} // namespace

// -----------------------------------------------------------------------------
// PitchEngine::Impl
// -----------------------------------------------------------------------------
struct PitchEngine::Impl {
    double sr = 48000.0;
    int maxBlock = 512;
    int maxCh = 2;
    bool prepared = false;

    Parameters params{};
    Quality activeQuality = Quality::Ultra;

    KaiserSincTable sincTable;
    ZeroLatencyCore lowCore;   // Quality::Low (0 samples)
    HQCore medCore;            // Quality::Medium (432*scale samples)
    PGHICore highCore;         // Quality::High (1056*scale samples)
    UltraHybridCore ultraCore; // Quality::Ultra (1568*scale samples, default)

    // Dry delay compensation ring buffer (aligned up to ultraCore.latencySamples())
    int dryDelaySize = 4096;
    int dryDelayMask = 4095;
    int dryWrite = 0;
    std::vector<std::vector<float>> dryRing;

    // Parameter smoothers (one-pole exponential, ~10 ms tau)
    float smoothAlpha = 0.0017f;
    float curPitchSemi = 0.0f;
    float curFormantSemi = 0.0f;
    float curMix = 1.0f;
    float curOutGain = 1.0f;
    float cachedPitchSemi = 0.0f;
    float cachedPitchRatio = 1.0f;
    float cachedFormantSemi = 0.0f;
    float cachedFormantShiftRatio = 1.0f;
    bool smoothInitialized = false;

    std::vector<float> scratchSample;

    void prepare(double sampleRate, int maxBlockSize, int maxChannels) {
        sr = (sampleRate > 8000.0) ? sampleRate : 48000.0;
        maxBlock = std::max(1, maxBlockSize);
        maxCh = std::max(1, std::min(8, maxChannels));

        sincTable.prepare(6.5);
        lowCore.prepare(sr, maxCh);
        medCore.prepare(sr, maxCh);
        highCore.prepare(sr, maxCh, &sincTable);
        ultraCore.prepare(sr, maxCh, &sincTable);

        const int maxLat = std::max(ultraCore.latencySamples(),
                           std::max(highCore.latencySamples(), medCore.latencySamples()));
        dryDelaySize = nextPow2(maxLat + 32);
        dryDelayMask = dryDelaySize - 1;
        dryRing.assign(static_cast<size_t>(maxCh), std::vector<float>(static_cast<size_t>(dryDelaySize), 0.0f));
        scratchSample.assign(static_cast<size_t>(maxCh), 0.0f);

        smoothAlpha = static_cast<float>(1.0 - std::exp(-1.0 / (0.010 * sr)));
        prepared = true;
        reset();
    }

    void reset() {
        lowCore.reset();
        medCore.reset();
        highCore.reset();
        ultraCore.reset();
        for (auto& r : dryRing) std::fill(r.begin(), r.end(), 0.0f);
        dryWrite = 0;
        activeQuality = params.quality;
        smoothInitialized = false;
    }

    int latencyFor(Quality q) const {
        if (!prepared) return 0;
        switch (q) {
            case Quality::Low:    return 0;
            case Quality::Medium: return medCore.latencySamples();
            case Quality::High:   return highCore.latencySamples();
            case Quality::Ultra:  return ultraCore.latencySamples();
        }
        return ultraCore.latencySamples();
    }

    int reportedLatency() const {
        return latencyFor(params.quality);
    }

    void process(float** io, int numCh, int n) {
        if (!prepared || io == nullptr || numCh <= 0 || n <= 0) {
            return;
        }

        ScopedDenormalFlush denormalGuard;

        const int chCount = std::min(numCh, maxCh);
        if (params.quality != activeQuality) {
            activeQuality = params.quality;
            switch (activeQuality) {
                case Quality::Low:    lowCore.reset(); break;
                case Quality::Medium: medCore.reset(); break;
                case Quality::High:   highCore.reset(); break;
                case Quality::Ultra:  ultraCore.reset(); break;
            }
            for (auto& r : dryRing) std::fill(r.begin(), r.end(), 0.0f);
            dryWrite = 0;
        }

        const int clampedSemis = std::max(-24, std::min(24, params.semitones));
        const float clampedCents = clampf(params.cents, -50.0f, 50.0f);
        const float targetPitchSemi = clampf(static_cast<float>(clampedSemis) + clampedCents * 0.01f, -24.0f, 24.0f);
        const float targetFormantSemi = clampf(params.formantShiftSemitones, -24.0f, 24.0f);
        const float targetMix = clampf(params.mix, 0.0f, 1.0f);
        const float targetOutGain = std::pow(10.0f, clampf(params.outputGainDb, -24.0f, 12.0f) * 0.05f);

        if (!smoothInitialized) {
            curPitchSemi = targetPitchSemi;
            curFormantSemi = targetFormantSemi;
            curMix = targetMix;
            curOutGain = targetOutGain;
            cachedPitchSemi = curPitchSemi;
            cachedPitchRatio = std::pow(2.0f, curPitchSemi * (1.0f / 12.0f));
            cachedFormantSemi = curFormantSemi;
            cachedFormantShiftRatio = std::pow(2.0f, curFormantSemi * (1.0f / 12.0f));
            smoothInitialized = true;
        }

        const int dryDelaySamples = latencyFor(activeQuality);
        const bool formantFollow = (params.formantMode == FormantMode::Follow);
        float* wetSample = scratchSample.data();

        for (int i = 0; i < n; ++i) {
            if (std::fabs(targetPitchSemi - curPitchSemi) > 1.0e-6f) {
                curPitchSemi += smoothAlpha * (targetPitchSemi - curPitchSemi);
            } else {
                curPitchSemi = targetPitchSemi;
            }
            if (std::fabs(targetFormantSemi - curFormantSemi) > 1.0e-6f) {
                curFormantSemi += smoothAlpha * (targetFormantSemi - curFormantSemi);
            } else {
                curFormantSemi = targetFormantSemi;
            }
            curMix += smoothAlpha * (targetMix - curMix);
            curOutGain += smoothAlpha * (targetOutGain - curOutGain);

            if (curPitchSemi != cachedPitchSemi) {
                cachedPitchSemi = curPitchSemi;
                cachedPitchRatio = std::pow(2.0f, curPitchSemi * (1.0f / 12.0f));
            }
            if (curFormantSemi != cachedFormantSemi) {
                cachedFormantSemi = curFormantSemi;
                cachedFormantShiftRatio = std::pow(2.0f, curFormantSemi * (1.0f / 12.0f));
            }

            const float pitchRatio = cachedPitchRatio;
            const float formantShiftRatio = cachedFormantShiftRatio;
            const float formantEnvRatio = formantFollow ? formantShiftRatio : (pitchRatio * formantShiftRatio);
            const bool formantActive = formantFollow || (std::fabs(curFormantSemi) > 0.01f);

            for (int ch = 0; ch < chCount; ++ch) {
                const float x = io[ch][i];
                dryRing[static_cast<size_t>(ch)][static_cast<size_t>(dryWrite)] = x;
                wetSample[ch] = x;
            }

            switch (activeQuality) {
                case Quality::Low:
                    lowCore.processSample(wetSample, chCount, pitchRatio, formantEnvRatio, formantActive);
                    break;
                case Quality::Medium:
                    medCore.processSample(wetSample, chCount, pitchRatio, formantEnvRatio, formantActive);
                    break;
                case Quality::High:
                    highCore.processSample(wetSample, chCount, pitchRatio, formantEnvRatio, formantActive);
                    break;
                case Quality::Ultra:
                    ultraCore.processSample(wetSample, chCount, pitchRatio, formantEnvRatio, formantActive);
                    break;
            }

            const int dryRead = (dryWrite - dryDelaySamples) & dryDelayMask;
            dryWrite = (dryWrite + 1) & dryDelayMask;

            const float dryMix = 1.0f - curMix;
            for (int ch = 0; ch < chCount; ++ch) {
                const float dryDelayed = dryRing[static_cast<size_t>(ch)][static_cast<size_t>(dryRead)];
                io[ch][i] = (dryMix * dryDelayed + curMix * wetSample[ch]) * curOutGain;
            }
        }
    }
};

// -----------------------------------------------------------------------------
// PitchEngine Public API Forwarding
// -----------------------------------------------------------------------------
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

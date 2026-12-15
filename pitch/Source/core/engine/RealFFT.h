#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#if defined(_MSC_VER)
#define PITCH_RESTRICT __restrict
#elif defined(__GNUC__) || defined(__clang__)
#define PITCH_RESTRICT __restrict__
#else
#define PITCH_RESTRICT
#endif

namespace pitch {

// Portable, zero-allocation (after prepare) split-complex (SoA) radix-2 Real FFT.
// Uses the half-size complex FFT pack/unpack algorithm with fused radix-4/len-8
// first passes and contiguous SoA butterflies for clean SIMD auto-vectorization.
class RealFFT {
public:
    struct Complex {
        float re;
        float im;
    };

    RealFFT() = default;

    void prepare(int fftSize) {
        n_ = fftSize;
        half_ = fftSize / 2;
        log2Half_ = 0;
        for (int t = half_; t > 1; t >>= 1) {
            ++log2Half_;
        }

        bitrev_.resize(static_cast<size_t>(half_));
        for (int i = 0; i < half_; ++i) {
            int rev = 0;
            int x = i;
            for (int b = 0; b < log2Half_; ++b) {
                rev = (rev << 1) | (x & 1);
                x >>= 1;
            }
            bitrev_[static_cast<size_t>(i)] = rev;
        }

        // Contiguous SoA twiddles per stage: stage length 2*h uses [h, 2*h).
        const double kTwoPi = 6.283185307179586476925286766559;
        twRe_.resize(static_cast<size_t>(half_));
        twIm_.resize(static_cast<size_t>(half_));
        for (int h = 1; h < half_; h <<= 1) {
            for (int j = 0; j < h; ++j) {
                const double angle = -kTwoPi * j / (2 * h);
                twRe_[static_cast<size_t>(h + j)] = static_cast<float>(std::cos(angle));
                twIm_[static_cast<size_t>(h + j)] = static_cast<float>(std::sin(angle));
            }
        }

        // Twiddles for real unpack/pack: exp(-j * 2*pi*k / N) for k = 0..half_/2
        rTwiddleRe_.resize(static_cast<size_t>(half_ / 2 + 1));
        rTwiddleIm_.resize(static_cast<size_t>(half_ / 2 + 1));
        for (int k = 0; k <= half_ / 2; ++k) {
            const double ang = -kTwoPi * static_cast<double>(k) / static_cast<double>(n_);
            rTwiddleRe_[static_cast<size_t>(k)] = static_cast<float>(std::cos(ang));
            rTwiddleIm_[static_cast<size_t>(k)] = static_cast<float>(std::sin(ang));
        }

        re_.resize(static_cast<size_t>(half_));
        im_.resize(static_cast<size_t>(half_));
    }

    int size() const { return n_; }
    int numBins() const { return half_ + 1; }

    // Forward real FFT: input[0..N-1] -> output[0..N/2] (unnormalized, standard DFT)
    void forward(const float* PITCH_RESTRICT input, Complex* PITCH_RESTRICT output) const {
        float* PITCH_RESTRICT re = re_.data();
        float* PITCH_RESTRICT im = im_.data();
        const int* PITCH_RESTRICT br = bitrev_.data();

        if (half_ >= 4) {
            // Fused bit-reversal gather + len=2 and len=4 stages (zero twiddle multiplies).
            for (int i = 0; i < half_; i += 4) {
                const int j0 = br[i], j1 = br[i + 1], j2 = br[i + 2], j3 = br[i + 3];
                const float x0r = input[2 * j0], x0i = input[2 * j0 + 1];
                const float x1r = input[2 * j1], x1i = input[2 * j1 + 1];
                const float x2r = input[2 * j2], x2i = input[2 * j2 + 1];
                const float x3r = input[2 * j3], x3i = input[2 * j3 + 1];

                const float a0r = x0r + x1r, a0i = x0i + x1i;
                const float a1r = x0r - x1r, a1i = x0i - x1i;
                const float a2r = x2r + x3r, a2i = x2i + x3i;
                const float a3r = x2r - x3r, a3i = x2i - x3i;

                re[i]     = a0r + a2r; im[i]     = a0i + a2i;
                re[i + 1] = a1r + a3i; im[i + 1] = a1i - a3r;
                re[i + 2] = a0r - a2r; im[i + 2] = a0i - a2i;
                re[i + 3] = a1r - a3i; im[i + 3] = a1i + a3r;
            }
            fftComplexCore<false>(re, im);
        } else {
            for (int i = 0; i < half_; ++i) {
                const int j = br[i];
                re[j] = input[2 * i];
                im[j] = input[2 * i + 1];
            }
            if (half_ == 2) {
                const float uRe = re[0], uIm = im[0], vRe = re[1], vIm = im[1];
                re[0] = uRe + vRe; im[0] = uIm + vIm;
                re[1] = uRe - vRe; im[1] = uIm - vIm;
            }
        }

        output[0].re = re[0] + im[0];
        output[0].im = 0.0f;
        output[half_].re = re[0] - im[0];
        output[half_].im = 0.0f;

        const int quarter = half_ >> 1;
        const float* PITCH_RESTRICT wr = rTwiddleRe_.data();
        const float* PITCH_RESTRICT wi = rTwiddleIm_.data();
        for (int k = 1; k < quarter; ++k) {
            const int mk = half_ - k;
            const float aRe = re[k],  aIm = im[k];
            const float bRe = re[mk], bIm = im[mk];

            const float eRe = 0.5f * (aRe + bRe);
            const float eIm = 0.5f * (aIm - bIm);
            const float oRe = 0.5f * (aIm + bIm);
            const float oIm = -0.5f * (aRe - bRe);

            const float wRe = wr[k];
            const float wIm = wi[k];

            const float tRe = wRe * oRe - wIm * oIm;
            const float tIm = wRe * oIm + wIm * oRe;

            output[k].re = eRe + tRe;
            output[k].im = eIm + tIm;
            output[mk].re = eRe - tRe;
            output[mk].im = tIm - eIm;
        }

        if (quarter > 0) {
            output[quarter].re = re[quarter];
            output[quarter].im = -im[quarter];
        }
    }

    // Inverse real FFT: input[0..N/2] -> output[0..N-1] (normalized by 1/N)
    void inverse(const Complex* PITCH_RESTRICT input, float* PITCH_RESTRICT output) const {
        float* PITCH_RESTRICT re = re_.data();
        float* PITCH_RESTRICT im = im_.data();
        const int* PITCH_RESTRICT br = bitrev_.data();

        re[0] = 0.5f * (input[0].re + input[half_].re);
        im[0] = 0.5f * (input[0].re - input[half_].re);

        const int quarter = half_ >> 1;
        const float* PITCH_RESTRICT wr = rTwiddleRe_.data();
        const float* PITCH_RESTRICT wi = rTwiddleIm_.data();
        for (int k = 1; k < quarter; ++k) {
            const int mk = half_ - k;
            const Complex xk = input[k];
            const Complex xmk = input[mk];

            const float eRe = 0.5f * (xk.re + xmk.re);
            const float eIm = 0.5f * (xk.im - xmk.im);
            const float dRe = 0.5f * (xk.re - xmk.re);
            const float dIm = 0.5f * (xk.im + xmk.im);

            // Conjugate twiddle: exp(+j * 2*pi*k / N) = (wRe, -wIm)
            const float wRe = wr[k];
            const float wIm = -wi[k];

            const float oRe = wRe * dRe - wIm * dIm;
            const float oIm = wRe * dIm + wIm * dRe;

            const int bk = br[k];
            const int bmk = br[mk];
            re[bk]  = eRe - oIm; im[bk]  = eIm + oRe;
            re[bmk] = eRe + oIm; im[bmk] = oRe - eIm;
        }

        if (quarter > 0) {
            const int bq = br[quarter];
            re[bq] = input[quarter].re;
            im[bq] = -input[quarter].im;
        }

        if (half_ >= 4) {
            for (int i = 0; i < half_; i += 4) {
                const float x0r = re[i],     x0i = im[i];
                const float x1r = re[i + 1], x1i = im[i + 1];
                const float x2r = re[i + 2], x2i = im[i + 2];
                const float x3r = re[i + 3], x3i = im[i + 3];

                const float a0r = x0r + x1r, a0i = x0i + x1i;
                const float a1r = x0r - x1r, a1i = x0i - x1i;
                const float a2r = x2r + x3r, a2i = x2i + x3i;
                const float a3r = x2r - x3r, a3i = x2i - x3i;

                re[i]     = a0r + a2r; im[i]     = a0i + a2i;
                re[i + 1] = a1r - a3i; im[i + 1] = a1i + a3r;
                re[i + 2] = a0r - a2r; im[i + 2] = a0i - a2i;
                re[i + 3] = a1r + a3i; im[i + 3] = a1i - a3r;
            }
            fftComplexCore<true>(re, im);
        } else if (half_ == 2) {
            const float uRe = re[0], uIm = im[0], vRe = re[1], vIm = im[1];
            re[0] = uRe + vRe; im[0] = uIm + vIm;
            re[1] = uRe - vRe; im[1] = uIm - vIm;
        }

        const float invM = 1.0f / static_cast<float>(half_);
        for (int i = 0; i < half_; ++i) {
            output[2 * i] = re[i] * invM;
            output[2 * i + 1] = im[i] * invM;
        }
    }

private:
    template <bool Inverse>
    void fftComplexCore(float* PITCH_RESTRICT re, float* PITCH_RESTRICT im) const {
        constexpr float kInvSqrt2 = 0.7071067811865475244f;
        if (half_ >= 8) {
            for (int i = 0; i < half_; i += 8) {
                {
                    const float ur = re[i], ui = im[i], vr = re[i + 4], vi = im[i + 4];
                    re[i] = ur + vr; im[i] = ui + vi;
                    re[i + 4] = ur - vr; im[i + 4] = ui - vi;
                }
                {
                    const float ur = re[i + 1], ui = im[i + 1], vr = re[i + 5], vi = im[i + 5];
                    float tr, ti;
                    if constexpr (Inverse) {
                        tr = (vr - vi) * kInvSqrt2; ti = (vr + vi) * kInvSqrt2;
                    } else {
                        tr = (vr + vi) * kInvSqrt2; ti = (vi - vr) * kInvSqrt2;
                    }
                    re[i + 1] = ur + tr; im[i + 1] = ui + ti;
                    re[i + 5] = ur - tr; im[i + 5] = ui - ti;
                }
                {
                    const float ur = re[i + 2], ui = im[i + 2], vr = re[i + 6], vi = im[i + 6];
                    const float tr = Inverse ? -vi : vi;
                    const float ti = Inverse ? vr : -vr;
                    re[i + 2] = ur + tr; im[i + 2] = ui + ti;
                    re[i + 6] = ur - tr; im[i + 6] = ui - ti;
                }
                {
                    const float ur = re[i + 3], ui = im[i + 3], vr = re[i + 7], vi = im[i + 7];
                    float tr, ti;
                    if constexpr (Inverse) {
                        tr = -(vr + vi) * kInvSqrt2; ti = (vr - vi) * kInvSqrt2;
                    } else {
                        tr = (vi - vr) * kInvSqrt2; ti = -(vr + vi) * kInvSqrt2;
                    }
                    re[i + 3] = ur + tr; im[i + 3] = ui + ti;
                    re[i + 7] = ur - tr; im[i + 7] = ui - ti;
                }
            }
        }

        for (int len = 16; len <= half_; len <<= 1) {
            const int halfLen = len >> 1;
            const float* PITCH_RESTRICT wr = twRe_.data() + halfLen;
            const float* PITCH_RESTRICT wi = twIm_.data() + halfLen;
            for (int i = 0; i < half_; i += len) {
                float* PITCH_RESTRICT ur = re + i;
                float* PITCH_RESTRICT ui = im + i;
                float* PITCH_RESTRICT vr = ur + halfLen;
                float* PITCH_RESTRICT vi = ui + halfLen;
                for (int j = 0; j < halfLen; ++j) {
                    const float wRe = wr[j];
                    const float wIm = wi[j];
                    const float vRe = vr[j];
                    const float vIm = vi[j];
                    float tRe, tIm;
                    if constexpr (Inverse) {
                        tRe = wRe * vRe + wIm * vIm;
                        tIm = wRe * vIm - wIm * vRe;
                    } else {
                        tRe = wRe * vRe - wIm * vIm;
                        tIm = wRe * vIm + wIm * vRe;
                    }
                    const float uRe = ur[j];
                    const float uIm = ui[j];
                    ur[j] = uRe + tRe;
                    ui[j] = uIm + tIm;
                    vr[j] = uRe - tRe;
                    vi[j] = uIm - tIm;
                }
            }
        }
    }

    int n_ = 0;
    int half_ = 0;
    int log2Half_ = 0;
    std::vector<int> bitrev_;
    std::vector<float> twRe_;
    std::vector<float> twIm_;
    std::vector<float> rTwiddleRe_;
    std::vector<float> rTwiddleIm_;
    mutable std::vector<float> re_;
    mutable std::vector<float> im_;
};

} // namespace pitch

#undef PITCH_RESTRICT

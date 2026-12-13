#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

namespace pitch {

// Portable, zero-allocation (after prepare) radix-2 Real FFT.
// Uses the half-size complex FFT pack/unpack algorithm for ~2x speedup.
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

        // Twiddles for complex FFT of size half_
        // Stage s has length len = 2 << s, halfLen = 1 << s
        const double kTwoPi = 6.283185307179586476925286766559;
        cTwiddleRe_.resize(static_cast<size_t>(half_));
        cTwiddleIm_.resize(static_cast<size_t>(half_));
        for (int k = 0; k < half_; ++k) {
            double ang = -kTwoPi * static_cast<double>(k) / static_cast<double>(half_);
            cTwiddleRe_[static_cast<size_t>(k)] = static_cast<float>(std::cos(ang));
            cTwiddleIm_[static_cast<size_t>(k)] = static_cast<float>(std::sin(ang));
        }

        // Twiddles for real unpack/pack: exp(-j * 2*pi*k / N) for k = 0..half_/2
        rTwiddleRe_.resize(static_cast<size_t>(half_ / 2 + 1));
        rTwiddleIm_.resize(static_cast<size_t>(half_ / 2 + 1));
        for (int k = 0; k <= half_ / 2; ++k) {
            double ang = -kTwoPi * static_cast<double>(k) / static_cast<double>(n_);
            rTwiddleRe_[static_cast<size_t>(k)] = static_cast<float>(std::cos(ang));
            rTwiddleIm_[static_cast<size_t>(k)] = static_cast<float>(std::sin(ang));
        }

        scratch_.resize(static_cast<size_t>(half_));
    }

    int size() const { return n_; }
    int numBins() const { return half_ + 1; }

    // Forward real FFT: input[0..N-1] -> output[0..N/2] (unnormalized, standard DFT)
    void forward(const float* input, Complex* output) const {
        Complex* z = scratch_.data();
        for (int i = 0; i < half_; ++i) {
            int j = bitrev_[static_cast<size_t>(i)];
            z[j].re = input[2 * i];
            z[j].im = input[2 * i + 1];
        }

        fftComplexCore(z, false);

        output[0].re = z[0].re + z[0].im;
        output[0].im = 0.0f;
        output[half_].re = z[0].re - z[0].im;
        output[half_].im = 0.0f;

        const int quarter = half_ / 2;
        for (int k = 1; k < quarter; ++k) {
            const Complex a = z[k];
            const Complex b = z[half_ - k];

            const float eRe = 0.5f * (a.re + b.re);
            const float eIm = 0.5f * (a.im - b.im);
            const float oRe = 0.5f * (a.im + b.im);
            const float oIm = -0.5f * (a.re - b.re);

            const float wRe = rTwiddleRe_[static_cast<size_t>(k)];
            const float wIm = rTwiddleIm_[static_cast<size_t>(k)];

            const float tRe = wRe * oRe - wIm * oIm;
            const float tIm = wRe * oIm + wIm * oRe;

            output[k].re = eRe + tRe;
            output[k].im = eIm + tIm;
            output[half_ - k].re = eRe - tRe;
            output[half_ - k].im = -(eIm - tIm);
        }

        if (quarter > 0) {
            output[quarter].re = z[quarter].re;
            output[quarter].im = -z[quarter].im;
        }
    }

    // Inverse real FFT: input[0..N/2] -> output[0..N-1] (normalized by 1/N)
    void inverse(const Complex* input, float* output) const {
        Complex* z = scratch_.data();
        z[0].re = 0.5f * (input[0].re + input[half_].re);
        z[0].im = 0.5f * (input[0].re - input[half_].re);

        const int quarter = half_ / 2;
        for (int k = 1; k < quarter; ++k) {
            const Complex xk = input[k];
            const Complex xmk = input[half_ - k];

            const float eRe = 0.5f * (xk.re + xmk.re);
            const float eIm = 0.5f * (xk.im - xmk.im);
            const float dRe = 0.5f * (xk.re - xmk.re);
            const float dIm = 0.5f * (xk.im + xmk.im);

            // Conjugate twiddle: exp(+j * 2*pi*k / N) = (wRe, -wIm)
            const float wRe = rTwiddleRe_[static_cast<size_t>(k)];
            const float wIm = -rTwiddleIm_[static_cast<size_t>(k)];

            const float oRe = wRe * dRe - wIm * dIm;
            const float oIm = wRe * dIm + wIm * dRe;

            // Z[k] = E + j*O = (eRe - oIm) + j*(eIm + oRe)
            z[k].re = eRe - oIm;
            z[k].im = eIm + oRe;
            // Z[M-k] = conj(E - j*O) = (eRe + oIm) - j*(eIm - oRe)
            z[half_ - k].re = eRe + oIm;
            z[half_ - k].im = oRe - eIm;
        }

        if (quarter > 0) {
            z[quarter].re = input[quarter].re;
            z[quarter].im = -input[quarter].im;
        }

        // Bit-reverse in place before inverse core
        for (int i = 0; i < half_; ++i) {
            int j = bitrev_[static_cast<size_t>(i)];
            if (i < j) {
                Complex tmp = z[i];
                z[i] = z[j];
                z[j] = tmp;
            }
        }

        fftComplexCore(z, true);

        const float invM = 1.0f / static_cast<float>(half_);
        for (int i = 0; i < half_; ++i) {
            output[2 * i] = z[i].re * invM;
            output[2 * i + 1] = z[i].im * invM;
        }
    }

private:
    void fftComplexCore(Complex* z, bool inverse) const {
        const float imSign = inverse ? -1.0f : 1.0f;
        for (int len = 2; len <= half_; len <<= 1) {
            const int halfLen = len >> 1;
            const int step = half_ / len;
            for (int i = 0; i < half_; i += len) {
                int tw = 0;
                for (int j = 0; j < halfLen; ++j) {
                    const float wRe = cTwiddleRe_[static_cast<size_t>(tw)];
                    const float wIm = cTwiddleIm_[static_cast<size_t>(tw)] * imSign;
                    tw += step;

                    const Complex u = z[i + j];
                    const Complex v = z[i + j + halfLen];
                    const float tRe = wRe * v.re - wIm * v.im;
                    const float tIm = wRe * v.im + wIm * v.re;

                    z[i + j].re = u.re + tRe;
                    z[i + j].im = u.im + tIm;
                    z[i + j + halfLen].re = u.re - tRe;
                    z[i + j + halfLen].im = u.im - tIm;
                }
            }
        }
    }

    int n_ = 0;
    int half_ = 0;
    int log2Half_ = 0;
    std::vector<int> bitrev_;
    std::vector<float> cTwiddleRe_;
    std::vector<float> cTwiddleIm_;
    std::vector<float> rTwiddleRe_;
    std::vector<float> rTwiddleIm_;
    mutable std::vector<Complex> scratch_;
};

} // namespace pitch

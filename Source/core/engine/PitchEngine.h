#pragma once

#include <memory>

namespace pitch {

enum class Quality {
    Low = 0,    // 0-sample causal PS-WSOLA + causal lattice formant filter (lowest latency/CPU)
    Medium = 1, // Sub-10 ms asymmetric Tukey-Hann phase-locked Direct-PV + True-Envelope
    High = 2,   // Single-resolution stereo-coherent PVDR-PGHI + 8-pt Kaiser sinc + True-Envelope
    Ultra = 3   // Default: Original 3-path multi-res hybrid (Transient + Dual-Res PGHI + Lookahead PS-WSOLA)
};

enum class FormantMode {
    Follow = 0, // Formants stay put (preserved, no chipmunk) + formantShift offset
    Free = 1    // Formants move freely with pitch (varispeed) + formantShift offset
};

struct Parameters {
    int semitones = 0;                  // [-24, +24] whole semitones (stepped)
    float cents = 0.0f;                 // [-50, +50] fine cents (continuous)
    float formantShiftSemitones = 0.0f; // [-24, +24] independent formant shift
    FormantMode formantMode = FormantMode::Follow;
    float mix = 1.0f;                   // [0, 1] dry/wet mix
    float outputGainDb = 0.0f;          // [-24, +12] post-mix output trim
    Quality quality = Quality::Ultra;   // Default: highest quality
};

// Portable C++17 real-time pitch shifting engine (zero external / JUCE dependencies).
// - prepare() allocates all buffers and precomputes windows / twiddles / sinc tables.
// - process() is strictly real-time safe: no allocations, locks, or syscalls, denormal-safe.
class PitchEngine {
public:
    PitchEngine();
    ~PitchEngine();

    PitchEngine(const PitchEngine&) = delete;
    PitchEngine& operator=(const PitchEngine&) = delete;
    PitchEngine(PitchEngine&&) noexcept;
    PitchEngine& operator=(PitchEngine&&) noexcept;

    // Allocates all working memory for the given sample rate, maximum block size, and channel count.
    void prepare(double sampleRate, int maxBlock, int maxChannels = 2);

    // Resets internal audio state without allocating memory.
    void reset();

    // Sets all parameters at once (smoothed internally inside process()).
    void setParameters(const Parameters& params);
    const Parameters& getParameters() const;

    // Individual parameter setters.
    void setQuality(Quality level);
    void setSemitones(int semitones);
    void setCents(float cents);
    void setFormant(float shiftSemitones, FormantMode mode);
    void setFormantMode(FormantMode mode);
    void setFormantShift(float semitones);
    void setMix(float mix);
    void setOutputGainDb(float gainDb);

    // In-place audio processing for numCh channels of n samples each.
    // Real-time safe: zero allocations, zero locks, zero syscalls, denormal-safe.
    void process(float** io, int numCh, int n);

    // Exact reported latency in samples for the currently selected quality level.
    int reportedLatencySamples() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace pitch

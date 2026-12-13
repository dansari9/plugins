#pragma once

#include <memory>

namespace pitch {

enum class Mode {
    ZeroLatency = 0,
    HQ = 1
};

enum class FormantMode {
    Follow = 0, // Formants stay put (preserved, no chipmunk) + formantShift offset
    Free = 1    // Formants move freely with pitch (varispeed) + formantShift offset
};

struct Parameters {
    float pitchSemitones = 0.0f;        // [-24, +24]
    float pitchCents = 0.0f;            // [-100, +100]
    float formantShiftSemitones = 0.0f; // [-24, +24]
    FormantMode formantMode = FormantMode::Follow;
    float mix = 1.0f;                   // [0, 1]
    float outputGainDb = 0.0f;          // [-24, +12]
    Mode mode = Mode::ZeroLatency;
};

// Portable C++17 real-time pitch shifting engine (zero external / JUCE dependencies).
// - prepare() allocates all buffers and precomputes windows / twiddles.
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

    // Convenience per-parameter setters.
    void setPitch(float semitones, float cents = 0.0f);
    void setFormantMode(FormantMode mode);
    void setFormantShift(float semitones);
    void setMix(float mix);
    void setOutputGainDb(float gainDb);
    void setMode(Mode mode);

    // In-place audio processing for numCh channels of n samples each.
    // Real-time safe: zero allocations, zero locks, zero syscalls, denormal-safe.
    void process(float** io, int numCh, int n);

    // Exact latency in samples for the currently selected mode (0 for ZeroLatency; <= ~10 ms for HQ).
    int reportedLatencySamples() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace pitch

#pragma once

#include <memory>

namespace pitch {
class PitchEngine;
}

namespace pitchcore {

enum class Quality : int {
    Ultra  = 0,
    High   = 1,
    Medium = 2,
    Low    = 3
};

enum class FormantMode : int {
    Follow = 0, // Preserve natural formants + formantSemis offset
    Free   = 1  // Scale formants with pitch + formantSemis offset
};

// Thin real-time-safe adapter over pitch::PitchEngine.
// Isolates native JUCE and Web Audio/WASM hosts from engine internals so a
// future PitchEngine with a native 4-level Quality enum can drop in by
// replacing core/engine/ and updating PitchCore.cpp only.
class PitchCore {
public:
    PitchCore();
    ~PitchCore();

    PitchCore(const PitchCore&) = delete;
    PitchCore& operator=(const PitchCore&) = delete;
    PitchCore(PitchCore&&) noexcept;
    PitchCore& operator=(PitchCore&&) noexcept;

    // Lifecycle (allocate in prepare; process/reset are real-time safe).
    void prepare(double sampleRate, int maxBlock, int maxChannels = 2);
    void reset();

    // In-place planar audio processing for ch channels of n samples.
    void process(float** io, int ch, int n);

    // Current reported latency in samples for the selected Quality.
    int latencySamples() const;

    // Parameter setters (real-time safe; output gain is fixed at 0 dB).
    void setSemitones(int semitones);       // [-24, +24] whole semitones
    void setCents(float cents);             // [-50, +50] cents
    void setFormantSemis(float semitones);  // [-24, +24] semitones
    void setFormantMode(FormantMode mode);  // Follow (default) / Free
    void setMix(float mix);                 // [0, 1] dry/wet
    void setQuality(Quality quality);       // Ultra (default) / High / Medium / Low

    // Current parameter state getters.
    int semitones() const noexcept { return semitones_; }
    float cents() const noexcept { return cents_; }
    float formantSemis() const noexcept { return formantSemis_; }
    FormantMode formantMode() const noexcept { return formantMode_; }
    float mix() const noexcept { return mix_; }
    Quality quality() const noexcept { return quality_; }

private:
    void syncAllToEngine();

    std::unique_ptr<pitch::PitchEngine> engine_;

    int semitones_ = 0;
    float cents_ = 0.0f;
    float formantSemis_ = 0.0f;
    FormantMode formantMode_ = FormantMode::Follow;
    float mix_ = 1.0f;
    Quality quality_ = Quality::Ultra;
};

} // namespace pitchcore

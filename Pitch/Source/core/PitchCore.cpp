#include "PitchCore.h"
#include "engine/PitchEngine.h"

#include <algorithm>
#include <cmath>

namespace pitchcore {

namespace {

inline int clampInt(int v, int lo, int hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float clampFinite(float v, float lo, float hi, float fallback) {
    if (!std::isfinite(v)) {
        return fallback;
    }
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline Quality sanitizeQuality(Quality q) {
    switch (q) {
        case Quality::Ultra:
        case Quality::High:
        case Quality::Medium:
        case Quality::Low:
            return q;
    }
    return Quality::Ultra;
}

inline FormantMode sanitizeFormantMode(FormantMode m) {
    return (m == FormantMode::Free) ? FormantMode::Free : FormantMode::Follow;
}

// Single authoritative quality -> underlying engine mode mapping.
// When a future PitchEngine with a 4-level Quality enum drops in, replace
// this mapping with direct forwarding to engine_->setQuality(...).
inline pitch::Mode mapQualityToEngineMode(Quality q) {
    switch (q) {
        case Quality::Ultra:
        case Quality::High:
            return pitch::Mode::HQ;
        case Quality::Medium:
        case Quality::Low:
            return pitch::Mode::ZeroLatency;
    }
    return pitch::Mode::HQ;
}

inline pitch::FormantMode mapFormantMode(FormantMode m) {
    return (m == FormantMode::Free)
        ? pitch::FormantMode::Free
        : pitch::FormantMode::Follow;
}

} // namespace

PitchCore::PitchCore()
    : engine_(std::make_unique<pitch::PitchEngine>()) {
    syncAllToEngine();
}

PitchCore::~PitchCore() = default;
PitchCore::PitchCore(PitchCore&&) noexcept = default;
PitchCore& PitchCore::operator=(PitchCore&&) noexcept = default;

void PitchCore::syncAllToEngine() {
    engine_->setPitch(static_cast<float>(semitones_), cents_);
    engine_->setFormantShift(formantSemis_);
    engine_->setFormantMode(mapFormantMode(formantMode_));
    engine_->setMix(mix_);
    engine_->setOutputGainDb(0.0f);
    engine_->setMode(mapQualityToEngineMode(quality_));
}

void PitchCore::prepare(double sampleRate, int maxBlock, int maxChannels) {
    syncAllToEngine();
    engine_->prepare(sampleRate, maxBlock, maxChannels);
}

void PitchCore::reset() {
    engine_->reset();
}

void PitchCore::process(float** io, int ch, int n) {
    engine_->process(io, ch, n);
}

int PitchCore::latencySamples() const {
    return engine_->reportedLatencySamples();
}

void PitchCore::setSemitones(int semitones) {
    semitones_ = clampInt(semitones, -24, 24);
    engine_->setPitch(static_cast<float>(semitones_), cents_);
}

void PitchCore::setCents(float cents) {
    cents_ = clampFinite(cents, -50.0f, 50.0f, 0.0f);
    engine_->setPitch(static_cast<float>(semitones_), cents_);
}

void PitchCore::setFormantSemis(float semitones) {
    formantSemis_ = clampFinite(semitones, -24.0f, 24.0f, 0.0f);
    engine_->setFormantShift(formantSemis_);
}

void PitchCore::setFormantMode(FormantMode mode) {
    formantMode_ = sanitizeFormantMode(mode);
    engine_->setFormantMode(mapFormantMode(formantMode_));
}

void PitchCore::setMix(float mix) {
    mix_ = clampFinite(mix, 0.0f, 1.0f, 1.0f);
    engine_->setMix(mix_);
}

void PitchCore::setQuality(Quality quality) {
    quality_ = sanitizeQuality(quality);
    engine_->setMode(mapQualityToEngineMode(quality_));
}

} // namespace pitchcore

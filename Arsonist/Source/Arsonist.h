#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine.h"
#include "Presets.h"

// arsonist: distortion by daveydidit (clean room: textbook DSP, see DSP.md).
// FROZEN: the parameter IDs drive, tone, output (ParameterID version 1, their ranges), feedback, fuel, mix (0.2.0,
// ParameterID version 2: AU hosts keep the first three where they were), type (0.3.0, ParameterID version 3: a choice of
// seven, after the six) and the state format (APVTS XML <ARSONIST> plus additive root attributes). Never rename, remove
// or reorder; only append.
// stateVersion 1 is 0.1.0's (three parameters; an A/B slot holds three values); 2 is 0.2.0's (six); 3 is 0.3.0's (seven);
// 4 is 0.4.0's (eight, appending trash with ParameterID version 4).
// A version 1..3 session loads missing parameters at their defaults (feedback 0, fuel 0, mix 100, type soft, trash 0).
namespace arsonist
{
inline constexpr int numParams = 8;
inline constexpr const char* ids[numParams] { "drive", "tone", "output", "feedback", "fuel", "mix", "type", "trash" };
enum { Drive, Tone, Output, Feedback, Fuel, Mix, Type, Trash };
} // namespace arsonist

class ArsonistProcessor : public juce::AudioProcessor
{
public:
    static constexpr int stateVersion = 4;

    ArsonistProcessor();
    ~ArsonistProcessor() override;
    void prepareToPlay(double sampleRate, int blockSize) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override; // the input, delayed by the reported latency
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    // Factory presets are the host's programs.
    int getNumPrograms() override { return arsonist::numPresets; }
    int getCurrentProgram() override { return juce::jmax(0, preset.load()); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    // Audio thread -> editor (relaxed atomics, written once per block): env, the input's level (linear RMS, 30 ms);
    // energy, that level against its recent top (0..1, the picture's breathing); hit, onsets (1 at a transient, falling
    // away over 90 ms: the flare-ups); peak, the output's peak since the editor last took it (exchange it with 0); swell,
    // how far the feedback tone has come in (0..1: the spark column's glow).
    arsonist::Feed feed;
    std::atomic<uint32_t> blocks { 0 }; // counts the host's calls: the editor lets the picture rest when it stops
    std::atomic<bool> bypassed { false }; // the last block was a bypassed one: nothing of the engine's is heard
    std::atomic<int> editorWidth { 0 }; // 0 = never resized; saved as an additive root attribute

    // Presets and A/B. preset: the factory index last loaded (the knobs may have moved since). 0.3.0's page has no A/B
    // any more; the slots stay for hosts' sessions that carry them (their state keys are frozen).
    void stepPreset(int delta); // wraps
    juce::String presetName() const;
    // The type of distortion: a whole number 0..6, stepped round the list as the presets are.
    int type() const;
    void setType(int index); // one gesture
    void stepType(int delta); // wraps
    std::atomic<int> preset { 0 };
    int abSlot() const { return ab.load(); }
    void selectAb(int slot);

private:
    void setAll(const float* normalised); // one gesture per parameter that changes
    void applyParams(const juce::XmlElement& state); // missing or unreadable -> default
    mutable juce::CriticalSection lock; // A/B slots; never held across a host callback
    std::vector<float> slots[2];
    int slotPreset[2] { 0, 0 };
    std::atomic<int> ab { 0 };
    std::atomic<bool> resetPending { false }; // set by prepareToPlay, taken by the first block after it
    std::atomic<float>* raw[arsonist::numParams] {};
    struct Dsp;
    std::unique_ptr<Dsp> dsp; // allocated once in the constructor, never on the audio thread
};

#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine.h"
#include "Presets.h"

// arsonist: distortion by daveydidit (clean room: textbook DSP, see DSP.md).
// FROZEN: the parameter IDs drive, tone, output (ParameterID version 1, their ranges) and the state format
// (APVTS XML <ARSONIST stateVersion="1"> plus additive root attributes). Never rename, remove or reorder; only append.
namespace arsonist
{
inline constexpr int numParams = 3;
inline constexpr const char* ids[numParams] { "drive", "tone", "output" };
enum { Drive, Tone, Output };
} // namespace arsonist

class ArsonistProcessor : public juce::AudioProcessor
{
public:
    static constexpr int stateVersion = 1;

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
    // away over 90 ms: the flare-ups); peak, the output's peak since the editor last took it (exchange it with 0).
    arsonist::Feed feed;
    std::atomic<uint32_t> blocks { 0 }; // counts the host's calls: the editor lets the picture rest when it stops
    std::atomic<int> editorWidth { 0 }; // 0 = never resized; saved as an additive root attribute

    // Presets and A/B. preset: the factory index last loaded (the knobs may have moved since).
    void stepPreset(int delta); // wraps
    juce::String presetName() const;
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

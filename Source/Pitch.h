#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>
#include <memory>
#include <string_view>
#include <vector>

// Pitch: ultra-high-quality pitch shifter by daveydidit.
// FROZEN: the parameter IDs listed in Pitch.cpp and the state format (APVTS XML <PTCH stateVersion="1">, plus additive
// root attributes). Never rename, remove or reorder; only append. Root tag <PTCH> never cross-loads other plug-ins.
namespace pitchplugin
{
inline constexpr int gridCols = 58;
inline constexpr int gridRows = 23;
inline constexpr int cellW = 8;
inline constexpr int cellH = 16;
inline constexpr int editorDesignWidth = gridCols * cellW;  // 464
inline constexpr int editorDesignHeight = gridRows * cellH; // 368

inline constexpr int numParams = 6;
inline constexpr int numPresetParams = 5; // pitch, fine, formant, mix, fmode (quality is global)
inline constexpr const char* ids[numParams] = { "pitch", "fine", "formant", "mix", "fmode", "quality" };
enum ParamIndex { Pitch = 0, Fine = 1, Formant = 2, Mix = 3, FMode = 4, Quality = 5 };

// Flat state XML validator: <PTCH> with attributes, children at most one level deep, matching closing tags, complete
// character references, no DTD. JUCE's XmlDocument checks none of that, so it is run first.
bool isFlatPitchXml(std::string_view xml);

struct Preset
{
    const char* name;
    int v[numPresetParams]; // pitch, fine, formant, mix, fmode (0 = follow, 1 = free)
};
inline constexpr int numPresets = 16;
extern const Preset presets[numPresets];
struct PresetGroup { const char* name; std::vector<int> presets; };
const std::vector<PresetGroup>& presetGroups();

// Lock-free / allocation-free meter feed from the audio thread to the editor.
struct MeterFeed
{
    std::atomic<uint32_t> blocks { 0 };
    std::atomic<float> peak { 0.0f };
    double (*clock)() = [] { return juce::Time::getMillisecondCounterHiRes(); }; // ms; tests substitute their own

    void loudest(float p)
    {
        float cur = peak.load(std::memory_order_relaxed);
        while (p > cur && !peak.compare_exchange_weak(cur, p, std::memory_order_relaxed)) {}
    }
};

// Deterministic hold for editor screenshots & tests (meterLevel < 0 uses live peak; non-empty label overrides preset text).
struct PictureHold
{
    double meterLevel = -1.0;
    juce::String customLabel;
};
void holdPicture(juce::AudioProcessorEditor& editor, const PictureHold* hold);
} // namespace pitchplugin

class PitchProcessor : public juce::AudioProcessor,
                       private juce::AudioProcessorValueTreeState::Listener,
                       private juce::AsyncUpdater
{
public:
    static constexpr int stateVersion = 1;

    struct Dsp;

    PitchProcessor();
    ~PitchProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return pitchplugin::numPresets; }
    int getCurrentProgram() override { return juce::jmax(0, preset.load(std::memory_order_relaxed)); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    pitchplugin::MeterFeed meter;
    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<int> editorWidth { 0 }; // 0 = never resized; saved as an additive root attribute
    std::atomic<int> preset { 0 };      // 0..15 factory preset, -1 custom

    void stepPreset(int delta);
    juce::String presetName() const;
    int latencyForQuality(int qualityIndex) const;

private:
    void parameterChanged(const juce::String& paramID, float newValue) override;
    void handleAsyncUpdate() override;
    void updateLatency();
    void applyParams(const juce::XmlElement& state);
    void serialize(juce::MemoryBlock&);

    struct Transaction;
    juce::CriticalSection txLock;
    mutable juce::CriticalSection stateLock;
    bool busy = false;
    juce::MemoryBlock committed;
    std::atomic<bool> resetPending { false };
    std::atomic<int> suppressCustomMark { 0 };
    std::array<std::atomic<int>, 4> qualityLatency { 0, 0, 0, 0 };
    std::array<std::atomic<float>*, pitchplugin::numParams> raw {};
    std::unique_ptr<Dsp> dsp;
};

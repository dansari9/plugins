#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <complex>
#include <string_view>
#include <vector>
#include "Band.h"
#include "Codec.h"
#include "Macros.h"

// rust: bitcrusher with packet loss and filters by daveydidit (Crumb 0.7.0 DSP driven via 6-knob macro mapping, o8 pure-ASCII wagon face).
// FROZEN: the parameter IDs listed in Rust.cpp and the state format (APVTS XML <RUST stateVersion="2">, loading
// stateVersion="1" via migration, plus additive root attributes). Never rename, remove or reorder; only append.
// Root tag <RUST> never cross-loads Crumb's <CRUMB>.
namespace rust
{
inline constexpr int editorDesignWidth = 1120;
inline constexpr int editorDesignHeight = 704;
inline constexpr int vizDesignHeight = 512;

void fft(std::vector<std::complex<double>>& x, bool inverse); // radix-2 in place, size a power of two
// Flat state XML validator: <RUST> with attributes, children at most one level deep, matching closing tags, complete
// character references, no DTD. JUCE's XmlDocument checks none of that, so it is run first.
bool isFlatRustXml(std::string_view xml);

// Butterworth damping 2cos((2i+1)pi/2N) of the cascaded sections: 8th-order approx filter, 4th-order images filter.
inline constexpr double approxK[] = { 1.9615705608, 1.6629392246, 1.1111404660, 0.3901806440 }, imagesK[] = { 1.8477590650, 0.7653668647 };

// ADC soft clip: linear up to the knee, then a tanh shoulder to +-1.
inline constexpr double knee = 0.5, soft = 1 - knee;
inline double clip(double x) { return std::abs(x) <= knee ? x : std::copysign(knee + soft * std::tanh((std::abs(x) - knee) / soft), x); }

// What that clip took off, in dB with the sample's sign: nothing until the sample is past the converter's full scale.
inline float clipped(double x) { return std::abs(x) > 1 ? (float) std::copysign(20 * std::log10(std::abs(x) / clip(std::abs(x))), x) : 0.0f; }

// Live display feed: exact lock-free/allocation-free feed from the DSP engine, plus output peak for the header meter.
struct Scope
{
    static constexpr int size = 1 << 15; // 170 ms at 192 kHz, 5 editor frames
    using Feed = std::vector<std::atomic<float>>; // allocated with the processor, never resized
    Feed dry = Feed((size_t) size), wet = Feed((size_t) size), gone = Feed((size_t) size);
    Feed pre = Feed((size_t) size), held = Feed((size_t) size);
    Feed inL = Feed((size_t) size), inR = Feed((size_t) size);
    Feed cut = Feed((size_t) size), over = Feed((size_t) size);
    std::vector<std::atomic<uint8_t>> mark = std::vector<std::atomic<uint8_t>>((size_t) size);
    std::atomic<uint32_t> write { 0 }, origin { 0 };
    std::atomic<float> peak { 0 };
    double (*clock)() = [] { return juce::Time::getMillisecondCounterHiRes(); }; // ms; tests substitute their own
    void push(uint32_t at, float d, float w, float g, uint8_t m, float c = 0, float o = 0, float p = 0, float h = 0, float l = 0, float r = 0)
    {
        const auto i = (size_t) (at & (size - 1));
        dry[i].store(d, std::memory_order_relaxed), wet[i].store(w, std::memory_order_relaxed);
        gone[i].store(g, std::memory_order_relaxed), mark[i].store(m, std::memory_order_relaxed);
        cut[i].store(c, std::memory_order_relaxed), over[i].store(o, std::memory_order_relaxed);
        pre[i].store(p, std::memory_order_relaxed), held[i].store(h, std::memory_order_relaxed);
        inL[i].store(l, std::memory_order_relaxed), inR[i].store(r, std::memory_order_relaxed);
    }
    void loudest(float p)
    {
        if (p > peak.load(std::memory_order_relaxed)) peak.store(p, std::memory_order_relaxed);
    }
};

inline constexpr int numParams = 35;
struct Preset
{
    const char* name;
    float preamp, stereo, crushAmt, lossAmt, lossStyle, djFilter, mix, output;
};
inline constexpr int numPresets = 41;
extern const Preset presets[numPresets];
extern const int presetOrder[numPresets];
struct PresetGroup { const char* name; std::vector<int> presets; };
const std::vector<PresetGroup>& presetGroups();

// Deterministic hold for editor screenshots & tests (time in seconds; non-empty label overrides header preset text).
struct PictureHold
{
    double time = 0.4;
    juce::String customLabel;
};
void holdPicture(juce::AudioProcessorEditor& editor, const PictureHold* hold);
} // namespace rust

class RustProcessor : public juce::AudioProcessor, private juce::AudioProcessorValueTreeState::Listener, private juce::AsyncUpdater
{
public:
    static constexpr int stateVersion = 2;

    struct Dsp;

    explicit RustProcessor(juce::File presetDirectory = {});
    ~RustProcessor() override;
    void prepareToPlay(double sampleRate, int blockSize) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    juce::AudioProcessorParameter* getBypassParameter() const override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    // Factory presets are the host's programs. User presets live in presetFolder() and are reached by prev/next.
    int getNumPrograms() override { return rust::numPresets; }
    int getCurrentProgram() override { return juce::jmax(0, preset.load()); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    rust::Scope scope;
    std::atomic<double> sampleRate { 48000 };
    std::atomic<int> editorWidth { 0 }; // 0 = never resized; saved as an additive root attribute

    // Preset UI and host-state transactions. preset: 0..40 factory, -1 user file or unknown.
    juce::File presetFolder() const;
    void stepPreset(int delta);
    juce::File saveUserPreset();
    juce::String presetName() const;
    std::atomic<int> preset { 0 };
    void randomize(int64_t seed);
    struct BandView { float low, high; bool invert, legacy; };
    BandView band() const;
    void adoptBand();
    juce::StringArray userPresets() const;
    void loadUserPreset(const juce::String& name);
    bool codecOn() const;
    rust::macros::Derived derivedParams() const;
    struct DriveEnvState { double env1 = 0, env2 = 0, ref = 0; };
    DriveEnvState driveEnvState() const;
    void values(float* to) const;
    int abSlot() const { return ab.load(); }
    void selectAb(int slot);

private:
    void parameterChanged(const juce::String&, float) override;
    void handleAsyncUpdate() override;
    void updateLatency();
    void setAll(const float* normalised);
    void applyParams(const juce::XmlElement& state, bool bypass);
    void setIdentity(int index, const juce::String& name);
    void serialize(juce::MemoryBlock&);
    struct Transaction;
    juce::CriticalSection txLock;
    mutable juce::CriticalSection stateLock;
    bool busy = false;
    juce::MemoryBlock committed;
    const juce::File presetDirectory;
    std::atomic<bool> resetPending { false };
    std::vector<float> slots[2];
    int slotPreset[2] { 0, 0 };
    std::atomic<int> ab { 0 };
    juce::String userName, slotName[2];
    std::unique_ptr<Dsp> dsp;
};

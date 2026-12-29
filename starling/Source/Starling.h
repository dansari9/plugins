#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <optional>

// Starling (silt until 0.4.3): a granular effect by daveydidit (clean room: original engine, curves and UI, textbook DSP).
// FROZEN: the parameter IDs in Starling.cpp (order, ranges, choice indices, ParameterID versions) and the state format
// (APVTS XML <SILT stateVersion="2"> plus additive root attributes). Never rename, remove or reorder; only append.
// The first numParamsV1 are 0.1.0's (version hint 1); 0.2 appended up to numParamsV2 (hint 2), each defaulting to 0.1.0's
// sound; 0.4.2 appended pitchSnap (hint 3: semi, or free for a saved pitch between semitones); 0.5.0 appended backwards (hint 4);
// 0.5.4 appended detuneSpread (hint 5); 0.6.0 appended voicing and shimmer (hint 6): sessions saved before them load as
// Dust (0.5.4's engine) with 0.5.4's defaults for anything missing, while new instances open on preset 20, bloom.
namespace starling
{
inline constexpr int numParamsV1 = 18, numParamsV2 = 38, numParamsV3 = 39, numParamsV4 = 40, numParamsV5 = 41, numParams = 43, numPresets = 32, numWindows = 3, numNotes = 17, maxGrains = 128;
extern const char* const noteNames[numNotes]; // 1/64 .. 2 bars, incl. triplets (T) and dotted (D)
// Note values in whole notes: noteNum / noteDen.
inline constexpr int noteNum[numNotes] { 1, 1, 1, 1, 1, 3, 1, 1, 3, 1, 1, 3, 1, 1, 3, 1, 2 };
inline constexpr int noteDen[numNotes] { 64, 48, 32, 24, 16, 32, 12, 8, 16, 6, 4, 8, 3, 2, 4, 1, 1 };
inline constexpr double maxBackSeconds = 8; // the capture buffer grains read from

// A grain window at x in 0..1: a decay curve f (1 at its peak, 0 at its end) mirrored around the peak at `skew`
// (0..1, the attack's share). The hann, dome and lean curves are normalised to end at 1.
double window(int shape, double x, double skew);

// Audio thread -> editor, lock-free atomics. wave is the main capture's peak ring (8 s / bins per slice),
// with the newest completed slice at at - 1; it stops while frozen. env reports live voice envelopes and
// history the actual grain footprints, for diagnostics; the editor reads wave, meter, events, time and frozen. centre is the new-grain read position (s).
struct Feed
{
    static_assert(std::atomic<float>::is_always_lock_free && std::atomic<int>::is_always_lock_free
                  && std::atomic<juce::int64>::is_always_lock_free && std::atomic<bool>::is_always_lock_free, "audio telemetry must be lock-free");
    static constexpr int bins = 224, dots = maxGrains;
    std::array<std::atomic<float>, bins> wave {};
    std::atomic<int> at {};
    std::array<std::atomic<float>, dots> env {};
    std::atomic<float> centre { 0 };
    std::atomic<bool> frozen { false };
    std::atomic<juce::int64> lastFire { -1 };
    std::atomic<float> lastPitch { 0 };
    std::atomic<int> lastLength { 0 };
    struct Event
    {
        std::atomic<unsigned> sequence { 0 }, grain { 0 };
        std::atomic<juce::int64> frame { -1 }, captureHead { 0 };
        std::atomic<float> back { 0 }, pitch { 0 }, size { 0 };
    };
    static constexpr size_t historySize = 2048;
    std::array<Event, historySize> history;
    std::atomic<juce::int64> time { 0 }, events { 0 }, captureHead { 0 };
    std::atomic<float> sampleRate { 48000 };
    std::atomic<int> note { 60 };
    std::atomic<bool> held { false }; // a MIDI note is transposing the grains
    std::array<std::atomic<float>, 3> meter {};
    std::atomic<int> fired { 0 }; // grains started since prepare (wraps)
    std::atomic<float> tempo { 120 }; // the host's, for typed note values
};

// Is the host playing? The engine asks the playhead for its position once a block; this stands in front of the host's and
// notes the answer on its way through, unchanged, so the audio path is as it was. Written on the audio thread, read by the editor.
class Transport final : public juce::AudioPlayHead
{
public:
    juce::Optional<PositionInfo> getPosition() const override
    {
        auto* const h = host.load(std::memory_order_acquire);
        auto position = h != nullptr ? h->getPosition() : juce::Optional<PositionInfo>();
        // A playhead that only counts samples (JUCE's standalone app) says nothing about a transport.
        const bool tells = position.hasValue() && (position->getIsPlaying() || position->getBpm().hasValue() || position->getPpqPosition().hasValue());
        playing.store(tells && position->getIsPlaying(), std::memory_order_relaxed);
        if (tells) seen.store(clock(), std::memory_order_release);
        return position;
    }
    bool canControlTransport() override { auto* const h = host.load(std::memory_order_acquire); return h != nullptr && h->canControlTransport(); }
    void transportPlay(bool start) override { if (auto* const h = host.load(std::memory_order_acquire)) h->transportPlay(start); }
    void transportRecord(bool start) override { if (auto* const h = host.load(std::memory_order_acquire)) h->transportRecord(start); }
    void transportRewind() override { if (auto* const h = host.load(std::memory_order_acquire)) h->transportRewind(); }

    static double clock() { return juce::Time::getMillisecondCounterHiRes(); }
    static constexpr double fresh = 150; // ms an answer counts for, unless the host's blocks are longer than that
    bool known(double ms = fresh) const { return clock() - seen.load(std::memory_order_acquire) <= ms; } // the host is telling, now
    bool isPlaying() const { return playing.load(std::memory_order_relaxed); }
    bool isBypassed(double ms = fresh) const { return clock() - bypassed.load(std::memory_order_acquire) <= ms; }

    std::atomic<juce::AudioPlayHead*> host { nullptr };
    std::atomic<double> bypassed { -1.0e9 }; // when the host last ran a bypassed block

private:
    mutable std::atomic<double> seen { -1.0e9 };
    mutable std::atomic<bool> playing { false };
    static_assert(std::atomic<double>::is_always_lock_free && std::atomic<juce::AudioPlayHead*>::is_always_lock_free, "audio telemetry must be lock-free");
};

namespace face { struct Grid; }
// The editor as the tests and --screenshot-face drive it: its clock stopped at one instant, or moved by hand.
struct FaceProbe
{
    struct Motion { double time = 3, level = 0, pulse = 0, gate = 0; };
    virtual ~FaceProbe() = default;
    virtual void pose(const Motion&) = 0;
    virtual void advance(double seconds) = 0; // what the editor's 40 ms timer does
    virtual Motion motion() const = 0;
    virtual const face::Grid& cells() const = 0;
};

struct Preset
{
    const char* name;
    float v[numParams]; // plain values in ID order, choices and switches by index
};
extern const Preset presets[numPresets];
struct PresetGroup { const char* name; std::vector<int> presets; };
const std::vector<PresetGroup>& presetGroups(); // the preset list's: every factory preset once, by what it does
} // namespace starling

class StarlingProcessor : public juce::AudioProcessor
{
public:
    static constexpr int stateVersion = 2;

    explicit StarlingProcessor(juce::File presetDirectory = {});
    ~StarlingProcessor() override;
    void prepareToPlay(double sampleRate, int blockSize) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    // The editor's birds rest while the host is stopped or has the plug-in bypassed; the audio is AudioProcessor's own bypass.
    void processBlockBypassed(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        if (getPlayHead() != nullptr) transport.getPosition();
        transport.bypassed.store(starling::Transport::clock(), std::memory_order_release);
        AudioProcessor::processBlockBypassed(audio, midi);
    }
    using AudioProcessor::processBlockBypassed;
    void setPlayHead(juce::AudioPlayHead* head) override
    {
        transport.host.store(head, std::memory_order_release);
        AudioProcessor::setPlayHead(head != nullptr ? &transport : nullptr);
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    // After the input stops: grains read up to 8 s back and last up to 4 s (free), then reverb and feedback decay.
    double getTailLengthSeconds() const override { return 20.0; }
    // Factory presets are the host's programs. User presets live in presetFolder(); the front panel, like the site's, does not list them.
    int getNumPrograms() override { return starling::numPresets; }
    int getCurrentProgram() override { return juce::jmax(0, preset.load()); }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    starling::Feed feed;
    starling::Transport transport;
    std::atomic<int> editorWidth { 0 }; // in 0.1.0's 1024-px-wide units (0 = never resized); saved as an additive root attribute. An old showMacros attribute is ignored.

    // Presets and A/B. preset: factory index, -1 = a user file or a custom sound.
    juce::File presetFolder() const;
    void stepPreset(int delta); // through the factory presets, then the user files
    void recall(int index); // a factory preset as the site's face loads it: with the parameters that face fixes (Face.h) at its values
    juce::File saveUserPreset();
    void loadUserPreset(const juce::File& file);
    juce::String presetName() const;
    std::atomic<int> preset { 20 }; // 0.6.0: bloom
    int abSlot() const { return ab.load(); }
    void selectAb(int slot, bool copy = false);
    // A musical, loudness-safe random sound from `seed`; mix, output, trigger, quality, onset and the macros stay. Undo with A/B.
    void randomise(juce::int64 seed);
    // Nudge continuous parameters by up to 15% of travel, preserving mix, output and macros and backing up to the other slot.
    void nudge(juce::int64 seed);
    // A typed value for a float parameter (PLAN 4.1 grammar), as a clamped plain value; nothing if the text is invalid.
    std::optional<float> parse(const juce::String& id, const juce::String& text) const;

private:
    void setAll(const float* normalised); // one gesture per parameter that changes
    void applyParams(const juce::XmlElement& state, bool gestures); // missing or unreadable -> default
    void setIdentity(int index, const juce::String& name);
    mutable juce::CriticalSection lock; // identity and A/B slots; never held across a host callback
    const juce::File presetDirectory;
    std::vector<float> slots[2];
    int slotPreset[2] { 0, 0 };
    std::atomic<int> ab { 0 };
    juce::String userName, slotName[2];
    std::atomic<bool> resetPending { false }; // set by prepareToPlay, taken by the first block after it
    struct Engine;
    std::unique_ptr<Engine> engine; // allocated in the constructor and prepareToPlay, never on the audio thread
};

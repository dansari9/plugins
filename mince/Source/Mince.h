// mince: thirteen effects one after another, each on its own lane of sixteen steps. Engine.h is the sound (a line-for-line port of the
// site's), Face.h the picture, MinceEditor.cpp the gestures; this is the plug-in around them.
//
// Who owns what. The host owns the parameters: mix, swing, step length, which pattern, which lanes are on. The project owns the
// rest: eight patterns, kept here as `score` under a lock that the audio thread never takes. It is sent there whole (Latest).
#pragma once
#include "Feed.h"
#include "Presets.h"
#include <juce_audio_utils/juce_audio_utils.h>

class MinceProcessor final : public juce::AudioProcessor
{
public:
    MinceProcessor();

    void prepareToPlay(double, int) override;
    void releaseResources() override {}
    void reset() override { restart.store(true, std::memory_order_release); }
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;
    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override { process(audio, false); }
    void processBlockBypassed(juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override { process(audio, true); }
    juce::AudioProcessorParameter* getBypassParameter() const override { return parameters[Bypass]; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 30.0; } // the longest an echo or a verb rings on
    int getNumPrograms() override { return static_cast<int>(mince::presets().size()); }
    int getCurrentProgram() override { return preset.load(); }
    void setCurrentProgram(int) override;
    const juce::String getProgramName(int) override;
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // FROZEN: the parameters' order, for hosts that count them; new ones only ever go at the end.
    enum Param { Mix, Swing, Rate, PatternParam, FirstLane, Bypass = FirstLane + 10, LaterLanes, numParams = LaterLanes + 3 };
    static const std::array<const char*, numParams> ids;
    // The switch of a lane. Ring, phaser and mod came later than the lanes they sit between.
    static constexpr int switchOf(int lane) { return lane < mince::Ring ? FirstLane + lane : lane <= mince::Mod ? LaterLanes + lane - mince::Ring : FirstLane + lane - 3; }
    int value(int p) const { return juce::roundToInt(raw[static_cast<std::size_t>(p)]->load(std::memory_order_relaxed)); }
    unsigned lanesOn() const;
    void set(int p, int v); // one gesture, if it changes anything

    // Everything one step of undo gives back.
    struct Shot
    {
        mince::Bank patterns {};
        int pattern = 0, rate = 1, swing = 50, mix = 100;
        unsigned on = (1u << mince::numLanes) - 1;
        int preset = 0;
        bool operator==(const Shot& o) const { return pattern == o.pattern && rate == o.rate && swing == o.swing && mix == o.mix && on == o.on && preset == o.preset && patterns == o.patterns; }
        bool operator!=(const Shot& o) const { return !(*this == o); }
    };
    void recall(const Shot&);                    // all of it, at once
    static Shot shotOf(int presetIndex);
    mince::Bank patterns() const;
    void write(const mince::Bank&);              // the window's strokes, as they are drawn
    void touched() { updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true)); } // the project has changed
    int revision() const { return revisions.load(std::memory_order_acquire); } // counts what replaced the patterns other than the window

    static constexpr int stateVersion = 1;
    juce::AudioProcessorValueTreeState apvts;
    std::atomic<int> editorWidth { 0 }, preset { 0 };
    std::int32_t seed() const;

    // The audio thread's side of the window.
    mince::Latest<mince::Frame> frames;
    mince::Columns columns;
    mince::Takes takes;
    mince::Capture capture;
    std::array<std::atomic<std::uint64_t>, mince::numLanes> holds {}; // mince::packed
    double (*clockMs)() = [] { return juce::Time::getMillisecondCounterHiRes(); };

    std::vector<Shot> back, forward; // undo and redo, the window's; they outlive it, but are not saved

private:
    void process(juce::AudioBuffer<float>&, bool hostBypass);
    bool listen(bool playing, float peak, int count);

    std::array<juce::RangedAudioParameter*, numParams> parameters {};
    std::array<std::atomic<float>*, numParams> raw {};

    mince::Score score; // guarded by stateLock
    mince::Latest<mince::Score> outbox;
    std::atomic<int> revisions { 0 };
    void send(); // score, to the audio thread

    // the audio thread's own
    std::unique_ptr<mince::Engine> engine;
    std::atomic<bool> restart { true };
    bool unsent = true, rolled = false, wasActive = false;
    int asked = 0, jumps = 0;
    double bypassed = 0, bypassStep = 1, awake = 0, settling = 0, hush = 0, sinceSound = 0; // the last four in seconds
    std::array<std::uint64_t, mince::numLanes> held {};
    static constexpr int chunk = 512;
    std::array<float, chunk> inL {}, inR {}, outL {}, outR {};

    void serialize(juce::MemoryBlock&);
    struct Transaction;
    juce::CriticalSection txLock;             // writers only, may call the host
    mutable juce::CriticalSection stateLock;  // short reads, never across a call to the host
    bool busy = false;
    juce::MemoryBlock committed;
};

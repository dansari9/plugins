#pragma once
#include "Parameters.h"
#include "chain/ReorderCrossfader.h"
#include "dsp/common/Delay.h"
#include "dsp/common/LoudnessMeter.h"
#include "dsp/common/Oversampler.h"
#include "dsp/common/Smoother.h"
#include "dsp/master/Master.h"
#include "dsp/modules/Push.h"
#include "dsp/modules/SubHiss.h"
#include "presets/StateIO.h"
#include <array>
#include <atomic>
#include <mutex>
#include <unordered_map>

// snap: drum multi-FX by daveydidit. Parameter table in Parameters.cpp, session state in presets/StateIO.
class SnapProcessor : public juce::AudioProcessor,
                      private juce::AudioProcessorValueTreeState::Listener,
                      private juce::ValueTree::Listener,
                      private juce::AsyncUpdater
{
public:
    SnapProcessor();
    ~SnapProcessor() override;
    void prepareToPlay(double sampleRate, int blockSize) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return snap::spaceConstants::maxTailSeconds(); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter("bypass"); }
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // Loudness Match: BS.1770 short-term loudness of the plug-in input and of the signal right before Output.
    float inputLufs() const { return inputMeter.lufs(); }
    float preOutputLufs() const { return master.preOutputLufs(); }
    void matchLoudness(); // message thread: sets Output so the output is as loud as the input
    bool clipping() const { return master.clipping(); }

    // Session controls (thread-safe against concurrent host state save/load). Order, locks and snapshots are session
    // state (saved with the host session), not parameters. Order changes, preset loads and snapshot recalls are undo steps.
    snap::ChainOrder order() const;
    void setOrder(const snap::ChainOrder&);
    bool locked(int group) const; // group: snap::Module index or snap::masterLock
    void setLocked(int group, bool on);
    void storeSnapshot(int slot);
    bool recallSnapshot(int slot); // false if the slot is empty
    bool hasSnapshot(int slot) const;
    bool loadPreset(const void* data, int size); // a state blob; keeps locks, locked groups and the session toggles
    void beginUndoStep();                        // the editor calls this at the start of each gesture
    bool undo();
    bool redo();
    bool canUndo() const;
    bool canRedo() const;
    int undoDepth() const;
    void clearUndoHistory();
    juce::var stateProperty(const juce::Identifier& key, const juce::var& fallback = {}) const;
    void setStateProperty(const juce::Identifier& key, const juce::var& value, bool withUndo = false);
    bool reordering() const { return middle.transitioning(); } // audio thread state, for tests and the display
    int reorderFadeSamples() const { return middle.fadeSamples(); }

    juce::UndoManager undoManager;
    juce::AudioProcessorValueTreeState apvts;

    // Display feed for the editor's 30 Hz visualizers: written by the audio thread with relaxed atomic stores (no locks,
    // no allocation), read by the message thread.
    struct Display
    {
        static constexpr int scopeSize = 2048;
        std::array<std::atomic<float>, scopeSize> scope {}; // the mono input after In gain, at the base rate
        std::atomic<int> scopeWrite { 0 };
        std::atomic<float> inPeak { 0 }, outPeak { 0 };      // linear peaks since the editor last took them
        std::atomic<float> pressDownDb { 0 }, pressUpDb { 0 }; // press gain readouts (downward <= 0, upward >= 0)
        std::atomic<float> pushLimitDb { 0 };                // push limiter reduction (<= 0)
        // Linear peaks since the editor last took them: space's wet, drive's input and what it added, push's likewise.
        std::atomic<float> spaceWet { 0 }, driveIn { 0 }, driveAdded { 0 }, pushIn { 0 }, pushAdded { 0 };
        std::array<std::atomic<int>, 2> hits {};             // sub and hiss detector hits so far
        std::atomic<unsigned> blocks { 0 };                  // processBlock calls so far (the editor's "audio is flowing")
    } display;

private:
    // Every parameter, read once per block; Magnitude pulls the scaled ones toward neutral.
    struct Control
    {
        const snap::ParamSpec* spec;
        std::atomic<float>* raw;
    };
    float value(std::string_view id) const; // host units, Magnitude applied
    bool on(std::string_view id) const { return value(id) > 0.5f; }
    float active(std::string_view onId, bool bypassed) const { return on(onId) && !bypassed ? 1.0f : 0.0f; } // module amount factor
    snap::SubHiss::Settings subHissSettings(bool bypassed) const;
    snap::Space::Settings spaceSettings(bool bypassed) const;
    void setModuleParams(bool bypassed);
    snap::Master::Params masterParams(bool bypassed) const;
    void setLowLatency(bool);
    int factorFor(bool low) const { return *oversampling > 0.5f && !low ? 1 << snap::constants::oversamplingStages : 1; }
    static int latencyFor(bool low, double fs, int f, int osLat);
    int latencyFor(bool low) const { return latencyFor(low, sampleRate, factor.load(std::memory_order_acquire), osLatency); }
    void parameterChanged(const juce::String&, float) override; // low_latency / oversampling: async latency or re-prepare
    void valueTreePropertyChanged(juce::ValueTree&, const juce::Identifier&) override; // "order" -> audio thread
    void handleAsyncUpdate() override; // message thread: report the new latency, or re-prepare for a new oversampling factor
    void prepareImpl(double fs, int maxBlockSize, bool fromReprepare);
    void processAudio(juce::AudioBuffer<float>&, bool forceBypass);
    void resetDsp();
    void commit() { apvts.copyState(); } // flushes parameter changes into the tree, so they join the current undo step

    static constexpr int subBlock = 64; // the chain runs in short slices so the display trace stays fine-grained
    std::atomic<float>*magnitude, *bypass, *lowLatency, *oversampling;
    std::unordered_map<std::string_view, Control> controls;
    mutable std::recursive_mutex stateMutex; // never locked on the audio thread
    std::mutex prepareMutex;                 // serialises prepareToPlay, re-prepare and releaseResources
    snap::Locks locks {};
    snap::Snapshots snapshots;
    std::atomic<int> requestedOrder { snap::pack(snap::defaultChainOrder) };
    std::atomic<int> inStateLoad { 0 };
    std::atomic<bool> stateLoadTouchedConfig { false };
    std::atomic<bool> prepared { false };
    std::atomic<bool> needsReset { false };
    std::atomic<int> factor { 1 }; // oversampling factor the chain was prepared for
    double sampleRate = 48000;
    int preparedBlockSize = subBlock;
    int osLatency = 0;
    bool lowLatencyNow = false; // the mode the chain currently runs in (audio thread)
    snap::Oversampler os;
    snap::Delay chainPad; // whatever the constant latency has left over after the stages
    snap::Smoother inGainDb;
    snap::SubHiss subHiss;
    snap::ReorderCrossfader middle; // shift, space, press, drive in the stored order
    snap::Push push;
    juce::AudioBuffer<float> postBus; // sub/hiss Post layers, delayed to meet the chain just before Clip
    snap::Delay postDelay;
    snap::Master master;
    snap::LoudnessMeter inputMeter;
};

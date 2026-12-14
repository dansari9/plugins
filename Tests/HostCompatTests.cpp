#include "Check.h"
#include "PluginProcessor.h"
#include "chain/Latency.h"
#include "loops/Loops.h"
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

// Host-compatibility & stability regression tests:
// - setStateInformation with oversampling=1 (pre-prepare, post-prepare, cross-thread with prepareToPlay / processBlock)
// - prepareToPlay across changing sample rates (44.1-192 kHz, invalid/extreme rates) and block sizes
// - 0-sample, 1-sample, odd, and oversized (> maxBlockSize) buffers, plus block-size invariance
// - mono/stereo layout changes (1->1, 2->2, 1->2), extra/mismatched channels
// - processBlockBypassed (constant latency, click-free, leaves bypass param untouched, zero allocs)
// - reset() (clears tails/delays/meters cleanly with zero allocations, safe concurrently)
// - offline render (setNonRealtime(true): deterministic Space IR swap without stale-IR crossfade)
namespace
{
using Proc = SnapProcessor;
using snap::ChainOrder;
using enum snap::Module;

void set(Proc& p, const char* id, float v)
{
    auto* param = p.apvts.getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1(v));
}

void setAll(Proc& p, std::initializer_list<std::pair<const char*, float>> values)
{
    for (auto& [id, v] : values)
        set(p, id, v);
}

void prepareLayout(Proc& p, double fs, int block, int inCh, int outCh)
{
    juce::AudioProcessor::BusesLayout l;
    l.inputBuses.add(juce::AudioChannelSet::canonicalChannelSet(inCh));
    l.outputBuses.add(juce::AudioChannelSet::canonicalChannelSet(outCh));
    CHECK(p.setBusesLayout(l));
    p.setPlayConfigDetails(inCh, outCh, fs, block);
    p.prepareToPlay(fs, block);
}

float sourceSample(int i, double fs)
{
    static const auto loop = loops::make(1, 48000, 4);
    return 0.5f * loop.getSample(0, (int) ((long) i * 48000 / (long) fs) % loop.getNumSamples());
}

bool allFiniteAndBounded(const juce::AudioBuffer<float>& b, float limit = 32.0f)
{
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float x = b.getSample(c, i);
            if (!std::isfinite(x) || std::abs(x) > limit)
                return false;
        }
    return true;
}

std::vector<float> renderBlocks(Proc& p, double fs, int ch, int totalSamples, const std::vector<int>& blockSizes,
                                bool bypassed = false, bool checkAllocs = true)
{
    std::vector<float> out((size_t) totalSamples * (size_t) ch, 0.0f);
    juce::MidiBuffer midi;
    if (checkAllocs)
        takeAudioAllocations();
    int pos = 0;
    size_t idx = 0;
    while (pos < totalSamples)
    {
        const int want = blockSizes[idx++ % blockSizes.size()];
        const int len = want == 0 ? 0 : std::min(want, totalSamples - pos);
        juce::AudioBuffer<float> buf(ch, len);
        for (int c = 0; c < ch; ++c)
            for (int i = 0; i < len; ++i)
                buf.setSample(c, i, sourceSample(pos + i, fs) * (c == 0 ? 1.0f : 0.8f));
        if (checkAllocs)
            setAudioThread(true);
        if (bypassed)
            p.processBlockBypassed(buf, midi);
        else
            p.processBlock(buf, midi);
        if (checkAllocs)
            setAudioThread(false);
        CHECK(allFiniteAndBounded(buf));
        for (int c = 0; c < ch; ++c)
            for (int i = 0; i < len; ++i)
                out[(size_t) (pos + i) * (size_t) ch + (size_t) c] = buf.getSample(c, i);
        pos += len;
    }
    if (checkAllocs)
        CHECK(takeAudioAllocations() == 0);
    return out;
}

const std::initializer_list<std::pair<const char*, float>> activeChain {
    { "sub_amt", 50 }, { "hiss_amt", 40 }, { "shift_amt", 30 }, { "space_amt", 45 }, { "press_amt", 55 },
    { "drive_amt", 50 }, { "push_amt", 45 }, { "sub_sens", 85 }, { "hiss_sens", 85 }, { "tone", 35 },
    { "air", 40 }, { "attack", 30 }, { "sustain", -25 }, { "clip_on", 1 }
};

void testOversamplingStateLoadAndConcurrency()
{
    // Build state blobs for oversampling=1, oversampling=0, and low_latency=1.
    juce::MemoryBlock osState, baseState, lowState;
    {
        Proc s;
        setAll(s, activeChain);
        s.setOrder({ drive, press, space, shift });
        set(s, "oversampling", 1);
        s.getStateInformation(osState);
        set(s, "oversampling", 0);
        s.setOrder(snap::defaultChainOrder);
        s.getStateInformation(baseState);
        set(s, "low_latency", 1);
        s.getStateInformation(lowState);
    }

    // 1. Pre-prepare setStateInformation(oversampling=1) -> prepareToPlay at multiple rates -> process -> flushMessages.
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        Proc p;
        CHECK(p.getLatencySamples() == snap::chainLatency(48000.0, false));
        p.setStateInformation(osState.getData(), (int) osState.getSize());
        prepareLayout(p, fs, 64, 2, 2);
        const int over = p.getLatencySamples();
        CHECK(over > snap::chainLatency(fs, false));
        flushMessages();
        CHECK(p.getLatencySamples() == over);
        renderBlocks(p, fs, 2, 2048, { 64 });
    }

    // 2. Post-prepare setStateInformation(oversampling=1) defers re-prepare to message queue (never synchronous).
    {
        Proc p;
        prepareLayout(p, 48000.0, 128, 2, 2);
        const int normal = p.getLatencySamples();
        p.setStateInformation(osState.getData(), (int) osState.getSize());
        CHECK(p.getLatencySamples() == normal); // deferred, not synchronous inside setStateInformation
        flushMessages();
        const int over = p.getLatencySamples();
        CHECK(over > normal);
        renderBlocks(p, 48000.0, 2, 2048, { 128 });
        p.setStateInformation(baseState.getData(), (int) baseState.getSize());
        CHECK(p.getLatencySamples() == over);
        flushMessages();
        CHECK(p.getLatencySamples() == normal);
    }

    // 3. Cross-thread race stress (reproduces headless host calling setStateInformation + prepareToPlay off-message-thread
    //    while AsyncUpdater runs handleAsyncUpdate on the message thread).
    {
        Proc p;
        prepareLayout(p, 48000.0, 64, 2, 2);
        std::atomic<bool> done { false };
        std::atomic<bool> ok { true };
        std::thread hostThread([&] {
            const std::array<double, 3> rates { 44100.0, 48000.0, 96000.0 };
            const std::array<int, 3> blocks { 32, 64, 256 };
            juce::MidiBuffer midi;
            for (int i = 0; i < 24; ++i)
            {
                const auto& blob = (i % 3 == 0) ? osState : (i % 3 == 1) ? baseState : lowState;
                p.setStateInformation(blob.getData(), (int) blob.getSize());
                const double fs = rates[(size_t) (i % 3)];
                const int blk = blocks[(size_t) ((i / 3) % 3)];
                p.setPlayConfigDetails(2, 2, fs, blk);
                p.prepareToPlay(fs, blk);
                juce::AudioBuffer<float> buf(2, blk);
                for (int c = 0; c < 2; ++c)
                    for (int s = 0; s < blk; ++s)
                        buf.setSample(c, s, sourceSample(s, fs));
                p.processBlock(buf, midi);
                if (!allFiniteAndBounded(buf))
                    ok.store(false);
            }
            done.store(true, std::memory_order_release);
        });

        while (!done.load(std::memory_order_acquire))
        {
            flushMessages();
            juce::MemoryBlock snap;
            p.getStateInformation(snap);
            if (snap.getSize() == 0)
                ok.store(false);
            std::this_thread::yield();
        }
        hostThread.join();
        flushMessages();
        CHECK(ok.load());
    }

    // 4. Audio thread processing continuously while background thread loads states / snapshots / locks
    //    and message thread dispatches updates + drives an open Editor.
    {
        Proc p;
        prepareLayout(p, 48000.0, 64, 2, 2);
        std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
        std::atomic<bool> stop { false };
        std::atomic<bool> audioOk { true };
        takeAudioAllocations();

        std::thread audioThread([&] {
            juce::AudioBuffer<float> buf(2, 64);
            juce::MidiBuffer midi;
            int frame = 0;
            while (!stop.load(std::memory_order_acquire))
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < 64; ++i)
                        buf.setSample(c, i, sourceSample(frame + i, 48000.0));
                setAudioThread(true);
                p.processBlock(buf, midi);
                setAudioThread(false);
                if (!allFiniteAndBounded(buf))
                    audioOk.store(false);
                frame += 64;
            }
        });

        std::thread stateThread([&] {
            for (int i = 0; i < 20; ++i)
            {
                const auto& blob = (i % 3 == 0) ? osState : (i % 3 == 1) ? lowState : baseState;
                p.setStateInformation(blob.getData(), (int) blob.getSize());
                p.setLocked(i % 6, (i % 2) == 0);
                p.storeSnapshot(i % 4);
                (void) p.recallSnapshot((i + 1) % 4);
                juce::MemoryBlock tmp;
                p.getStateInformation(tmp);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });

        for (int i = 0; i < 40; ++i)
        {
            flushMessages();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        stateThread.join();
        stop.store(true, std::memory_order_release);
        audioThread.join();
        flushMessages();
        editor.reset();
        CHECK(audioOk.load());
        CHECK(takeAudioAllocations() == 0);
    }
}

void testPrepareRatesAndBlockSizes()
{
    Proc p;
    setAll(p, activeChain);
    const std::array<double, 6> rates { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
    const std::array<int, 6> blocks { 1, 13, 64, 127, 512, 1024 };

    for (size_t i = 0; i < rates.size(); ++i)
    {
        const double fs = rates[i];
        const int blk = blocks[i];
        set(p, "oversampling", (float) (i % 2));
        set(p, "low_latency", (float) (i % 3 == 2));
        prepareLayout(p, fs, blk, 2, 2);
        flushMessages();
        const int expectedLat = (i % 3 == 2) ? 64 : p.getLatencySamples();
        CHECK(p.getLatencySamples() == expectedLat && expectedLat > 0);
        if (i % 3 != 2 && i % 2 == 0)
            CHECK(p.getLatencySamples() == snap::chainLatency(fs, false));
        renderBlocks(p, fs, 2, std::max(blk * 4, 256), { blk });
    }

    // Extreme / invalid sample rates and block sizes must sanitize safely without crash or NaN.
    set(p, "oversampling", 0);
    set(p, "low_latency", 0);
    for (double badFs : { 0.0, -48000.0, 1.0, 1.0e9, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() })
    {
        prepareLayout(p, badFs, 0, 2, 2);
        renderBlocks(p, 48000.0, 2, 128, { 32 });
    }

    // releaseResources() followed by processBlock() outputs clean silence with zero allocations, then recovers on re-prepare.
    p.releaseResources();
    {
        juce::AudioBuffer<float> buf(2, 64);
        buf.clear();
        for (int i = 0; i < 64; ++i)
            buf.setSample(0, i, 0.5f), buf.setSample(1, i, -0.5f);
        juce::MidiBuffer midi;
        takeAudioAllocations();
        setAudioThread(true);
        p.processBlock(buf, midi);
        setAudioThread(false);
        CHECK(takeAudioAllocations() == 0);
        CHECK(buf.getMagnitude(0, 64) == 0.0f);
    }
    prepareLayout(p, 48000.0, 64, 2, 2);
    const auto recovered = renderBlocks(p, 48000.0, 2, 4096, { 64 });
    float peak = 0.0f;
    for (float y : recovered)
        peak = std::max(peak, std::abs(y));
    CHECK(peak > 0.05f);
}

void testOddOneSampleAndOversizedBuffers()
{
    // Prepared with small maxBlockSize (32), then fed 0, 1, odd, and oversized (> 32) buffers.
    for (bool os : { false, true })
    {
        constexpr double fs = 48000.0;
        constexpr int total = 4800;
        const auto runWith = [&](int prepBlock, const std::vector<int>& sizes) {
            Proc p;
            setAll(p, activeChain);
            set(p, "oversampling", os ? 1.0f : 0.0f);
            p.setNonRealtime(true);
            prepareLayout(p, fs, prepBlock, 2, 2);
            return renderBlocks(p, fs, 2, total, sizes);
        };

        const auto ref64 = runWith(64, { 64 });
        const auto blk1 = runWith(32, { 1 });
        const auto blkOdd = runWith(32, { 0, 1, 3, 7, 13, 31, 63, 64, 65, 127, 257, 511 });
        CHECK(ref64.size() == blk1.size() && ref64.size() == blkOdd.size());

        float diff1 = 0.0f, diffOdd = 0.0f;
        for (size_t i = 0; i < ref64.size(); ++i)
        {
            diff1 = std::max(diff1, std::abs(ref64[i] - blk1[i]));
            diffOdd = std::max(diffOdd, std::abs(ref64[i] - blkOdd[i]));
        }
        CHECK(diff1 <= 1.0e-5f);
        CHECK(diffOdd <= 1.0e-5f);
    }
}

void testMonoStereoLayoutsAndChannels()
{
    Proc p;
    const auto layout = [](juce::AudioChannelSet in, juce::AudioChannelSet out) {
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add(in);
        l.outputBuses.add(out);
        return l;
    };
    CHECK(p.isBusesLayoutSupported(layout(juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())));
    CHECK(p.isBusesLayoutSupported(layout(juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())));
    CHECK(p.isBusesLayoutSupported(layout(juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo())));
    CHECK(!p.isBusesLayoutSupported(layout(juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())));
    CHECK(!p.isBusesLayoutSupported(layout(juce::AudioChannelSet::disabled(), juce::AudioChannelSet::stereo())));
    CHECK(!p.isBusesLayoutSupported(layout(juce::AudioChannelSet::stereo(), juce::AudioChannelSet::disabled())));
    CHECK(!p.isBusesLayoutSupported(layout(juce::AudioChannelSet::quadraphonic(), juce::AudioChannelSet::quadraphonic())));

    // 1->2 mono-in, stereo-out: neutral produces exact dual-mono at reported latency; Space creates true stereo spread;
    // non-finite input on ch 0 is sanitized before duplicating to ch 1.
    {
        Proc m2s;
        prepareLayout(m2s, 48000.0, 64, 1, 2);
        const int lat = m2s.getLatencySamples();
        const int total = lat + 1024;
        juce::AudioBuffer<float> full(2, total);
        juce::MidiBuffer midi;
        takeAudioAllocations();
        for (int pos = 0; pos < total; pos += 64)
        {
            const int len = std::min(64, total - pos);
            juce::AudioBuffer<float> buf(2, len);
            for (int i = 0; i < len; ++i)
            {
                buf.setSample(0, i, sourceSample(pos + i, 48000.0));
                buf.setSample(1, i, 999.0f); // uninitialized garbage on unused input ch 1 must be ignored
            }
            setAudioThread(true);
            m2s.processBlock(buf, midi);
            setAudioThread(false);
            for (int c = 0; c < 2; ++c)
                full.copyFrom(c, pos, buf, c, 0, len);
        }
        CHECK(takeAudioAllocations() == 0);
        float maxErr = 0.0f, maxLrDiff = 0.0f;
        for (int i = 0; i + lat < total; ++i)
        {
            const float l = full.getSample(0, i + lat), r = full.getSample(1, i + lat);
            maxErr = std::max(maxErr, std::abs(l - sourceSample(i, 48000.0)));
            maxLrDiff = std::max(maxLrDiff, std::abs(l - r));
        }
        CHECK(maxErr == 0.0f && maxLrDiff == 0.0f);

        // Non-finite ch 0 in 1->2 must not poison ch 1.
        {
            juce::AudioBuffer<float> bad(2, 64);
            bad.clear();
            bad.setSample(0, 0, std::numeric_limits<float>::quiet_NaN());
            bad.setSample(0, 1, std::numeric_limits<float>::infinity());
            bad.setSample(1, 0, std::numeric_limits<float>::quiet_NaN());
            m2s.processBlock(bad, midi);
            CHECK(allFiniteAndBounded(bad));
        }

        // Active stereo Space on 1->2 produces genuine stereo width (L != R).
        setAll(m2s, { { "space_amt", 80 }, { "space_type", 6 }, { "space_width", 100 } });
        m2s.setNonRealtime(true);
        m2s.reset();
        float stereoDiff = 0.0f;
        for (int pos = 0; pos < 8192; pos += 64)
        {
            juce::AudioBuffer<float> buf(2, 64);
            for (int i = 0; i < 64; ++i)
                buf.setSample(0, i, sourceSample(pos + i, 48000.0)), buf.setSample(1, i, 0.0f);
            m2s.processBlock(buf, midi);
            CHECK(allFiniteAndBounded(buf));
            for (int i = 0; i < 64; ++i)
                stereoDiff = std::max(stereoDiff, std::abs(buf.getSample(0, i) - buf.getSample(1, i)));
        }
        CHECK(stereoDiff > 1.0e-3f);
    }

    // Dynamic layout transitions on the same instance: 2->2 -> 1->1 -> 1->2 -> 2->2.
    {
        Proc dyn;
        setAll(dyn, activeChain);
        for (auto [inCh, outCh] : std::array<std::pair<int, int>, 4> { { { 2, 2 }, { 1, 1 }, { 1, 2 }, { 2, 2 } } })
        {
            prepareLayout(dyn, 48000.0, 64, inCh, outCh);
            renderBlocks(dyn, 48000.0, outCh, 1024, { 64 });
        }

        // Extra channels (4ch buffer on 2->2 instance) are cleared; mismatched (1ch) and 0ch buffers are safe.
        juce::MidiBuffer midi;
        {
            juce::AudioBuffer<float> four(4, 64);
            for (int c = 0; c < 4; ++c)
                for (int i = 0; i < 64; ++i)
                    four.setSample(c, i, c < 2 ? sourceSample(i, 48000.0) : 0.75f);
            takeAudioAllocations();
            setAudioThread(true);
            dyn.processBlock(four, midi);
            setAudioThread(false);
            CHECK(takeAudioAllocations() == 0);
            CHECK(allFiniteAndBounded(four));
            CHECK(four.getMagnitude(2, 0, 64) == 0.0f && four.getMagnitude(3, 0, 64) == 0.0f);
        }
        {
            juce::AudioBuffer<float> one(1, 64);
            for (int i = 0; i < 64; ++i)
                one.setSample(0, i, 0.5f);
            dyn.processBlock(one, midi);
            CHECK(one.getMagnitude(0, 0, 64) == 0.0f);
        }
        {
            juce::AudioBuffer<float> empty(0, 64);
            dyn.processBlock(empty, midi);
        }
    }
}

void testProcessBlockBypassed()
{
    constexpr double fs = 48000.0;
    for (int mode = 0; mode < 3; ++mode) // 0=normal, 1=low_latency, 2=oversampling
    {
        Proc p;
        setAll(p, activeChain);
        set(p, "in_gain", 6.0f);
        set(p, "out_gain", -6.0f);
        set(p, "low_latency", mode == 1 ? 1.0f : 0.0f);
        set(p, "oversampling", mode == 2 ? 1.0f : 0.0f);
        prepareLayout(p, fs, 64, 2, 2);
        const int lat = p.getLatencySamples();
        const int total = lat + 24000; // 0.5 s past latency so ramp from active->bypassed finishes

        // Use a clean 1 kHz sine so half-band oversampling error is well-defined.
        const auto sine = [](int i) { return 0.5f * std::sin(2.0f * juce::MathConstants<float>::pi * 1000.0f * (float) i / (float) fs); };
        juce::MidiBuffer midi;
        std::vector<float> out((size_t) total);
        takeAudioAllocations();
        for (int pos = 0; pos < total; pos += 64)
        {
            const int len = std::min(64, total - pos);
            juce::AudioBuffer<float> buf(2, len);
            for (int i = 0; i < len; ++i)
                buf.setSample(0, i, sine(pos + i)), buf.setSample(1, i, sine(pos + i));
            setAudioThread(true);
            p.processBlockBypassed(buf, midi);
            setAudioThread(false);
            CHECK(allFiniteAndBounded(buf));
            for (int i = 0; i < len; ++i)
                out[(size_t) (pos + i)] = buf.getSample(0, i);
        }
        CHECK(takeAudioAllocations() == 0);
        // Bypass parameter must remain untouched (0).
        CHECK(p.apvts.getRawParameterValue("bypass")->load() < 0.5f);
        CHECK(p.getLatencySamples() == lat);

        // Steady-state output matches delayed input at exact reported latency.
        float maxErr = 0.0f;
        const int settle = (int) (0.25 * fs);
        for (int i = settle; i + lat < total; ++i)
            maxErr = std::max(maxErr, std::abs(out[(size_t) (i + lat)] - sine(i)));
        CHECK(maxErr <= (mode == 2 ? 1.0e-3f : 1.0e-6f));
    }

    // Smooth click-free transition when toggling between processBlock and processBlockBypassed on a DC/low-freq tone.
    {
        Proc p;
        setAll(p, { { "drive_amt", 80 }, { "press_amt", 70 }, { "in_gain", 12 }, { "out_gain", -6 }, { "clip_on", 1 } });
        prepareLayout(p, fs, 64, 2, 2);
        const int total = 48000;
        juce::MidiBuffer midi;
        std::vector<float> out;
        out.reserve((size_t) total);
        takeAudioAllocations();
        for (int pos = 0; pos < total; pos += 64)
        {
            juce::AudioBuffer<float> buf(2, 64);
            for (int i = 0; i < 64; ++i)
            {
                const float x = 0.4f * std::sin(2.0f * juce::MathConstants<float>::pi * 220.0f * (float) (pos + i) / (float) fs);
                buf.setSample(0, i, x), buf.setSample(1, i, x);
            }
            const bool hostBypass = (pos >= 16000 && pos < 32000);
            setAudioThread(true);
            if (hostBypass)
                p.processBlockBypassed(buf, midi);
            else
                p.processBlock(buf, midi);
            setAudioThread(false);
            out.insert(out.end(), buf.getReadPointer(0), buf.getReadPointer(0) + 64);
        }
        CHECK(takeAudioAllocations() == 0);
        // Check around both transition edges (shifted by latency) for clicks.
        const int lat = p.getLatencySamples();
        float worstStep = 0.0f;
        for (int edge : { 16000 + lat, 32000 + lat })
            for (int i = std::max(1, edge - 128); i < std::min(total, edge + 2048); ++i)
                worstStep = std::max(worstStep, std::abs(out[(size_t) i] - out[(size_t) (i - 1)]));
        CHECK(worstStep < 0.08f);
    }
}

void testReset()
{
    constexpr double fs = 48000.0;
    Proc p;
    setAll(p, { { "space_amt", 100 }, { "space_type", 6 }, { "space_decay", 100 }, { "sub_amt", 80 }, { "sub_sens", 100 } });
    prepareLayout(p, fs, 64, 2, 2);
    juce::MidiBuffer midi;

    // Feed an impulse burst to excite a long Space tail and Sub voice.
    for (int b = 0; b < 64; ++b)
    {
        juce::AudioBuffer<float> buf(2, 64);
        buf.clear();
        if (b == 0)
            for (int i = 0; i < 16; ++i)
                buf.setSample(0, i, 0.9f), buf.setSample(1, i, 0.9f);
        p.processBlock(buf, midi);
    }
    // Verify tail is clearly audible before reset.
    juce::AudioBuffer<float> tailCheck(2, 64);
    tailCheck.clear();
    p.processBlock(tailCheck, midi);
    CHECK(tailCheck.getMagnitude(0, 64) > 0.02f);

    // reset() must clear all tails, delays, voices, and meters with zero allocations.
    takeAudioAllocations();
    setAudioThread(true);
    p.reset();
    setAudioThread(false);
    CHECK(takeAudioAllocations() == 0);
    CHECK(p.inputLufs() <= snap::LoudnessMeter::silence);
    CHECK(p.preOutputLufs() <= snap::LoudnessMeter::silence);

    float afterResetPeak = 0.0f;
    for (int b = 0; b < 80; ++b) // covers full chain latency + tail
    {
        juce::AudioBuffer<float> silence(2, 64);
        silence.clear();
        setAudioThread(true);
        p.processBlock(silence, midi);
        setAudioThread(false);
        afterResetPeak = std::max(afterResetPeak, silence.getMagnitude(0, 64));
    }
    CHECK(afterResetPeak == 0.0f);
    CHECK(takeAudioAllocations() == 0);

    // Concurrent reset() while audio thread processes must never deadlock or allocate.
    std::atomic<bool> stop { false };
    std::thread resetter([&] {
        for (int i = 0; i < 30; ++i)
        {
            p.reset();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        stop.store(true, std::memory_order_release);
    });
    while (!stop.load(std::memory_order_acquire))
    {
        juce::AudioBuffer<float> buf(2, 64);
        for (int i = 0; i < 64; ++i)
            buf.setSample(0, i, sourceSample(i, fs)), buf.setSample(1, i, sourceSample(i, fs));
        setAudioThread(true);
        p.processBlock(buf, midi);
        setAudioThread(false);
        CHECK(allFiniteAndBounded(buf));
    }
    resetter.join();
    CHECK(takeAudioAllocations() == 0);
}

void testOfflineRender()
{
    constexpr double fs = 48000.0;
    constexpr int total = 16384;

    // Create Preset B state (different Space IR, different focus cutoffs, different chain order).
    juce::MemoryBlock presetB;
    {
        Proc b;
        setAll(b, { { "space_amt", 80 }, { "space_type", 6 }, { "space_decay", 75 }, { "space_focus_lo", 500 },
                    { "space_focus_hi", 6000 }, { "drive_amt", 40 }, { "press_amt", 40 } });
        b.setOrder({ drive, press, space, shift });
        b.getStateInformation(presetB);
    }

    // Reference: freshly prepared directly on Preset B in offline mode.
    Proc ref;
    ref.setStateInformation(presetB.getData(), (int) presetB.getSize());
    ref.setNonRealtime(true);
    prepareLayout(ref, fs, 128, 2, 2);
    const auto expected = renderBlocks(ref, fs, 2, total, { 128 }, false, false);

    // Reused instance: prepared on Preset A, processes audio, then switches to Preset B via setStateInformation + reset()
    // WITHOUT calling prepareToPlay(), and bounces offline.
    Proc reused;
    setAll(reused, { { "space_amt", 80 }, { "space_type", 0 }, { "space_decay", 20 }, { "space_focus_lo", 80 },
                     { "space_focus_hi", 16000 }, { "drive_amt", 10 }, { "press_amt", 10 } });
    reused.setOrder(snap::defaultChainOrder);
    prepareLayout(reused, fs, 128, 2, 2);
    renderBlocks(reused, fs, 2, 4096, { 128 }, false, false);

    reused.setStateInformation(presetB.getData(), (int) presetB.getSize());
    reused.setNonRealtime(true);
    reused.reset();
    const auto actual = renderBlocks(reused, fs, 2, total, { 128 }, false, false);

    float maxDiff = 0.0f;
    for (size_t i = 0; i < expected.size(); ++i)
        maxDiff = std::max(maxDiff, std::abs(expected[i] - actual[i]));
    CHECK(maxDiff <= 1.0e-5f);
}
} // namespace

void testHostCompat()
{
    testOversamplingStateLoadAndConcurrency();
    testPrepareRatesAndBlockSizes();
    testOddOneSampleAndOversizedBuffers();
    testMonoStereoLayoutsAndChannels();
    testProcessBlockBypassed();
    testReset();
    testOfflineRender();
}

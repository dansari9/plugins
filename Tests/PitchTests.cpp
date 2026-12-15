// PitchTests: drives the real PitchProcessor and PitchEditor without a host.
// Exit code 1 on failure.
//   PitchTests                        run full unit, spec.json parity, latency, state, DSP, and editor tests
//   PitchTests --shots <dir> [scale]  render native-ui.png and native-ui-preset.png (default scale 2.0)
#include "BinaryData.h"
#include "Pitch.h"
#include "core/PitchCore.h"
#include <juce_cryptography/juce_cryptography.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <thread>
#include <vector>

#ifndef PITCH_SPEC_JSON
 #define PITCH_SPEC_JSON "Source/core/spec.json"
#endif

// Real-time allocation check on audio thread (matches RustTests / CrumbTests harness)
static thread_local bool onAudioThread = false;
static std::atomic<int> audioAllocations { 0 };
static void countAllocation() { audioAllocations += onAudioThread ? 1 : 0; }
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
extern "C" void* __libc_malloc(size_t);
extern "C" void* __libc_calloc(size_t, size_t);
extern "C" void* __libc_realloc(void*, size_t);
extern "C" void* malloc(size_t n) noexcept { return countAllocation(), __libc_malloc(n); }
extern "C" void* calloc(size_t n, size_t s) noexcept { return countAllocation(), __libc_calloc(n, s); }
extern "C" void* realloc(void* p, size_t n) noexcept { return countAllocation(), __libc_realloc(p, n); }
#endif
void* operator new(std::size_t n)
{
    countAllocation();
    if (void* p = std::malloc(n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t n, std::align_val_t a)
{
    countAllocation();
    void* p = nullptr;
    if (posix_memalign(&p, std::max(sizeof(void*), (std::size_t) a), n == 0 ? 1 : n) == 0) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return countAllocation(), std::malloc(n == 0 ? 1 : n); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

static int failures = 0;
#define CHECK(c) ((c) ? (void) 0 : (void) (++failures, std::cerr << "FAIL " << __LINE__ << ": " #c "\n"))

using Proc = PitchProcessor;

static void setParam(Proc& p, const char* id, float v)
{
    auto* param = p.apvts.getParameter(id);
    CHECK(param != nullptr);
    if (param != nullptr)
        param->setValueNotifyingHost(param->convertTo0to1(v));
}

static float getParam(Proc& p, const char* id)
{
    return p.apvts.getRawParameterValue(id)->load();
}

static bool isAtDefaults(Proc& p)
{
    for (auto* param : p.getParameters())
        if (std::abs(param->getValue() - param->getDefaultValue()) > 1e-6f)
            return false;
    return true;
}

static void prepare(Proc& p, double fs, int block, int ch)
{
    juce::AudioProcessor::BusesLayout l;
    l.inputBuses.add(juce::AudioChannelSet::canonicalChannelSet(ch));
    l.outputBuses.add(juce::AudioChannelSet::canonicalChannelSet(ch));
    CHECK(p.setBusesLayout(l));
    p.setPlayConfigDetails(ch, ch, fs, block);
    p.prepareToPlay(fs, block);
}

static float harmonicSignal(int i, double fs)
{
    const double t = (double) i / fs;
    const double twoPi = juce::MathConstants<double>::twoPi;
    double y = 0.30 * std::sin(twoPi * 220.0 * t)
             + 0.18 * std::sin(twoPi * 440.0 * t + 0.4)
             + 0.10 * std::sin(twoPi * 660.0 * t + 1.1)
             + 0.06 * std::sin(twoPi * 1320.0 * t + 2.0);
    if (i >= 4000 && i < 4200)
        y += 0.25 * std::sin(twoPi * 1800.0 * t) * std::exp(-(double) (i - 4000) / 40.0);
    return (float) y;
}

template <typename In>
static std::vector<float> runAudio(Proc& p, int block, int ch, int samples, In in, bool poison = false, bool bypassed = false)
{
    juce::AudioBuffer<float> buffer(ch, 4096);
    juce::MidiBuffer midi;
    juce::Random sizes(7);
    std::vector<float> out;
    out.reserve((size_t) samples);
    for (int start = 0, n = 0; start < samples; start += n)
    {
        n = juce::jmin(samples - start, block > 0 ? block : 1 + sizes.nextInt(2048));
        buffer.setSize(ch, n, false, false, true);
        for (int c = 0; c < ch; ++c)
            for (int i = 0; i < n; ++i)
                buffer.setSample(c, i, in(start + i) * (c == 0 ? 1.0f : -0.8f));
        if (poison && (start / juce::jmax(1, n)) % 3 == 1)
        {
            buffer.setSample(0, n / 2, start % 2 ? NAN : INFINITY);
            buffer.setSample(ch - 1, 0, -INFINITY);
        }
        onAudioThread = true;
        if (bypassed) p.processBlockBypassed(buffer, midi);
        else p.processBlock(buffer, midi);
        onAudioThread = false;
        for (int i = 0; i < n; ++i)
            out.push_back(buffer.getSample(0, i));
    }
    return out;
}

static juce::MemoryBlock blob(const juce::String& xml)
{
    juce::MemoryOutputStream m;
    m.writeInt(0x21324356);
    m.writeInt((int) xml.getNumBytesAsUTF8());
    m.write(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    return m.getMemoryBlock();
}

static void loadState(Proc& p, const juce::MemoryBlock& m)
{
    p.setStateInformation(m.getData(), (int) m.getSize());
}

static juce::String sha(const juce::MemoryOutputStream& m)
{
    return juce::SHA256(m.getData(), m.getDataSize()).toHexString();
}

static juce::String pixelsHash(const juce::Image& image)
{
    const juce::Image argb = image.convertedToFormat(juce::Image::ARGB);
    const juce::Image::BitmapData d(argb, juce::Image::BitmapData::readOnly);
    juce::MemoryOutputStream m;
    for (int y = 0; y < d.height; ++y)
        m.write(d.getLinePointer(y), (size_t) (d.width * d.pixelStride));
    return sha(m);
}

static juce::Component* findById(juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id) return &root;
    for (auto* c : root.getChildren())
        if (auto* hit = findById(*c, id)) return hit;
    return nullptr;
}

static void pump(int ms = 1) { juce::MessageManager::getInstance()->runDispatchLoopUntil(ms); }

template <typename Ready>
static void pumpUntil(Ready ready, int limitMs = 2000)
{
    const double end = juce::Time::getMillisecondCounterHiRes() + limitMs;
    while (!ready() && juce::Time::getMillisecondCounterHiRes() < end) pump(5);
}

static int savePng(const juce::Image& image, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream out(file);
    return out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out) ? 0 : 1;
}

static juce::var loadSpecJson()
{
    const juce::File f(PITCH_SPEC_JSON);
    CHECK(f.existsAsFile());
    const auto parsed = juce::JSON::parse(f);
    CHECK(parsed.isObject());
    return parsed;
}

// ================================ 1. Identity & spec.json Parameter Contract ================================
static void testIdentityAndSpec()
{
    CHECK(JucePlugin_PluginCode == 0x50746368);       // 'Ptch'
    CHECK(JucePlugin_ManufacturerCode == 0x44776b73); // 'Dwks'
    CHECK(juce::String(JUCE_STRINGIFY(JucePlugin_AUMainType)) == "'aufx'");
    CHECK(juce::String(JUCE_STRINGIFY(JucePlugin_CFBundleIdentifier)) == "com.dripworks.pitch");
    CHECK(juce::String(JucePlugin_Name) == "Pitch");
    CHECK(juce::String(JucePlugin_Manufacturer) == "daveydidit");
    CHECK(juce::String(JucePlugin_VersionString) == "0.2.0");
    static_assert(JUCE_VST3_CAN_REPLACE_VST2 == 0 && JUCE_FORCE_USE_LEGACY_PARAM_IDS == 0, "frozen host-facing IDs");
    CHECK(!JucePlugin_IsSynth && !JucePlugin_WantsMidiInput);

    const auto spec = loadSpecJson();
    CHECK(spec["name"].toString() == "Pitch");
    CHECK(spec["version"].toString() == "0.2.0");

    const auto* specParams = spec["parameters"].getArray();
    CHECK(specParams != nullptr && specParams->size() == pitchplugin::numParams);

    Proc p;
    CHECK(p.getName() == "Pitch");
    CHECK(p.getParameters().size() == pitchplugin::numParams);
    CHECK(p.getLatencySamples() == 0);
    CHECK(p.getTailLengthSeconds() == 0.0);

    for (int i = 0; i < specParams->size(); ++i)
    {
        const auto& sp = (*specParams)[i];
        const juce::String id = sp["id"].toString();
        const juce::String type = sp["type"].toString();
        const int lo = (int) sp["min"];
        const int hi = (int) sp["max"];
        const int def = (int) sp["default"];

        auto* base = p.getParameters()[i];
        auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(base);
        CHECK(withId != nullptr && withId->paramID == id && withId->getVersionHint() == 1);

        auto* ranged = p.apvts.getParameter(id);
        CHECK(ranged != nullptr);
        const auto r = ranged->getNormalisableRange();
        CHECK(juce::roundToInt(r.start) == lo);
        CHECK(juce::roundToInt(r.end) == hi);
        CHECK(juce::roundToInt(ranged->convertFrom0to1(ranged->getDefaultValue())) == def);
        CHECK(juce::roundToInt(getParam(p, id.toRawUTF8())) == def);

        if (type == "int")
        {
            auto* intP = dynamic_cast<juce::AudioParameterInt*>(ranged);
            CHECK(intP != nullptr && intP->getRange().getStart() == lo && intP->getRange().getEnd() == hi);
        }
        else if (type == "choice")
        {
            auto* choiceP = dynamic_cast<juce::AudioParameterChoice*>(ranged);
            CHECK(choiceP != nullptr);
            const auto* choices = sp["choices"].getArray();
            CHECK(choices != nullptr && choiceP->choices.size() == choices->size());
            for (int c = 0; c < choices->size(); ++c)
                CHECK(choiceP->choices[c] == (*choices)[c].toString());
        }
    }

    // Verify stepped text formatting and Unicode minus parsing
    auto* pitchP = p.apvts.getParameter("pitch");
    CHECK(pitchP->getCurrentValueAsText() == "0 st");
    setParam(p, "pitch", 7);
    CHECK(pitchP->getCurrentValueAsText() == "+7 st");
    setParam(p, "pitch", -12);
    CHECK(pitchP->getCurrentValueAsText() == "-12 st");
    CHECK(juce::roundToInt(pitchP->convertFrom0to1(pitchP->getValueForText(juce::String::fromUTF8("−7 st")))) == -7);
    CHECK(juce::roundToInt(pitchP->convertFrom0to1(pitchP->getValueForText("+12"))) == 12);

    std::cout << "ok   identity & spec.json parameter contract (Ptch / Dwks / com.dripworks.pitch / 6 params)\n";
}

// ================================ 2. Presets Parity with spec.json ================================
static void testPresets()
{
    const auto spec = loadSpecJson();
    const auto* specPresets = spec["presets"].getArray();
    const auto* specGroups = spec["presetGroups"].getArray();
    CHECK(specPresets != nullptr && specPresets->size() == pitchplugin::numPresets);
    CHECK(specGroups != nullptr && specGroups->size() == 4);

    Proc p;
    CHECK(p.getNumPrograms() == specPresets->size());
    CHECK(p.getCurrentProgram() == 0 && p.presetName() == "init");

    // Verify group layout matches spec.json
    const auto& groups = pitchplugin::presetGroups();
    CHECK((int) groups.size() == specGroups->size());
    for (int g = 0; g < specGroups->size(); ++g)
    {
        const auto& sg = (*specGroups)[g];
        CHECK(juce::String(groups[(size_t) g].name) == sg["name"].toString());
        const auto* idxs = sg["indices"].getArray();
        CHECK(idxs != nullptr && (int) groups[(size_t) g].presets.size() == idxs->size());
        for (int k = 0; k < idxs->size(); ++k)
            CHECK(groups[(size_t) g].presets[(size_t) k] == (int) (*idxs)[k]);
    }

    // Quality is global: verify presets never overwrite it
    setParam(p, "quality", 2.0f); // medium
    for (int i = 0; i < specPresets->size(); ++i)
    {
        const auto& sp = (*specPresets)[i];
        p.setCurrentProgram(i);
        CHECK(p.getCurrentProgram() == i);
        CHECK(p.getProgramName(i) == sp["name"].toString());
        CHECK(p.presetName() == sp["name"].toString());

        const auto& params = sp["params"];
        CHECK(juce::roundToInt(getParam(p, "pitch"))   == (int) params["pitch"]);
        CHECK(juce::roundToInt(getParam(p, "fine"))    == (int) params["fine"]);
        CHECK(juce::roundToInt(getParam(p, "formant")) == (int) params["formant"]);
        CHECK(juce::roundToInt(getParam(p, "mix"))     == (int) params["mix"]);
        CHECK(juce::roundToInt(getParam(p, "fmode"))   == (int) params["fmode"]);
        CHECK(juce::roundToInt(getParam(p, "quality")) == 2); // unchanged!
    }

    // Stepping wraps cleanly
    p.setCurrentProgram(0);
    p.stepPreset(-1);
    CHECK(p.getCurrentProgram() == pitchplugin::numPresets - 1 && p.presetName() == "two oct dn");
    p.stepPreset(1);
    CHECK(p.getCurrentProgram() == 0 && p.presetName() == "init");

    // Editing a non-quality param marks preset custom; editing quality keeps preset name
    p.setCurrentProgram(4);
    CHECK(p.presetName() == "fifth up");
    setParam(p, "quality", 1.0f);
    CHECK(p.presetName() == "fifth up" && p.preset.load() == 4);
    setParam(p, "pitch", 5.0f);
    CHECK(p.presetName() == "custom" && p.preset.load() == -1);

    std::cout << "ok   presets match spec.json (16 presets across 4 groups, global quality preserved)\n";
}

// ================================ 3. Latency Reporting Per Quality ================================
static void testLatency()
{
    struct LatencySpy final : public juce::AudioProcessorListener
    {
        std::vector<int> reported;
        void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged(juce::AudioProcessor* proc, const ChangeDetails& details) override
        {
            if (details.latencyChanged)
                reported.push_back(proc->getLatencySamples());
        }
    };

    const double rates[] = { 44100.0, 48000.0, 96000.0, 192000.0 };
    const char* qNames[] = { "ultra", "high", "medium", "low" };
    constexpr int expected44_48[4] = { 1824, 1440, 432, 288 };

    for (double sr : rates)
    {
        pitchcore::PitchCore refCore;
        refCore.prepare(sr, 512, 2);

        Proc p;
        LatencySpy spy;
        p.addListener(&spy);
        prepare(p, sr, 512, 2);

        // prepareToPlay must report default quality (ultra) latency to the host
        CHECK(!spy.reported.empty() && spy.reported.back() == p.latencyForQuality(0));
        spy.reported.clear();

        for (int q = 0; q < 4; ++q)
        {
            refCore.setQuality(static_cast<pitchcore::Quality>(q));
            const int expected = refCore.latencySamples();
            setParam(p, "quality", (float) q);
            CHECK(p.latencyForQuality(q) == expected);
            CHECK(p.getLatencySamples() == expected);
            const int scale = sr > 112000 ? 4 : (sr > 56000 ? 2 : 1);
            CHECK(expected == scale * expected44_48[q]);
            CHECK(p.getLatencySamples() == scale * expected44_48[q]);

            // Check the real wet path against host PDC, including the first
            // input sample and a second impulse away from a frame boundary.
            refCore.reset();
            std::vector<float> impulse((size_t) (expected + 4096));
            impulse[0] = 1.0f;
            impulse[1729] = -0.75f;
            for (int pos = 0; pos < (int) impulse.size(); pos += 127)
            {
                float* block = impulse.data() + pos;
                refCore.process(&block, 1, std::min(127, (int) impulse.size() - pos));
            }
            double error = 0.0;
            for (int i = 0; i < (int) impulse.size(); ++i)
            {
                const double ideal = i == expected ? 1.0 : (i == expected + 1729 ? -0.75 : 0.0);
                error += std::pow(impulse[(size_t) i] - ideal, 2);
            }
            CHECK(error < 1.0e-10);
            std::printf("lat  %.0f Hz %-6s -> %d samples (%.2f ms)\n",
                        sr, qNames[q], p.getLatencySamples(), 1000.0 * p.getLatencySamples() / sr);
        }

        // Verify host latency-change notifications fired for each transition (0->1->2->3)
        CHECK(spy.reported.size() == 3);
        if (spy.reported.size() == 3)
        {
            CHECK(spy.reported[0] == p.latencyForQuality(1));
            CHECK(spy.reported[1] == p.latencyForQuality(2));
            CHECK(spy.reported[2] == p.latencyForQuality(3));
        }

        // Stepping back to ultra (3->0) must also notify host
        spy.reported.clear();
        setParam(p, "quality", 0.0f);
        CHECK(p.getLatencySamples() == p.latencyForQuality(0));
        CHECK(spy.reported.size() == 1 && spy.reported[0] == p.latencyForQuality(0));

        // Dynamic quality updates from a background thread use AsyncUpdater safely and notify host
        for (int nextQ : { 1, 2, 3, 0 })
        {
            spy.reported.clear();
            std::thread worker([&] { setParam(p, "quality", (float) nextQ); });
            worker.join();
            pumpUntil([&] { return p.getLatencySamples() == p.latencyForQuality(nextQ); });
            CHECK(p.getLatencySamples() == p.latencyForQuality(nextQ));
            CHECK(spy.reported.size() == 1 && spy.reported[0] == p.latencyForQuality(nextQ));
        }

        p.removeListener(&spy);
    }

    std::cout << "ok   latency per quality (1824/1440/432/288 at 44.1k & 48k, scaled at 96k & 192k, impulse and host notifications)\n";
}

// ================================ 4. State Save/Restore & <PTCH> Isolation ================================
static void testState()
{
    juce::Random r(12345);
    for (int n = 0; n < 30; ++n)
    {
        Proc a, b;
        prepare(a, 48000, 256, 2);
        prepare(b, 48000, 256, 2);

        setParam(a, "pitch",   (float) (r.nextInt(49) - 24));
        setParam(a, "fine",    (float) (r.nextInt(101) - 50));
        setParam(a, "formant", (float) (r.nextInt(49) - 24));
        setParam(a, "mix",     (float) r.nextInt(101));
        setParam(a, "fmode",   (float) r.nextInt(2));
        setParam(a, "quality", (float) r.nextInt(4));
        a.editorWidth = 464 + (n % 3) * 116;

        juce::MemoryBlock m, m2;
        a.getStateInformation(m);
        auto xml = juce::AudioProcessor::getXmlFromBinary(m.getData(), (int) m.getSize());
        CHECK(xml != nullptr && xml->hasTagName("PTCH") && xml->getIntAttribute("stateVersion") == 1);

        loadState(b, m);
        b.getStateInformation(m2);
        CHECK(m == m2);
        for (const char* id : pitchplugin::ids)
            CHECK(getParam(a, id) == getParam(b, id));
        CHECK(b.getLatencySamples() == a.getLatencySamples());
        CHECK(b.editorWidth.load() == a.editorWidth.load());

        if (n < 4)
        {
            prepare(a, 48000, 256, 2);
            prepare(b, 48000, 256, 2);
            const auto ya = runAudio(a, 256, 2, 4096, [](int i) { return harmonicSignal(i, 48000); });
            const auto yb = runAudio(b, 256, 2, 4096, [](int i) { return harmonicSignal(i, 48000); });
            CHECK(ya == yb);
        }
    }

    // Must reject other plug-in XML tags & hostile/malformed XML
    Proc p;
    setParam(p, "pitch", 7.0f);
    setParam(p, "formant", 3.0f);
    CHECK(pitchplugin::isFlatPitchXml(R"(<PTCH stateVersion="1"><PARAM id="pitch" value="5"/></PTCH>)"));
    for (auto* bad : {
             R"(<RUST stateVersion="1"><PARAM id="pitch" value="5"/></RUST>)",
             R"(<CRUMB stateVersion="4"><PARAM id="pitch" value="5"/></CRUMB>)",
             R"(<ARSONIST stateVersion="3"><PARAM id="pitch" value="5"/></ARSONIST>)",
             "<PTCH>&#x", "<PTCH><a></PTCH>", "<PTCH><PARAM id='pitch' value='3'/></BROKEN>",
             R"(<!DOCTYPE PTCH [<!ENTITY a "x">]><PTCH/>)", "<PTCH/>trailing", "junk<PTCH/>",
             "<PTCH x='1' x='2'/>" })
    {
        CHECK(!pitchplugin::isFlatPitchXml(bad));
        loadState(p, blob(bad));
        CHECK(getParam(p, "pitch") == 7.0f && getParam(p, "formant") == 3.0f);
    }

    // Truncated / empty / null state never crashes
    Proc g;
    juce::MemoryBlock good;
    p.getStateInformation(good);
    g.setStateInformation(nullptr, 0);
    g.setStateInformation(good.getData(), 0);
    for (size_t cut = 1; cut + 8 < good.getSize(); ++cut)
        g.setStateInformation(good.getData(), (int) cut);
    CHECK(isAtDefaults(g));

    std::cout << "ok   state round-trip & <PTCH> isolation\n";
}

// ================================ 5. DSP Processing Across All Qualities ================================
static void testDsp()
{
    const int pitches[] = { -24, -12, 0, 7, 24 };
    for (double sr : { 44100.0, 48000.0 })
    {
        for (int q = 0; q < 4; ++q)
        {
            for (int st : pitches)
            {
                Proc p;
                setParam(p, "quality", (float) q);
                setParam(p, "pitch", (float) st);
                setParam(p, "fine", st == 7 ? 15.0f : 0.0f);
                setParam(p, "formant", st == -12 ? -4.0f : 3.0f);
                setParam(p, "fmode", (q % 2 == 0) ? 0.0f : 1.0f);
                setParam(p, "mix", 100.0f);
                prepare(p, sr, 256, 2);

                audioAllocations = 0;
                const auto y = runAudio(p, 256, 2, 8192, [sr](int i) { return harmonicSignal(i, sr); });
                CHECK(audioAllocations.load() == 0);

                float peak = 0.0f;
                for (float v : y)
                {
                    CHECK(std::isfinite(v) && std::abs(v) < 10.0f);
                    peak = std::max(peak, std::abs(v));
                }
                CHECK(peak > 0.05f);
            }
        }
    }

    // NaN / Inf poison, variable block sizes, dynamic quality switch across all 4 levels, mono & stereo, zero audio-thread allocs
    for (int ch : { 1, 2 })
    {
        Proc p;
        p.setCurrentProgram(11); // chipmunk (+10 st, +8 formant, free)
        prepare(p, 48000, 512, ch);
        audioAllocations = 0;
        const auto y0 = runAudio(p, 0, ch, 4096, [](int i) { return harmonicSignal(i, 48000); }, true);
        setParam(p, "quality", 1.0f); // high (1440)
        const auto y1 = runAudio(p, 0, ch, 4096, [](int i) { return harmonicSignal(i, 48000); }, true);
        setParam(p, "quality", 2.0f); // medium (432)
        const auto y2 = runAudio(p, 0, ch, 4096, [](int i) { return harmonicSignal(i, 48000); }, true);
        setParam(p, "quality", 3.0f); // low (288)
        const auto y3 = runAudio(p, 0, ch, 4096, [](int i) { return harmonicSignal(i, 48000); }, true);
        const auto y4 = runAudio(p, 256, ch, 2048, [](int i) { return harmonicSignal(i, 48000); }, true, true); // bypassed
        CHECK(audioAllocations.load() == 0);
        for (const auto& vec : { y0, y1, y2, y3, y4 })
            for (float v : vec)
                CHECK(std::isfinite(v) && std::abs(v) < 100.0f);
    }

    // Dry mix (mix = 0%) and processBlockBypassed both align to reported latency across all 4 qualities
    for (int q : { 0, 1, 2, 3 })
    {
        Proc p;
        setParam(p, "quality", (float) q);
        setParam(p, "pitch", 12.0f);
        setParam(p, "mix", 0.0f);
        prepare(p, 48000, 128, 2);
        const int lat = p.getLatencySamples();
        const int total = lat + 2048;
        const auto y = runAudio(p, 128, 2, total, [](int i) { return harmonicSignal(i, 48000); });
        double maxErr = 0.0;
        for (int i = lat + 64; i < total; ++i)
            maxErr = std::max(maxErr, std::abs((double) y[(size_t) i] - (double) harmonicSignal(i - lat, 48000)));
        CHECK(maxErr < 1e-4);

        Proc pb;
        setParam(pb, "quality", (float) q);
        prepare(pb, 48000, 128, 2);
        CHECK(pb.getLatencySamples() == lat);
        const auto yb = runAudio(pb, 128, 2, total, [](int i) { return harmonicSignal(i, 48000); }, false, true);
        double maxBypassErr = 0.0;
        for (int i = lat + 64; i < total; ++i)
            maxBypassErr = std::max(maxBypassErr, std::abs((double) yb[(size_t) i] - (double) harmonicSignal(i - lat, 48000)));
        CHECK(maxBypassErr < 1e-6);

        // Active -> bypassed handoff: bypass ring stays warmed during processBlock so bypass aligns immediately
        Proc ph;
        setParam(ph, "quality", (float) q);
        setParam(ph, "pitch", 0.0f);
        prepare(ph, 48000, 128, 2);
        const int warm = 4096;
        (void) runAudio(ph, 128, 2, warm, [](int i) { return harmonicSignal(i, 48000); }, false, false);
        const auto yh = runAudio(ph, 128, 2, 1024, [warm](int i) { return harmonicSignal(warm + i, 48000); }, false, true);
        double maxHandoffErr = 0.0;
        for (int i = 0; i < 1024; ++i)
            maxHandoffErr = std::max(maxHandoffErr, std::abs((double) yh[(size_t) i] - (double) harmonicSignal(warm + i - lat, 48000)));
        CHECK(maxHandoffErr < 1e-6);
    }

    std::cout << "ok   DSP across all 4 qualities, mono/stereo, NaN poison, bypass, dry mix, 0 audio allocs\n";
}

// Check the first departure from unity, successive steps and a return to
// unity. A fourth difference strongly rejects the smoothly gliding partial
// but catches the old EQ dropout, IIR startup click and persistent images.
static void testPitchAutomation()
{
    constexpr int block = 64;
    constexpr int samples = 96000;
    for (int q = 0; q < 4; ++q)
    {
        pitchcore::PitchCore core;
        core.setQuality(static_cast<pitchcore::Quality>(q));
        core.prepare(48000, block, 2);
        const int latency = core.latencySamples();
        std::vector<float> left(samples), right(samples);
        for (int i = 0; i < samples; ++i)
            left[(size_t) i] = right[(size_t) i] = (float) (0.5 * std::sin(juce::MathConstants<double>::twoPi * 440 * i / 48000));
        constexpr int steps[] = { 0, 1, 2, 3, 5, 7, 5, 1, 0, -1 };
        audioAllocations = 0;
        for (int pos = 0; pos < samples; pos += block)
        {
            float* data[] { left.data() + pos, right.data() + pos };
            onAudioThread = true;
            core.setSemitones(steps[pos / 9600]);
            core.process(data, 2, block);
            onAudioThread = false;
        }
        CHECK(audioAllocations.load() == 0);
        CHECK(core.latencySamples() == latency);
        CHECK(left == right);
        double spike = 0.0, power = 0.0;
        for (size_t i = (size_t) latency + 4800; i < left.size(); ++i)
        {
            const double d = left[i] - 4.0 * left[i-1] + 6.0 * left[i-2] - 4.0 * left[i-3] + left[i-4];
            spike = std::max(spike, std::abs(d));
            power += left[i] * left[i];
        }
        CHECK(spike < 0.001);
        CHECK(power / (samples - latency - 4800) > 0.11);
        // Count positive zero crossings in 100 ms of the +7 plateau.
        int crossings = 0;
        for (size_t i = (size_t) latency + 52800; i < (size_t) latency + 57600; ++i)
            if (left[i-1] <= 0 && left[i] > 0) ++crossings;
        CHECK(crossings == 65 || crossings == 66);
    }
    std::cout << "ok   semitone automation, clean transitions and stereo coherence\n";
}

// ================================ 6. Editor Layout, Interaction & Hairline Removal ================================
static void testEditor()
{
    Proc p;
    prepare(p, 48000, 256, 2);
    std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
    auto& timer = dynamic_cast<juce::Timer&>(*e);
    timer.stopTimer();

    CHECK(e->getWidth() == 464 && e->getHeight() == 368 && e->isResizable());
    for (int pct : { 50, 150, 200, 100 })
    {
        e->setSize(464 * pct / 100, 368 * pct / 100);
        CHECK(e->getWidth() == 464 * pct / 100 && e->getHeight() == 368 * pct / 100);
        CHECK(p.editorWidth.load() == e->getWidth());
        CHECK(e->createComponentSnapshot(e->getLocalBounds()).isValid());
    }

    // No site-only or non-Pitch controls
    for (auto* gone : { "play", "beta", "A", "B", "randomize", "output", "mode", "viz" })
        CHECK(findById(*e, gone) == nullptr);

    // Verify all interactive controls exist, are inside bounds, and never overlap
    const juce::StringArray allControls {
        "prev", "preset", "next",
        "pitch", "formant", "fine", "mix",
        "fmode-", "fmode:menu", "fmode+",
        "quality-", "quality:menu", "quality+"
    };
    for (int i = 0; i < allControls.size(); ++i)
    {
        auto* c = findById(*e, allControls[i]);
        CHECK(c != nullptr && c->isVisible() && c->getParentComponent()->getLocalBounds().contains(c->getBoundsInParent()));
        for (int j = i + 1; j < allControls.size(); ++j)
            CHECK(!c->getBoundsInParent().intersects(findById(*e, allControls[j])->getBoundsInParent()));
    }

    // Stepped whole-semitone pitch dial
    auto* pitchSlider = dynamic_cast<juce::Slider*>(findById(*e, "pitch"));
    CHECK(pitchSlider != nullptr && pitchSlider->getInterval() == 1.0);
    pitchSlider->setValue(7.4, juce::sendNotificationSync);
    CHECK(juce::roundToInt(getParam(p, "pitch")) == 7 && pitchSlider->getTextFromValue(7) == "+7 st");
    pitchSlider->setValue(-12.6, juce::sendNotificationSync);
    CHECK(juce::roundToInt(getParam(p, "pitch")) == -13);
    pitchSlider->setValue(pitchSlider->getValueFromText(juce::String::fromUTF8("−5 st")), juce::sendNotificationSync);
    CHECK(juce::roundToInt(getParam(p, "pitch")) == -5);
    pitchSlider->setValue(pitchSlider->getDoubleClickReturnValue(), juce::sendNotificationSync);
    CHECK(juce::roundToInt(getParam(p, "pitch")) == 0);

    // Preset grouped dropdown (16 items in 4 groups) + stepper
    auto* presetMenu = findById(*e, "presetMenu");
    CHECK(presetMenu != nullptr && !presetMenu->isVisible());
    dynamic_cast<juce::Button*>(findById(*e, "preset"))->onClick();
    CHECK(presetMenu->isVisible() && presetMenu->getNumChildComponents() == pitchplugin::numPresets);
    dynamic_cast<juce::Button*>(findById(*presetMenu, "preset4"))->onClick();
    CHECK(!presetMenu->isVisible() && p.preset.load() == 4 && p.presetName() == "fifth up");
    CHECK(juce::roundToInt(getParam(p, "pitch")) == 7 && juce::roundToInt(getParam(p, "formant")) == 3);
    dynamic_cast<juce::Button*>(findById(*e, "next"))->onClick();
    CHECK(p.preset.load() == 5 && p.presetName() == "octave up");
    dynamic_cast<juce::Button*>(findById(*e, "prev"))->onClick();
    CHECK(p.preset.load() == 4 && p.presetName() == "fifth up");

    // Bottom formant & quality menus (stepping + popup selection)
    auto* fmodeMenu = findById(*e, "fmodeMenu");
    CHECK(fmodeMenu != nullptr && !fmodeMenu->isVisible());
    dynamic_cast<juce::Button*>(findById(*e, "fmode:menu"))->onClick();
    CHECK(fmodeMenu->isVisible() && fmodeMenu->getNumChildComponents() == 2);
    dynamic_cast<juce::Button*>(findById(*fmodeMenu, "fmode:1"))->onClick();
    CHECK(!fmodeMenu->isVisible() && juce::roundToInt(getParam(p, "fmode")) == 1);
    dynamic_cast<juce::Button*>(findById(*e, "fmode-"))->onClick();
    CHECK(juce::roundToInt(getParam(p, "fmode")) == 0);

    p.setCurrentProgram(4);
    auto* qualityMenu = findById(*e, "qualityMenu");
    CHECK(qualityMenu != nullptr && !qualityMenu->isVisible());
    dynamic_cast<juce::Button*>(findById(*e, "quality:menu"))->onClick();
    CHECK(qualityMenu->isVisible() && qualityMenu->getNumChildComponents() == 4);
    dynamic_cast<juce::Button*>(findById(*qualityMenu, "quality:2"))->onClick();
    CHECK(!qualityMenu->isVisible() && juce::roundToInt(getParam(p, "quality")) == 2);
    CHECK(p.getLatencySamples() == 432);
    CHECK(p.presetName() == "fifth up"); // quality is global!
    dynamic_cast<juce::Button*>(findById(*e, "quality+"))->onClick();
    CHECK(juce::roundToInt(getParam(p, "quality")) == 3 && p.getLatencySamples() == 288);
    dynamic_cast<juce::Button*>(findById(*e, "quality+"))->onClick();
    CHECK(juce::roundToInt(getParam(p, "quality")) == 0 && p.getLatencySamples() == 1824);
    dynamic_cast<juce::Button*>(findById(*e, "quality+"))->onClick();
    CHECK(juce::roundToInt(getParam(p, "quality")) == 1 && p.getLatencySamples() == 1440);
    dynamic_cast<juce::Button*>(findById(*e, "quality-"))->onClick();
    CHECK(juce::roundToInt(getParam(p, "quality")) == 0 && p.getLatencySamples() == 1824);

    // DAVID'S MANDATORY CHANGE: verify zero hairlines on row 2, row 20, and row 22
    {
        timer.timerCallback();
        const auto snap = e->createComponentSnapshot(e->getLocalBounds(), true, 1.0f);
        const juce::Colour bg(0xff0d0d0d);
        for (int row : { 2, 20, 22 })
        {
            const int y0 = row * 16;
            const int y1 = y0 + 16;
            for (int y = y0; y < y1; ++y)
                for (int x = 0; x < 464; ++x)
                    CHECK(snap.getPixelAt(x, y) == bg);
        }
    }

    // Header meter cells (cols 39..43 on row 1) stay completely blank both idle and under loud audio;
    // dials animate purely from the monotonic 8 s loop (never driven by audio).
    {
        Proc mp;
        prepare(mp, 48000, 256, 2);
        std::unique_ptr<juce::AudioProcessorEditor> me(mp.createEditor());
        auto& mt = dynamic_cast<juce::Timer&>(*me);
        mt.stopTimer();
        const juce::Colour bg(0xff0d0d0d);
        const juce::Rectangle<int> freedMeterBox(39 * 8, 16, 5 * 8, 16);
        const juce::Rectangle<int> brandBox(46 * 8, 16, 10 * 8, 16);
        const juce::Rectangle<int> headerBand(0, 0, 464, 3 * 16);
        const juce::Rectangle<int> footerBand(0, 20 * 16, 464, 3 * 16);
        auto allBg = [&](const juce::Image& img) {
            for (int y = 0; y < img.getHeight(); ++y)
                for (int x = 0; x < img.getWidth(); ++x)
                    if (img.getPixelAt(x, y) != bg) return false;
            return true;
        };
        mt.timerCallback();
        CHECK(allBg(me->createComponentSnapshot(freedMeterBox)));
        CHECK(!allBg(me->createComponentSnapshot(brandBox)));
        const auto idleHeaderHash = pixelsHash(me->createComponentSnapshot(headerBand));
        const auto idleFooterHash = pixelsHash(me->createComponentSnapshot(footerBand));

        // At a fixed hold time, loud audio must leave the entire face pixel-identical
        pitchplugin::PictureHold fixed { {}, 1.25 };
        pitchplugin::holdPicture(*me, &fixed);
        const auto fixedIdleHash = pixelsHash(me->createComponentSnapshot(me->getLocalBounds()));
        for (int f = 0; f < 6; ++f)
        {
            runAudio(mp, 256, 2, 1024, [](int i) { return 0.8f * (float) std::sin(i * 0.05); });
            mt.timerCallback();
        }
        CHECK(allBg(me->createComponentSnapshot(freedMeterBox)));
        CHECK(pixelsHash(me->createComponentSnapshot(headerBand)) == idleHeaderHash);
        CHECK(pixelsHash(me->createComponentSnapshot(footerBand)) == idleFooterHash);
        CHECK(pixelsHash(me->createComponentSnapshot(me->getLocalBounds())) == fixedIdleHash);

        // Seamless 8 s loop and time-based dial motion at 0 st, +7 st, and -12 st
        for (int pitchSt : { 0, 7, -12 })
        {
            setParam(mp, "pitch", (float) pitchSt);
            const pitchplugin::PictureHold h0 { {}, 0.0 };
            const pitchplugin::PictureHold h1 { {}, 1.5 };
            const pitchplugin::PictureHold h8 { {}, 8.0 };
            pitchplugin::holdPicture(*me, &h0);
            const auto hash0 = pixelsHash(me->createComponentSnapshot(me->getLocalBounds()));
            const auto hdr0  = pixelsHash(me->createComponentSnapshot(headerBand));
            const auto ftr0  = pixelsHash(me->createComponentSnapshot(footerBand));
            pitchplugin::holdPicture(*me, &h1);
            const auto hash1 = pixelsHash(me->createComponentSnapshot(me->getLocalBounds()));
            CHECK(hash1 != hash0);
            CHECK(pixelsHash(me->createComponentSnapshot(headerBand)) == hdr0);
            CHECK(pixelsHash(me->createComponentSnapshot(footerBand)) == ftr0);
            pitchplugin::holdPicture(*me, &h8);
            CHECK(pixelsHash(me->createComponentSnapshot(me->getLocalBounds())) == hash0);
        }

        // Unheld live monotonic clock advances dial animation across timer ticks
        setParam(mp, "pitch", 7.0f);
        pitchplugin::holdPicture(*me, nullptr);
        mt.timerCallback();
        const auto live0 = pixelsHash(me->createComponentSnapshot(me->getLocalBounds()));
        juce::Thread::sleep(60);
        mt.timerCallback();
        const auto live1 = pixelsHash(me->createComponentSnapshot(me->getLocalBounds()));
        CHECK(live1 != live0);
    }

    std::cout << "ok   editor layout, resize, stepped dial, popups, zero hairlines, no header meter, 8s dial motion\n";
}

// ================================ CLI: Native Editor Screenshots ================================
static int renderShots(const juce::String& outDirPath, float scale)
{
    const juce::File dir = juce::File::getCurrentWorkingDirectory().getChildFile(outDirPath);
    dir.createDirectory();
    int bad = 0;

    const auto snapProgram = [&](int programIdx, const char* fileName, bool openPresetMenu = false) {
        Proc p;
        prepare(p, 48000, 512, 2);
        p.setCurrentProgram(programIdx);
        std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
        dynamic_cast<juce::Timer&>(*e).stopTimer();
        pitchplugin::PictureHold h {};
        pitchplugin::holdPicture(*e, &h);
        if (openPresetMenu)
            dynamic_cast<juce::Button*>(findById(*e, "preset"))->onClick();
        const auto img = e->createComponentSnapshot(e->getLocalBounds(), true, scale);
        const auto out = dir.getChildFile(fileName);
        if (savePng(img, out) != 0) ++bad;
        else std::cout << "Saved " << out.getFullPathName() << " (" << img.getWidth() << "x" << img.getHeight() << ")\n";
    };

    snapProgram(0, "native-ui.png",        false);
    snapProgram(4, "native-ui-preset.png", false);
    return bad;
}

#if JUCE_LINUX
#include <dlfcn.h>
static void ignoreXErrors()
{
    if (auto* x11 = dlopen("libX11.so.6", RTLD_NOW))
        if (auto fn = (void* (*) (int (*)(void*, void*))) dlsym(x11, "XSetErrorHandler"))
            fn([](void*, void*) { return 0; });
}
#endif

int main(int argc, char** argv)
{
#if JUCE_LINUX
    ignoreXErrors();
#endif
    const juce::ScopedJuceInitialiser_GUI gui;
    juce::StringArray args(argv + 1, argc - 1);
    if (args.size() >= 2 && args[0] == "--shots")
        return renderShots(args[1], args.size() >= 3 ? args[2].getFloatValue() : 2.0f);

    testIdentityAndSpec();
    testPresets();
    testLatency();
    testState();
    testDsp();
    testPitchAutomation();
    testEditor();

    std::cout << (failures == 0 ? "All Pitch tests passed\n" : "Pitch tests FAILED\n");
    return failures == 0 ? 0 : 1;
}

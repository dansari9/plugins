// RustTests: drives the real RustProcessor, o8 Wagon visualizer parity, and RustEditor without a host.
// Exit code 1 on failure.
//   RustTests                                  run full unit, DSP parity, o8 visualizer parity, and editor tests
//   RustTests --shots <dir> [scale]            render native-clean.png and native-eroded.png (default scale 2.0)
//   RustTests --parity                         run o8 visualizer parity test only
#include "BinaryData.h"
#include "Rust.h"
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wsign-conversion", "-Wfloat-equal", "-Wshadow", "-Wconversion", "-Wfloat-conversion", "-Wimplicit-int-conversion", "-Wshorten-64-to-32")
#include "Wagon.Paint.h"
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
#include <juce_cryptography/juce_cryptography.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <new>
#include <set>
#include <thread>

#ifndef RUST_GOLDEN_DIR
 #define RUST_GOLDEN_DIR "Tests/golden"
#endif

// Real-time allocation check on audio thread (exact CrumbTests harness)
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

using Proc = RustProcessor;
using Settings = std::vector<std::pair<const char*, float>>;

static const juce::StringArray ids {
    "preamp", "bits", "dcShift", "dither", "rate", "jitter", "approxOn", "approxDev", "imagesOn",
    "imagesShift", "fType", "fOrder", "cutoff", "reso", "mix", "output", "bypass", "autoGain",
    "loss", "speed", "drop", "fill", "keep", "ear", "gate", "stereo", "lowCut", "highCut", "slope", "invert", "auto"
};

static double testMs = 0;
static double testClock() { return testMs; }

static void set(Proc& p, const char* id, float v)
{
    auto* param = p.apvts.getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1(v));
}
static void set(Proc& p, const Settings& s)
{
    for (auto& [id, v] : s) set(p, id, v);
}
static float get(Proc& p, const juce::String& id) { return p.apvts.getRawParameterValue(id)->load(); }
static const Settings cleanCrush { { "bits", 0 }, { "rate", 44100 }, { "approxOn", 0 } };
static const Settings cleanPreset {
    { "preamp", 0 }, { "bits", 0 }, { "rate", 44100 }, { "jitter", 0 }, { "dither", 0 },
    { "approxOn", 1 }, { "approxDev", 0 }, { "imagesOn", 0 }, { "imagesShift", 0 },
    { "loss", 0 }, { "speed", 100 }, { "drop", 0 }, { "lowCut", 20 }, { "highCut", 20000 },
    { "reso", 0 }, { "mix", 100 }, { "output", 0 }, { "fType", 0 }, { "invert", 0 },
    { "stereo", 0 }, { "ear", 0 }, { "fill", 0 }, { "keep", 0 }, { "slope", 3 },
};
static const Settings erodedPreset {
    { "preamp", 34 }, { "bits", 3 }, { "rate", 920 }, { "jitter", 72 }, { "dither", 78 },
    { "approxOn", 0 }, { "approxDev", 0 }, { "imagesOn", 1 }, { "imagesShift", 65 },
    { "loss", 86 }, { "speed", 18 }, { "drop", 58 }, { "lowCut", 340 }, { "highCut", 1200 },
    { "reso", 78 }, { "mix", 100 }, { "output", -4.0f }, { "fType", 0 }, { "invert", 0 },
    { "stereo", 0 }, { "ear", 0 }, { "fill", 0 }, { "keep", 0 }, { "slope", 4 },
};

static bool defaults(Proc& p)
{
    for (auto* param : p.getParameters())
        if (param->getValue() != param->getDefaultValue()) return false;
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

static float signal(int i, double fs)
{
    juce::uint32 h = (juce::uint32) i * 2654435761u;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du, h ^= h >> 12;
    const double t = i / fs, noise = (h >> 8) * 0x1p-24;
    return (float) (0.2 * std::sin(2 * juce::MathConstants<double>::pi * 220 * t)
                    + 0.15 * std::sin(2 * juce::MathConstants<double>::pi * 3150 * t)
                    + 0.1 * (noise * 2 - 1));
}

static float groove(int i)
{
    const double t = i / 48000.0, kickT = std::fmod(t, 0.25), snareT = std::fmod(t + 0.125, 0.25), pi = juce::MathConstants<double>::pi;
    juce::uint32 h = (juce::uint32) i * 2654435761u;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du, h ^= h >> 12;
    const double kick = std::sin(2 * pi * (50 * kickT + 2 * (1 - std::exp(-kickT / 0.02)))) * std::exp(-kickT / 0.12);
    const double snare = std::sin(2 * pi * 185 * snareT) * std::exp(-snareT / 0.08) + ((h >> 8) * 0x1p-23 - 1) * 0.15 * std::exp(-snareT / 0.01);
    return (float) (0.4 * kick + 0.45 * snare + 0.25 * std::sin(2 * pi * 55 * t) + 0.08 * std::sin(2 * pi * 110 * t + 0.5));
}

template <typename In>
static std::vector<float> run(Proc& p, int block, int ch, int samples, In in, bool poison = false)
{
    juce::AudioBuffer<float> buffer(ch, 4096);
    juce::MidiBuffer midi;
    juce::Random sizes(3);
    std::vector<float> out;
    for (int start = 0, n = 0; start < samples; start += n)
    {
        n = juce::jmin(samples - start, block > 0 ? block : 1 + sizes.nextInt(4096));
        buffer.setSize(ch, n, false, false, true);
        for (int c = 0; c < ch; ++c)
            for (int i = 0; i < n; ++i)
                buffer.setSample(c, i, in(start + i) * (c == 0 ? 1.0f : -0.7f));
        if (poison && (start / juce::jmax(1, n)) % 3 == 1)
            buffer.setSample(0, n / 2, start % 2 ? NAN : INFINITY), buffer.setSample(ch - 1, 0, -INFINITY);
        onAudioThread = true;
        p.processBlock(buffer, midi);
        onAudioThread = false;
        for (int i = 0; i < n; ++i)
            out.push_back(buffer.getSample(0, i));
    }
    return out;
}

static juce::MemoryBlock blob(const juce::String& xml)
{
    juce::MemoryOutputStream m;
    m.writeInt(0x21324356), m.writeInt((int) xml.getNumBytesAsUTF8()), m.write(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    return m.getMemoryBlock();
}
static void load(Proc& p, const juce::MemoryBlock& m) { p.setStateInformation(m.getData(), (int) m.getSize()); }
static juce::String sha(const juce::MemoryOutputStream& m) { return juce::SHA256(m.getData(), m.getDataSize()).toHexString(); }
static juce::String pixels(const juce::Image& image)
{
    const juce::Image argb = image.convertedToFormat(juce::Image::ARGB);
    const juce::Image::BitmapData d(argb, juce::Image::BitmapData::readOnly);
    juce::MemoryOutputStream m;
    for (int y = 0; y < d.height; ++y)
        m.write(d.getLinePointer(y), (size_t) (d.width * d.pixelStride));
    return sha(m);
}
static juce::Component* find(juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id) return &root;
    for (auto* c : root.getChildren())
        if (auto* hit = find(*c, id)) return hit;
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

// ================================ 1. Identity & Parameter Contract ================================
static void testIdentity()
{
    CHECK(JucePlugin_PluginCode == 0x52757374);       // 'Rust'
    CHECK(JucePlugin_ManufacturerCode == 0x44776b73); // 'Dwks'
    CHECK(juce::String(JUCE_STRINGIFY(JucePlugin_AUMainType)) == "'aufx'");
    CHECK(juce::String(JUCE_STRINGIFY(JucePlugin_CFBundleIdentifier)) == "com.dripworks.rust");
    CHECK(juce::String(JucePlugin_Name) == "rust" && juce::String(JucePlugin_Manufacturer) == "daveydidit");
    CHECK(juce::String(JucePlugin_VersionString) == "0.1.2");
    static_assert(JUCE_VST3_CAN_REPLACE_VST2 == 0 && JUCE_FORCE_USE_LEGACY_PARAM_IDS == 0, "frozen host-facing IDs");
    CHECK(!JucePlugin_IsSynth && !JucePlugin_WantsMidiInput);

    Proc p;
    juce::StringArray found;
    for (auto* param : p.getParameters())
    {
        auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(param);
        CHECK(withId != nullptr && withId->getVersionHint() == (found.size() < 17 ? 1 : found.size() == 17 ? 2 : 3));
        found.add(withId->paramID);
    }
    CHECK(found == ids && found.size() == 31 && p.getName() == "rust");
    CHECK(p.getBypassParameter() == p.apvts.getParameter("bypass"));
    // Exact Crumb 0.7.0 defaults
    CHECK(get(p, "preamp") == 0 && get(p, "bits") == 12 && get(p, "dcShift") == 0 && get(p, "dither") == 0 && get(p, "rate") == 26040
          && get(p, "jitter") == 0 && get(p, "approxOn") == 1 && get(p, "approxDev") == 0 && get(p, "imagesOn") == 0
          && get(p, "imagesShift") == 0 && get(p, "fType") == 0 && get(p, "fOrder") == 1 && get(p, "cutoff") == 20000 && get(p, "reso") == 0
          && get(p, "mix") == 100 && get(p, "output") == 0 && get(p, "bypass") == 0 && get(p, "autoGain") == 0);
    CHECK(get(p, "loss") == 0 && get(p, "speed") == 100 && get(p, "drop") == 0 && get(p, "fill") == 0 && get(p, "keep") == 0 && get(p, "ear") == 0
          && get(p, "gate") == -96 && get(p, "stereo") == 0 && get(p, "lowCut") == 20 && get(p, "highCut") == 20000 && get(p, "slope") == 3 && get(p, "invert") == 0 && get(p, "auto") == 100);
    CHECK(p.getNumPrograms() == 41 && p.getLatencySamples() == 0 && p.getTailLengthSeconds() == 0);
    std::cout << "ok   identity (Rust / Dwks / com.dripworks.rust / 31 params / 41 presets)\n";
}

// ================================ 2. State & Crumb Cross-Load Isolation ================================
static void testState()
{
    juce::Random r(42);
    for (int n = 0; n < 30; ++n)
    {
        Proc a, b;
        for (auto* param : a.getParameters())
            if (param != a.getBypassParameter()) param->setValueNotifyingHost(r.nextFloat());
        CHECK(!defaults(a));
        juce::MemoryBlock m, m2;
        a.getStateInformation(m);
        auto xml = juce::AudioProcessor::getXmlFromBinary(m.getData(), (int) m.getSize());
        CHECK(xml != nullptr && xml->hasTagName("RUST") && xml->getIntAttribute("stateVersion") == 1);
        load(b, m);
        b.getStateInformation(m2);
        CHECK(m == m2);
        for (auto& id : ids) CHECK(get(a, id) == get(b, id));
        if (n < 4)
        {
            prepare(a, 48000, 256, 2), prepare(b, 48000, 256, 2);
            const auto ya = run(a, 256, 2, 12000, [](int i) { return signal(i, 48000); });
            const auto yb = run(b, 256, 2, 12000, [](int i) { return signal(i, 48000); });
            CHECK(ya == yb);
        }
    }

    // Rust MUST reject Crumb <CRUMB> sessions and hostile/malformed XML so sessions never cross-load
    Proc p;
    set(p, { { "bits", 7 }, { "preamp", 15.5f } });
    CHECK(!rust::isFlatRustXml(R"(<CRUMB stateVersion="4"><PARAM id="bits" value="3"/></CRUMB>)"));
    CHECK(!rust::isFlatRustXml(R"(<SNAP><PARAM id="bits" value="3"/></SNAP>)"));
    CHECK(rust::isFlatRustXml(R"(<RUST stateVersion="1"><PARAM id="bits" value="3"/></RUST>)"));
    load(p, blob(R"(<CRUMB stateVersion="4"><PARAM id="bits" value="3"/><PARAM id="preamp" value="0"/></CRUMB>)"));
    CHECK(get(p, "bits") == 7 && get(p, "preamp") == 15.5f); // untouched!

    for (auto* bad : { "<RUST>&#x", "<RUST><a></RUST>", "<RUST><PARAM id='bits' value='3'/></BROKEN>",
                       R"(<!DOCTYPE RUST [<!ENTITY a "x">]><RUST/>)", "<RUST/>trailing", "junk<RUST/>",
                       "<RUST x='1' x='2'/>" })
    {
        CHECK(!rust::isFlatRustXml(bad));
        load(p, blob(bad));
        CHECK(get(p, "bits") == 7 && get(p, "preamp") == 15.5f);
    }

    // Truncated/fuzzed state never crashes
    Proc g;
    juce::MemoryBlock good;
    p.getStateInformation(good);
    g.setStateInformation(nullptr, 0);
    g.setStateInformation(good.getData(), 0);
    for (size_t cut = 1; cut + 8 < good.getSize(); ++cut)
        g.setStateInformation(good.getData(), (int) cut);
    CHECK(defaults(g));
    std::cout << "ok   state round-trip & <RUST> vs <CRUMB> isolation\n";
}

// ================================ 3. DSP Bit-Exact Parity with Crumb 0.7.0 ================================
struct Baked { int program; float mix, output; };
static constexpr Baked baked[] = {
    { 1, 100, -1 }, { 2, 100, -2 }, { 3, 100, -4 }, { 5, 100, 0 }, { 6, 100, -6 }, { 7, 100, -4 },
    { 8, 100, -1 }, { 9, 100, -3 }, { 10, 100, -6 }, { 11, 100, -2 }, { 12, 100, -3 }, { 13, 70, -2 },
    { 14, 100, -2 }, { 15, 100, -3 }, { 16, 60, -2 }, { 17, 100, 0 }, { 18, 100, -2 }, { 19, 100, -1 },
    { 21, 100, 0 }, { 23, 100, -8 }, { 24, 35, 0 },
};
static void sweep(Proc& p, int b)
{
    if (b % 8 != 0) return;
    const double s = b / 8;
    set(p, "rate", (float) (2000 * std::pow(20.0, 0.5 + 0.5 * std::sin(0.7 * s))));
    set(p, "cutoff", (float) (200 * std::pow(100.0, 0.5 + 0.5 * std::cos(0.5 * s))));
    set(p, "reso", (float) (50 + 50 * std::sin(0.9 * s)));
    set(p, "approxDev", (float) (100 * std::sin(1.3 * s)));
    set(p, "imagesShift", (float) (50 + 50 * std::sin(0.4 * s)));
    set(p, "bits", (float) ((b / 8 * 7) % 25));
    set(p, "jitter", b >= 96 && b < 192 ? 30.0f : 0.0f);
}
static juce::String renderAudio(int program, int channels)
{
    Proc p;
    set(p, "autoGain", 0);
    if (program >= 0)
    {
        p.setCurrentProgram(program);
        for (auto& b : baked) if (b.program == program) set(p, { { "mix", b.mix }, { "output", b.output } });
        if (program == 8 || program == 19) set(p, "dcShift", 1);
        if (program == 16) set(p, "fOrder", 0);
    }
    else
        set(p, { { "preamp", 6.0f }, { "dither", 20.0f }, { "imagesOn", 1.0f }, { "fType", 1.0f } });
    prepare(p, 48000, 512, channels);
    juce::AudioBuffer<float> buffer(channels, 512);
    juce::MidiBuffer midi;
    juce::MemoryOutputStream bytes;
    const bool swept = program == -1 || program == -2;
    for (int b = 0; b < (swept ? 375 : 188); ++b)
    {
        if (swept) sweep(p, b);
        if (program == -2 && b == 200) prepare(p, 96000, 512, channels);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < 512; ++i)
                buffer.setSample(c, i, groove(b * 512 + i) * (c == 0 ? 1.0f : -0.7f));
        p.processBlock(buffer, midi);
        for (int c = 0; c < channels; ++c)
            bytes.write(buffer.getReadPointer(c), 512 * sizeof(float));
    }
    return sha(bytes);
}

static void testDsp()
{
    // Null test (cleanCrush + neutral filter + codec off at 44.1 kHz = bit-exact pass-through)
    {
        Proc p;
        set(p, cleanCrush), prepare(p, 44100, 256, 2);
        const auto y = run(p, 256, 2, 4800, [](int i) { return signal(i, 44100); });
        double err = 0;
        for (size_t i = 0; i < y.size(); ++i) err = std::max(err, std::abs((double) y[i] - (double) signal((int) i, 44100)));
        CHECK(err < 1e-6);
    }
    // Bounded output under NaN/Inf poison and extreme settings, zero allocations on audio thread
    {
        Proc p;
        set(p, erodedPreset);
        prepare(p, 48000, 512, 2);
        CHECK(p.getLatencySamples() == 2048);
        audioAllocations = 0;
        const auto y = run(p, 0, 2, 16000, [](int i) { return signal(i, 48000); }, true);
        CHECK(audioAllocations.load() == 0);
        for (float v : y) CHECK(std::isfinite(v) && std::abs(v) < 100.0f);
    }
    // Bit-exact match against Crumb 0.7.0 golden audio hashes on matching Linux x86_64 glibc
    CHECK(renderAudio(-1, 2) == renderAudio(-1, 2));
#if JUCE_LINUX && JUCE_INTEL && JUCE_64BIT
    juce::MemoryOutputStream math;
    for (int i = 1; i <= 256; ++i)
    {
        volatile double input = i * 0.123456789;
        const double x = input;
        const double values[] = { std::sin(x), std::cos(x), std::tan(x), std::exp(-x), std::exp2(x),
                                  std::log(x), std::log2(x), std::log1p(x), std::tanh(x), std::pow(x, 0.37) };
        math.write(values, sizeof(values));
    }
    const bool matchingMath = sha(math) == "07adb83962bd7f372226ea055bca705c159534fa4a19d3279488b12cd95eea5c";
    const bool ci = std::getenv("GITHUB_ACTIONS") != nullptr;
    if (matchingMath && !ci)
    {
        struct Golden { int program, channels; const char* hash; };
        const Golden sounds[] = {
            { -2, 2, "6b4a7e3db119bd7953b329a5a71f07bf5c5e02f5050930ea45c399f2cc6a9e7f" },
            { -1, 2, "445d8085bf79a75d05fe72045b84b65e4c8aa564bd33a06d2f08e4b152a95311" },
            {  0, 2, "9befbda2d1f1802ffc80fb83aa9b18bfaff9ff65a1f1b7d6eaee8e8045ff6f2e" },
            {  3, 2, "0a5f81fb7826e543082c8481504d80d3aa7146abab6cbee700910980db691a6a" },
            {  7, 2, "207c8748b4b37579268869a2ea55574577be87d247afa3a512db012432a77781" },
            { 19, 2, "694c5e0dcc767629da7070f9b1ab69297537b1b92b728607603bcdaa85111f34" },
            { 23, 2, "3dd38314799190f0b3a37c7cdacbc1465a9fc03864e2b7a1ba2d85def5c6e6e6" },
        };
        for (const auto& s : sounds)
            CHECK(renderAudio(s.program, s.channels) == s.hash);
        std::cout << "ok   DSP bit-exact parity with Crumb 0.7.0 (7 golden audio hashes verified)\n";
    }
    else
        std::cout << "ok   DSP determinism, null, codec latency, poison, zero audio-thread allocs\n";
#else
    std::cout << "ok   DSP determinism, null, codec latency, poison, zero audio-thread allocs\n";
#endif
}

// ================================ 4. o8 Visualizer Parity vs Reference PNGs ================================
static rust::wagon::RawParams makeCleanParams()
{
    rust::wagon::RawParams p;
    p.preamp = 0; p.bits = 0; p.rate = 44100; p.jitter = 0; p.dither = 0;
    p.approxOn = 1; p.approxDev = 0; p.imagesOn = 0; p.imagesShift = 0;
    p.loss = 0; p.speed = 100; p.drop = 0; p.lowCut = 20; p.highCut = 20000;
    p.reso = 0; p.mix = 100; p.output = 0; p.fType = 0;
    p.stereo = 0; p.ear = 0; p.fill = 0; p.keep = 0; p.slope = 3;
    return p;
}
static rust::wagon::RawParams makeErodedParams()
{
    rust::wagon::RawParams p;
    p.preamp = 34; p.bits = 3; p.rate = 920; p.jitter = 72; p.dither = 78;
    p.approxOn = 0; p.approxDev = 0; p.imagesOn = 1; p.imagesShift = 65;
    p.loss = 86; p.speed = 18; p.drop = 58; p.lowCut = 340; p.highCut = 1200;
    p.reso = 78; p.mix = 100; p.output = -4.0; p.fType = 0;
    p.stereo = 0; p.ear = 0; p.fill = 0; p.keep = 0; p.slope = 4;
    return p;
}
static rust::wagon::RawParams makeAltParams()
{
    auto p = makeErodedParams();
    p.rate = 120; p.approxOn = 1; p.approxDev = -60;
    p.stereo = 2; p.ear = 1; p.fill = 1; p.keep = 1;
    return p;
}

static void testWagonParity()
{
    using namespace rust::wagon;
    const juce::File goldenDir(RUST_GOLDEN_DIR);
    CHECK(goldenDir.isDirectory());

    Engine engine;
    const auto semiBold = juce::Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize);
    Painter painter(semiBold);

    struct Case { const char* file; RawParams params; double t; int scale; };
    const Case cases[] = {
        { "o8-clean-1x.png",  makeCleanParams(),  0.4, 1 },
        { "o8-eroded-1x.png", makeErodedParams(), 6.2, 1 },
        { "o8-clean-2x.png",  makeCleanParams(),  0.4, 2 },
        { "o8-eroded-2x.png", makeErodedParams(), 6.2, 2 },
        { "o8-alt-1x.png",    makeAltParams(),    3.1, 1 },
    };

    for (const auto& c : cases)
    {
        const juce::File refFile = goldenDir.getChildFile(c.file);
        const juce::Image ref = juce::ImageFileFormat::loadFrom(refFile).convertedToFormat(juce::Image::ARGB);
        CHECK(ref.isValid());
        const int w = designWidth * c.scale, h = designHeight * c.scale;
        CHECK(ref.getWidth() == w && ref.getHeight() == h);

        const Grid& g = engine.frame(deriveEffects(c.params), c.t);
        juce::Image rendered(juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        {
            juce::Graphics gr(rendered);
            painter.invalidate();
            painter.paint(gr, { 0, 0, w, h }, g);
        }

        const juce::Image::BitmapData refData(ref, juce::Image::BitmapData::readOnly);
        const juce::Image::BitmapData renData(rendered, juce::Image::BitmapData::readOnly);
        long diffExact = 0, diffGt2 = 0;
        int maxErr = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto a = refData.getPixelColour(x, y);
                const auto b = renData.getPixelColour(x, y);
                const int err = std::max({ std::abs((int) a.getRed() - (int) b.getRed()),
                                           std::abs((int) a.getGreen() - (int) b.getGreen()),
                                           std::abs((int) a.getBlue() - (int) b.getBlue()) });
                if (err > 0) ++diffExact;
                if (err > 2) ++diffGt2;
                if (err > maxErr) maxErr = err;
            }
        const long total = (long) w * (long) h;
        const double pctExact = 100.0 * (double) diffExact / (double) total;
        const double pctGt2 = 100.0 * (double) diffGt2 / (double) total;
        std::printf("parity %-17s (%dx%d): diff=%ld/%ld (%.6f%%), >2=%ld (%.6f%%), max_err=%d\n",
                    c.file, w, h, diffExact, total, pctExact, diffGt2, pctGt2, maxErr);
        // Allow tiny libm 1-ULP variance on non-glibc platforms (e.g. macOS arm64), while requiring near-0 parity.
        CHECK(pctExact < 0.25 && pctGt2 < 0.05);

        // Pure-ASCII o8 invariant: zero halftone underlays or cell fills (>=45% exact #0d0d0d per cell at 2x)
        if (c.scale == 2)
        {
            const double cw = (double) w / (double) COLS;
            const double ch = (double) h / (double) ROWS;
            int filledCells = 0;
            double minBgPct = 100.0;
            for (int r = 0; r < ROWS; ++r)
            {
                const int ya = detail::jsRound(r * ch), yb = detail::jsRound((r + 1) * ch);
                for (int col = 0; col < COLS; ++col)
                {
                    const int xa = detail::jsRound(col * cw), xb = detail::jsRound((col + 1) * cw);
                    int bg = 0, cellTotal = 0;
                    for (int y = ya; y < yb; ++y)
                        for (int x = xa; x < xb; ++x, ++cellTotal)
                        {
                            const auto px = renData.getPixelColour(x, y);
                            if (px.getRed() == 13 && px.getGreen() == 13 && px.getBlue() == 13) ++bg;
                        }
                    const double bgPct = 100.0 * (double) bg / (double) std::max(1, cellTotal);
                    if (bgPct < minBgPct) minBgPct = bgPct;
                    if (bgPct < 45.0) ++filledCells;
                }
            }
            std::printf("ascii  %-17s: filled_cells(<45%% bg)=%d/%d, min_cell_bg=%.2f%%\n",
                        c.file, filledCells, CELLS, minBgPct);
            CHECK(filledCells == 0 && minBgPct >= 45.0);
        }
    }

    // Dynamic host-rasterized scale (75 % = 840x384): exercises JUCE Geist Mono SemiBold fallback & incremental dirty rects
    {
        Compositor comp;
        const int dw = 840, dh = 384;
        CHECK(comp.resize(dw, dh) && comp.needsMasks());
        juce::Image dyn(juce::Image::ARGB, dw, dh, true, juce::SoftwareImageType());
        const Grid g = engine.frame(deriveEffects(makeErodedParams()), 6.2);
        {
            juce::Graphics gr(dyn);
            painter.paint(gr, { 0, 0, dw, dh }, g);
        }
        CHECK(dyn.getPixelAt(10, 10) == juce::Colour(0xff0d0d0d)); // top header margin stays pure #0d0d0d
        // Repeat composite reports 0 dirty area; mutating 1 cell reports exact single cell
        std::vector<std::uint32_t> px((size_t) (dw * dh), 0);
        const auto first = comp.composite(g, reinterpret_cast<std::uint8_t*>(px.data()), dw * 4);
        const auto second = comp.composite(g, reinterpret_cast<std::uint8_t*>(px.data()), dw * 4);
        CHECK(first.w == dw && first.h == dh && second.w == 0 && second.h == 0);
        Grid mutated = g;
        mutated.glyph[10 * COLS + 20] = (std::uint8_t) (mutated.glyph[10 * COLS + 20] == CH_AT ? CH_HASH : CH_AT);
        const auto one = comp.composite(mutated, reinterpret_cast<std::uint8_t*>(px.data()), dw * 4);
        CHECK(one.w > 0 && one.w <= 8 && one.h > 0 && one.h <= 12);
    }

    // Verify every single knob & selector visibly affects the visualizer
    {
        const auto countDiff = [](const Grid& a, const Grid& b) {
            int n = 0;
            for (int i = 0; i < CELLS; ++i)
                n += (a.glyph[i] != b.glyph[i]
                      || std::memcmp(a.ink + i * 3, b.ink + i * 3, 3) != 0);
            return n;
        };
        const auto baseP = makeCleanParams();
        const Grid baseG = engine.frame(deriveEffects(baseP), 0.4);
        const auto changedFromClean = [&](auto mutate) {
            auto p = baseP;
            mutate(p);
            return countDiff(baseG, engine.frame(deriveEffects(p), 0.4));
        };
        CHECK(changedFromClean([](RawParams& p) { p.preamp = 30; }) > 20);
        CHECK(changedFromClean([](RawParams& p) { p.bits = 3; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.rate = 400; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.jitter = 80; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.dither = 90; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.approxOn = 0; }) > 50);
        CHECK(changedFromClean([](RawParams& p) { p.imagesOn = 1; p.imagesShift = 70; }) > 15);
        CHECK(changedFromClean([](RawParams& p) { p.loss = 80; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.speed = 10; }) > 50);
        CHECK(changedFromClean([](RawParams& p) { p.drop = 60; }) > 50);
        CHECK(changedFromClean([](RawParams& p) { p.lowCut = 500; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.highCut = 1000; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.reso = 80; }) > 100);
        CHECK(changedFromClean([](RawParams& p) { p.output = -12; }) > 500);
        CHECK(changedFromClean([](RawParams& p) { p.stereo = 2; }) > 500);
        // mix=0 restores clean even with heavy erosion
        auto dryEroded = makeErodedParams();
        dryEroded.output = 0;
        dryEroded.mix = 0;
        dryEroded.speed = 100;
        CHECK(countDiff(baseG, engine.frame(deriveEffects(dryEroded), 0.4)) == 0);
        std::cout << "ok   all 15 knobs + selectors drive o8 visualizer & mix=0 returns clean\n";
    }
}

// ================================ 5. Editor Layout, Interaction, Presets & Meter ================================
static void testEditor()
{
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("rust-ed", "", false);
    Proc p(folder);
    prepare(p, 48000, 128, 2);
    std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
    auto& timer = dynamic_cast<juce::Timer&>(*e);
    timer.stopTimer();

    CHECK(e->getWidth() == 1120 && e->getHeight() == 816 && e->isResizable());
    for (int pct : { 50, 150, 200, 100 })
    {
        e->setSize(1120 * pct / 100, 816 * pct / 100);
        CHECK(e->getWidth() == 1120 * pct / 100 && e->getHeight() == 816 * pct / 100 && p.editorWidth == e->getWidth());
        CHECK(e->createComponentSnapshot(e->getLocalBounds()).isValid());
    }

    // No A/B, randomize, play, join beta, or Crumb viz switcher
    for (auto* gone : { "A", "B", "randomize", "viz-", "viz", "viz+", "play", "beta", "verb", "gate", "autoGain" })
        CHECK(find(*e, gone) == nullptr);

    const auto cellsOf = [&](const juce::String& id) {
        const auto r = find(*e, id)->getBoundsInParent();
        return juce::Rectangle<int>(r.getX() / 8, r.getY() / 16, r.getWidth() / 8, r.getHeight() / 16);
    };
    CHECK(cellsOf("prev") == juce::Rectangle<int>(55, 1, 3, 1));
    CHECK(cellsOf("preset") == juce::Rectangle<int>(58, 1, 24, 1));
    CHECK(cellsOf("next") == juce::Rectangle<int>(82, 1, 3, 1));

    const juce::StringArray allControls {
        "prev", "preset", "next",
        "preamp", "bits", "rate", "jitter", "dither", "approxDev", "imagesShift",
        "loss", "speed", "drop", "lowCut", "highCut", "reso", "mix", "output",
        "stereo-", "stereo+", "ear-", "ear+", "fill-", "fill+", "keep-", "keep+", "slope-", "slope+"
    };
    for (int i = 0; i < allControls.size(); ++i)
    {
        auto* c = find(*e, allControls[i]);
        CHECK(c != nullptr && c->isVisible() && c->getParentComponent()->getLocalBounds().contains(c->getBoundsInParent()));
        for (int j = i + 1; j < allControls.size(); ++j)
            CHECK(!c->getBoundsInParent().intersects(find(*e, allControls[j])->getBoundsInParent()));
    }
    CHECK(find(*e, "bits")->getParentComponent()->getNumChildComponents() == allControls.size() + 1); // + presetMenu

    // Special knob mechanics: off positions & inverted rate dial
    auto* bits = dynamic_cast<juce::Slider*>(find(*e, "bits"));
    auto* approx = dynamic_cast<juce::Slider*>(find(*e, "approxDev"));
    auto* images = dynamic_cast<juce::Slider*>(find(*e, "imagesShift"));
    auto* rate = dynamic_cast<juce::Slider*>(find(*e, "rate"));
    bits->setValue(1.06, juce::sendNotificationSync), CHECK(get(p, "bits") == 0 && bits->getTextFromValue(0) == "off");
    bits->setValue(1.0, juce::sendNotificationSync), CHECK(get(p, "bits") == 24);
    bits->setValue(0.0, juce::sendNotificationSync), CHECK(get(p, "bits") == 1);
    approx->setValue(-0.06, juce::sendNotificationSync), CHECK(get(p, "approxOn") == 0 && approx->getTextFromValue(0) == "off");
    approx->setValue(0.75, juce::sendNotificationSync), CHECK(get(p, "approxOn") == 1 && get(p, "approxDev") == 50);
    images->setValue(0.0, juce::sendNotificationSync), CHECK(get(p, "imagesOn") == 1 && get(p, "imagesShift") == 0);
    images->setValue(-0.06, juce::sendNotificationSync), CHECK(get(p, "imagesOn") == 0);
    rate->setValue(0.0, juce::sendNotificationSync), CHECK(get(p, "rate") == 44100 && rate->getTextFromValue(0) == "44.1 kHz");
    rate->setValue(1.0, juce::sendNotificationSync), CHECK(get(p, "rate") == 44 && rate->getTextFromValue(0) == "44 Hz");
    rate->setValue(rate->getValueFromText("9.2k"), juce::sendNotificationSync), CHECK(get(p, "rate") == 9200);
    rate->setValue(rate->getDoubleClickReturnValue(), juce::sendNotificationSync), CHECK(get(p, "rate") == 26040);

    // Preset menu: opens with 41 factory presets + save, clicks load and close
    auto* menu = find(*e, "presetMenu");
    CHECK(menu != nullptr && !menu->isVisible());
    dynamic_cast<juce::Button*>(find(*e, "preset"))->onClick();
    CHECK(menu->isVisible() && menu->getNumChildComponents() == rust::numPresets + 1);
    dynamic_cast<juce::Button*>(find(*menu, "preset28"))->onClick();
    CHECK(!menu->isVisible() && p.preset == 28 && p.presetName() == "56k stream");
    dynamic_cast<juce::Button*>(find(*e, "next"))->onClick();
    CHECK(p.preset == 29);
    dynamic_cast<juce::Button*>(find(*e, "prev"))->onClick();
    CHECK(p.preset == 28);

    // Selectors step and wrap
    for (auto [id, count] : { std::pair { "stereo", 3 }, { "ear", 2 }, { "fill", 2 }, { "keep", 2 }, { "slope", 8 } })
    {
        set(p, id, 0);
        for (int k = 1; k <= count; ++k)
        {
            dynamic_cast<juce::Button*>(find(*e, juce::String(id) + "+"))->onClick();
            CHECK((int) get(p, id) == k % count);
        }
        dynamic_cast<juce::Button*>(find(*e, juce::String(id) + "-"))->onClick();
        CHECK((int) get(p, id) == count - 1);
    }

    // Header gap between preset stepper '>' (col 83) and "daveydidit" (col 127) — covering both the
    // former numeric output dB readout (cols 108..116) and former meter (cols 118..124) — stays pure
    // #0d0d0d at rest, across output gain changes, and under loud audio; "daveydidit" and body output
    // knob readout stay drawn.
    {
        Proc mp;
        mp.scope.clock = testClock, testMs = 0;
        set(mp, cleanPreset), prepare(mp, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> me(mp.createEditor());
        auto& mt = dynamic_cast<juce::Timer&>(*me);
        mt.stopTimer();
        const juce::Rectangle<int> headerGapBox(84 * 8, 16, (127 - 84) * 8, 16);
        const auto allBg = [](const juce::Image& img) {
            for (int y = 0; y < img.getHeight(); ++y)
                for (int x = 0; x < img.getWidth(); ++x)
                    if (img.getPixelAt(x, y) != juce::Colour(0xff0d0d0d)) return false;
            return true;
        };
        mt.timerCallback();
        const auto restShot = me->createComponentSnapshot(headerGapBox);
        CHECK(allBg(restShot));
        CHECK(!allBg(me->createComponentSnapshot({ 3 * 8, 16, 6 * 8, 16 })));         // "Rust" title stays
        CHECK(!allBg(me->createComponentSnapshot({ 127 * 8, 16, 10 * 8, 16 })));      // "daveydidit" stays
        CHECK(!allBg(me->createComponentSnapshot({ 128 * 8, 38 * 16, 11 * 8, 16 }))); // body output dB stays
        for (float gainDb : { 2.6f, -4.0f, 12.0f, -24.0f, 0.0f })
        {
            set(mp, "output", gainDb);
            mt.timerCallback();
            CHECK(allBg(me->createComponentSnapshot(headerGapBox)));
        }
        for (int f = 0; f < 6; ++f)
        {
            run(mp, 512, 2, 1600, [](int i) { return 0.8f * (float) std::sin(i * 0.05); });
            testMs += 1000.0 / 30.0;
            mt.timerCallback();
        }
        const auto audioShot = me->createComponentSnapshot(headerGapBox);
        CHECK(allBg(audioShot) && pixels(audioShot) == pixels(restShot));
    }

    folder.deleteRecursively();
    std::cout << "ok   editor layout, resize, knobs, selectors, preset menu, header dB & meter absent\n";
}

// ================================ CLI: Native Editor Screenshots ================================
static int renderShots(const juce::String& outDirPath, float scale)
{
    const juce::File dir = juce::File::getCurrentWorkingDirectory().getChildFile(outDirPath);
    dir.createDirectory();
    int bad = 0;

    const auto snapState = [&](const Settings& s, const char* fileName, double t, const char* label) {
        Proc p;
        set(p, s);
        prepare(p, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
        dynamic_cast<juce::Timer&>(*e).stopTimer();
        rust::PictureHold h { t, label };
        rust::holdPicture(*e, &h);
        const auto img = e->createComponentSnapshot(e->getLocalBounds(), true, scale);
        const auto out = dir.getChildFile(fileName);
        if (savePng(img, out) != 0) ++bad;
        else std::cout << "Saved " << out.getFullPathName() << " (" << img.getWidth() << "x" << img.getHeight() << ")\n";
    };

    snapState(cleanPreset,  "native-clean.png",  0.4, "clean");
    snapState(erodedPreset, "native-eroded.png", 6.2, "eroded");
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
    if (args.size() == 1 && args[0] == "--parity")
    {
        testWagonParity();
        return failures == 0 ? 0 : 1;
    }

    testIdentity();
    testState();
    testDsp();
    testWagonParity();
    testEditor();

    std::cout << (failures == 0 ? "All Rust tests passed\n" : "Rust tests FAILED\n");
    return failures == 0 ? 0 : 1;
}

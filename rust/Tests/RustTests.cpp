// RustTests: drives the real RustProcessor, rear three-quarter wagon visualizer parity, and RustEditor without a host.
// Exit code 1 on failure.
//   RustTests                                  run full unit, DSP parity, wagon visualizer parity, and editor tests
//   RustTests --shots <dir> [scale]            render native-clean.png and native-eroded.png (default scale 2.0)
//   RustTests --parity                         run wagon visualizer parity test only
#include "BinaryData.h"
#include "Rust.h"
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wsign-conversion", "-Wfloat-equal", "-Wshadow", "-Wconversion", "-Wfloat-conversion", "-Wimplicit-int-conversion", "-Wshorten-64-to-32")
#include "Wagon.Paint.h"
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
#include <juce_cryptography/juce_cryptography.h>
#include <cfloat>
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
    "loss", "speed", "drop", "fill", "keep", "ear", "gate", "stereo", "lowCut", "highCut", "slope", "invert", "auto",
    "crushAmt", "lossAmt", "djFilter", "lossStyle"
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
static const Settings cleanMacros {
    { "preamp", 0 }, { "stereo", 0 }, { "crushAmt", 0 }, { "lossAmt", 0 },
    { "lossStyle", 2 }, { "djFilter", 0 }, { "mix", 100 }, { "output", 0 },
};
static const Settings erodedMacros {
    { "preamp", 34 }, { "stereo", 0 }, { "crushAmt", 92 }, { "lossAmt", 88 },
    { "lossStyle", 0 }, { "djFilter", -52 }, { "mix", 100 }, { "output", -4.0f },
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
    CHECK(juce::String(JucePlugin_VersionString) == "0.2.1");
    CHECK(juce::String(rust::macros::macroVersion) == "0.2.1");
    static_assert(JUCE_VST3_CAN_REPLACE_VST2 == 0 && JUCE_FORCE_USE_LEGACY_PARAM_IDS == 0, "frozen host-facing IDs");
    CHECK(!JucePlugin_IsSynth && !JucePlugin_WantsMidiInput);

    Proc p;
    juce::StringArray found;
    for (auto* param : p.getParameters())
    {
        auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(param);
        const int expectedHint = found.size() < 17 ? 1 : found.size() == 17 ? 2 : found.size() < 31 ? 3 : 4;
        CHECK(withId != nullptr && withId->getVersionHint() == expectedHint);
        found.add(withId->paramID);
    }
    CHECK(found == ids && found.size() == 35 && p.getName() == "rust");
    CHECK(p.getBypassParameter() == p.apvts.getParameter("bypass"));
    // A fresh instance matches an explicit init recall, with the legacy defaults intact.
    Proc recalled;
    recalled.setCurrentProgram(28);
    recalled.setCurrentProgram(0);
    CHECK(p.getCurrentProgram() == 0 && p.presetName() == "init");
    for (const auto& id : ids) CHECK(get(p, id) == get(recalled, id));
    CHECK(get(p, "preamp") == 0 && get(p, "bits") == 12 && get(p, "dcShift") == 0 && get(p, "dither") == 0 && get(p, "rate") == 26040
          && get(p, "jitter") == 0 && get(p, "approxOn") == 1 && get(p, "approxDev") == 0 && get(p, "imagesOn") == 0
          && get(p, "imagesShift") == 0 && get(p, "fType") == 0 && get(p, "fOrder") == 1 && get(p, "cutoff") == 20000 && get(p, "reso") == 0
          && get(p, "mix") == 100 && get(p, "output") == 0 && get(p, "bypass") == 0 && get(p, "autoGain") == 0);
    CHECK(get(p, "loss") == 0 && get(p, "speed") == 100 && get(p, "drop") == 0 && get(p, "fill") == 0 && get(p, "keep") == 0 && get(p, "ear") == 0
          && get(p, "gate") == -96 && get(p, "stereo") == 0 && get(p, "lowCut") == 20 && get(p, "highCut") == 20000 && get(p, "slope") == 3 && get(p, "invert") == 0 && get(p, "auto") == 100);
    CHECK(get(p, "crushAmt") == 17 && get(p, "lossAmt") == 0 && get(p, "djFilter") == 0 && (int) get(p, "lossStyle") == 2);
    CHECK(p.apvts.getParameter("crushAmt")->getDefaultValue() == 0.0f);
    CHECK(p.apvts.getParameter("lossStyle")->getCurrentValueAsText() == "smear");
    CHECK(rust::presets[0].lossStyle == 2.0f && rust::presets[0].lossAmt == 0.0f);
    CHECK(p.getNumPrograms() == 41 && p.getLatencySamples() == 0 && p.getTailLengthSeconds() == 0);
    std::cout << "ok   identity (Rust / Dwks / com.dripworks.rust / 35 params v1-4 / 41 presets / 0.2.1 / default lossStyle=smear)\n";
}

// ================================ 1b. C++ <-> JS Macro Mapping Golden Parity ================================
static void testMappingVectors()
{
    const juce::File vecFile = juce::File(RUST_GOLDEN_DIR).getChildFile("mapping-vectors.json");
    CHECK(vecFile.existsAsFile());
    const auto parsed = juce::JSON::parse(vecFile);
    CHECK(parsed.isObject());
    CHECK(parsed.getProperty("version", "").toString() == "0.2.1");
    const double tol = (double) parsed.getProperty("tolerance", 1e-6);

    const auto* deriveArr = parsed.getProperty("derive", {}).getArray();
    CHECK(deriveArr != nullptr && deriveArr->size() == 89);
    const auto close = [tol](double a, double b) { return std::abs(a - b) <= tol; };
    if (deriveArr != nullptr)
    {
        for (const auto& entry : *deriveArr)
        {
            const auto inObj = entry.getProperty("input", {});
            const auto outObj = entry.getProperty("output", {});
            rust::macros::MacroInput in;
            in.preamp    = (double) inObj.getProperty("preamp", 0.0);
            in.stereo    = (double) inObj.getProperty("stereo", 0.0);
            in.crushAmt  = (double) inObj.getProperty("crushAmt", 0.0);
            in.lossAmt   = (double) inObj.getProperty("lossAmt", 0.0);
            in.lossStyle = (double) inObj.getProperty("lossStyle", 0.0);
            in.djFilter  = (double) inObj.getProperty("djFilter", 0.0);
            in.mix       = (double) inObj.getProperty("mix", 100.0);
            in.output    = (double) inObj.getProperty("output", 0.0);

            const auto d = rust::macros::deriveParams(in);
            CHECK(close(d.preamp,      (double) outObj.getProperty("preamp", 0.0)));
            CHECK(d.bits        == (int) outObj.getProperty("bits", 0));
            CHECK(d.dcShift     == (int) outObj.getProperty("dcShift", 0));
            CHECK(close(d.dither,      (double) outObj.getProperty("dither", 0.0)));
            CHECK(close(d.rate,        (double) outObj.getProperty("rate", 44100.0)));
            CHECK(close(d.jitter,      (double) outObj.getProperty("jitter", 0.0)));
            CHECK(d.approxOn    == (int) outObj.getProperty("approxOn", 1));
            CHECK(close(d.approxDev,   (double) outObj.getProperty("approxDev", 0.0)));
            CHECK(d.imagesOn    == (int) outObj.getProperty("imagesOn", 0));
            CHECK(close(d.imagesShift, (double) outObj.getProperty("imagesShift", 0.0)));
            CHECK(d.fType       == (int) outObj.getProperty("fType", 0));
            CHECK(d.fOrder      == (int) outObj.getProperty("fOrder", 1));
            CHECK(close(d.cutoff,      (double) outObj.getProperty("cutoff", 20000.0)));
            CHECK(close(d.reso,        (double) outObj.getProperty("reso", 0.0)));
            CHECK(close(d.mix,         (double) outObj.getProperty("mix", 100.0)));
            CHECK(close(d.output,      (double) outObj.getProperty("output", 0.0)));
            CHECK(d.bypass      == (int) outObj.getProperty("bypass", 0));
            CHECK(d.autoGain    == (int) outObj.getProperty("autoGain", 0));
            CHECK(close(d.loss,        (double) outObj.getProperty("loss", 0.0)));
            CHECK(close(d.speed,       (double) outObj.getProperty("speed", 100.0)));
            CHECK(close(d.drop,        (double) outObj.getProperty("drop", 0.0)));
            CHECK(d.fill        == (int) outObj.getProperty("fill", 1));
            CHECK(d.keep        == (int) outObj.getProperty("keep", 0));
            CHECK(d.ear         == (int) outObj.getProperty("ear", 0));
            CHECK(close(d.gate,        (double) outObj.getProperty("gate", -96.0)));
            CHECK(d.stereo      == (int) outObj.getProperty("stereo", 0));
            CHECK(close(d.lowCut,      (double) outObj.getProperty("lowCut", 20.0)));
            CHECK(close(d.highCut,     (double) outObj.getProperty("highCut", 20000.0)));
            CHECK(d.slope       == (int) outObj.getProperty("slope", 3));
            CHECK(d.invert      == (int) outObj.getProperty("invert", 0));
            CHECK(close(d.autoAmt,     (double) outObj.getProperty("auto", 100.0)));
            CHECK(juce::String(rust::macros::formatDjFilter(in.djFilter)) == entry.getProperty("filterText", "").toString());
        }
    }

    const auto* migrateArr = parsed.getProperty("migrate", {}).getArray();
    CHECK(migrateArr != nullptr && migrateArr->size() == 10);
    if (migrateArr != nullptr)
    {
        for (const auto& entry : *migrateArr)
        {
            const auto inObj = entry.getProperty("input", {});
            const auto outObj = entry.getProperty("output", {});
            rust::macros::LegacyInput old;
            old.bits    = (double) inObj.getProperty("bits", 0.0);
            old.rate    = (double) inObj.getProperty("rate", 44100.0);
            old.loss    = (double) inObj.getProperty("loss", 0.0);
            old.speed   = (double) inObj.getProperty("speed", 100.0);
            old.drop    = (double) inObj.getProperty("drop", 0.0);
            old.fill    = (double) inObj.getProperty("fill", 0.0);
            old.fType   = (double) inObj.getProperty("fType", 0.0);
            old.cutoff  = (double) inObj.getProperty("cutoff", 20000.0);
            old.lowCut  = (double) inObj.getProperty("lowCut", 20.0);
            old.highCut = (double) inObj.getProperty("highCut", 20000.0);
            const auto m = rust::macros::migrateLegacyParams(old);
            CHECK(close(m.crushAmt, (double) outObj.getProperty("crushAmt", 0.0)));
            CHECK(close(m.lossAmt,  (double) outObj.getProperty("lossAmt", 0.0)));
            CHECK(m.lossStyle == (int) outObj.getProperty("lossStyle", 0));
            CHECK(close(m.djFilter, (double) outObj.getProperty("djFilter", 0.0)));
        }
    }
    std::cout << "ok   C++ mapping == mapping-vectors.json (89 derive + 10 migrate vectors within 1e-6)\n";
}

// ================================ 1c. Drive Auto-Gain Golden Parity & DSP Invariants ================================
static void testDriveComp()
{
    using C = rust::macros::Curve;
    const juce::File dcFile = juce::File(RUST_GOLDEN_DIR).getChildFile("golden-driveComp.json");
    CHECK(dcFile.existsAsFile());
    const auto parsed = juce::JSON::parse(dcFile);
    CHECK(parsed.isObject());
    CHECK(parsed.getProperty("version", "").toString() == "0.2.1");
    const double tol = (double) parsed.getProperty("tolerance", 1e-6);
    const auto close = [](double a, double b, double eps) { return std::abs(a - b) <= eps; };

    // Verify curve constants match golden JSON verbatim
    const auto curveObj = parsed.getProperty("curve", {});
    CHECK(close(C::DRIVE_COMP_MAX,    (double) curveObj.getProperty("DRIVE_COMP_MAX", 0.0),    1e-12));
    CHECK(close(C::DRIVE_COMP_SCALE,  (double) curveObj.getProperty("DRIVE_COMP_SCALE", 0.0),  1e-12));
    CHECK(close(C::DRIVE_TRIM_MAX,    (double) curveObj.getProperty("DRIVE_TRIM_MAX", 0.0),    1e-12));
    CHECK(close(C::DRIVE_TRIM_SCALE,  (double) curveObj.getProperty("DRIVE_TRIM_SCALE", 0.0),  1e-12));
    CHECK(close(C::DRIVE_ENV_TAU,     (double) curveObj.getProperty("DRIVE_ENV_TAU", 0.0),     1e-12));
    CHECK(close(C::DRIVE_ENV_REF_DB,  (double) curveObj.getProperty("DRIVE_ENV_REF_DB", 0.0),  1e-12));
    CHECK(close(C::DRIVE_ENV_GATE_DB, (double) curveObj.getProperty("DRIVE_ENV_GATE_DB", 0.0), 1e-12));

    // Verify all 20 driveCompDb / compGain / driveTrimWeight golden vectors (C++ == JS)
    const auto* dcArr = parsed.getProperty("driveComp", {}).getArray();
    CHECK(dcArr != nullptr && dcArr->size() == 20);
    if (dcArr != nullptr)
    {
        for (const auto& entry : *dcArr)
        {
            const double preamp = (double) entry.getProperty("preamp", 0.0);
            const double expDb = (double) entry.getProperty("compDb", 0.0);
            const double expGain = (double) entry.getProperty("compGain", 1.0);
            const double expW = (double) entry.getProperty("trimWeight", 0.0);
            const double gotDb = rust::macros::driveCompDb(preamp);
            const double gotGain = juce::Decibels::decibelsToGain(gotDb);
            const double gotW = rust::macros::driveTrimWeight(preamp);
            CHECK(close(gotDb, expDb, tol));
            CHECK(close(gotGain, expGain, tol));
            CHECK(close(gotW, expW, tol));
        }
    }
    // Non-finite fallback & strict monotonicity over 0..48 dB
    CHECK(rust::macros::driveCompDb(NAN) == 0.0 && rust::macros::driveTrimWeight(NAN) == 0.0);
    CHECK(rust::macros::driveCompDb(INFINITY) == 0.0 && rust::macros::driveTrimWeight(-INFINITY) == 0.0);
    double prevDb = 0.0, prevW = 0.0;
    for (int step = 1; step <= 480; ++step)
    {
        const double d = step * 0.1;
        const double db = rust::macros::driveCompDb(d);
        const double w = rust::macros::driveTrimWeight(d);
        CHECK(db < prevDb && w > prevW && w <= 1.0);
        prevDb = db, prevW = w;
    }

    // Verify 2-pole feed-forward RMS detector parity across 44.1 / 48 / 96 kHz against golden-driveComp.json
    const double minR = std::pow(10.0, -C::DRIVE_TRIM_MAX / 10.0);
    const double maxR = std::pow(10.0,  C::DRIVE_TRIM_MAX / 10.0);
    const double w24 = rust::macros::driveTrimWeight(24.0);
    const double w48 = rust::macros::driveTrimWeight(48.0);
    const auto* dpArr = parsed.getProperty("detectorParity", {}).getArray();
    CHECK(dpArr != nullptr && dpArr->size() == 3);
    if (dpArr != nullptr)
    {
        for (const auto& srEntry : *dpArr)
        {
            const double sr = (double) srEntry.getProperty("sampleRate", 48000.0);
            const auto* cps = srEntry.getProperty("checkpoints", {}).getArray();
            CHECK(cps != nullptr && cps->size() == 8);
            if (cps == nullptr) continue;

            Proc p;
            set(p, cleanMacros);
            set(p, "preamp", 24.0f);
            prepare(p, sr, 256, 2);
            const double aQuiet = std::pow(10.0, -30.0 / 20.0) * std::sqrt(2.0);
            const double aLoud  = std::pow(10.0, -12.0 / 20.0) * std::sqrt(2.0);
            const double aNom   = std::pow(10.0, -16.5 / 20.0) * std::sqrt(2.0);
            const double twoPi220 = 2.0 * juce::MathConstants<double>::pi * 220.0 / sr;
            const int total = (int) std::llround(sr * 3.0);
            juce::AudioBuffer<float> buf(2, 256);
            juce::MidiBuffer midi;
            int nextCp = 0, pos = 0;
            while (pos < total)
            {
                int stopAt = std::min(total, pos + 256);
                if (nextCp < cps->size())
                {
                    const int cpEnd = (int) (*cps)[nextCp].getProperty("sampleIndex", -1) + 1;
                    if (cpEnd > pos && cpEnd < stopAt) stopAt = cpEnd;
                }
                const int m = stopAt - pos;
                buf.setSize(2, m, false, false, true);
                for (int i = 0; i < m; ++i)
                {
                    const int idx = pos + i;
                    const double t = (double) idx / sr;
                    const double amp = t < 1.0 ? aQuiet : t < 2.0 ? aLoud : t < 2.5 ? 0.0 : aNom;
                    buf.setSample(0, i, (float) (amp * std::sin(twoPi220 * idx)));
                    buf.setSample(1, i, (float) (amp * std::cos(twoPi220 * idx)));
                }
                p.processBlock(buf, midi);
                pos = stopAt;
                if (nextCp < cps->size() && pos == (int) (*cps)[nextCp].getProperty("sampleIndex", -1) + 1)
                {
                    const auto& cp = (*cps)[nextCp++];
                    const auto st = p.driveEnvState();
                    const double ratio = juce::jlimit(minR, maxR, st.env2 / st.ref);
                    const double trim24 = 1.0 + w24 * (std::sqrt(ratio) - 1.0);
                    const double trim48 = 1.0 + w48 * (std::sqrt(ratio) - 1.0);
                    CHECK(close(st.env1, (double) cp.getProperty("driveEnv1", 0.0), 1e-6));
                    CHECK(close(st.env2, (double) cp.getProperty("driveEnv2", 0.0), 1e-6));
                    CHECK(close(trim24,  (double) cp.getProperty("trimGain24Db", 1.0), 1e-6));
                    CHECK(close(trim48,  (double) cp.getProperty("trimGain48Db", 1.0), 1e-6));
                }
            }
            CHECK(nextCp == cps->size());
        }
    }

    // Wet-path only: Mix=0% dry signal untouched at Drive 48 dB; Mix=50% == 0.5*dry + 0.5*wet; Output independent
    {
        const auto runStereo = [](const Settings& s, double sr, int block, const std::vector<float>& inL, const std::vector<float>& inR) {
            Proc p;
            set(p, cleanMacros);
            set(p, s);
            prepare(p, sr, block, 2);
            const int n = (int) inL.size();
            std::vector<float> outL((size_t) n), outR((size_t) n);
            juce::AudioBuffer<float> buf(2, block);
            juce::MidiBuffer midi;
            for (int off = 0; off < n; off += block)
            {
                const int m = std::min(block, n - off);
                buf.setSize(2, m, false, false, true);
                std::memcpy(buf.getWritePointer(0), inL.data() + off, (size_t) m * sizeof(float));
                std::memcpy(buf.getWritePointer(1), inR.data() + off, (size_t) m * sizeof(float));
                p.processBlock(buf, midi);
                std::memcpy(outL.data() + off, buf.getReadPointer(0), (size_t) m * sizeof(float));
                std::memcpy(outR.data() + off, buf.getReadPointer(1), (size_t) m * sizeof(float));
            }
            return std::tuple { outL, outR, p.driveEnvState() };
        };

        const int n = 4800;
        std::vector<float> qL((size_t) n), qR((size_t) n), mL((size_t) n), mR((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const double ph1 = 2.0 * juce::MathConstants<double>::pi * 440.0 * i / 48000.0;
            const double ph2 = 2.0 * juce::MathConstants<double>::pi * 330.0 * i / 48000.0;
            qL[(size_t) i] = (float) (0.05 * std::sin(ph1));
            qR[(size_t) i] = (float) (0.05 * std::cos(ph1));
            mL[(size_t) i] = (float) (0.25 * std::sin(ph2));
            mR[(size_t) i] = mL[(size_t) i];
        }

        // Mix=0% at Drive 48 dB
        {
            const auto [oL, oR, _] = runStereo({ { "preamp", 48.0f }, { "mix", 0.0f } }, 48000.0, 128, qL, qR);
            float maxDiff = 0.0f;
            for (int i = 0; i < n; ++i)
                maxDiff = std::max({ maxDiff, std::abs(oL[(size_t) i] - qL[(size_t) i]), std::abs(oR[(size_t) i] - qR[(size_t) i]) });
            CHECK(maxDiff < 1e-6f);
        }
        // Mix=50% == 0.5*dry + 0.5*compensated_wet
        {
            const auto [wL, wR, _1] = runStereo({ { "preamp", 36.0f }, { "mix", 100.0f } }, 48000.0, 128, mL, mR);
            const auto [hL, hR, _2] = runStereo({ { "preamp", 36.0f }, { "mix", 50.0f } }, 48000.0, 128, mL, mR);
            float maxErr = 0.0f;
            for (int i = 2400; i < n; ++i)
                maxErr = std::max(maxErr, std::abs(hL[(size_t) i] - (0.5f * mL[(size_t) i] + 0.5f * wL[(size_t) i])));
            CHECK(maxErr < 1e-6f);
        }
        // Output param (-6 dB) stacks cleanly & independently
        {
            const auto [o0L, o0R, _1] = runStereo({ { "preamp", 24.0f }, { "output", 0.0f } }, 48000.0, 128, mL, mR);
            const auto [o6L, o6R, _2] = runStereo({ { "preamp", 24.0f }, { "output", -6.0f } }, 48000.0, 128, mL, mR);
            const float ratio = (float) std::pow(10.0, -6.0 / 20.0);
            float maxErr = 0.0f;
            for (int i = 2400; i < n; ++i)
                maxErr = std::max(maxErr, std::abs(o6L[(size_t) i] - o0L[(size_t) i] * ratio));
            CHECK(maxErr < 1e-5f);
        }

        // Sample-rate independence (44.1/48/96k) & block-size invariance (1..2048), zero NaNs/denormals
        double envMin = 1e9, envMax = -1e9;
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            const int len2s = (int) std::llround(sr * 2.0);
            const double amp = std::pow(10.0, -24.0 / 20.0) * std::sqrt(2.0);
            std::vector<float> sL((size_t) len2s), sR((size_t) len2s);
            for (int i = 0; i < len2s; ++i)
            {
                const double ph = 2.0 * juce::MathConstants<double>::pi * 220.0 * i / sr;
                sL[(size_t) i] = (float) (amp * std::sin(ph));
                sR[(size_t) i] = (float) (amp * std::cos(ph));
            }
            const auto [uL, uR, st] = runStereo({ { "preamp", 30.0f } }, sr, 128, sL, sR);
            envMin = std::min(envMin, st.env2);
            envMax = std::max(envMax, st.env2);

            std::vector<float> subL(sL.begin(), sL.begin() + 4096), subR(sR.begin(), sR.begin() + 4096);
            const Settings heavy { { "preamp", 28.8f }, { "crushAmt", 40.0f }, { "lossAmt", 35.0f }, { "lossStyle", 2.0f }, { "djFilter", -25.0f } };
            const auto [refL, refR, _ref] = runStereo(heavy, sr, 128, subL, subR);
            for (int bs : { 1, 7, 64, 512, 2048 })
            {
                const auto [gotL, gotR, _g] = runStereo(heavy, sr, bs, subL, subR);
                float maxDiff = 0.0f;
                for (int i = 0; i < 4096; ++i)
                {
                    const float vl = gotL[(size_t) i], vr = gotR[(size_t) i];
                    CHECK(std::isfinite(vl) && std::isfinite(vr));
                    CHECK(vl == 0.0f || std::abs(vl) >= FLT_MIN);
                    CHECK(vr == 0.0f || std::abs(vr) >= FLT_MIN);
                    maxDiff = std::max({ maxDiff, std::abs(vl - refL[(size_t) i]), std::abs(vr - refR[(size_t) i]) });
                }
                CHECK(maxDiff < 1e-5f);
            }
        }
        CHECK(envMax - envMin < 1e-5);

        // Silence hold (zero drift / zero denormals) & +40 dBFS spike clamp
        {
            std::vector<float> sil(48000 * 3, 0.0f);
            const auto [oL, oR, st] = runStereo({ { "preamp", 36.0f } }, 48000.0, 128, sil, sil);
            CHECK(st.env1 == st.ref && st.env2 == st.ref);

            std::vector<float> spk(48000, 0.0f);
            std::fill(spk.begin(), spk.begin() + 256, 100.0f);
            const auto [sL, sR, sst] = runStereo({ { "preamp", 36.0f } }, 48000.0, 128, spk, spk);
            CHECK(std::isfinite(sst.env1) && std::isfinite(sst.env2) && sst.env1 <= 4.0 && sst.env2 <= 4.0);
        }
    }

    // Click detector on abrupt 0 <-> 48 dB Drive step & continuous DC sweep (40 ms ramp >= 30 ms), zero audio-thread allocs
    {
        const double sr = 48000.0;
        const int n = 48000 * 2;
        Proc p;
        set(p, cleanMacros);
        prepare(p, sr, 128, 2);
        std::vector<float> outL((size_t) n);
        juce::AudioBuffer<float> buf(2, 128);
        juce::MidiBuffer midi;
        audioAllocations = 0;
        for (int off = 0; off < n; off += 128)
        {
            const int m = std::min(128, n - off);
            set(p, "preamp", (off >= 24000 && off < 57600) ? 48.0f : 0.0f);
            buf.setSize(2, m, false, false, true);
            for (int i = 0; i < m; ++i)
            {
                const float s = (float) (0.25 * std::sin(2.0 * juce::MathConstants<double>::pi * 100.0 * (off + i) / sr));
                buf.setSample(0, i, s), buf.setSample(1, i, s);
            }
            onAudioThread = true;
            p.processBlock(buf, midi);
            onAudioThread = false;
            std::memcpy(outL.data() + off, buf.getReadPointer(0), (size_t) m * sizeof(float));
        }
        CHECK(audioAllocations.load() == 0);
        auto boundaryD2 = [&](int b) {
            float mx = 0.0f;
            for (int i = b - 4; i <= b + 4; ++i)
                mx = std::max(mx, std::abs(outL[(size_t) i] - 2.0f * outL[(size_t) (i - 1)] + outL[(size_t) (i - 2)]));
            return mx;
        };
        CHECK(boundaryD2(24000) < 1e-3f && boundaryD2(57600) < 1e-3f);

        // Continuous 0 -> 48 -> 0 dB triangle sweep on DC input
        Proc dcP;
        set(dcP, cleanMacros);
        prepare(dcP, sr, 128, 2);
        std::vector<float> dcOut((size_t) n);
        for (int off = 0; off < n; off += 128)
        {
            const int m = std::min(128, n - off);
            const double u = (double) off / (double) n;
            const double tri = u < 0.5 ? u * 2.0 : (1.0 - u) * 2.0;
            const float preamp = (float) (std::round(tri * 48.0 * 10.0) / 10.0);
            set(dcP, "preamp", preamp);
            buf.setSize(2, m, false, false, true);
            for (int i = 0; i < m; ++i) buf.setSample(0, i, 0.25f), buf.setSample(1, i, 0.25f);
            dcP.processBlock(buf, midi);
            std::memcpy(dcOut.data() + off, buf.getReadPointer(0), (size_t) m * sizeof(float));
        }
        float maxD1 = 0.0f, maxD2 = 0.0f;
        for (int i = 512; i < n; ++i)
        {
            CHECK(std::isfinite(dcOut[(size_t) i]));
            maxD1 = std::max(maxD1, std::abs(dcOut[(size_t) i] - dcOut[(size_t) (i - 1)]));
            maxD2 = std::max(maxD2, std::abs(dcOut[(size_t) i] - 2.0f * dcOut[(size_t) (i - 1)] + dcOut[(size_t) (i - 2)]));
        }
        CHECK(maxD1 < 1e-4f && maxD2 < 1e-4f);
    }

    std::cout << "ok   C++ driveComp == golden-driveComp.json (20 curve + 3-rate detectorParity, wet-only, click-free, SR/block-invariant)\n";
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
        CHECK(xml != nullptr && xml->hasTagName("RUST") && xml->getIntAttribute("stateVersion") == 2);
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

    // Legacy 0.1.x state (without macro IDs) loads cleanly and migrates best-effort
    {
        Proc m;
        // 0.1.1 56k stream state (31 legacy params only, stateVersion="1")
        const juce::String old56k =
            R"(<RUST stateVersion="1" preset="28" slotA="0;0,0.5,0,0,0.5,0,1,0.5,0,0,0,1,1,0,1,0.6666667,0,0,1,0,0,0,0,0,0,0,1,0.4285714,0,1">)"
            R"(<PARAM id="preamp" value="3"/><PARAM id="bits" value="16"/><PARAM id="rate" value="22000"/>)"
            R"(<PARAM id="loss" value="70"/><PARAM id="speed" value="40"/><PARAM id="drop" value="6"/><PARAM id="fill" value="1"/>)"
            R"(<PARAM id="lowCut" value="160"/><PARAM id="highCut" value="6300"/><PARAM id="stereo" value="0"/>)"
            R"(<PARAM id="mix" value="100"/><PARAM id="output" value="2.6"/></RUST>)";
        load(m, blob(old56k));
        CHECK(std::abs(get(m, "preamp") - 3.0f) < 1e-5f && std::abs(get(m, "output") - 2.6f) < 1e-5f);
        CHECK(std::abs(get(m, "crushAmt") - 23.1f) < 1e-5f);
        CHECK(std::abs(get(m, "lossAmt") - 92.2f) < 1e-5f);
        CHECK((int) get(m, "lossStyle") == 0);
        CHECK(std::abs(get(m, "djFilter") - 33.6f) < 1e-5f);
        CHECK(m.codecOn());
        // Save -> reload after migration writes stateVersion="2" and is bit-exact
        juce::MemoryBlock saved, resaved;
        m.getStateInformation(saved);
        auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), (int) saved.getSize());
        CHECK(xml != nullptr && xml->getIntAttribute("stateVersion") == 2);
        Proc m2;
        load(m2, saved);
        m2.getStateInformation(resaved);
        CHECK(saved == resaved);

        // Legacy slow smear detection (loss > 15, speed <= 20, drop <= 5 -> smear)
        const juce::String oldSmear =
            R"(<RUST stateVersion="1"><PARAM id="bits" value="0"/><PARAM id="rate" value="44100"/>)"
            R"(<PARAM id="loss" value="62"/><PARAM id="speed" value="0"/><PARAM id="drop" value="0"/>)"
            R"(<PARAM id="fill" value="0"/><PARAM id="lowCut" value="40"/><PARAM id="highCut" value="14000"/></RUST>)";
        load(m, blob(oldSmear));
        CHECK(get(m, "crushAmt") == 0.0f && std::abs(get(m, "lossAmt") - 66.2f) < 1e-5f
              && (int) get(m, "lossStyle") == 2 && std::abs(get(m, "djFilter") - 9.3f) < 1e-5f);

        // Legacy fType=1 (LP) migration
        const juce::String oldLp =
            R"(<RUST stateVersion="1"><PARAM id="bits" value="12"/><PARAM id="rate" value="26040"/>)"
            R"(<PARAM id="fType" value="1"/><PARAM id="cutoff" value="4000"/></RUST>)";
        load(m, blob(oldLp));
        CHECK(std::abs(get(m, "crushAmt") - 32.9f) < 1e-5f && std::abs(get(m, "djFilter") - (-33.0f)) < 1e-5f);

        // 0.2.0 state with macro IDs does NOT trigger legacy migration even if legacy params are non-default
        const juce::String v2State =
            R"(<RUST stateVersion="2"><PARAM id="bits" value="4"/><PARAM id="rate" value="2000"/><PARAM id="loss" value="90"/>)"
            R"(<PARAM id="crushAmt" value="0"/><PARAM id="lossAmt" value="0"/><PARAM id="djFilter" value="0"/><PARAM id="lossStyle" value="2"/></RUST>)";
        load(m, blob(v2State));
        CHECK(get(m, "crushAmt") == 0.0f && get(m, "lossAmt") == 0.0f && get(m, "djFilter") == 0.0f && (int) get(m, "lossStyle") == 2);

        // Saved state with lossStyle=repeat (0) reloads as repeat (0), NOT overwritten by new default smear (2)
        {
            Proc src, dst;
            CHECK((int) get(src, "lossStyle") == 2 && (int) get(dst, "lossStyle") == 2); // fresh instances default to smear
            set(src, { { "crushAmt", 0.0f }, { "lossAmt", 45.0f }, { "lossStyle", 0.0f } }); // repeat
            CHECK((int) get(src, "lossStyle") == 0 && src.apvts.getParameter("lossStyle")->getCurrentValueAsText() == "repeat");
            juce::MemoryBlock savedRepeat;
            src.getStateInformation(savedRepeat);
            load(dst, savedRepeat);
            CHECK(dst.presetName() == "init" && get(dst, "crushAmt") == 0.0f);
            CHECK((int) get(dst, "lossStyle") == 0 && std::abs(get(dst, "lossAmt") - 45.0f) < 1e-5f);
            CHECK(dst.apvts.getParameter("lossStyle")->getCurrentValueAsText() == "repeat");

            // Also verify explicit 0.2.0 XML with lossStyle=0 (repeat) and lossStyle=1 (silence)
            const juce::String v2Repeat =
                R"(<RUST stateVersion="2"><PARAM id="crushAmt" value="10"/><PARAM id="lossAmt" value="30"/><PARAM id="djFilter" value="0"/><PARAM id="lossStyle" value="0"/></RUST>)";
            load(dst, blob(v2Repeat));
            CHECK((int) get(dst, "lossStyle") == 0);
            const juce::String v2Silence =
                R"(<RUST stateVersion="2"><PARAM id="crushAmt" value="10"/><PARAM id="lossAmt" value="30"/><PARAM id="djFilter" value="0"/><PARAM id="lossStyle" value="1"/></RUST>)";
            load(dst, blob(v2Silence));
            CHECK((int) get(dst, "lossStyle") == 1);
        }
    }

    // All 41 presets round-trip accurately, keep their explicit lossStyle, and never write back to inert legacy params
    {
        Proc pr;
        set(pr, { { "bits", 7 }, { "rate", 9200 }, { "loss", 55 } });
        // Spot-check explicit preset styles: init=smear(2), 56k stream=repeat(0), 256k stream=silence(1), slow smear=smear(2)
        pr.setCurrentProgram(0);  CHECK((int) get(pr, "lossStyle") == 2 && get(pr, "lossAmt") == 0.0f);
        pr.setCurrentProgram(25); CHECK((int) get(pr, "lossStyle") == 1); // 256k stream (silence)
        pr.setCurrentProgram(28); CHECK((int) get(pr, "lossStyle") == 0); // 56k stream (repeat)
        pr.setCurrentProgram(30); CHECK((int) get(pr, "lossStyle") == 2); // slow smear (smear)
        pr.setCurrentProgram(32); CHECK((int) get(pr, "lossStyle") == 1); // bad line (silence)
        pr.setCurrentProgram(33); CHECK((int) get(pr, "lossStyle") == 0); // stuck buffer (repeat)
        for (int idx = 0; idx < rust::numPresets; ++idx)
        {
            pr.setCurrentProgram(idx);
            const auto& exp = rust::presets[idx];
            CHECK(pr.getCurrentProgram() == idx && pr.presetName() == juce::String::fromUTF8(exp.name));
            CHECK(std::abs(get(pr, "preamp") - exp.preamp) < 1e-5f);
            CHECK(std::abs(get(pr, "stereo") - exp.stereo) < 1e-5f);
            CHECK(std::abs(get(pr, "crushAmt") - exp.crushAmt) < 1e-5f);
            CHECK(std::abs(get(pr, "lossAmt") - exp.lossAmt) < 1e-5f);
            CHECK(std::abs(get(pr, "lossStyle") - exp.lossStyle) < 1e-5f);
            CHECK(std::abs(get(pr, "djFilter") - exp.djFilter) < 1e-5f);
            CHECK(std::abs(get(pr, "mix") - exp.mix) < 1e-5f);
            CHECK(std::abs(get(pr, "output") - exp.output) < 1e-5f);
            // Inert legacy params untouched (zero host automation churn)
            CHECK(get(pr, "bits") == 7.0f && get(pr, "rate") == 9200.0f && get(pr, "loss") == 55.0f);

            juce::MemoryBlock s1, s2;
            pr.getStateInformation(s1);
            Proc pr2;
            load(pr2, s1);
            pr2.getStateInformation(s2);
            CHECK(s1 == s2 && pr2.getCurrentProgram() == idx);
        }
    }

    // Rust MUST reject Crumb <CRUMB> sessions and hostile/malformed XML so sessions never cross-load
    Proc p;
    set(p, { { "crushAmt", 42.5f }, { "preamp", 15.5f } });
    CHECK(!rust::isFlatRustXml(R"(<CRUMB stateVersion="4"><PARAM id="bits" value="3"/></CRUMB>)"));
    CHECK(!rust::isFlatRustXml(R"(<SNAP><PARAM id="bits" value="3"/></SNAP>)"));
    CHECK(rust::isFlatRustXml(R"(<RUST stateVersion="2"><PARAM id="crushAmt" value="35"/></RUST>)"));
    load(p, blob(R"(<CRUMB stateVersion="4"><PARAM id="crushAmt" value="10"/><PARAM id="preamp" value="0"/></CRUMB>)"));
    CHECK(get(p, "crushAmt") == 42.5f && get(p, "preamp") == 15.5f); // untouched!

    for (auto* bad : { "<RUST>&#x", "<RUST><a></RUST>", "<RUST><PARAM id='bits' value='3'/></BROKEN>",
                       R"(<!DOCTYPE RUST [<!ENTITY a "x">]><RUST/>)", "<RUST/>trailing", "junk<RUST/>",
                       "<RUST x='1' x='2'/>" })
    {
        CHECK(!rust::isFlatRustXml(bad));
        load(p, blob(bad));
        CHECK(get(p, "crushAmt") == 42.5f && get(p, "preamp") == 15.5f);
    }

    // Truncated state must leave the entire fresh init state untouched.
    Proc g;
    juce::MemoryBlock good, before, after;
    p.getStateInformation(good);
    g.getStateInformation(before);
    g.setStateInformation(nullptr, 0);
    g.setStateInformation(good.getData(), 0);
    const auto payloadSize = juce::ByteOrder::littleEndianInt(static_cast<const char*>(good.getData()) + 4);
    for (size_t cut = 1; cut < 8 + payloadSize; ++cut)
        g.setStateInformation(good.getData(), (int) cut);
    g.getStateInformation(after);
    CHECK(before == after);
    std::cout << "ok   state round-trip, 0.1.x migration, 41 presets round-trip & <RUST> isolation\n";
}

// ================================ 3. DSP Transparency, Macro Curves, Determinism & Safety ================================
static juce::String renderMacroAudio(int program, int channels)
{
    Proc p;
    if (program >= 0)
        p.setCurrentProgram(program);
    else
        set(p, erodedMacros);
    prepare(p, 48000, 512, channels);
    juce::AudioBuffer<float> buffer(channels, 512);
    juce::MidiBuffer midi;
    juce::MemoryOutputStream bytes;
    const bool swept = program == -1;
    for (int b = 0; b < (swept ? 120 : 60); ++b)
    {
        if (swept && b % 4 == 0)
        {
            const double t = (double) b / 120.0;
            set(p, "crushAmt", (float) (t * 100.0));
            set(p, "lossAmt", (float) (t * 80.0));
            set(p, "djFilter", (float) (-100.0 + 200.0 * t));
        }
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
    // Transparency & legacy inertness at defaults (crushAmt=0, lossAmt=0, djFilter=0) at 44.1 kHz:
    // 1. Cranking inert legacy params produces bit-exact identical output to cleanMacros (0.0 diff) and 0 latency.
    // 2. Passband magnitude is flat within < 0.001 dB (0.000 dB gain change at 44.1 kHz; approxOn=1 at 21.6 kHz matches CLEAN_PARAMS).
    {
        Proc cleanP, legacyP;
        set(cleanP, cleanMacros);
        set(legacyP, { { "bits", 2 }, { "rate", 400 }, { "jitter", 90 }, { "loss", 95 }, { "drop", 50 },
                       { "lowCut", 4000 }, { "highCut", 300 }, { "fType", 1 }, { "cutoff", 500 } });
        set(legacyP, cleanMacros);
        prepare(cleanP, 44100, 256, 2), prepare(legacyP, 44100, 256, 2);
        CHECK(cleanP.getLatencySamples() == 0 && legacyP.getLatencySamples() == 0);
        const auto yClean = run(cleanP, 256, 2, 4800, [](int i) { return signal(i, 44100); });
        const auto yLegacy = run(legacyP, 256, 2, 4800, [](int i) { return signal(i, 44100); });
        CHECK(yClean == yLegacy);

        // Passband 1 kHz sine transparency (< 0.001 dB RMS error after 100-sample settle)
        Proc sineP;
        set(sineP, cleanMacros);
        prepare(sineP, 44100, 256, 2);
        const auto sineIn = [](int i) { return (float) (0.5 * std::sin(2.0 * juce::MathConstants<double>::pi * 1000.0 * i / 44100.0)); };
        const auto ySine = run(sineP, 256, 2, 4800, sineIn);
        double inSq = 0.0, outSq = 0.0;
        for (size_t i = 256; i < ySine.size(); ++i)
        {
            const double s = (double) sineIn((int) i);
            inSq += s * s;
            outSq += (double) ySine[i] * (double) ySine[i];
        }
        const double dbDiff = std::abs(10.0 * std::log10(outSq / inSq));
        CHECK(dbDiff < 0.001);

        // Filter dead zone (+-3%) produces bit-exact identical output to djFilter=0
        Proc deadPos, deadNeg;
        set(deadPos, cleanMacros), set(deadPos, "djFilter", 2.9f);
        set(deadNeg, cleanMacros), set(deadNeg, "djFilter", -2.9f);
        prepare(deadPos, 44100, 256, 2), prepare(deadNeg, 44100, 256, 2);
        const auto yDeadPos = run(deadPos, 256, 2, 4800, [](int i) { return signal(i, 44100); });
        const auto yDeadNeg = run(deadNeg, 256, 2, 4800, [](int i) { return signal(i, 44100); });
        CHECK(yDeadPos == yClean && yDeadNeg == yClean);
    }

    // LP (-100) cuts highs; HP (+100) cuts lows; centre sweep click-free
    {
        const auto rmsTone = [](float djFilter, double hz) {
            Proc f;
            set(f, cleanMacros);
            set(f, "djFilter", djFilter);
            prepare(f, 48000, 256, 2);
            const auto out = run(f, 256, 2, 9600, [hz](int i) { return (float) (0.5 * std::sin(2.0 * juce::MathConstants<double>::pi * hz * i / 48000.0)); });
            double sum = 0;
            for (size_t i = 4800; i < out.size(); ++i) sum += (double) out[i] * (double) out[i];
            return std::sqrt(sum / (double) (out.size() - 4800));
        };
        CHECK(rmsTone(-100.0f, 3000.0) < 0.01 && rmsTone(-100.0f, 80.0) > 0.25); // LP passes 80 Hz, kills 3 kHz
        CHECK(rmsTone(100.0f, 80.0) < 0.005 && rmsTone(100.0f, 10000.0) > 0.25); // HP kills 80 Hz, passes 10 kHz

        // Continuous centre-crossing sweep -30 -> +30 on 440 Hz sine produces no click
        Proc sw;
        set(sw, cleanMacros);
        set(sw, "djFilter", -30.0f);
        prepare(sw, 48000, 64, 2);
        juce::AudioBuffer<float> buf(2, 64);
        juce::MidiBuffer midi;
        float prev = 0.0f, maxDelta = 0.0f;
        const double w = 2.0 * juce::MathConstants<double>::pi * 440.0 / 48000.0;
        const float dryMaxDelta = (float) (0.5 * w);
        for (int b = 0; b < 400; ++b)
        {
            set(sw, "djFilter", -30.0f + 60.0f * (float) b / 399.0f);
            for (int i = 0; i < 64; ++i)
            {
                const float s = (float) (0.5 * std::sin(w * (b * 64 + i)));
                buf.setSample(0, i, s), buf.setSample(1, i, s);
            }
            sw.processBlock(buf, midi);
            for (int i = 0; i < 64; ++i)
            {
                const float cur = buf.getSample(0, i);
                if (b > 20) maxDelta = std::max(maxDelta, std::abs(cur - prev));
                prev = cur;
            }
        }
        CHECK(maxDelta < dryMaxDelta * 1.5f);
    }

    // Loss styles: repeat/silence/smear all engage codec (latency 2048) at lossAmt > 0 and return to 0 at lossAmt = 0
    for (int style = 0; style < 3; ++style)
    {
        Proc p;
        set(p, cleanMacros);
        set(p, "lossStyle", (float) style);
        prepare(p, 48000, 512, 2);
        CHECK(p.getLatencySamples() == 0);
        set(p, "lossAmt", 65.0f);
        CHECK(p.getLatencySamples() == 2048);
        const auto y = run(p, 512, 2, 12000, [](int i) { return groove(i); });
        double energy = 0;
        for (float v : y) { CHECK(std::isfinite(v)); energy += (double) v * (double) v; }
        CHECK(energy > 1.0);
        set(p, "lossAmt", 0.0f);
        CHECK(p.getLatencySamples() == 0);
    }

    // Bounded output under NaN/Inf poison and extreme macro settings, zero allocations on audio thread
    {
        Proc p;
        set(p, erodedMacros);
        prepare(p, 48000, 512, 2);
        CHECK(p.getLatencySamples() == 2048);
        audioAllocations = 0;
        const auto y = run(p, 0, 2, 16000, [](int i) { return signal(i, 48000); }, true);
        CHECK(audioAllocations.load() == 0);
        for (float v : y) CHECK(std::isfinite(v) && std::abs(v) < 100.0f);
    }

    // Determinism across repeated runs
    CHECK(renderMacroAudio(-1, 2) == renderMacroAudio(-1, 2));
    CHECK(renderMacroAudio(28, 2) == renderMacroAudio(28, 2));
    CHECK(renderMacroAudio(30, 2) == renderMacroAudio(30, 2));
    std::cout << "ok   DSP null/transparency, legacy inertness, DJ filter sweep, 3 loss styles, poison, zero audio-thread allocs\n";
}

// ================================ 4. Wagon Visualizer Parity vs Reference PNGs ================================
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

static rust::wagon::RawParams macroRaw(rust::macros::MacroInput in)
{
    const auto m = rust::macros::deriveParams(in);
    rust::wagon::RawParams p;
    p.preamp = m.preamp; p.bits = (double) m.bits; p.dither = m.dither; p.rate = m.rate;
    p.jitter = m.jitter; p.approxOn = (double) m.approxOn; p.approxDev = m.approxDev;
    p.imagesOn = (double) m.imagesOn; p.imagesShift = m.imagesShift; p.fType = (double) m.fType;
    p.cutoff = m.cutoff; p.reso = m.reso; p.mix = m.mix; p.output = m.output;
    p.loss = m.loss; p.speed = m.speed; p.drop = m.drop; p.fill = (double) m.fill;
    p.keep = (double) m.keep; p.ear = (double) m.ear; p.stereo = (double) m.stereo;
    p.lowCut = m.lowCut; p.highCut = m.highCut; p.slope = (double) m.slope;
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
    // Chrome renders rust-viz.js at these times. The mid frame uses the approved sweep at u = 0.35.
    const auto mid = macroRaw({ 0.2, 0, 94, 44, 0, 0, 100, 0 });
    const Case cases[] = {
        { "o8-clean-1x.png",  makeCleanParams(),  0.4, 1 },
        { "o8-mid-1x.png",    mid,                2.8, 1 },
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

        // Pure-ASCII wagon invariant: zero halftone underlays or cell fills (>=45% exact #0d0d0d per cell at 2x)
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

        // Verify all 6 macro controls + 2 steppers visibly drive the wagon visualizer via rust::macros::deriveParams
        const auto changedFromCleanMacro = [&](auto mutate) {
            rust::macros::MacroInput in;
            mutate(in);
            return countDiff(baseG, engine.frame(deriveEffects(macroRaw(in)), 0.4));
        };
        CHECK(changedFromCleanMacro([](auto&) {}) == 0);
        CHECK(changedFromCleanMacro([](auto& m) { m.preamp = 24; }) > 20);
        CHECK(changedFromCleanMacro([](auto& m) { m.crushAmt = 75; }) > 100);
        CHECK(changedFromCleanMacro([](auto& m) { m.lossAmt = 70; }) > 100);
        CHECK(changedFromCleanMacro([](auto& m) { m.djFilter = -65; }) > 100);
        CHECK(changedFromCleanMacro([](auto& m) { m.djFilter = 65; }) > 100);
        CHECK(changedFromCleanMacro([](auto& m) { m.output = -12; }) > 500);
        CHECK(changedFromCleanMacro([](auto& m) { m.stereo = 2; }) > 500);
        const Grid repG = engine.frame(deriveEffects(macroRaw({ 0, 0, 0, 75, 0, 0, 100, 0 })), 0.4);
        const Grid smearG = engine.frame(deriveEffects(macroRaw({ 0, 0, 0, 75, 2, 0, 100, 0 })), 0.4);
        CHECK(countDiff(repG, smearG) > 50);
        std::cout << "ok   all 6 macro knobs + 2 steppers & legacy signals drive wagon visualizer\n";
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

    CHECK(e->getWidth() == 1120 && e->getHeight() == 704 && e->isResizable());
    CHECK(e->getConstrainer()->getFixedAspectRatio() == 1120.0 / 704.0);
    for (int pct : { 50, 150, 200, 100 })
    {
        e->setSize(1120 * pct / 100, 704 * pct / 100);
        CHECK(e->getWidth() == 1120 * pct / 100 && e->getHeight() == 704 * pct / 100 && p.editorWidth == e->getWidth());
        CHECK(e->createComponentSnapshot(e->getLocalBounds()).isValid());
        if (pct == 150)
        {
            juce::MemoryBlock saved;
            p.getStateInformation(saved);
            Proc restored;
            load(restored, saved);
            std::unique_ptr<juce::AudioProcessorEditor> reopened(restored.createEditor());
            CHECK(reopened->getLocalBounds() == e->getLocalBounds());
        }
    }

    // No A/B, randomize, play, join beta, Crumb viz switcher, or removed legacy bottom-deck controls
    for (auto* gone : { "A", "B", "randomize", "viz-", "viz", "viz+", "play", "beta", "verb", "gate", "autoGain",
                        "bits", "rate", "jitter", "dither", "approxDev", "imagesShift", "loss", "speed", "drop",
                        "lowCut", "highCut", "reso", "ear-", "ear+", "fill-", "fill+", "keep-", "keep+", "slope-", "slope+" })
        CHECK(find(*e, gone) == nullptr);

    const auto cellsOf = [&](const juce::String& id) {
        const auto r = find(*e, id)->getBoundsInParent();
        return juce::Rectangle<int>(r.getX() / 8, r.getY() / 16, r.getWidth() / 8, r.getHeight() / 16);
    };
    CHECK(cellsOf("prev") == juce::Rectangle<int>(55, 1, 3, 1));
    CHECK(cellsOf("preset") == juce::Rectangle<int>(58, 1, 24, 1));
    CHECK(cellsOf("next") == juce::Rectangle<int>(82, 1, 3, 1));

    // Symmetric 6-knob row (equal pitch 22, 14-cell width, 15-cell centres [15,37,59,81,103,125]) + 2 centred steppers
    const juce::StringArray knobIds { "preamp", "crushAmt", "lossAmt", "djFilter", "mix", "output" };
    for (int i = 0; i < knobIds.size(); ++i)
        CHECK(cellsOf(knobIds[i]) == juce::Rectangle<int>(15 + 22 * i - 7, 33, 14, 8));
    CHECK(cellsOf("stereo-") == juce::Rectangle<int>(9, 42, 3, 1));
    CHECK(cellsOf("stereo+") == juce::Rectangle<int>(18, 42, 3, 1));
    CHECK(cellsOf("lossStyle-") == juce::Rectangle<int>(53, 42, 3, 1));
    CHECK(cellsOf("lossStyle+") == juce::Rectangle<int>(62, 42, 3, 1));

    const juce::StringArray allControls {
        "prev", "preset", "next",
        "preamp", "crushAmt", "lossAmt", "djFilter", "mix", "output",
        "stereo-", "stereo+", "lossStyle-", "lossStyle+"
    };
    for (int i = 0; i < allControls.size(); ++i)
    {
        auto* c = find(*e, allControls[i]);
        CHECK(c != nullptr && c->isVisible() && c->getParentComponent()->getLocalBounds().contains(c->getBoundsInParent()));
        for (int j = i + 1; j < allControls.size(); ++j)
            CHECK(!c->getBoundsInParent().intersects(find(*e, allControls[j])->getBoundsInParent()));
    }
    CHECK(find(*e, "crushAmt")->getParentComponent()->getNumChildComponents() == allControls.size() + 1); // + presetMenu

    // Macro knob mechanics: crush, loss, bipolar DJ filter value formatting & text entry
    auto* crush = dynamic_cast<juce::Slider*>(find(*e, "crushAmt"));
    auto* loss = dynamic_cast<juce::Slider*>(find(*e, "lossAmt"));
    auto* filter = dynamic_cast<juce::Slider*>(find(*e, "djFilter"));
    crush->setValue(0.35, juce::sendNotificationSync);
    CHECK(std::abs(get(p, "crushAmt") - 35.0f) < 1e-5f && crush->getTextFromValue(0) == "35%");
    crush->setValue(crush->getDoubleClickReturnValue(), juce::sendNotificationSync);
    CHECK(get(p, "crushAmt") == 0.0f && crush->getTextFromValue(0) == "0%");

    loss->setValue(0.58, juce::sendNotificationSync);
    CHECK(std::abs(get(p, "lossAmt") - 58.0f) < 1e-5f && loss->getTextFromValue(0) == "58%");
    loss->setValue(loss->getDoubleClickReturnValue(), juce::sendNotificationSync);
    CHECK(get(p, "lossAmt") == 0.0f);

    filter->setValue(0.5, juce::sendNotificationSync);
    CHECK(get(p, "djFilter") == 0.0f && filter->getTextFromValue(0) == "off");
    filter->setValue(0.0, juce::sendNotificationSync);
    CHECK(get(p, "djFilter") == -100.0f && filter->getTextFromValue(0) == "lp 180 Hz");
    filter->setValue(1.0, juce::sendNotificationSync);
    CHECK(get(p, "djFilter") == 100.0f && filter->getTextFromValue(0) == "hp 7.0 kHz");
    filter->setValue(0.25, juce::sendNotificationSync);
    CHECK(filter->getTextFromValue(0) == "lp 1.8 kHz");
    filter->setValue(0.75, juce::sendNotificationSync);
    CHECK(filter->getTextFromValue(0) == "hp 406 Hz");
    filter->setValue(filter->getValueFromText("lp 180 Hz"), juce::sendNotificationSync);
    CHECK(std::abs(get(p, "djFilter") - (-100.0f)) < 0.2f);
    filter->setValue(filter->getValueFromText("off"), juce::sendNotificationSync);
    CHECK(get(p, "djFilter") == 0.0f);

    // Preset menu: opens with 41 factory presets + save, clicks load and close
    auto* menu = find(*e, "presetMenu");
    CHECK(menu != nullptr && !menu->isVisible());
    dynamic_cast<juce::Button*>(find(*e, "preset"))->onClick();
    CHECK(menu->isVisible() && menu->getNumChildComponents() == rust::numPresets + 1);
    dynamic_cast<juce::Button*>(find(*menu, "preset28"))->onClick();
    CHECK(!menu->isVisible() && p.preset == 28 && p.presetName() == "56k stream"
          && std::abs(get(p, "crushAmt") - 32.0f) < 1e-5f && std::abs(get(p, "lossAmt") - 58.0f) < 1e-5f
          && std::abs(get(p, "djFilter") - (-24.0f)) < 1e-5f);
    dynamic_cast<juce::Button*>(find(*e, "next"))->onClick();
    CHECK(p.preset == 29);
    dynamic_cast<juce::Button*>(find(*e, "prev"))->onClick();
    CHECK(p.preset == 28);

    // Selectors step and wrap (stereo: 3, lossStyle: 3)
    for (auto [id, count] : { std::pair { "stereo", 3 }, { "lossStyle", 3 } })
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

    // Header gap between preset stepper '>' (col 83) and corner hummingbird + "maxout.cc" (cols 125..136) — covering both the
    // former numeric output dB readout (cols 108..116) and former meter (cols 118..124) — stays pure
    // #0d0d0d at rest, across output gain changes, and under loud audio; hummingbird, "maxout.cc" and body output
    // knob readout stay drawn.
    {
        Proc mp;
        mp.scope.clock = testClock, testMs = 0;
        set(mp, cleanMacros), prepare(mp, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> me(mp.createEditor());
        auto& mt = dynamic_cast<juce::Timer&>(*me);
        mt.stopTimer();
        const juce::Rectangle<int> headerGapBox(84 * 8, 16, (125 - 84) * 8, 16);
        const auto allBg = [](const juce::Image& img) {
            for (int y = 0; y < img.getHeight(); ++y)
                for (int x = 0; x < img.getWidth(); ++x)
                    if (img.getPixelAt(x, y) != juce::Colour(0xff0d0d0d)) return false;
            return true;
        };
        mt.timerCallback();
        const auto restShot = me->createComponentSnapshot(headerGapBox);
        CHECK(allBg(restShot));
        CHECK(!allBg(me->createComponentSnapshot({ 3 * 8, 16, 6 * 8, 16 })));          // "Rust" title stays
        CHECK(!allBg(me->createComponentSnapshot({ 125 * 8, 16, 3 * 8, 16 })));        // hummingbird stays
        CHECK(!allBg(me->createComponentSnapshot({ 128 * 8, 16, 9 * 8, 16 })));        // "maxout.cc" stays
        CHECK(!allBg(me->createComponentSnapshot({ 118 * 8, 40 * 16, 14 * 8, 16 }))); // body output dB stays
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

    // Bypass visual: ~0.5 s calm ease to full grayscale (exact R==G==B across entire viz) + complete motion freeze,
    // bottom deck unaffected (remains colourful), and ~0.5 s calm ease restoring colour + motion on un-bypass.
    {
        const auto chromaStats = [](const juce::Image& img) {
            const juce::Image argb = img.convertedToFormat(juce::Image::ARGB);
            const juce::Image::BitmapData d(argb, juce::Image::BitmapData::readOnly);
            int maxChroma = 0;
            double sumChroma = 0.0;
            for (int y = 0; y < d.height; ++y)
                for (int x = 0; x < d.width; ++x)
                {
                    const auto px = d.getPixelColour(x, y);
                    const int r = (int) px.getRed(), g = (int) px.getGreen(), b = (int) px.getBlue();
                    const int ch = std::max({ std::abs(r - g), std::abs(g - b), std::abs(r - b) });
                    if (ch > maxChroma) maxChroma = ch;
                    sumChroma += (double) ch;
                }
            return std::pair<int, double> { maxChroma, sumChroma / (double) std::max(1, d.width * d.height) };
        };

        Proc bp;
        bp.scope.clock = testClock;
        testMs = 1000.0;
        bp.setCurrentProgram(28); // 56k stream (active wagon animation)
        prepare(bp, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> be(bp.createEditor());
        auto& bt = dynamic_cast<juce::Timer&>(*be);
        bt.stopTimer();
        const juce::Rectangle<int> vizRect(0, 32, rust::editorDesignWidth, rust::vizDesignHeight - 32);
        const juce::Rectangle<int> deckRect(0, rust::vizDesignHeight, rust::editorDesignWidth, rust::editorDesignHeight - rust::vizDesignHeight);
        const auto step = [&](int frames) {
            for (int k = 0; k < frames; ++k)
            {
                testMs += 1000.0 / 30.0;
                bt.timerCallback();
            }
        };

        // 1. Active: colourful and moving
        const auto active0 = be->createComponentSnapshot(vizRect);
        const auto [activeMaxCh, activeMeanCh] = chromaStats(active0);
        CHECK(activeMaxCh > 100 && activeMeanCh > 5.0);
        step(15); // 0.5 s active motion
        const auto active1 = be->createComponentSnapshot(vizRect);
        CHECK(pixels(active0) != pixels(active1)); // visibly moving when active

        // 2. Engage bypass: smooth mid-transition at ~0.25 s (7 frames = 233 ms)
        set(bp, "bypass", 1.0f);
        step(7);
        const auto midOffToOn = be->createComponentSnapshot(vizRect);
        const auto [midMaxCh, midMeanCh] = chromaStats(midOffToOn);
        CHECK(midMaxCh > 10 && midMeanCh > 0.5 && midMeanCh < activeMeanCh * 0.9); // smooth partial desaturation

        // 3. Finish 0.5 s transition (total 18 frames = 600 ms): pure grayscale + completely frozen
        step(11);
        const auto frozen1 = be->createComponentSnapshot(vizRect);
        const auto [frzMaxCh, frzMeanCh] = chromaStats(frozen1);
        CHECK(frzMaxCh == 0 && frzMeanCh == 0.0); // EVERY pixel in viz is exact R == G == B
        // Deck and header corner hummingbird stay colourful (not desaturated)
        const auto [deckMaxCh, deckMeanCh] = chromaStats(be->createComponentSnapshot(deckRect));
        CHECK(deckMaxCh > 100);
        CHECK(chromaStats(be->createComponentSnapshot({ 125 * 8, 16, 3 * 8, 16 })).first > 100);
        // Advance 2.0 full seconds (60 frames at 30 Hz): must be 100% pixel-identical (frozen)
        step(60);
        const auto frozen2 = be->createComponentSnapshot(vizRect);
        CHECK(pixels(frozen1) == pixels(frozen2));

        // 4. Un-bypass: smooth mid-transition at ~0.25 s, then full colour + motion restored by ~0.55 s
        set(bp, "bypass", 0.0f);
        step(7);
        const auto midOnToOff = be->createComponentSnapshot(vizRect);
        const auto [midBackMax, midBackMean] = chromaStats(midOnToOff);
        CHECK(midBackMax > 10 && midBackMean > 0.5 && midBackMean < activeMeanCh * 0.9);
        step(11); // total 600 ms
        const auto restored0 = be->createComponentSnapshot(vizRect);
        const auto [restMaxCh, restMeanCh] = chromaStats(restored0);
        CHECK(restMaxCh > 100 && restMeanCh > 5.0);
        step(15); // 0.5 s active motion again
        const auto restored1 = be->createComponentSnapshot(vizRect);
        CHECK(pixels(restored0) != pixels(restored1));

        // 5. Opening an already-bypassed editor starts immediately grayscale + frozen
        Proc bpInit;
        bpInit.scope.clock = testClock;
        testMs = 5000.0;
        bpInit.setCurrentProgram(28);
        set(bpInit, "bypass", 1.0f);
        prepare(bpInit, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> bi(bpInit.createEditor());
        auto& bit = dynamic_cast<juce::Timer&>(*bi);
        bit.stopTimer();
        const auto initFrz1 = bi->createComponentSnapshot(vizRect);
        CHECK(chromaStats(initFrz1).first == 0);
        for (int k = 0; k < 60; ++k) { testMs += 1000.0 / 30.0; bit.timerCallback(); }
        CHECK(pixels(initFrz1) == pixels(bi->createComponentSnapshot(vizRect)));
    }

    folder.deleteRecursively();
    std::cout << "ok   editor layout, resize, knobs, selectors, preset menu, header dB & meter absent, bypass grayscale+freeze\n";
}

// ================================ CLI: Native Editor Screenshots ================================
static int renderBypassShots(const juce::String& outDirPath, float scale)
{
    const juce::File dir = juce::File::getCurrentWorkingDirectory().getChildFile(outDirPath);
    dir.createDirectory();
    int bad = 0;

    // 1. Fresh init preset (17% crush, smear)
    {
        Proc p;
        prepare(p, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
        dynamic_cast<juce::Timer&>(*e).stopTimer();
        rust::PictureHold h { 0.4, {} };
        rust::holdPicture(*e, &h);
        const auto img = e->createComponentSnapshot(e->getLocalBounds(), true, scale);
        const auto out = dir.getChildFile("native-default.png");
        if (savePng(img, out) != 0) ++bad;
        else std::cout << "Saved " << out.getFullPathName() << " (" << img.getWidth() << "x" << img.getHeight() << ")\n";
    }

    // 2. Bypass off, bypass on frame1, bypass on frame2 (exact 2 s later), plus 30 fps transition frames
    {
        Proc p;
        p.scope.clock = testClock;
        testMs = 1000.0;
        p.setCurrentProgram(28); // 56k stream (active wagon animation)
        prepare(p, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
        auto& timer = dynamic_cast<juce::Timer&>(*e);
        timer.stopTimer();

        const auto snap = [&](const juce::File& out) {
            const auto img = e->createComponentSnapshot(e->getLocalBounds(), true, scale);
            if (savePng(img, out) != 0) ++bad;
            return img;
        };
        const auto stepTick = [&] {
            testMs += 1000.0 / 30.0;
            timer.timerCallback();
        };

        // Active frame (bypass off)
        for (int k = 0; k < 12; ++k) stepTick();
        const auto imgOff = snap(dir.getChildFile("native-bypass-off.png"));
        std::cout << "Saved " << dir.getChildFile("native-bypass-off.png").getFullPathName()
                  << " (" << imgOff.getWidth() << "x" << imgOff.getHeight() << ")\n";

        // Transition frames directory for native-bypass.gif
        const auto framesDir = dir.getChildFile("bypass-frames");
        framesDir.deleteRecursively();
        framesDir.createDirectory();
        int frameIdx = 0;
        const auto dumpFrame = [&] {
            char name[32];
            std::snprintf(name, sizeof(name), "f%03d.png", frameIdx++);
            snap(framesDir.getChildFile(name));
        };

        // 0.6 s active motion (18 frames at 30 fps)
        for (int k = 0; k < 18; ++k) { stepTick(); dumpFrame(); }

        // Engage bypass -> 0.5 s calm ease to grayscale + freeze (15 frames) + settle (3 frames)
        set(p, "bypass", 1.0f);
        for (int k = 0; k < 18; ++k) { stepTick(); dumpFrame(); }

        // Capture frame 1 (settled bypassed)
        const auto imgOn1 = snap(dir.getChildFile("native-bypass-on-frame1.png"));
        std::cout << "Saved " << dir.getChildFile("native-bypass-on-frame1.png").getFullPathName()
                  << " (" << imgOn1.getWidth() << "x" << imgOn1.getHeight() << ")\n";

        // Hold frozen for 2.0 full seconds (60 ticks = 2000 ms), dumping first 24 frames for GIF hold
        for (int k = 0; k < 60; ++k)
        {
            stepTick();
            if (k < 24) dumpFrame();
        }

        // Capture frame 2 (exact 2.0 s after frame 1; must be pixel-identical = frozen)
        const auto imgOn2 = snap(dir.getChildFile("native-bypass-on-frame2.png"));
        std::cout << "Saved " << dir.getChildFile("native-bypass-on-frame2.png").getFullPathName()
                  << " (" << imgOn2.getWidth() << "x" << imgOn2.getHeight() << ")\n";

        // Un-bypass -> 0.5 s calm ease back to full colour + motion + 0.6 s active run
        set(p, "bypass", 0.0f);
        for (int k = 0; k < 36; ++k) { stepTick(); dumpFrame(); }
        std::cout << "Saved " << frameIdx << " transition frames in " << framesDir.getFullPathName() << "\n";
    }
    return bad;
}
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

    snapState(cleanMacros,  "native-clean.png",  0.4, "clean");
    snapState(erodedMacros, "native-eroded.png", 6.2, "eroded");
    {
        Proc p;
        p.setCurrentProgram(28); // 56k stream (site default live preset)
        prepare(p, 48000, 512, 2);
        std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
        dynamic_cast<juce::Timer&>(*e).stopTimer();
        rust::PictureHold h { 0.4, {} };
        rust::holdPicture(*e, &h);
        const auto img = e->createComponentSnapshot(e->getLocalBounds(), true, scale);
        const auto out = dir.getChildFile("native-56k.png");
        if (savePng(img, out) != 0) ++bad;
        else std::cout << "Saved " << out.getFullPathName() << " (" << img.getWidth() << "x" << img.getHeight() << ")\n";
    }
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
    if (args.size() >= 2 && args[0] == "--bypass-shots")
        return renderBypassShots(args[1], args.size() >= 3 ? args[2].getFloatValue() : 1.0f);
    if (args.size() == 1 && args[0] == "--parity")
    {
        testWagonParity();
        return failures == 0 ? 0 : 1;
    }

    testIdentity();
    testMappingVectors();
    testDriveComp();
    testState();
    testDsp();
    testWagonParity();
    testEditor();

    std::cout << (failures == 0 ? "All Rust tests passed\n" : "Rust tests FAILED\n");
    return failures == 0 ? 0 : 1;
}

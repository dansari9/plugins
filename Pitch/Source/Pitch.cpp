#include "Pitch.h"
#include "core/PitchCore.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <sstream>

using namespace juce;

namespace
{
using namespace pitchplugin;

int parseIntText(const String& text, int lo, int hi)
{
    const String clean = text.replace(CharPointer_UTF8("\xe2\x88\x92"), "-")
                             .retainCharacters("+-.0123456789");
    if (clean.isEmpty())
        return 0;
    return jlimit(lo, hi, roundToInt(clean.getDoubleValue()));
}

AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    auto signedUnit = [](const char* unit) {
        return [u = String(unit)](int v, int) {
            if (v == 0) return String("0 ") + u;
            return (v > 0 ? "+" : "") + String(v) + " " + u;
        };
    };

    return {
        std::make_unique<AudioParameterInt>(
            ParameterID { ids[Pitch], 1 }, "Pitch", -24, 24, 0,
            AudioParameterIntAttributes()
                .withLabel("st")
                .withStringFromValueFunction(signedUnit("st"))
                .withValueFromStringFunction([](const String& t) { return parseIntText(t, -24, 24); })),
        std::make_unique<AudioParameterInt>(
            ParameterID { ids[Fine], 1 }, "Fine", -50, 50, 0,
            AudioParameterIntAttributes()
                .withLabel("c")
                .withStringFromValueFunction(signedUnit("c"))
                .withValueFromStringFunction([](const String& t) { return parseIntText(t, -50, 50); })),
        std::make_unique<AudioParameterInt>(
            ParameterID { ids[Formant], 1 }, "Formant", -24, 24, 0,
            AudioParameterIntAttributes()
                .withLabel("st")
                .withStringFromValueFunction(signedUnit("st"))
                .withValueFromStringFunction([](const String& t) { return parseIntText(t, -24, 24); })),
        std::make_unique<AudioParameterInt>(
            ParameterID { ids[Mix], 1 }, "Mix", 0, 100, 100,
            AudioParameterIntAttributes()
                .withLabel("%")
                .withStringFromValueFunction([](int v, int) { return String(v) + "%"; })
                .withValueFromStringFunction([](const String& t) { return parseIntText(t, 0, 100); })),
        std::make_unique<AudioParameterChoice>(
            ParameterID { ids[FMode], 1 }, "Formant Mode", StringArray { "follow", "free" }, 0),
        std::make_unique<AudioParameterChoice>(
            ParameterID { ids[Quality], 1 }, "Quality", StringArray { "ultra", "high", "medium", "low" }, 0),
    };
}

std::unique_ptr<XmlElement> decode(std::string_view x)
{
    return isFlatPitchXml(x) ? XmlDocument::parse(String::fromUTF8(x.data(), (int) x.size())) : nullptr;
}

std::optional<double> number(const String& t)
{
    std::istringstream in(t.toStdString());
    in.imbue(std::locale::classic());
    double v = 0;
    return in >> v && std::isfinite(v) && (in >> std::ws).eof()
               ? std::optional(jlimit(-1.0e6, 1.0e6, v))
               : std::nullopt;
}
} // namespace

struct PitchProcessor::Dsp
{
    pitchcore::PitchCore core;
    std::array<std::vector<float>, 2> bypassRing;
    int bypassSize = 0;
    int bypassWrite = 0;

    void prepareBypass(int maxLatency)
    {
        bypassSize = jmax(1, maxLatency + 1);
        for (auto& r : bypassRing)
            r.assign((size_t) bypassSize, 0.0f);
        bypassWrite = 0;
    }

    void resetBypass()
    {
        for (auto& r : bypassRing)
            std::fill(r.begin(), r.end(), 0.0f);
        bypassWrite = 0;
    }

    void reset()
    {
        core.reset();
        resetBypass();
    }

    void syncParams(const std::array<std::atomic<float>*, numParams>& raw)
    {
        const int pitchSt = jlimit(-24, 24, roundToInt(raw[Pitch]->load(std::memory_order_relaxed)));
        const float fineCents = jlimit(-50.0f, 50.0f, raw[Fine]->load(std::memory_order_relaxed));
        const float formantSt = jlimit(-24.0f, 24.0f, raw[Formant]->load(std::memory_order_relaxed));
        const float mix = jlimit(0.0f, 1.0f, raw[Mix]->load(std::memory_order_relaxed) * 0.01f);
        const auto fmode = roundToInt(raw[FMode]->load(std::memory_order_relaxed)) == 1
                               ? pitchcore::FormantMode::Free
                               : pitchcore::FormantMode::Follow;
        const auto quality = static_cast<pitchcore::Quality>(
            jlimit(0, 3, roundToInt(raw[Quality]->load(std::memory_order_relaxed))));

        core.setSemitones(pitchSt);
        core.setCents(fineCents);
        core.setFormantSemis(formantSt);
        core.setFormantMode(fmode);
        core.setMix(mix);
        core.setQuality(quality);
    }
};

PitchProcessor::PitchProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", AudioChannelSet::stereo())
                         .withOutput("Output", AudioChannelSet::stereo())),
      apvts(*this, nullptr, "PTCH", createParameterLayout()),
      dsp(std::make_unique<Dsp>())
{
    for (int i = 0; i < numParams; ++i)
    {
        raw[(size_t) i] = apvts.getRawParameterValue(ids[i]);
        apvts.addParameterListener(ids[i], this);
    }
    dsp->syncParams(raw);
}

PitchProcessor::~PitchProcessor()
{
    for (int i = 0; i < numParams; ++i)
        apvts.removeParameterListener(ids[i], this);
    cancelPendingUpdate();
}

int PitchProcessor::latencyForQuality(int qualityIndex) const
{
    return qualityLatency[(size_t) jlimit(0, 3, qualityIndex)].load(std::memory_order_relaxed);
}

void PitchProcessor::updateLatency()
{
    const int q = jlimit(0, 3, roundToInt(raw[Quality]->load(std::memory_order_relaxed)));
    if (const int lat = latencyForQuality(q); lat != getLatencySamples())
        setLatencySamples(lat);
}

void PitchProcessor::handleAsyncUpdate()
{
    updateLatency();
}

void PitchProcessor::parameterChanged(const String& paramID, float)
{
    if (paramID == ids[Quality])
    {
        const int q = jlimit(0, 3, roundToInt(raw[Quality]->load(std::memory_order_relaxed)));
        if (latencyForQuality(q) == getLatencySamples())
            return;
        if (auto* mm = MessageManager::getInstanceWithoutCreating(); mm == nullptr || mm->isThisTheMessageThread())
            updateLatency();
        else
            triggerAsyncUpdate();
        return;
    }

    if (suppressCustomMark.load(std::memory_order_relaxed) == 0)
        preset.store(-1, std::memory_order_relaxed);
}

bool PitchProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet();
    return in == l.getMainOutputChannelSet()
           && (in == AudioChannelSet::mono() || in == AudioChannelSet::stereo());
}

void PitchProcessor::prepareToPlay(double fs, int samplesPerBlock)
{
    const double cleanFs = (fs > 0.0 && fs < 1.0e7) ? fs : 48000.0;
    const int maxBlock = jmax(1, samplesPerBlock);
    sampleRate.store(cleanFs, std::memory_order_relaxed);

    auto& d = *dsp;
    d.core.prepare(cleanFs, maxBlock, 2);

    int maxLat = 0;
    for (int q = 0; q < 4; ++q)
    {
        d.core.setQuality(static_cast<pitchcore::Quality>(q));
        const int lat = jmax(0, d.core.latencySamples());
        qualityLatency[(size_t) q].store(lat, std::memory_order_relaxed);
        maxLat = jmax(maxLat, lat);
    }

    d.prepareBypass(maxLat);
    d.syncParams(raw);
    d.core.reset();
    updateLatency();
    resetPending.store(true, std::memory_order_release);
}

void PitchProcessor::processBlock(AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int channels = jmin(2, getTotalNumInputChannels(), getTotalNumOutputChannels(), buffer.getNumChannels());
    for (int c = channels; c < buffer.getNumChannels(); ++c)
        buffer.clear(c, 0, n);
    if (channels <= 0 || n <= 0)
        return;

    auto& d = *dsp;
    if (resetPending.exchange(false, std::memory_order_acquire))
        d.reset();

    d.syncParams(raw);

    float* io[2] = {
        buffer.getWritePointer(0),
        channels > 1 ? buffer.getWritePointer(1) : nullptr,
    };

    const int ringSize = d.bypassSize;
    const int writeStart = d.bypassWrite;
    for (int c = 0; c < channels; ++c)
    {
        float* x = io[c];
        auto& ring = d.bypassRing[(size_t) c];
        int w = writeStart;
        for (int i = 0; i < n; ++i)
        {
            const float s = std::isfinite(x[i]) ? jlimit(-1000.0f, 1000.0f, x[i]) : 0.0f;
            x[i] = s;
            if (ringSize > 0)
            {
                ring[(size_t) w] = s;
                if (++w == ringSize) w = 0;
            }
        }
    }
    if (ringSize > 0)
        d.bypassWrite = (writeStart + n) % ringSize;

    d.core.process(io, channels, n);

    float peak = 0.0f;
    for (int c = 0; c < channels; ++c)
    {
        float* x = io[c];
        for (int i = 0; i < n; ++i)
        {
            if (!std::isfinite(x[i]))
                x[i] = 0.0f;
            peak = jmax(peak, std::abs(x[i]));
        }
    }

    meter.blocks.fetch_add(1, std::memory_order_relaxed);
    meter.loudest(peak);
}

void PitchProcessor::processBlockBypassed(AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int channels = jmin(2, getTotalNumInputChannels(), getTotalNumOutputChannels(), buffer.getNumChannels());
    for (int c = channels; c < buffer.getNumChannels(); ++c)
        buffer.clear(c, 0, n);
    if (channels <= 0 || n <= 0)
        return;

    auto& d = *dsp;
    if (resetPending.exchange(false, std::memory_order_acquire))
        d.reset();

    const int q = jlimit(0, 3, roundToInt(raw[Quality]->load(std::memory_order_relaxed)));
    const int lat = jmin(latencyForQuality(q), jmax(0, d.bypassSize - 1));
    const int ringSize = d.bypassSize;

    if (lat > 0 && ringSize > lat)
    {
        const int writeStart = d.bypassWrite;
        for (int c = 0; c < channels; ++c)
        {
            float* x = buffer.getWritePointer(c);
            auto& ring = d.bypassRing[(size_t) c];
            int w = writeStart;
            for (int i = 0; i < n; ++i)
            {
                const float in = std::isfinite(x[i]) ? jlimit(-1000.0f, 1000.0f, x[i]) : 0.0f;
                int r = w - lat;
                if (r < 0) r += ringSize;
                ring[(size_t) w] = in;
                x[i] = ring[(size_t) r];
                if (++w == ringSize) w = 0;
            }
        }
        d.bypassWrite = (writeStart + n) % ringSize;
    }
    else
    {
        for (int c = 0; c < channels; ++c)
        {
            float* x = buffer.getWritePointer(c);
            for (int i = 0; i < n; ++i)
                if (!std::isfinite(x[i])) x[i] = 0.0f;
        }
    }

    meter.blocks.fetch_add(1, std::memory_order_relaxed);
}

struct PitchProcessor::Transaction
{
    PitchProcessor& p;
    const ScopedLock writer;
    const bool outer;
    explicit Transaction(PitchProcessor& owner) : p(owner), writer(p.txLock), outer(!p.busy)
    {
        p.suppressCustomMark.fetch_add(1, std::memory_order_relaxed);
        if (const ScopedLock sl(p.stateLock); outer)
            p.serialize(p.committed), p.busy = true;
    }
    ~Transaction()
    {
        {
            const ScopedLock sl(p.stateLock);
            p.busy = p.busy && !outer;
        }
        p.suppressCustomMark.fetch_sub(1, std::memory_order_relaxed);
    }
};

void PitchProcessor::getStateInformation(MemoryBlock& dest)
{
    const ScopedLock sl(stateLock);
    busy ? (void) (dest = committed) : serialize(dest);
}

void PitchProcessor::serialize(MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty("stateVersion", stateVersion, nullptr);
    state.setProperty("preset", preset.load(std::memory_order_relaxed), nullptr);
    if (const int ew = editorWidth.load(std::memory_order_relaxed); ew > 0)
        state.setProperty("editorWidth", ew, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, dest);
}

bool pitchplugin::isFlatPitchXml(std::string_view xml)
{
    if (xml.size() > 1 << 20 || !CharPointer_UTF8::isValidString(xml.data(), (int) xml.size()))
        return false;
    size_t pos = 0;
    auto skip = [&] { while (pos < xml.size() && std::string_view(" \t\r\n").find(xml[pos]) != std::string_view::npos) ++pos; };
    auto name = [&] {
        const size_t start = pos;
        auto first = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':'; };
        if (pos < xml.size() && first(xml[pos]))
            while (++pos < xml.size() && (first(xml[pos]) || (xml[pos] >= '0' && xml[pos] <= '9') || xml[pos] == '-' || xml[pos] == '.')) {}
        return xml.substr(start, pos - start);
    };
    std::string_view stack[2];
    int depth = 0;
    bool complete = false, declaration = false;
    skip();
    while (pos < xml.size() && !complete)
    {
        if (xml[pos++] != '<' || pos == xml.size()) return false;
        const bool decl = xml[pos] == '?', closing = xml[pos] == '/';
        pos += decl || closing ? 1 : 0;
        const auto tag = name();
        if (tag.empty() || (decl && (declaration || depth != 0 || tag != "xml"))) return false;
        if (closing)
        {
            skip();
            if (depth == 0 || stack[depth - 1] != tag || pos == xml.size() || xml[pos++] != '>') return false;
            complete = --depth == 0;
        }
        else
        {
            std::vector<std::string_view> keys;
            for (;;)
            {
                const auto before = pos;
                skip();
                if (pos == xml.size()) return false;
                if (xml[pos] == '/' || xml[pos] == '>' || (decl && xml[pos] == '?')) break;
                if (pos == before) return false;
                const auto key = name();
                if (key.empty() || std::find(keys.begin(), keys.end(), key) != keys.end()) return false;
                keys.push_back(key);
                skip();
                if (pos == xml.size() || xml[pos++] != '=') return false;
                skip();
                if (pos == xml.size() || (xml[pos] != '\'' && xml[pos] != '"')) return false;
                const char quote = xml[pos++];
                while (pos < xml.size() && xml[pos] != quote)
                {
                    const auto c = (unsigned char) xml[pos++];
                    if (c == '<' || (c < 32 && c != 9 && c != 10 && c != 13)) return false;
                    if (c != '&') continue;
                    const auto end = xml.find(';', pos);
                    if (end == std::string_view::npos) return false;
                    const auto ref = xml.substr(pos, end - pos);
                    if (ref != "amp" && ref != "lt" && ref != "gt" && ref != "quot" && ref != "apos")
                    {
                        if (ref.empty() || ref[0] != '#') return false;
                        const bool hex = ref.size() > 1 && ref[1] == 'x';
                        const auto digits = ref.substr(hex ? 2 : 1);
                        if (digits.empty() || digits.size() > 7
                            || digits.find_first_not_of(hex ? "0123456789abcdefABCDEF" : "0123456789") != std::string_view::npos)
                            return false;
                        const auto code = std::stoul(std::string(digits), nullptr, hex ? 16 : 10);
                        if (!(code == 9 || code == 10 || code == 13 || (code >= 32 && code <= 0xd7ff)
                              || (code >= 0xe000 && code <= 0xfffd) || (code >= 0x10000 && code <= 0x10ffff)))
                            return false;
                    }
                    pos = end + 1;
                }
                if (pos++ == xml.size()) return false;
            }
            const bool empty = xml[pos] == '/';
            if ((decl || empty) && xml[pos++] != (decl ? '?' : '/')) return false;
            if (pos == xml.size() || xml[pos++] != '>') return false;
            if (decl) declaration = true;
            else
            {
                if (depth == 2 || (depth == 0 && tag != "PTCH")) return false;
                stack[depth] = tag;
                depth += empty ? 0 : 1;
                complete = depth == 0;
            }
        }
        skip();
    }
    return complete && pos == xml.size();
}

void PitchProcessor::applyParams(const XmlElement& state)
{
    for (int i = 0; i < numParams; ++i)
    {
        auto* p = apvts.getParameter(ids[i]);
        const XmlElement* c = nullptr;
        for (auto* e : state.getChildWithTagNameIterator("PARAM"))
            if (c == nullptr && e->getStringAttribute("id") == ids[i])
                c = e;
        const auto v = number(c != nullptr ? c->getStringAttribute("value") : String());
        const float norm = v ? p->convertTo0to1(p->getNormalisableRange().snapToLegalValue((float) *v))
                             : p->getDefaultValue();
        p->setValueNotifyingHost(norm);
    }
}

void PitchProcessor::setStateInformation(const void* data, int size)
{
    const auto* bytes = static_cast<const char*>(data);
    if (bytes == nullptr || size < 8
        || ByteOrder::littleEndianInt(bytes) != 0x21324356
        || ByteOrder::littleEndianInt(bytes + 4) > (uint32) size - 8)
        return;
    const auto tree = decode({ bytes + 8, ByteOrder::littleEndianInt(bytes + 4) });
    if (tree == nullptr)
        return;

    const Transaction transaction(*this);
    applyParams(*tree);
    editorWidth.store((int) jlimit(0.0, 4096.0, number(tree->getStringAttribute("editorWidth")).value_or(0)),
                      std::memory_order_relaxed);
    preset.store((int) jlimit(-1.0, (double) (numPresets - 1), number(tree->getStringAttribute("preset")).value_or(-1)),
                 std::memory_order_relaxed);
}

// ================================ Factory presets (exact spec.json / tool-data.js) ================================
// Vector order: [pitch, fine, formant, mix, fmode (0=follow, 1=free)]. Quality is global.
constexpr pitchplugin::Preset pitchplugin::presets[numPresets] = {
    // subtle (0..3)
    { "init",         {   0,   0,   0, 100, 0 } },
    { "micro detune", {   0,   8,   0,  45, 0 } },
    { "vocal warmth", {   0,   3,  -2,  55, 0 } },
    { "bright sheen", {   0,   0,   3,  35, 0 } },
    // octaves & fifths (4..7)
    { "fifth up",     {   7,   0,   3, 100, 0 } },
    { "octave up",    {  12,   0,   0, 100, 0 } },
    { "octave down",  { -12,   0,  -2, 100, 0 } },
    { "sub layer",    { -12,   0,  -4,  50, 0 } },
    // voice (8..11)
    { "deep voice",   {  -4,   0,  -5, 100, 0 } },
    { "bright voice", {   3,   0,   4, 100, 0 } },
    { "baritone",     {  -5,  -4,  -6, 100, 0 } },
    { "chipmunk",     {  10,   0,   8, 100, 1 } },
    // fx (12..15)
    { "tape drop",    {  -7, -12,  -5, 100, 1 } },
    { "giant",        { -12,  -6, -10, 100, 1 } },
    { "helium",       {  15,   5,  12, 100, 1 } },
    { "two oct dn",   { -24,   0, -12,  85, 0 } },
};

const std::vector<pitchplugin::PresetGroup>& pitchplugin::presetGroups()
{
    static const std::vector<PresetGroup> groups {
        { "subtle",           { 0, 1, 2, 3 } },
        { "octaves & fifths", { 4, 5, 6, 7 } },
        { "voice",            { 8, 9, 10, 11 } },
        { "fx",               { 12, 13, 14, 15 } },
    };
    return groups;
}

void PitchProcessor::setCurrentProgram(int index)
{
    if (!isPositiveAndBelow(index, numPresets))
        return;

    const auto& v = presets[index].v;
    {
        const Transaction transaction(*this);
        for (int k = 0; k < numPresetParams; ++k)
        {
            auto* p = apvts.getParameter(ids[k]);
            const float norm = p->convertTo0to1((float) v[k]);
            if (std::abs(p->getValue() - norm) > 1e-7f)
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost(norm);
                p->endChangeGesture();
            }
        }
        preset.store(index, std::memory_order_relaxed);
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

const String PitchProcessor::getProgramName(int index)
{
    return isPositiveAndBelow(index, numPresets) ? String::fromUTF8(presets[index].name) : String();
}

String PitchProcessor::presetName() const
{
    const int idx = preset.load(std::memory_order_relaxed);
    return isPositiveAndBelow(idx, numPresets) ? String::fromUTF8(presets[idx].name) : String("custom");
}

void PitchProcessor::stepPreset(int delta)
{
    const int cur = preset.load(std::memory_order_relaxed);
    const int at = isPositiveAndBelow(cur, numPresets) ? cur : 0;
    setCurrentProgram((at + delta + numPresets) % numPresets);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PitchProcessor(); }

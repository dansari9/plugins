#include "Arsonist.h"
#include <optional>
#include <sstream>

using namespace juce;

namespace
{
AudioProcessorValueTreeState::ParameterLayout layout()
{
    // Every value snaps to its step of 0.1: save -> reload is then bit-exact (the snapped value converts back to itself).
    // version: 1 for 0.1.0's parameters, 2 for those 0.2.0 added, 3 for 0.3.0's type (an AU host orders parameters by it, so the old ones keep their places)
    auto num = [](int i, int version, const char* name, float lo, float hi, float def, const char* unit, std::function<String(float)> text) {
        const auto snap = [](float s, float e, float v) { return jlimit(s, e, std::round(v * 10) / 10 + 0.0f); };
        NormalisableRange<float> r(lo, hi, [=](float s, float e, float v) { return snap(s, e, s + (e - s) * v); }, [](float s, float e, float v) { return (v - s) / (e - s); }, snap);
        r.interval = 0.1f;
        const auto parse = [](const String& t) { return (float) t.replace(CharPointer_UTF8("\xe2\x88\x92"), "-").retainCharacters("+-.0123456789").getDoubleValue(); };
        return std::make_unique<AudioParameterFloat>(ParameterID { arsonist::ids[i], version }, name, r, def,
                                                     AudioParameterFloatAttributes().withLabel(unit).withStringFromValueFunction([text](float v, int) { return text(v); }).withValueFromStringFunction(parse));
    };
    auto percent = [](float v) { return String(roundToInt(v)) + "%"; };
    const auto& first = arsonist::presets[0].v; // the default sound is the first preset
    return { num(arsonist::Drive, 1, "Drive", 0, 100, first[0], "%", percent), num(arsonist::Tone, 1, "Tone", 0, 100, first[1], "%", percent),
             num(arsonist::Output, 1, "Output", -24, 12, first[2], "dB", [](float v) { return String(v > 0 ? "+" : "") + String(v, 1) + " dB"; }),
             num(arsonist::Feedback, 2, "Feedback", 0, 100, first[3], "%", percent), num(arsonist::Fuel, 2, "Fat", 0, 100, first[4], "%", percent),
             num(arsonist::Mix, 2, "Mix", 0, 100, first[5], "%", percent),
             std::make_unique<AudioParameterChoice>(ParameterID { arsonist::ids[arsonist::Type], 3 }, "Type", StringArray(arsonist::typeNames, arsonist::numTypes), (int) first[6]),
             num(arsonist::Trash, 4, "Trash", 0, 100, first[7], "%", percent) };
}

std::optional<double> number(const String& t) // the whole text is one finite number (C locale); else nothing
{
    std::istringstream in(t.toStdString());
    in.imbue(std::locale::classic());
    double v = 0;
    return in >> v && std::isfinite(v) && (in >> std::ws).eof() ? std::optional(jlimit(-1.0e6, 1.0e6, v)) : std::nullopt;
}
} // namespace

// The engine and the bypass path's delay line (the dry signal, as late as the engine's output).
struct ArsonistProcessor::Dsp
{
    arsonist::Engine engine;
    float dry[2][arsonist::latency] {};
    int at = 0;
    void reset()
    {
        engine.reset(), at = 0;
        for (auto& c : dry)
            std::fill(std::begin(c), std::end(c), 0.0f);
    }
};

ArsonistProcessor::ArsonistProcessor()
    : AudioProcessor(BusesProperties().withInput("Input", AudioChannelSet::stereo()).withOutput("Output", AudioChannelSet::stereo())),
      apvts(*this, nullptr, "ARSONIST", layout()), dsp(std::make_unique<Dsp>())
{
    for (int i = 0; i < arsonist::numParams; ++i)
        raw[i] = apvts.getRawParameterValue(arsonist::ids[i]);
    setLatencySamples(arsonist::latency); // the two resampling filters: constant, at every sample rate
}

ArsonistProcessor::~ArsonistProcessor() = default;

bool ArsonistProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet();
    return in == l.getMainOutputChannelSet() && (in == AudioChannelSet::mono() || in == AudioChannelSet::stereo());
}

void ArsonistProcessor::prepareToPlay(double fs, int)
{
    dsp->engine.prepare(fs);
    resetPending = true; // the first block starts the engine at the parameters it then sees, restored or not
    setLatencySamples(arsonist::latency);
}

void ArsonistProcessor::processBlock(AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    auto& d = *dsp;
    if (resetPending.exchange(false))
        d.reset();
    blocks.fetch_add(1, std::memory_order_relaxed), bypassed.store(false, std::memory_order_relaxed);
    const int n = buffer.getNumSamples(), channels = jmin(2, getMainBusNumInputChannels(), getMainBusNumOutputChannels());
    for (int c = channels; c < buffer.getNumChannels(); ++c)
        buffer.clear(c, 0, n);
    if (channels <= 0 || n <= 0)
        return;
    auto& e = d.engine;
    for (int i = 0; i < arsonist::numParams; ++i)
        e.p[i] = (double) raw[i]->load(std::memory_order_relaxed);
    for (int c = 0; c < channels; ++c) // the bypass path's memory: the last `latency` samples of the input
    {
        const auto* x = buffer.getReadPointer(c);
        for (int i = jmax(0, n - arsonist::latency); i < n; ++i)
            d.dry[c][(d.at + i) % arsonist::latency] = x[i];
    }
    d.at = (d.at + n) % arsonist::latency;
    e.feed.peak = 0, e.feed.flare = 0, e.feed.dropPeak = 0, e.feed.cracklePeak = 0;
    e.process(buffer.getArrayOfReadPointers(), buffer.getArrayOfWritePointers(), channels, n);
    feed.env.store((float) e.feed.env, std::memory_order_relaxed), feed.energy.store((float) e.feed.energy, std::memory_order_relaxed);
    feed.hit.store((float) e.feed.flare, std::memory_order_relaxed); // the block's sharpest onset
    feed.swell.store((float) e.feed.swell, std::memory_order_relaxed);
    feed.fbFreq.store((float) e.feed.fbFreq, std::memory_order_relaxed);
    feed.dropout.store((float) e.feed.dropPeak, std::memory_order_relaxed);
    feed.crackle.store((float) e.feed.cracklePeak, std::memory_order_relaxed);
    feed.sag.store((float) e.feed.sag, std::memory_order_relaxed);
    if (const auto peak = (float) e.feed.peak; peak > feed.peak.load(std::memory_order_relaxed))
        feed.peak.store(peak, std::memory_order_relaxed);
}

void ArsonistProcessor::processBlockBypassed(AudioBuffer<float>& buffer, MidiBuffer&)
{
    auto& d = *dsp;
    if (resetPending.exchange(false))
        d.reset();
    blocks.fetch_add(1, std::memory_order_relaxed), bypassed.store(true, std::memory_order_relaxed);
    const int n = buffer.getNumSamples(), channels = jmin(2, getMainBusNumInputChannels(), getMainBusNumOutputChannels());
    for (int c = channels; c < buffer.getNumChannels(); ++c)
        buffer.clear(c, 0, n);
    for (int c = 0; c < channels; ++c)
    {
        auto* x = buffer.getWritePointer(c);
        for (int i = 0; i < n; ++i)
            std::swap(x[i], d.dry[c][(d.at + i) % arsonist::latency]);
    }
    d.at = (d.at + n) % arsonist::latency;
    feed.env.store(0, std::memory_order_relaxed), feed.energy.store(0, std::memory_order_relaxed), feed.hit.store(0, std::memory_order_relaxed);
    feed.swell.store(0, std::memory_order_relaxed), feed.fbFreq.store(0, std::memory_order_relaxed);
    feed.dropout.store(0, std::memory_order_relaxed), feed.crackle.store(0, std::memory_order_relaxed), feed.sag.store(0, std::memory_order_relaxed);
}

// ================================ State, presets, A/B ================================
void ArsonistProcessor::getStateInformation(MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty("stateVersion", stateVersion, nullptr);
    {
        const ScopedLock sl(lock);
        state.setProperty("preset", preset.load(), nullptr);
        state.setProperty("ab", ab.load(), nullptr);
        for (int k = 0; k < 2; ++k)
            if (!slots[k].empty()) // "preset;drive,tone,output,feedback,fuel,mix,type", normalised, 9 significant digits: every float reads back exactly
            {
                std::ostringstream t;
                t.imbue(std::locale::classic()), t.precision(9), t << slotPreset[k] << ';';
                for (const float& v : slots[k])
                    t << v << (&v == &slots[k].back() ? "" : ",");
                state.setProperty(k == 0 ? "slotA" : "slotB", String(t.str()), nullptr);
            }
    }
    if (editorWidth > 0)
        state.setProperty("editorWidth", editorWidth.load(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, dest);
}

void ArsonistProcessor::applyParams(const XmlElement& state)
{
    for (int i = 0; i < arsonist::numParams; ++i)
    {
        auto* p = apvts.getParameter(arsonist::ids[i]);
        const XmlElement* e = nullptr; // the first PARAM with this id
        for (auto* c : state.getChildWithTagNameIterator("PARAM"))
            e = e == nullptr && c->getStringAttribute("id") == arsonist::ids[i] ? c : e;
        const auto v = number(e != nullptr ? e->getStringAttribute("value") : String());
        p->setValueNotifyingHost(v ? p->convertTo0to1(p->getNormalisableRange().snapToLegalValue((float) *v)) : p->getDefaultValue());
    }
}

// A newer stateVersion loads the parameters this version knows; each future bump gets an explicit migration. 0.1.0's
// (stateVersion 1) has neither feedback, fuel nor mix: the parameters take their defaults (0, 0, 100 %: 0.1.0's sound
// exactly) and so do its A/B slots, which held three values. 0.2.x's (stateVersion 2) has no type: it takes its default
// (soft: 0.2.1's sound exactly), in the parameters and in its slots of six. Malformed documents change nothing; JUCE's parser accepts a truncated one, so the text must also end with the root's closing tag.
void ArsonistProcessor::setStateInformation(const void* data, int size)
{
    const auto* bytes = static_cast<const char*>(data);
    if (bytes == nullptr || size < 8 || ByteOrder::littleEndianInt(bytes) != 0x21324356 || ByteOrder::littleEndianInt(bytes + 4) > (uint32) size - 8)
        return;
    const auto text = String::fromUTF8(bytes + 8, (int) ByteOrder::littleEndianInt(bytes + 4)).trimEnd();
    const auto tree = text.endsWith("</ARSONIST>") || (text.endsWith("/>") && !text.fromFirstOccurrenceOf("<ARSONIST", false, false).containsChar('<')) ? parseXML(text) : nullptr;
    if (tree == nullptr || !tree->hasTagName("ARSONIST"))
        return;
    applyParams(*tree);
    const ScopedLock sl(lock);
    for (int k = 0; k < 2; ++k) // a slot counts only with a preset and all eight normalised values, 0.3.x's seven, 0.2.x's six or 0.1.0's three
    {
        const auto t = StringArray::fromTokens(tree->getStringAttribute(k == 0 ? "slotA" : "slotB"), ";,", "");
        const int have = t.size() - 1;
        slots[k].clear();
        slotPreset[k] = (int) jlimit(0.0, arsonist::numPresets - 1.0, number(t[0]).value_or(0));
        for (int i = 1; i < t.size() && (have == arsonist::numParams || have == 7 || have == 6 || have == 3); ++i)
            if (const auto v = number(t[i]); v && *v >= 0 && *v <= 1)
                slots[k].push_back((float) *v);
        for (int i = have; i < arsonist::numParams && slots[k].size() == (size_t) i; ++i)
            slots[k].push_back(apvts.getParameter(arsonist::ids[i])->getDefaultValue());
        if (slots[k].size() != (size_t) arsonist::numParams)
            slots[k].clear();
    }
    ab = number(tree->getStringAttribute("ab")).value_or(0) > 0.5 ? 1 : 0;
    editorWidth = (int) jlimit(0.0, 4096.0, number(tree->getStringAttribute("editorWidth")).value_or(0));
    preset = (int) jlimit(0.0, arsonist::numPresets - 1.0, number(tree->getStringAttribute("preset")).value_or(0));
}

void ArsonistProcessor::setAll(const float* normalised)
{
    for (int k = 0; k < arsonist::numParams; ++k)
        if (auto* p = apvts.getParameter(arsonist::ids[k]); std::abs(p->getValue() - normalised[k]) > 1e-7f)
            p->beginChangeGesture(), p->setValueNotifyingHost(normalised[k]), p->endChangeGesture();
}

void ArsonistProcessor::setCurrentProgram(int index)
{
    if (!isPositiveAndBelow(index, arsonist::numPresets))
        return;
    float v[arsonist::numParams];
    for (int k = 0; k < arsonist::numParams; ++k)
        v[k] = apvts.getParameter(arsonist::ids[k])->convertTo0to1(arsonist::presets[index].v[k]);
    setAll(v), preset = index;
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

const String ArsonistProcessor::getProgramName(int index) { return isPositiveAndBelow(index, arsonist::numPresets) ? String::fromUTF8(arsonist::presets[index].name) : String(); }

String ArsonistProcessor::presetName() const { return String::fromUTF8(arsonist::presets[jlimit(0, arsonist::numPresets - 1, preset.load())].name); }

void ArsonistProcessor::stepPreset(int delta) { setCurrentProgram(((jmax(0, preset.load()) + delta) % arsonist::numPresets + arsonist::numPresets) % arsonist::numPresets); }

int ArsonistProcessor::type() const { return jlimit(0, arsonist::numTypes - 1, roundToInt(raw[arsonist::Type]->load(std::memory_order_relaxed))); }

void ArsonistProcessor::setType(int index)
{
    auto* p = apvts.getParameter(arsonist::ids[arsonist::Type]);
    if (const float v = p->convertTo0to1((float) jlimit(0, arsonist::numTypes - 1, index)); std::abs(p->getValue() - v) > 1e-7f)
        p->beginChangeGesture(), p->setValueNotifyingHost(v), p->endChangeGesture();
}

void ArsonistProcessor::stepType(int delta) { setType(((type() + delta) % arsonist::numTypes + arsonist::numTypes) % arsonist::numTypes); }

void ArsonistProcessor::selectAb(int slot)
{
    std::vector<float> to;
    int toPreset = 0;
    {
        const ScopedLock sl(lock);
        const int from = ab;
        if (slot == from || !isPositiveAndBelow(slot, 2))
            return;
        slots[from].resize(arsonist::numParams);
        for (int k = 0; k < arsonist::numParams; ++k)
            slots[from][(size_t) k] = apvts.getParameter(arsonist::ids[k])->getValue();
        slotPreset[from] = preset;
        to = slots[slot], toPreset = slotPreset[slot], ab = slot;
    }
    if (!to.empty()) // never visited: it starts as a copy of the other slot
        setAll(to.data()), preset = toPreset;
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ArsonistProcessor(); }

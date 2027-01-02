#include "Mince.h"
#include "Transaction.h"

using namespace juce;

// FROZEN: a project finds its parameters by these.
const std::array<const char*, MinceProcessor::numParams> MinceProcessor::ids { "mix", "swing", "rate", "pattern", "repeat", "reverse", "stop", "half", "gate", "duck", "filter", "crush", "echo", "verb", "bypass", "ring", "phaser", "mod" };

namespace
{
AudioProcessorValueTreeState::ParameterLayout layout()
{
    AudioProcessorValueTreeState::ParameterLayout all;
    const auto whole = [&](int p, const char* name, float low, float high, float start, const char* label) {
        all.add(std::make_unique<AudioParameterFloat>(ParameterID(MinceProcessor::ids[static_cast<std::size_t>(p)], 1), name, NormalisableRange<float>(low, high, 1.0f), start,
            AudioParameterFloatAttributes().withLabel(label).withStringFromValueFunction([](float v, int) { return String(roundToInt(v)); }).withValueFromStringFunction([](const String& t) { return t.getFloatValue(); })));
    };
    whole(MinceProcessor::Mix, "Mix", 0, 100, 100, "%"), whole(MinceProcessor::Swing, "Swing", 50, 75, 50, "%");
    all.add(std::make_unique<AudioParameterChoice>(ParameterID(MinceProcessor::ids[MinceProcessor::Rate], 1), "Step", StringArray(mince::rates, mince::numRates), 1));
    all.add(std::make_unique<AudioParameterChoice>(ParameterID(MinceProcessor::ids[MinceProcessor::PatternParam], 1), "Pattern", StringArray { "A", "B", "C", "D", "E", "F", "G", "H" }, 0));
    for (int p = MinceProcessor::FirstLane; p < MinceProcessor::numParams; ++p) // the lanes' switches, and among them the bypass
    {
        const String id = MinceProcessor::ids[static_cast<std::size_t>(p)];
        all.add(std::make_unique<AudioParameterBool>(ParameterID(id, 1), id.substring(0, 1).toUpperCase() + id.substring(1), p != MinceProcessor::Bypass));
    }
    return all;
}
constexpr float audible = 1.0e-4f; // -80 dB
}

MinceProcessor::MinceProcessor()
    : AudioProcessor(BusesProperties().withInput("Input", AudioChannelSet::stereo(), true).withOutput("Output", AudioChannelSet::stereo(), true)), apvts(*this, nullptr, "MINCE", layout())
{
    for (std::size_t i = 0; i < ids.size(); ++i) parameters[i] = apvts.getParameter(ids[i]), raw[i] = apvts.getRawParameterValue(ids[i]);
    setCurrentProgram(0); // its step, swing and mix are the parameters' own starts
}

// ================================ The document ================================
unsigned MinceProcessor::lanesOn() const
{
    unsigned on = 0;
    for (int l = 0; l < mince::numLanes; ++l) on |= value(switchOf(l)) != 0 ? 1u << l : 0u;
    return on;
}
void MinceProcessor::set(int p, int v)
{
    auto* const to = parameters[static_cast<std::size_t>(p)];
    if (const float n = to->convertTo0to1(static_cast<float>(v)); !exactlyEqual(n, to->getValue())) to->beginChangeGesture(), to->setValueNotifyingHost(n), to->endChangeGesture();
}
void MinceProcessor::send() { outbox.back() = score, outbox.publish(); }
mince::Bank MinceProcessor::patterns() const
{
    const ScopedLock lock(stateLock);
    return score.patterns;
}
std::int32_t MinceProcessor::seed() const
{
    const ScopedLock lock(stateLock);
    return score.seed;
}
void MinceProcessor::write(const mince::Bank& bank)
{
    const ScopedLock lock(stateLock);
    score.patterns = bank, send();
}
MinceProcessor::Shot MinceProcessor::shotOf(int index)
{
    const auto& p = mince::presets()[static_cast<std::size_t>(index)];
    Shot s;
    s.patterns = mince::bankOf(p), s.rate = p.rate, s.swing = p.swing, s.mix = p.mix, s.preset = index;
    return s;
}
void MinceProcessor::recall(const Shot& s)
{
    const Transaction transaction(*this);
    set(Rate, s.rate), set(Swing, s.swing), set(Mix, s.mix), set(PatternParam, s.pattern);
    for (int l = 0; l < mince::numLanes; ++l) set(switchOf(l), static_cast<int>(s.on >> l & 1));
    const ScopedLock lock(stateLock);
    preset = s.preset, score.patterns = s.patterns, ++score.jumps, send(), ++revisions;
}
void MinceProcessor::setCurrentProgram(int index)
{
    if (!isPositiveAndBelow(index, getNumPrograms())) return;
    recall(shotOf(index));
    updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
}
const String MinceProcessor::getProgramName(int index) { return isPositiveAndBelow(index, getNumPrograms()) ? String(mince::presets()[static_cast<std::size_t>(index)].name) : String(); }

// ================================ The sound ================================
bool MinceProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    return (in == AudioChannelSet::mono() || in == AudioChannelSet::stereo()) && (out == in || out == AudioChannelSet::stereo());
}
void MinceProcessor::prepareToPlay(double rate, int)
{
    const double fs = std::isfinite(rate) ? jlimit(8000.0, 768000.0, rate) : 48000;
    if (engine == nullptr || !exactlyEqual(engine->fs, fs)) engine = std::make_unique<mince::Engine>(fs), capture.prepare(fs), columns.seen = 0, held.fill(0);
    bypassStep = 1 / (0.02 * fs), unsent = true;
    restart = true;
    setLatencySamples(0);
}

// Is there anything to watch? While the host plays, yes. When it stops, whatever still rings into the track is let go by, for a
// second and a half at most; after that, sound that comes in counts, until it has been gone for a second.
bool MinceProcessor::listen(bool playing, float peak, int count)
{
    const double time = count / engine->fs;
    const bool loud = peak > audible;
    sinceSound = loud ? 0 : sinceSound + time;
    if (playing) awake = 0, settling = 1.5, hush = 0;
    else if (settling > 0)
    {
        hush = loud ? 0 : hush + time, settling -= time;
        if (hush >= 0.1) settling = 0;
    }
    else awake = loud ? 1 : awake - time;
    return playing || awake > 0;
}

void MinceProcessor::process(AudioBuffer<float>& audio, bool hostBypass)
{
    const ScopedNoDenormals noDenormals;
    const int count = audio.getNumSamples(), ins = jmin(2, getTotalNumInputChannels(), audio.getNumChannels()), outs = jmin(2, getTotalNumOutputChannels(), audio.getNumChannels());
    for (int c = outs; c < audio.getNumChannels(); ++c) audio.clear(c, 0, count);
    if (engine == nullptr || ins == 0 || outs == 0 || count == 0) return;
    auto& e = *engine;

    // The host's place. A tempo or a position that is no number counts as none; stopped, the engine runs on at the host's tempo.
    double bpm = 120, ppq = 0, loopStart = 0, loopEnd = 0;
    bool playing = false;
    if (auto* head = getPlayHead())
        if (const auto at = head->getPosition())
        {
            if (const auto b = at->getBpm(); b && std::isfinite(*b) && *b > 0) bpm = jlimit(20.0, 999.0, *b);
            if (const auto q = at->getPpqPosition(); q && std::isfinite(*q) && std::abs(*q) < 1.0e8 && at->getIsPlaying()) playing = true, ppq = *q;
            if (const auto l = at->getLoopPoints(); l && at->getIsLooping() && std::isfinite(l->ppqStart) && std::isfinite(l->ppqEnd) && l->ppqEnd - l->ppqStart >= 1 / 16.0) loopStart = l->ppqStart, loopEnd = l->ppqEnd;
        }

    // What the window and the host ask for.
    const int rate = value(Rate), pattern = value(PatternParam);
    const double swing = value(Swing), mix = raw[Mix]->load(std::memory_order_relaxed) / 100.0;
    const bool bypass = hostBypass || value(Bypass) != 0;
    if (restart.exchange(false, std::memory_order_acq_rel)) e.reset(), bypassed = bypass ? 1 : 0, columns.seen = e.closed, awake = 0;
    const bool sent = outbox.fetch(), first = std::exchange(unsent, false);
    if (sent || first)
    {
        const auto& s = outbox.front();
        e.setState(s.patterns, rate, swing, mix, lanesOn(), s.seed);
        if (std::exchange(jumps, s.jumps) != s.jumps || first) asked = pattern, e.setPattern(pattern, true);
    }
    else e.setControls(rate, swing, mix, lanesOn());
    if (std::exchange(asked, pattern) != pattern) e.setPattern(pattern, !wasActive);
    for (std::size_t l = 0; l < held.size(); ++l)
    {
        const auto now = holds[l].load(std::memory_order_relaxed);
        if (now == held[l]) continue;
        auto& t = e.tracks[l];
        if (now == 0 && t.now.on && t.now.held) // let go: the steps it was on, from where the engine had placed it
            takes.push({ static_cast<int>(l), mince::unpacked(held[l]), e.stepsAt(e.held[l]), e.stepsAt(e.pos) });
        const auto v = mince::unpacked(now);
        e.setHold(static_cast<int>(l), now != 0 ? &v : nullptr);
        held[l] = now;
    }

    float peak = 0;
    for (int c = 0; c < ins; ++c) peak = jmax(peak, audio.getMagnitude(c, 0, count));
    const bool active = listen(playing, std::isfinite(peak) ? peak : 1.0f, count);
    if (!active && wasActive && e.queued >= 0) e.setPattern(e.queued, true); // no bar line is coming
    wasActive = active;
    const bool filed = playing || (active && sinceSound < 0.03); // stopped, silence does not wipe what was heard

    const double per = bpm / (60 * e.fs), now = clockMs();
    const bool loops = playing && loopEnd > loopStart && ppq < loopEnd - mince::edge * per;
    double q = ppq, from = playing ? ppq : e.pos, fromMs = now;
    for (int done = 0; done < count;)
    {
        int m = jmin(chunk, count - done);
        if (loops) // the host's loop may come round inside this buffer
        {
            if (q >= loopEnd - mince::edge * per) q = from = loopStart + (q - loopEnd), fromMs = now + 1000 * done / e.fs;
            m = static_cast<int>(jmin(static_cast<double>(m), std::ceil((loopEnd - q) / per - mince::edge)));
        }
        const float* sources[2] { audio.getReadPointer(0, done), audio.getReadPointer(ins - 1, done) };
        for (int i = 0; i < m; ++i)
        {
            const auto clean = [i](const float* s) { return std::isfinite(s[i]) ? jlimit(-1000.0f, 1000.0f, s[i]) : 0.0f; };
            const auto k = static_cast<std::size_t>(i);
            inL[k] = clean(sources[0]), inR[k] = clean(sources[1]);
        }
        if (filed) capture.write(inL.data(), inR.data(), m, playing ? q : e.pos, per);
        e.process(inL.data(), inR.data(), outL.data(), outR.data(), m, { bpm, q, playing });
        float *a = audio.getWritePointer(0, done), *b = audio.getWritePointer(outs - 1, done);
        for (int i = 0; i < m; ++i)
        {
            const auto k = static_cast<std::size_t>(i);
            bypassed = bypass ? jmin(1.0, bypassed + bypassStep) : jmax(0.0, bypassed - bypassStep);
            const auto w = static_cast<float>(bypassed);
            const float x = bypassed >= 1 ? inL[k] : outL[k] + w * (inL[k] - outL[k]), y = bypassed >= 1 ? inR[k] : outR[k] + w * (inR[k] - outR[k]);
            if (outs == 2) a[i] = x, b[i] = y;
            else a[i] = 0.5f * (x + y); // mono: both sides are the same but for the verb
        }
        columns.take(e);
        q += m * per, done += m;
    }

    auto& f = frames.back();
    f.ms = fromMs, f.ppq = from, f.end = e.pos, f.bpm = bpm, f.fs = e.fs, f.block = 1000 * count / e.fs, f.loop = e.loop, f.pattern = e.playing, f.active = active;
    for (std::size_t l = 0; l < f.held.size(); ++l) f.held[l] = e.tracks[l].hold.on && e.tracks[l].now.held ? e.stepsAt(e.held[l]) : mince::nowhere;
    frames.publish();
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MinceProcessor(); }

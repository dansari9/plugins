// Tests/tools/script.mjs, number for number: what the browser's engine and the plug-in's are both put through.
#pragma once
#include "../Source/Face.h"
#include "../Source/Presets.h"

namespace script
{
constexpr int window = 2048, seconds = 4;

struct Rand
{
    std::uint32_t s;
    std::uint32_t next() { return s = s * 1664525u + 1013904223u; }
    double unit() { return next() / 4294967296.0; }
    int below(int n) { return static_cast<int>(std::floor(unit() * n)); }
};
struct Sound // hits of noise over a saw, from nothing but sums and products
{
    Rand r;
    int hit, i = 0;
    double step, env = 0, phase = 0, was = 0;
    float L = 0, R = 0;
    Sound(std::uint32_t seed, double fs) : r { seed }, hit(static_cast<int>(std::floor(fs / 8))), step(110 / fs) {}
    void next()
    {
        env = i++ % hit == 0 ? 1 : env * 0.9995, phase += step;
        if (phase >= 1) phase -= 1;
        const double noise = 2 * r.unit() - 1, saw = 2 * phase - 1;
        L = static_cast<float>(0.6 * env * noise + 0.3 * saw), R = static_cast<float>(0.6 * env * was - 0.2 * saw), was = noise;
    }
};
struct Tally
{
    Rand r { 99 };
    std::vector<double> out;
    double sum = 0;
    int n = 0;
    void add(double v) { sum += v * (r.next() / 4294967296.0 - 0.5); }
    void tick()
    {
        if (++n == window) end();
    }
    void end() { out.push_back(sum), sum = 0, n = 0; }
};
inline void render(mince::Engine& engine, Sound& sound, Tally& tally, int count, const mince::Host& host)
{
    static double L[1024], R[1024], O[1024], P[1024];
    for (int i = 0; i < count; ++i) sound.next(), L[i] = static_cast<double>(sound.L), R[i] = static_cast<double>(sound.R);
    engine.process(L, R, O, P, count, host);
    for (int i = 0; i < count; ++i) tally.add(O[i]), tally.add(P[i]), tally.tick();
}
inline std::vector<double> finish(mince::Engine& engine, Tally& tally)
{
    if (tally.n != 0) tally.end();
    for (const float v : engine.pic) tally.add(static_cast<double>(v));
    tally.end();
    return tally.out;
}

inline std::vector<double> presetRun(const mince::Preset& preset, int p)
{
    const double fs = 48000, bpm = 118 + 2 * p;
    mince::Engine e(fs);
    Sound sound(5, fs);
    Tally tally;
    e.setState(bankOf(preset), preset.rate, preset.swing, preset.mix / 100.0, 1023, 1), e.setPattern(p, true);
    for (int n = 0; n < seconds * 48000; n += 480) render(e, sound, tally, 480, { bpm, n / fs * bpm / 60, true });
    return finish(e, tally);
}
inline std::vector<double> abuse(int c)
{
    using namespace mince;
    Rand r { static_cast<std::uint32_t>(1000 + c) };
    constexpr double rates[] { 44100, 48000, 96000 };
    const double fs = rates[c % 3];
    Engine e(fs);
    Sound sound(static_cast<std::uint32_t>(c), fs);
    Tally tally;
    const auto values = [&](int l) {
        Values v {};
        const auto& knobs = lanes()[static_cast<std::size_t>(l)].knobs;
        for (std::size_t i = 0; i < knobs.size(); ++i)
            v[i] = static_cast<std::int8_t>(i == knobs.size() - 1 ? (r.below(3) != 0 ? 100 : r.below(101)) : knobs[i].min + r.below(knobs[i].max - knobs[i].min + 1));
        return v;
    };
    Bank bank {};
    for (std::size_t p = 0; p < 2; ++p)
        for (int l = 0; l < numLanes; ++l)
            for (int at = r.below(6); at < 16;)
            {
                const int len = std::min(16 - at, 1 + r.below(6));
                auto b = block(l, at, len);
                b.v = values(l), bank[p].push(b);
                at += len + r.below(6);
            }
    double bpm = 70 + r.below(110);
    int rate = r.below(3), swing = 50 + r.below(26);
    double mix = c % 4 == 3 ? 0.5 : 1, ppq = 0;
    bool playing = true;
    unsigned on = 1023;
    const int seed = r.below(1000);
    const auto send = [&] { e.setState(bank, rate, swing, mix, on, seed); };
    send();
    for (int n = 0; n < seconds * fs;)
    {
        const int count = 1 + r.below(700);
        if (r.below(60) == 0) ppq = r.below(64) / 4.0 - 4;
        if (r.below(80) == 0) playing = !playing;
        if (r.below(40) == 0)
        {
            auto& p = bank[static_cast<std::size_t>(r.below(2))];
            auto& b = p[r.below(p.count)];
            b.v = values(b.l), send();
        }
        if (r.below(50) == 0)
        {
            const int l = r.below(numLanes);
            if (r.below(3) != 0)
            {
                const auto v = values(l);
                e.setHold(l, &v);
            }
            else
                for (int k = 0; k < numLanes; ++k) e.setHold(k, nullptr);
        }
        if (r.below(90) == 0)
        {
            const int p = r.below(2);
            e.setPattern(p, r.below(2) == 0);
        }
        if (r.below(70) == 0) bpm = 60 + r.below(140);
        if (r.below(100) == 0) swing = 50 + r.below(26), rate = r.below(3), send();
        if (r.below(60) == 0) on ^= 1u << r.below(numLanes), send();
        if (r.below(120) == 0) mix = r.below(5) / 4.0, send();
        if (r.below(200) == 0) e.reset();
        render(e, sound, tally, count, { bpm, ppq, playing });
        n += count, ppq += count * bpm / (60 * fs);
    }
    return finish(e, tally);
}

// A screen: a preset or a pattern of random blocks, with everything else on it random too.
inline mince::face::State screen(int c)
{
    using namespace mince;
    Rand r { static_cast<std::uint32_t>(5000 + c) };
    const auto flag = [&](int n) { return r.below(n) == 0; };
    const auto values = [&](int l) {
        Values v {};
        const auto& knobs = lanes()[static_cast<std::size_t>(l)].knobs;
        for (std::size_t i = 0; i < knobs.size(); ++i) v[i] = static_cast<std::int8_t>(knobs[i].min + r.below(knobs[i].max - knobs[i].min + 1));
        return v;
    };
    face::State s;
    const auto& preset = presets()[static_cast<std::size_t>(c) % presets().size()];
    s.patterns = bankOf(preset);
    if (c % 3 == 2)
    {
        s.patterns[0] = {};
        for (int l = 0; l < numLanes; ++l)
            for (int at = r.below(6); at < 16;)
            {
                const int len = std::min(16 - at, 1 + r.below(6));
                auto b = block(l, at, len);
                b.v = values(l), s.patterns[0].push(b);
                at += len + r.below(6);
            }
    }
    s.playing = flag(4) ? r.below(8) : 0;
    const auto& list = s.blocks();
    for (int l = 0; l < numLanes; ++l) s.brush[static_cast<std::size_t>(l)] = values(l);
    s.now = flag(4) ? -1 : r.unit(), s.queued = flag(3) ? r.below(8) : -1, s.rate = r.below(3), s.swing = 50 + r.below(26), s.mix = r.below(101), s.on = 0;
    for (int l = 0; l < numLanes; ++l) s.on |= flag(6) ? 0u : 1u << l;
    s.seed = r.below(1000), s.preset = preset.name, s.lane = r.below(numLanes), s.sel = list.count > 0 && flag(2) ? r.below(list.count) : -1;
    s.over = list.count > 0 && flag(3) ? r.below(list.count) : -1, s.canUndo = flag(2), s.bar = r.below(50), s.loop = r.below(4);
    if (s.sel >= 0) s.lane = list[s.sel].l;
    if (flag(3))
    {
        const int l = r.below(numLanes);
        s.ghosted = true, s.ghost = block(l, r.below(16), 1), s.ghost.v = s.brush[static_cast<std::size_t>(l)];
    }
    for (int l = 0; l < numLanes; ++l) s.holds |= flag(6) ? 1u << l : 0u;
    for (auto& since : s.since) since = flag(3) ? face::notHeld : flag(3) ? 0 : 16 * r.unit() * std::max(0.0, s.now);
    std::vector<std::string> ids { "prev", "next", "swing", "mix", "roll", "clear", "undo", "pattern-", "pattern+", "rate-", "rate+" };
    ids.push_back("knob" + std::to_string(r.below(4))), ids.push_back("lane" + std::to_string(r.below(numLanes)));
    for (auto& id : s.hot) id = ids[static_cast<std::size_t>(r.below(static_cast<int>(ids.size())))];
    for (auto* p : { &s.heard, &s.guess })
        for (auto& to : *p)
        {
            const double v = r.unit();
            to = flag(5) ? 0.0f : static_cast<float>(v * v * v);
        }
    for (auto& old : s.stale) old = flag(3) ? 1 : 0;
    s.gain = 0.8 + r.unit(), s.turning = flag(2);
    if (c == 47) // a stop that is dragged says its time, not its way
    {
        const auto& p = s.patterns[static_cast<std::size_t>(s.playing)];
        for (s.sel = 0; s.sel < p.count - 1 && (p[s.sel].l != Stop || p[s.sel].v[3] == 0); ++s.sel) {}
        s.lane = Stop, s.turning = true;
    }
    return s;
}
struct Hash // FNV-1a 32 over little-endian words, or over text
{
    std::uint32_t h = 0x811c9dc5;
    void byte(unsigned b) { h = (h ^ (b & 255)) * 0x01000193u; }
    void word(std::uint32_t w)
    {
        for (int i = 0; i < 4; ++i) byte(w >> (8 * i));
    }
    void text(const std::string& s)
    {
        for (const char c : s) byte(static_cast<unsigned char>(c));
        byte(0);
    }
};
inline std::uint32_t lineHash(const mince::face::Sheet& g, int j)
{
    Hash h;
    for (int i = 0; i < mince::face::fineColumns; ++i)
    {
        const auto n = static_cast<std::size_t>(j * mince::face::fineColumns + i);
        const bool seen = g.code[n] != ' ';
        h.word(static_cast<std::uint32_t>(g.code[n])), h.word(seen ? g.ink[n] : 0u);
    }
    return h.h;
}
inline std::uint32_t wordsHash(const mince::face::Sheet& g)
{
    Hash h;
    const auto near = [](double x) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(mince::nearest(x * 1024))); };
    for (const auto& w : g.words)
        for (const auto v : { near(w.x), near(w.y), static_cast<std::uint32_t>(w.c), w.ink, w.bold ? 1u : 0u, near(w.size) }) h.word(v);
    return h.h;
}
inline std::uint32_t dialsHash(const mince::face::Sheet& g)
{
    Hash h;
    for (const auto& d : g.dials)
        h.text(d.id), mince::face::bigKnob([&](int dx, int dy, mince::face::Ink ink, int radius) { for (const auto v : { static_cast<std::uint32_t>(dx), static_cast<std::uint32_t>(dy), ink, static_cast<std::uint32_t>(radius) }) h.word(v); }, d, mince::face::accent);
    return h.h;
}
} // namespace script

// mince: the engine. Thirteen effects one after another, each with its own lane of blocks on sixteen steps, played over the
// host's beat. No latency: it can only play what it has already heard, so a repeat's first slice is the live sound, and a
// reverse plays the sound that came just before it.
//
// A line-for-line port of the site's public/dsp/mince-core.js, with no JUCE in it. Change that file first, then this one, then
// regenerate Tests/EngineGolden.h (Tests/tools/golden.mjs), which holds the site's own output. Nothing is allocated while it
// runs, and nothing is random but a hash. Lengths are counted in units of a 1/64 note. The four effects that move time are pure
// functions of the clock (where the block began, how it is cut), so a block that is edited, jumped into or painted under the
// playhead is picked up mid-way as if it had been playing all along.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>
#if defined(__GNUC__) // clang too: the comparisons with == are meant to be exact, as the site's are
 #pragma GCC diagnostic push
 #pragma GCC diagnostic ignored "-Wfloat-equal"
#endif

namespace mince
{
constexpr int steps = 16, unitsInStep[] { 8, 4, 2 }, numRates = 3;
constexpr const char* rates[] { "1/8", "1/16", "1/32" };
constexpr int cols = 14, wide = steps * cols; // the pictures: columns in a step, in a pattern
enum Lane { Repeat, Reverse, Stop, Half, Gate, Duck, Filter, Crush, Ring, Phaser, Mod, Echo, Verb, numLanes };
constexpr int stageIn = 0, stageOut = 14, stageWet = 15, numStages = 17; // the sound coming in, after each lane, going out; what echo and verb add
constexpr int numKnobs = 5, numPatterns = 8, mostSlices = steps * 8 + 1;
constexpr double pi = 3.141592653589793;

// Math.round: the nearest whole number, halves up
inline double nearest(double x)
{
    const double whole = std::floor(x);
    return x - whole >= .5 ? whole + 1 : whole;
}

// ================================ The lanes and their knobs ================================
struct Knob
{
    const char *id, *label;
    int min, max, start;
    std::string (*text)(int);
    const char* const* names = nullptr; // instead of text: the name of each notch
    bool centred = false;
    std::string say(int v) const { return names != nullptr ? names[std::clamp(v, min, max)] : text(v); }
};
struct LaneSpec
{
    const char* id;
    std::vector<Knob> knobs; // a block carries a value for each, the chance always last. The first is the one a block says and a drag up or down turns: a length of time wherever there is one
};
constexpr int unitsOf[numLanes][7] { { 16, 8, 4, 2, 1 }, { 0, 16, 8, 4 }, { 1, 2, 3, 4 }, { 64, 32, 16, 8 }, { 16, 8, 4, 2, 1 }, { 32, 16, 8, 4 }, {}, {}, {}, { 256, 128, 64, 32, 16, 8, 4 }, { 256, 128, 64, 32, 16, 8, 4 }, { 2, 4, 8, 12, 16, 24 }, {} };
constexpr int numUnits[numLanes] { 5, 4, 4, 4, 5, 4, 0, 0, 0, 7, 7, 6, 0 };
constexpr int knobsOf[numLanes] { 5, 5, 5, 4, 5, 4, 5, 4, 5, 5, 5, 5, 4 };

inline double seconds(double v) { return 0.3 * std::pow(2.0, v * 0.047); } // 0.3 to 7.8
inline std::string percent(int v) { return std::to_string(v) + "%"; }
inline std::string plain(int v) { return std::to_string(v); }
inline std::string withSign(int v) { return (v > 0 ? "+" : "") + std::to_string(v); }
inline std::string fixed(double v, int places, bool bare = false) // toFixed; bare: without its first ".0"
{
    char s[24];
    std::snprintf(s, sizeof s, "%.*f", places, v);
    std::string t = s;
    if (const auto at = t.find(".0"); bare && at != std::string::npos) t.erase(at, 2);
    return t;
}
inline std::string rounded(double f) { return f < 1000 ? std::to_string(static_cast<int>(nearest(f / 10) * 10)) : fixed(f / 1000, f < 9950 ? 1 : 0, true) + "k"; }
inline std::string hertz(int v) { return rounded(40 * std::pow(2.0, v * 0.086)); }
inline double swept(double v) { return 100 * std::pow(2.0, v * 0.06); }          // where the phaser sweeps about: 100 to 6400
inline double tuned(double v) { return 440 * std::pow(2.0, (v - 69) / 12); }     // a carrier, by the number of its note
inline std::string pitchOf(int v)
{
    const double f = tuned(v);
    return f < 999.5 ? std::to_string(static_cast<int>(nearest(f))) : fixed(f / 1000, 1, true) + "k";
}
inline double wait(double v) { return 0.5 * std::pow(2.0, v * 0.06); } // ms: 0.5 to 32
inline std::string length(int v) { return v == 100 ? "hold" : fixed(seconds(v), 1) + " s"; }
inline const std::array<LaneSpec, numLanes>& lanes()
{
    static constexpr const char *notes[] { "1/4", "1/8", "1/16", "1/32", "1/64" }, *chunks[] { "whole", "1/4", "1/8", "1/16" }, *times[] { "quick", "short", "mid", "long" },
                         *ways[] { "stop", "start", "dip" }, *windows[] { "1 bar", "1/2", "1/4", "1/8" }, *slows[] { "1/4", "1/3", "1/2", "2/3", "3/4" }, *everys[] { "1/2", "1/4", "1/8", "1/16" },
                         *types[] { "low", "band", "high" }, *tones[] { "sine", "square", "trem" }, *paces[] { "4 bar", "2 bar", "1 bar", "1/2", "1/4", "1/8", "1/16" }, *echoes[] { "1/32", "1/16", "1/8", "3/16", "1/4", "3/8" };
    static const Knob chance { "chance", "chance", 0, 100, 100, percent },
        speed { "speed", "speed up", -2, 2, 0, [](int v) { return v == 0 ? std::string("off") : (v > 0 ? "x" : "/") + std::to_string(1 << std::abs(v)); }, nullptr, true },
        pitch { "pitch", "pitch", -12, 12, 0, [](int v) { return withSign(v) + " st"; }, nullptr, true }, fade { "fade", "fade", 0, 100, 0, percent };
    static const std::array<LaneSpec, numLanes> all { {
        { "repeat", { { "size", "size", 0, 4, 3, nullptr, notes }, speed, pitch, fade, chance } },
        { "reverse", { { "size", "size", 0, 3, 0, nullptr, chunks }, speed, pitch, fade, chance } },
        { "stop", { { "time", "time", 0, 3, 3, nullptr, times }, { "depth", "depth", 10, 100, 100, percent }, { "curve", "curve", -100, 100, 0, withSign, nullptr, true }, { "way", "way", 0, 2, 0, nullptr, ways }, chance } },
        { "half", { { "size", "size", 0, 3, 2, nullptr, windows }, { "speed", "speed", 0, 4, 2, nullptr, slows }, fade, chance } },
        { "gate", { { "size", "size", 0, 4, 3, nullptr, notes }, speed, { "open", "open", 0, 90, 50, [](int v) { return v == 0 ? std::string("shut") : percent(v); } }, { "soft", "soft", 0, 100, 0, percent }, chance } },
        { "duck", { { "every", "every", 0, 3, 1, nullptr, everys }, { "depth", "depth", 0, 100, 90, percent }, { "length", "length", 10, 100, 70, percent }, chance } },
        { "filter", { { "from", "from", 0, 100, 30, hertz }, { "to", "to", 0, 100, 88, hertz }, { "reso", "reso", 0, 100, 35, percent }, { "type", "type", 0, 2, 0, nullptr, types }, chance } },
        { "crush", { { "rate", "rate", 0, 100, 60, percent }, { "bits", "bits", 1, 16, 8, plain }, { "drive", "drive", 0, 100, 20, percent }, chance } },
        { "ring", { { "from", "from", 0, 108, 69, pitchOf }, { "to", "to", 0, 108, 69, pitchOf }, { "mix", "mix", 0, 100, 80, percent }, { "type", "type", 0, 2, 0, nullptr, tones }, chance } },
        { "phaser", { { "rate", "rate", 0, 6, 3, nullptr, paces }, { "depth", "depth", 0, 100, 70, percent }, { "centre", "centre", 0, 100, 52, [](int v) { return rounded(swept(v)); } }, { "again", "feedback", 0, 90, 55, percent }, chance } },
        { "mod", { { "rate", "rate", 0, 6, 4, nullptr, paces }, { "depth", "depth", 0, 100, 60, percent }, { "delay", "delay", 0, 100, 35, [](int v) { return fixed(wait(v), v < 73 ? 1 : 0) + " ms"; } }, { "again", "feedback", -90, 90, 50, withSign, nullptr, true }, chance } },
        { "echo", { { "time", "time", 0, 5, 3, nullptr, echoes }, { "again", "repeats", 0, 95, 55, percent }, { "tone", "tone", 0, 100, 70, percent }, { "level", "level", 0, 100, 80, percent }, chance } },
        { "verb", { { "length", "length", 0, 100, 55, length }, { "tone", "tone", 0, 100, 60, percent }, { "level", "level", 0, 100, 70, percent }, chance } },
    } };
    return all;
}

// ================================ Patterns ================================
// A block: its lane, first step (0 to 15), length in steps, and the value of each of its lane's knobs.
struct Block
{
    std::int8_t l = 0, at = 0, len = 1;
    std::array<std::int8_t, numKnobs> v {};
    int chance() const { return v[static_cast<std::size_t>(knobsOf[l] - 1)]; }
    bool operator==(const Block& o) const { return l == o.l && at == o.at && len == o.len && v == o.v; }
    bool operator!=(const Block& o) const { return !(*this == o); }
};
using Values = std::array<std::int8_t, numKnobs>;
inline Values startsOf(int lane)
{
    Values v {};
    const auto& knobs = lanes()[static_cast<std::size_t>(lane)].knobs;
    for (std::size_t i = 0; i < knobs.size(); ++i) v[i] = static_cast<std::int8_t>(knobs[i].start);
    return v;
}
// At most one block over a step in a lane, so never more than one for every step of every lane. Plain data: it crosses threads whole.
struct Pattern
{
    static constexpr int most = numLanes * steps;
    int count = 0;
    std::array<Block, most> blocks {};
    const Block* begin() const { return blocks.data(); }
    const Block* end() const { return blocks.data() + count; }
    const Block& operator[](int i) const { return blocks[static_cast<std::size_t>(i)]; }
    Block& operator[](int i) { return blocks[static_cast<std::size_t>(i)]; }
    void push(const Block& b)
    {
        if (count < most) blocks[static_cast<std::size_t>(count++)] = b;
    }
    void remove(int i)
    {
        for (; i + 1 < count; ++i) blocks[static_cast<std::size_t>(i)] = blocks[static_cast<std::size_t>(i + 1)];
        --count;
    }
    bool operator==(const Pattern& o) const { return count == o.count && std::equal(begin(), end(), o.begin()); }
    bool operator!=(const Pattern& o) const { return !(*this == o); }
};
using Bank = std::array<Pattern, numPatterns>;

// The notch a block really plays: a repeat as long as its block would repeat nothing, so it drops to one that fits twice.
template <class N> int fit(int lane, int notch, N total)
{
    if (lane == Repeat) while (notch < 4 && unitsOf[Repeat][notch] >= total) ++notch;
    if (lane == Gate) while (notch < 4 && unitsOf[Gate][notch] > total) ++notch;
    if (lane == Reverse && unitsOf[Reverse][notch] >= total) return 0; // all of it
    return notch;
}
template <class V> int ending(int lane, const V& v) { return std::min(numUnits[lane] - 1, std::max(0, static_cast<int>(v[0]) + static_cast<int>(v[1]))); }
// Cuts `total` units into slices whose length runs from the size to the size it speeds up to. A run to longer slices is one
// to shorter ones laid from the end, so both begin and end on a whole slice; what does not fit is cut short.
// Fills `out` with where each slice ends; returns how many. N: a stretch that is held may end between units.
template <class V, class N> int slices(int lane, const V& v, N total, std::array<N, mostSlices>& out)
{
    const auto& units = unitsOf[lane];
    const auto sized = [&](int notch) { return units[notch] != 0 ? static_cast<N>(units[notch]) : total; };
    const int from = fit(lane, static_cast<int>(v[0]), total), to = lane == Half ? from : fit(lane, ending(lane, v), total);
    const N a = sized(from), b = sized(to);
    const bool grow = b > a;
    const int first = grow ? to : from, finish = grow ? from : to;
    const N last = std::min(total, grow ? a : b);
    N at = 0;
    std::size_t n = 0;
    while (at < total && n < out.size())
    {
        const double u = first != finish && total > last ? std::min(1.0, static_cast<double>(at) / (total - last)) : 0.0;
        at = std::min(total, at + sized(static_cast<int>(std::floor(first + (finish - first) * u + 0.5))));
        out[n++] = at;
    }
    if (grow) // turn it round: the ends, measured from the other side
    {
        std::reverse(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(n) - 1);
        for (std::size_t i = 0; i + 1 < n; ++i) out[i] = total - out[i];
    }
    return static_cast<int>(n);
}
// Does a block play this time round? The same answer every time it is asked, so the picture can say so beforehand.
inline bool plays(std::int32_t seed, std::int64_t bar, std::int64_t loop, int lane, int at, int odds)
{
    if (odds >= 100) return true;
    std::uint32_t h = (static_cast<std::uint32_t>(seed) ^ 0x9e3779b9u) * 0x85ebca6bu;
    for (const std::int64_t k : { bar, loop, static_cast<std::int64_t>(lane), static_cast<std::int64_t>(at) })
    {
        h = (h ^ (static_cast<std::uint32_t>(k) + 0x7f4a7c15u)) * 0xc2b2ae35u;
        h ^= h >> 15;
    }
    h = (h ^ (h >> 13)) * 0x27d4eb2fu;
    h ^= h >> 16;
    return static_cast<int>(h % 100) < odds;
}
// A length as a note: 4 units is 1/16.
inline std::string note(double units)
{
    if (units >= 64 && std::fmod(units, 64) == 0) return std::to_string(static_cast<int>(units / 64)) + " bar";
    int over = 64;
    while (std::fmod(units, 1) != 0) units *= 2, over *= 2;
    while (std::fmod(units, 2) == 0) units /= 2, over /= 2;
    return std::to_string(static_cast<int>(units)) + "/" + std::to_string(over);
}
// What a block says it is: the time it works in, or what it does if it has none. room: how many characters fit on it. One that is
// held has no end to fit into: it plays its own size, and a stop takes a beat.
template <class B> std::string label(const B& b, int rate, int room = 99, bool isHeld = false)
{
    const int l = b.l;
    const auto total = b.len * unitsInStep[rate];
    const auto& v = b.v;
    const auto& k = lanes()[static_cast<std::size_t>(l)].knobs;
    const auto say = [room](std::initializer_list<std::string> all) {
        for (const auto& t : all)
            if (static_cast<int>(t.size()) <= room) return t;
        return std::string();
    };
    const auto run = [&](const std::string& a, const std::string& z, const std::string& unit) { return a == z ? say({ a + unit, a }) : say({ a + ">" + z + unit, a + ">" + z, a + ">", a }); };
    if (l == Gate && v[2] == 0) return "cut"; // shut from end to end: a silence
    if (isHeld && (l == Repeat || l == Reverse || l == Gate)) return say({ note(unitsOf[l][v[0]] != 0 ? unitsOf[l][v[0]] : 16) });
    if (l == Repeat || l == Reverse || l == Gate) return run(k[0].say(fit(l, v[0], total)), k[0].say(fit(l, ending(l, v), total)), "");
    if (l == Stop) // how long it takes to
    {
        const auto t = note(isHeld ? 16 : unitsOf[Stop][v[0]] / 4.0 * total);
        return v[3] == 0 ? say({ t }) : say({ k[3].say(v[3]) + " " + t, k[3].say(v[3]) });
    }
    if (l == Half)
    {
        const double size = unitsOf[Half][v[0]];
        const auto t = note(isHeld ? size : std::min(size, static_cast<double>(total)));
        return v[1] == 2 ? say({ t }) : say({ t + " x" + k[1].say(v[1]), t });
    }
    if (l == Filter || l == Ring) return run(k[0].say(v[0]), k[1].say(v[1]), l == Ring ? "Hz" : "");
    auto s = k[0].say(v[0]);
    if (const auto at = s.find(" s"); at != std::string::npos) s.erase(at, 1);
    return say({ s });
}

// The lengths a block can be dragged to, the longest first, and the steps it then takes. One that would not be heard in the block
// as it is makes it longer, up to `room` steps: a repeat until it plays twice. A reverse only grows if all it has is the whole.
struct Sizes
{
    int count = 0;
    std::array<std::pair<int, int>, 6> all {}; // the notch, the steps
    void push(int notch, int len) { all[static_cast<std::size_t>(count++)] = { notch, len }; }
};
inline Sizes sizes(const Block& b, int rate, int room)
{
    const int l = b.l, unit = unitsInStep[rate], total = b.len * unit, now = std::min(unitsOf[l][b.v[0]], total);
    const auto fits = [&](int k, int len) { return fit(l, k, len * unit) == k; };
    const auto stepsFor = [unit](int units) { return (units + unit - 1) / unit; };
    Sizes out;
    bool at = false;
    for (int k = 0; k < numUnits[l]; ++k)
    {
        int len = b.len;
        if (l == Half) // one that is longer than the block plays all of it, so that is what it is now
        {
            const int size = unitsOf[Half][k];
            if (size <= now && !at) at = true, out.push(b.v[0], len); // the one it has
            if (size == now) continue;
            if (size > now)
            {
                len = std::max(len, stepsFor(size));
                if (len > room) continue;
            }
        }
        else if (!fits(k, len))
        {
            if (l == Reverse && (k < numUnits[l] - 1 || out.count > 1)) continue;
            len = std::min(room, stepsFor(unitsOf[l][k] * (l == Gate ? 1 : 2)));
            if (!fits(k, len)) continue;
        }
        out.push(k, len);
    }
    if (l == Half && !at) out.push(b.v[0], b.len);
    return out;
}
// The block `by` notches further up, with `room` steps from where it begins to the next one in its lane. Up is always the shorter time.
inline Block turned(Block b, int rate, int room, int by)
{
    const int l = b.l;
    auto &main = b.v[0], &other = b.v[1];
    if (l == Repeat || l == Reverse || l == Gate || l == Half)
    {
        const auto all = sizes(b, rate, room);
        const int now = fit(l, main, b.len * unitsInStep[rate]);
        int from = 0;
        while (from < all.count - 1 && all.all[static_cast<std::size_t>(from)] != std::pair<int, int> { now, b.len }) ++from;
        const int to = std::min(all.count - 1, std::max(0, from + by));
        if (to != from) main = static_cast<std::int8_t>(all.all[static_cast<std::size_t>(to)].first), b.len = static_cast<std::int8_t>(all.all[static_cast<std::size_t>(to)].second);
        return b; // unturned, what it says may be more than it has room for: that is kept
    }
    if (l == Stop || l == Echo) by = -by;
    const bool two = l == Filter || l == Ring; // those keep their shape: both ends move
    const auto& knob = lanes()[static_cast<std::size_t>(l)].knobs[0];
    const int low = two ? std::min(main, other) : main, high = two ? std::max(main, other) : main;
    by = std::min(knob.max - high, std::max(knob.min - low, by));
    main = static_cast<std::int8_t>(main + by);
    if (two) other = static_cast<std::int8_t>(other + by);
    return b;
}

// Swing: of every two steps the first takes its share. Quarters to steps, and back.
inline double stepLength(int rate) { return unitsInStep[rate] / 16.0; } // quarters
inline double toSteps(double q, int rate, double swing)
{
    const double x = q / stepLength(rate), pair = 2 * std::floor(x / 2), f = x - pair, s = swing / 50;
    return pair + (f < s ? f / s : 1 + (f - s) / (2 - s));
}
inline double toQuarters(double u, int rate, double swing)
{
    const double pair = 2 * std::floor(u / 2), f = u - pair, s = swing / 50;
    return (pair + (f < 1 ? f * s : s + (f - 1) * (2 - s))) * stepLength(rate);
}

// ================================ The engine ================================
constexpr double edge = 1e-3; // samples: a line this close behind a sample belongs to it (hosts' positions carry rounding)
constexpr double forever = std::numeric_limits<double>::infinity();
constexpr std::int64_t never = std::int64_t { 1 } << 60; // a sample that does not come
inline double smooth(double x) { return x <= 0 ? 0 : x >= 1 ? 1 : x * x * (3 - 2 * x); }
inline double blunt(double z) { return z / std::sqrt(1 + 2 * z * z); } // what is fed back bends before it can howl

struct Host
{
    double bpm = 120, ppq = 0;
    bool playing = false; // stopped, or with no position: it runs on at the host's tempo
};

class Engine
{
public:
    struct Voice
    {
        bool on = false, held = false;
        std::int64_t origin = 0, size = 0, last = 0;
        double end = 0, unit = 0;
        int count = 0, slice = 0, at = 0, len = 0;
        std::array<double, numKnobs> v {};
        std::array<std::int64_t, mostSlices> cut {};
    };
    struct Hold
    {
        bool on = false;
        std::array<double, numKnobs> v {};
    };
    struct Track
    {
        Voice now, was;
        int handing = 0;
        bool dirty = false;
        Hold hold;
        double gain = 1, wet = 0, a = 0, b = 0, c = 0, d = 0, g = -1, turn = 0;
        double step = -1;
    };

    explicit Engine(double sampleRate) : fs(sampleRate)
    {
        std::int64_t size = 1;
        while (static_cast<double>(size) < 10.5 * fs) size *= 2;
        mask = size - 1;
        for (auto& t : tape)
            for (auto& c : t) c.resize(static_cast<std::size_t>(size));
        glide = 1 / (0.02 * fs);
        fade = std::max(8, static_cast<int>(nearest(0.003 * fs)));
        hand = std::max(8, static_cast<int>(nearest(0.004 * fs)));
        slew = 1 / std::max(4.0, 0.0015 * fs);
        std::int64_t d = 1;
        while (static_cast<double>(d) < 5.2 * fs) d *= 2;
        for (auto& e : echoes) e.L.resize(static_cast<std::size_t>(d)), e.R.resize(static_cast<std::size_t>(d)), e.mask = d - 1;
        constexpr double rooms[] { 0.0297, 0.0371, 0.0411, 0.0437, 0.0533, 0.0617, 0.0719, 0.0831 }, spreads[] { 0.0051, 0.0077, 0.0127, 0.0171 };
        for (std::size_t i = 0; i < room.size(); ++i) room[i].buf.resize(static_cast<std::size_t>(nearest(rooms[i] * fs)));
        for (std::size_t i = 0; i < spread.size(); ++i) spread[i].buf.resize(static_cast<std::size_t>(nearest(spreads[i] * fs)));
        for (auto& p : map) p.fill(-1);
        std::int64_t c = 1;
        while (static_cast<double>(c) < 0.07 * fs) c *= 2;
        for (auto& q : comb) q.resize(static_cast<std::size_t>(c));
        reset();
    }

    void reset()
    {
        n = 0, pos = 0, per = 0, clock = false, wet = mix, loop = 0, K = 0, col = -1, acted = 0;
        for (auto& t : tracks) t.now.on = t.was.on = false, t.handing = 0, t.dirty = false, t.gain = 1, t.wet = 0, t.a = t.b = t.c = t.d = t.turn = 0, t.step = -1;
        for (auto& e : echoes) e.live = 0, e.send = e.a = e.b = 0; // the tapes and the echoes' lines keep what is on them: nothing from before a restart is ever read
        quietRoom();
        peaks.fill(0), pic.fill(0), fresh.fill(0), acts.fill(0);
    }

    // The patterns: at most one block over a step in a lane.
    void setState(const Bank& patterns, int newRate, double newSwing, double newMix, unsigned lanesOn, std::int32_t newSeed)
    {
        bank = patterns;
        for (std::size_t p = 0; p < bank.size(); ++p)
        {
            map[p].fill(-1);
            for (int i = 0; i < bank[p].count; ++i)
            {
                const auto& b = bank[p][i];
                for (int s = b.at; s < b.at + b.len; ++s) map[p][static_cast<std::size_t>(b.l * steps + s)] = static_cast<std::int16_t>(i);
            }
        }
        setControls(newRate, newSwing, newMix, lanesOn);
        seed = newSeed;
        for (auto& t : tracks) t.dirty = true;
    }
    // The rest of the state without the patterns, as a host moves it.
    void setControls(int newRate, double newSwing, double newMix, unsigned lanesOn)
    {
        if (newRate != rate || newSwing != swing) moved = true;
        if (lanesOn != on)
            for (auto& t : tracks) t.dirty = true;
        rate = newRate, swing = newSwing, mix = newMix, on = lanesOn;
        if (!clock) wet = mix;
    }
    // The pattern that plays: at once, or from the next one's start. Asked for in the first step it is only just late, by hand
    // or by a host's automation that comes a buffer after the line: it takes over at once.
    void setPattern(int p, bool now)
    {
        const double u = stepsAt(pos);
        const bool late = clock && u - steps * std::floor(u / steps) < 1;
        if (now || late)
        {
            playing = p, queued = -1;
            for (auto& t : tracks) t.dirty = true;
        }
        else queued = p == playing ? -1 : p;
    }
    void setHold(int l, const Values* v)
    {
        auto& t = tracks[static_cast<std::size_t>(l)];
        t.hold.on = v != nullptr;
        if (v != nullptr)
            for (std::size_t i = 0; i < v->size(); ++i) t.hold.v[i] = (*v)[i];
        t.dirty = true;
    }

    double stepsAt(double q) const { return toSteps(q, rate, swing); }
    double quartersAt(double u) const { return toQuarters(u, rate, swing); }

    // Stopped, or with no position, it runs on at the host's tempo.
    template <class In, class Out> void process(const In* inL, const In* inR, Out* outL, Out* outR, int count, const Host& host)
    {
        const double tempo = host.bpm > 0 ? std::min(999.0, std::max(20.0, host.bpm)) : 120, start0 = host.playing ? host.ppq : pos;
        per = tempo / (60 * fs), bpm = tempo;
        const bool jumped = !clock || std::abs(start0 - pos) > 1 / 64.0 || moved; // less is a host's rounding: it moves the lines ahead, no more
        if (clock && !moved && host.playing && start0 < pos - 1 / 64.0) ++loop; // round again: chances are rolled anew
        if (host.playing && !rolling) loop = 0;
        rolling = host.playing, clock = true, moved = false;
        const double at = start0;
        if (jumped)
        {
            const double c = std::floor(stepsAt(at + edge * per) * cols + 1e-6);
            K = static_cast<std::int64_t>(c) + 1, col = wrap(static_cast<std::int64_t>(c)), peaks.fill(0), acted = 0;
            for (int l = 0; l < numLanes; ++l) resolve(l, at, true);
        }
        const std::int64_t start = n;
        for (auto& t : tracks)
            for (auto* v : { &t.now, &t.was }) v->last = lastOf(*v, at, start);
        int i = 0;
        auto line = lineAfter(at);
        while (i < count)
        {
            const double p = at + i * per;
            while (i >= line) // a column's line: put the last one away; on a step's line, see what plays next
            {
                close();
                if (K % wide == 0 && queued >= 0) playing = queued, queued = -1;
                col = wrap(K);
                if (K % cols == 0)
                    for (int l = 0; l < numLanes; ++l)
                        if (!(track(l).dirty && track(l).handing > 0)) settle(l, p, at, start);
                ++K, line = lineAfter(at);
            }
            int m = static_cast<int>(std::min<std::int64_t>({ 256, count - i, line - i }));
            // An edit waits for the last one's fade: a voice knows its place at any time, so a few ms late is not out of step.
            for (int l = 0; l < numLanes; ++l)
            {
                auto& t = track(l);
                if (!t.dirty) continue;
                if (t.handing > 0) m = std::min(m, t.handing);
                else settle(l, p, at, start);
            }
            for (const auto live : { echoes[0].live, echoes[1].live, verb.live }) // a tail ends on its own sample
                if (live > 0) m = static_cast<int>(std::min<std::int64_t>(m, live));
            for (int j = 0; j < m; ++j) x[J(j)] = dx[J(j)] = static_cast<double>(inL[i + j]), y[J(j)] = dy[J(j)] = static_cast<double>(inR[i + j]);
            meter(stageIn, x, y, m);
            for (int l = 0; l < numLanes; ++l)
            {
                if (l >= Echo) std::fill_n(ex.begin(), m, 0.0), std::fill_n(ey.begin(), m, 0.0);
                run(l, m);
                if (l >= Echo)
                {
                    meter(stageWet + l - Echo, ex, ey, m);
                    for (int j = 0; j < m; ++j) x[J(j)] += ex[J(j)], y[J(j)] += ey[J(j)];
                }
                meter(l + 1, x, y, m);
                if (track(l).now.on && n >= track(l).now.origin) acted |= 1u << l;
            }
            for (int j = 0; j < m; ++j)
            {
                wet += std::max(-glide, std::min(glide, mix - wet)); // 20 ms from end to end
                x[J(j)] = dx[J(j)] + wet * (x[J(j)] - dx[J(j)]), y[J(j)] = dy[J(j)] + wet * (y[J(j)] - dy[J(j)]);
                outL[i + j] = static_cast<Out>(x[J(j)]), outR[i + j] = static_cast<Out>(y[J(j)]);
            }
            meter(stageOut, x, y, m);
            i += m, n += m;
        }
        pos = at + count * per;
    }

    // The pictures: each column keeps its loudest moment after every lane, and which lanes were at work.
    void close()
    {
        if (col < 0) return;
        const auto c = static_cast<std::size_t>(col);
        for (std::size_t s = 0; s < numStages; ++s) pic[s * wide + c] = static_cast<float>(peaks[s]), peaks[s] = 0;
        acts[c] = static_cast<std::uint16_t>(acted), fresh[c] = 1, ++closed, acted = 0;
    }

    const double fs;
    std::array<float, numStages * wide> pic {};
    std::array<std::uint8_t, wide> fresh {};
    std::array<std::uint16_t, wide> acts {};
    unsigned closed = 0; // counts the columns put away
    std::array<Track, numLanes> tracks {};
    std::array<double, numLanes> held {}; // where each held lane was placed, in quarters
    double pos = 0;
    std::int64_t loop = 0;
    int playing = 0, queued = -1;
    bool rolling = false;

private:
    using Stretch = std::array<double, 256>;
    static std::size_t J(int j) { return static_cast<std::size_t>(j); }
    static int wrap(std::int64_t k) { return static_cast<int>(((k % wide) + wide) % wide); }
    Track& track(int l) { return tracks[static_cast<std::size_t>(l)]; }
    std::int64_t lineAfter(double at) const { return static_cast<std::int64_t>(std::ceil((quartersAt(static_cast<double>(K) / cols) - at) / per - edge)); }
    std::int64_t lastOf(const Voice& v, double at, std::int64_t start) const { return v.end == forever ? never : start + static_cast<std::int64_t>(std::ceil((v.end - at) / per - edge)); }
    void settle(int l, double p, double at, std::int64_t start)
    {
        resolve(l, p, false);
        auto& v = track(l).now;
        v.last = lastOf(v, at, start);
    }

    // Decides what a lane plays from here: on every step's line, after an edit, and after the host jumps.
    void resolve(int l, double at0, bool force)
    {
        auto& t = track(l);
        auto& v = t.now;
        const auto& h = t.hold;
        const double slack = edge * per, step = std::floor(stepsAt(at0 + slack) + 1e-9), bar = std::floor(step / steps), unit = fs * 60 / (bpm * 16);
        const auto& units = unitsOf[l];
        t.dirty = false;
        bool active = false;
        int at = 0, len = 0;
        double begin = 0, end = 0;
        std::array<double, numKnobs> values {};
        const auto count = static_cast<std::size_t>(knobsOf[l]);
        if (h.on)
        {
            // Held: placed on the beat's grid, not from the press, and picked up part-way, so a loose press lands in time. A
            // press in the last quarter of a slice means the next one.
            const bool mine = v.on && v.held;
            const bool sized = l == Repeat || l == Reverse || l == Half || l == Gate || l == Duck;
            const double len0 = sized ? (units[I(h.v[0])] != 0 ? units[I(h.v[0])] : 16) / 16.0 : stepLength(rate);
            if (mine && !force && v.v[0] == h.v[0])
            {
                if (l > Half && l < Echo)
                {
                    v.v = h.v;
                    return;
                }
                if (v.v == h.v) return;
            }
            const double g = (at0 + slack) / len0, k = std::floor(g);
            active = true, at = -1, values = h.v, end = forever;
            begin = l >= Filter ? at0 : (k + (g - k > 0.75 && !mine ? 1 : 0)) * len0;
            auto& placed = held[static_cast<std::size_t>(l)];
            if (mine && !force && (l == Stop || l >= Filter)) begin = placed;
            placed = begin;
        }
        else
        {
            const int s = static_cast<int>(step - bar * steps), i = (on >> l & 1) != 0 ? map[static_cast<std::size_t>(playing)][static_cast<std::size_t>(l * steps + s)] : -1;
            if (i >= 0)
            {
                const auto& b = bank[static_cast<std::size_t>(playing)][i];
                if (plays(seed, static_cast<std::int64_t>(bar), loop, l, b.at, b.chance()))
                {
                    active = true, at = b.at, len = b.len;
                    for (std::size_t j = 0; j < count; ++j) values[j] = b.v[j];
                    begin = quartersAt(bar * steps + at), end = quartersAt(bar * steps + at + len);
                }
            }
        }
        const bool same = !force && !v.held && !h.on && v.on == active && (!active || (v.at == at && v.len == len && v.end == end));
        if (same && (!active || std::equal(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(count), v.v.begin()))) return;
        // The effects that move time hand over under a short fade: the old voice plays on. One that ended on its line has
        // already faded to the live sound.
        if (l <= Half && (v.on || active))
        {
            const bool ran = v.on && !(v.end != forever && at0 + slack >= v.end);
            if (ran || (active && at0 + slack - begin > per)) t.was = v, t.handing = hand;
        }
        v.slice = 0, v.on = active, v.held = h.on, v.at = at, v.len = len, v.end = end;
        if (!active) return;
        v.v = values;
        v.origin = n - static_cast<std::int64_t>(std::floor((at0 - begin) / per + edge));
        v.size = h.on ? 0 : static_cast<std::int64_t>(nearest((end - begin) / per)), v.count = 0;
        if (l == Repeat || l == Reverse || l == Half || l == Gate)
        {
            if (h.on) v.unit = (units[I(v.v[0])] != 0 ? units[I(v.v[0])] : 16) * unit;
            else
            {
                const int total = len * unitsInStep[rate];
                v.count = slices(l, v.v, total, ends), v.cut[0] = 0;
                for (int k = 0; k < v.count; ++k) v.cut[J(k + 1)] = static_cast<std::int64_t>(nearest(static_cast<double>(ends[J(k)]) / total * static_cast<double>(v.size)));
            }
        }
        else if (l == Stop) v.unit = h.on ? 16 * unit : units[I(v.v[0])] / 4.0 * static_cast<double>(v.size);
        else if (l == Duck) v.unit = units[I(v.v[0])] * unit;
        else if (l == Filter || l == Ring) v.unit = h.on ? 64 * unit : static_cast<double>(v.size);
        else if (l == Phaser || l == Mod) // its swing keeps to the song, not to the block
        {
            const double w = 16.0 / units[I(v.v[0])];
            t.turn = begin * w + static_cast<double>(n - v.origin) * per * w;
            t.turn -= std::floor(t.turn);
        }
        else if (l == Echo) throwEcho(v.v, static_cast<std::int64_t>(nearest(units[I(v.v[0])] * unit)));
        else if (l == Verb)
        {
            auto& r = verb;
            r.level = v.v[2] / 100, r.tone = lowpass(500 * std::pow(2.0, v.v[1] * 0.05)), r.hold = v.v[0] == 100;
            const double rt = r.hold ? 3 : seconds(v.v[0]); // what was held dies away in 3 s
            r.length = static_cast<std::int64_t>(nearest(1.6 * rt * fs));
            for (auto& q : room) q.gain = std::pow(10.0, -3 * static_cast<double>(q.buf.size()) / (rt * fs));
        }
    }
    static int I(double v) { return static_cast<int>(v); }
    double lowpass(double f) const { return 1 - std::exp(-2 * pi * std::min(f, 0.45 * fs) / fs); }
    // An echo of a new length takes the other line, so the copies still ringing keep their places.
    void throwEcho(const std::array<double, numKnobs>& v, std::int64_t time)
    {
        auto* e = &echoes[J(echo)];
        time = std::min(time, e->mask - 256);
        if (e->time != time && e->live > 0)
        {
            echo = 1 - echo, e = &echoes[J(echo)];
            if (e->time != time && e->live > 0) e->live = 0, e->a = e->b = e->send = 0;
        }
        e->time = time, e->again = v[1] / 100, e->tone = lowpass(400 * std::pow(2.0, v[2] * 0.054)), e->level = v[3] / 100;
        e->length = static_cast<std::int64_t>(std::min(30 * fs, std::ceil(static_cast<double>(time) * (1 + std::log(0.001) / std::log(std::max(0.03, e->again))))));
    }

    // The tape between its samples, into l1 and r1: a cubic, but no closer to `now` than there are samples for one.
    static double heard(const float* t, std::int64_t i, std::int64_t m) { return i < 0 ? 0.0 : static_cast<double>(t[i & m]); } // before the first sample there was silence
    using Tape = std::array<std::vector<float>, 2>;
    void tap(const Tape& from, double p, double now, std::int64_t m)
    {
        const double floorP = std::floor(p), f = p - floorP, d = now - p, c = std::min(1.0, std::max(0.0, d - 1));
        const auto i = static_cast<std::int64_t>(floorP);
        for (int k = 0; k < 2; ++k)
        {
            const float* t = from[J(k)].data();
            const double y1 = heard(t, i, m), y2 = d <= 0 ? y1 : heard(t, i + 1, m), straight = y1 + f * (y2 - y1);
            double v = straight;
            if (c > 0)
            {
                const double y0 = heard(t, i - 1, m), y3 = heard(t, i + 2, m), c1 = (y2 - y0) / 2, c2 = y0 - 2.5 * y1 + 2 * y2 - 0.5 * y3, c3 = (y3 - y0) / 2 + 1.5 * (y1 - y2);
                v = straight + c * (((c3 * f + c2) * f + c1) * f + y1 - straight);
            }
            (k == 0 ? l1 : r1) = v;
        }
    }
    // Where a voice is in its slices, t samples in.
    int sliceAt(Voice& v, std::int64_t t) const
    {
        int k = v.slice;
        if (k >= v.count || t < v.cut[J(k)]) k = 0;
        while (k + 1 < v.count && t >= v.cut[J(k + 1)]) ++k;
        return v.slice = k;
    }
    // One sample of an effect that moves time, both channels, into l1 and r1.
    void read(int l, Voice& v, std::int64_t now)
    {
        const Tape& whole = tape[J(l)];
        const float *a = whole[0].data(), *b = whole[1].data();
        const double L = static_cast<double>(a[now & mask]), R = static_cast<double>(b[now & mask]), nowD = static_cast<double>(now);
        const std::int64_t left = v.last - now, t = now - v.origin;
        l1 = L, r1 = R;
        if (!v.on || left <= 0 || t < 0) return; // t < 0: held, waiting for its line
        std::int64_t from = 0, to = never;
        int k = 0;
        if (l != Stop)
        {
            if (v.count == 0)
            {
                auto q = static_cast<std::int64_t>(std::floor(static_cast<double>(t) / v.unit));
                from = static_cast<std::int64_t>(nearest(static_cast<double>(q) * v.unit)), to = static_cast<std::int64_t>(nearest(static_cast<double>(q + 1) * v.unit));
                if (t >= to) ++q, from = to, to = static_cast<std::int64_t>(nearest(static_cast<double>(q + 1) * v.unit));
                else if (t < from) --q, to = from, from = static_cast<std::int64_t>(nearest(static_cast<double>(q) * v.unit));
                k = static_cast<int>(std::min<std::int64_t>(q, 1 << 30));
            }
            else k = sliceAt(v, t), from = v.cut[J(k)], to = v.cut[J(k + 1)];
        }
        const auto f = std::min<std::int64_t>(fade, (to - from) / 4), near = to - t;
        const double tD = static_cast<double>(t), fromD = static_cast<double>(from), originD = static_cast<double>(v.origin), nearD = static_cast<double>(near), fD = static_cast<double>(f),
                     through = v.size > 0 ? tD / static_cast<double>(v.size) : 0;
        double p1, q1;
        if (l == Repeat) // every slice starts again from the block's first sample; the pitch climbs from one to the next
        {
            const double bend = v.v[2];
            const auto up = [&](int j) { return bend == 0 || j == 0 ? 1.0 : std::pow(2.0, bend / 12 * (v.count > 1 ? std::min(1.0, static_cast<double>(j) / (v.count - 1)) : 1.0)); };
            const double r = up(k);
            if (r == 1) p1 = heard(a, v.origin + t - from, mask), q1 = heard(b, v.origin + t - from, mask);
            else tap(whole, std::min(nowD, originD + r * (tD - fromD)), nowD, mask), p1 = l1, q1 = r1; // never past now
            if (near <= f) // into the sound just before it, so the hit itself is untouched
            {
                const double w = smooth(1 - nearD / fD), q = up(k + 1);
                double c, d;
                if (q == 1) c = heard(a, v.origin - near, mask), d = heard(b, v.origin - near, mask);
                else tap(whole, originD - q * nearD, nowD, mask), c = l1, d = r1;
                p1 += w * (c - p1), q1 += w * (d - q1);
            }
            if (v.v[3] > 0)
            {
                const double g = 1 - v.v[3] / 100 * through;
                p1 *= g, q1 *= g;
            }
        }
        else if (l == Reverse) // every slice plays the sound that came just before it, backwards
        {
            const double r = v.v[2] == 0 ? 1 : std::pow(2.0, v.v[2] / 12), p = originD + fromD - 1 - r * (tD - fromD);
            l1 = L, r1 = R;
            if (p < 2 || nowD - p > static_cast<double>(mask - 4)) return; // not heard yet, or no longer on the tape
            if (r == 1) p1 = heard(a, v.origin + from - 1 - (t - from), mask), q1 = heard(b, v.origin + from - 1 - (t - from), mask);
            else tap(whole, p, nowD, mask), p1 = l1, q1 = r1;
            if (near <= f)
            {
                const double w = smooth(1 - nearD / fD);
                p1 += w * (L - p1), q1 += w * (R - q1);
            }
            if (v.v[3] > 0) // it swells
            {
                const double g = 1 - v.v[3] / 100 * (1 - through) * smooth(tD / fade);
                p1 *= g, q1 *= g;
            }
        }
        else if (l == Stop) // the tape slows to a halt, starts from one, or dips; near a standstill it fades, or it would hum
        {
            const double depth = v.v[1] / 100, c = std::pow(2.0, v.v[2] / 50), T = v.v[3] == 2 ? v.unit / 2 : v.unit, q = tD / T, h = depth * T / (c + 1);
            const int way = I(v.v[3]);
            double speed, p;
            if (way == 1)
            {
                const double u = std::min(1.0, q), z = std::pow(u, c);
                speed = 1 - depth + depth * z, p = (1 - depth) * std::min(tD, T) + h * u * z + std::max(0.0, tD - T);
            }
            else if (q < 1)
            {
                const double z = std::pow(q, c);
                speed = 1 - depth * z, p = tD - h * q * z;
            }
            else if (way == 0) speed = 1 - depth, p = T - h + speed * (tD - T);
            else
            {
                const double u = std::max(0.0, 2 - q), z = std::pow(u, c);
                speed = 1 - depth * z, p = tD - h - h * (1 - u * z);
            }
            if (speed <= 0) p1 = q1 = 0;
            else
            {
                tap(whole, originD + p, nowD, mask), p1 = l1, q1 = r1;
                if (speed < 0.25)
                {
                    const double w = std::sin(2 * pi * speed);
                    p1 *= w * w, q1 *= w * w;
                }
            }
            if (way == 1 && t < fade)
            {
                const double w = smooth(tD / fade);
                p1 = L + w * (p1 - L), q1 = R + w * (q1 - R);
            }
        }
        else // half: every window plays its own beginning, slowly
        {
            constexpr double slow[] { 1.0 / 4, 1.0 / 3, 1.0 / 2, 2.0 / 3, 3.0 / 4 };
            tap(whole, originD + fromD + slow[I(v.v[1])] * (tD - fromD), nowD, mask), p1 = l1, q1 = r1;
            if (near <= f)
            {
                const double w = smooth(1 - nearD / fD);
                p1 += w * (L - p1), q1 += w * (R - q1);
            }
            if (v.v[2] > 0)
            {
                const double g = 1 - v.v[2] / 100 * through;
                p1 *= g, q1 *= g;
            }
        }
        const double g = smooth(static_cast<double>(left) / fade); // back to the live sound by the block's end
        l1 = L + g * (p1 - L), r1 = R + g * (q1 - R);
    }

    // One lane over a stretch of samples with no line in it, in place.
    void run(int l, int m)
    {
        auto& t = track(l);
        auto& v = t.now;
        const std::int64_t n0 = n;
        if (l <= Half)
        {
            float *a = tape[J(l)][0].data(), *b = tape[J(l)][1].data();
            for (int j = 0; j < m; ++j) a[(n0 + j) & mask] = static_cast<float>(x[J(j)]), b[(n0 + j) & mask] = static_cast<float>(y[J(j)]);
            if (!v.on && t.handing <= 0) return;
            for (int j = 0; j < m; ++j)
            {
                read(l, v, n0 + j);
                double p = l1, q = r1;
                if (t.handing > 0)
                {
                    const double w = smooth(static_cast<double>(t.handing) / hand);
                    --t.handing;
                    read(l, t.was, n0 + j);
                    p += w * (l1 - p), q += w * (r1 - q);
                }
                x[J(j)] = p, y[J(j)] = q;
            }
            return;
        }
        if (l == Gate || l == Duck)
        {
            if (!v.on && t.gain == 1) return;
            const double open = v.v[2] / 100, soft = v.v[3] / 100, depth = v.v[1] / 100, longish = v.v[2] / 100, back = 1 / slew;
            for (int j = 0; j < m; ++j)
            {
                double want = 1;
                const std::int64_t at = n0 + j - v.origin;
                if (v.on && at >= 0 && static_cast<double>(v.last - n0 - j) > back)
                {
                    if (l == Gate)
                    {
                        double from, to;
                        if (v.count == 0) from = std::floor(static_cast<double>(at) / v.unit) * v.unit, to = from + v.unit;
                        else
                        {
                            const int k = sliceAt(v, at);
                            from = static_cast<double>(v.cut[J(k)]), to = static_cast<double>(v.cut[J(k + 1)]);
                        }
                        const double u = static_cast<double>(at) - from, w = open * (to - from), r = std::max(1e-9, soft * 0.5 * w);
                        want = u >= w ? 0 : std::min({ 1.0, soft > 0 && (from > 0 || v.held) ? u / r : 1.0, soft > 0 ? (w - u) / r : 1.0 });
                    }
                    else want = 1 - depth * (1 - smooth(std::fmod(static_cast<double>(at), v.unit) / v.unit / longish));
                }
                t.gain += std::max(-slew, std::min(slew, want - t.gain));
                x[J(j)] *= t.gain, y[J(j)] *= t.gain;
            }
            return;
        }
        if (l == Filter || l == Crush)
        {
            if (!v.on && t.wet <= 0) return;
            const double ramp = 1.0 / fade;
            if (t.wet <= 0) t.a = t.c = 0, t.b = x[0], t.d = y[0], t.step = -1, t.g = -1;
            const double reso = v.v[2] / 100, k = 1 / (0.6 * std::pow(2.0, reso * 4)), tame = (v.v[3] == 1 ? 1.7 : 1.0) / (1 + 1.3 * reso * reso); // a band is less of the sound, so it is given more
            const int type = I(v.v[3]);
            const double h = std::max(1.0, fs / (24000 * std::pow(2.0, -v.v[0] * 0.063))), levels = l == Crush ? static_cast<double>(1 << (I(v.v[1]) - 1)) : 1;
            const double drive = 1 + v.v[2] * 0.2, bite = drive - 1, even = std::pow(drive, -0.48); // as loud driven as not
            for (int j = 0; j < m; ++j)
            {
                const double at = static_cast<double>(n0 + j - v.origin);
                const bool want = v.on && v.last - n0 - j > fade;
                t.wet = std::max(0.0, std::min(1.0, t.wet + (want ? ramp : -ramp)));
                if (t.wet <= 0) continue;
                double p, q;
                const double in1 = x[J(j)], in2 = y[J(j)];
                if (l == Filter)
                {
                    if (((n0 + j) & 15) == 0 || t.g < 0)
                    {
                        const double u = std::min(1.0, std::max(0.0, at / v.unit)), f = 40 * std::pow(2.0, (v.v[0] + (v.v[1] - v.v[0]) * u) * 0.086);
                        t.g = std::tan(pi * std::min(f, 0.45 * fs) / fs);
                    }
                    const double g = t.g, a1 = 1 / (1 + g * (g + k)), a2 = g * a1, a3 = g * a2;
                    double v3 = in1 - t.b, v1 = a1 * t.a + a2 * v3, v2 = t.b + a2 * t.a + a3 * v3;
                    t.a = 2 * v1 - t.a, t.b = 2 * v2 - t.b, p = type == 0 ? v2 : type == 1 ? k * v1 : in1 - k * v1 - v2;
                    v3 = in2 - t.d, v1 = a1 * t.c + a2 * v3, v2 = t.d + a2 * t.c + a3 * v3;
                    t.c = 2 * v1 - t.c, t.d = 2 * v2 - t.d, q = type == 0 ? v2 : type == 1 ? k * v1 : in2 - k * v1 - v2;
                    p *= tame, q *= tame;
                }
                else
                {
                    if (const double s = std::floor(at / h); s != t.step)
                    {
                        t.step = s;
                        const auto c = [&](double z) {
                            const double u = drive * z / (1 + bite * std::abs(z));
                            return even * std::floor(u * levels + 0.5) / levels;
                        };
                        t.a = c(in1), t.b = c(in2);
                    }
                    p = t.a, q = t.b;
                }
                x[J(j)] += t.wet * (p - in1), y[J(j)] += t.wet * (q - in2);
            }
            return;
        }
        if (l == Ring) // times a tone that can glide; the third type only dips it
        {
            if (!v.on && t.wet <= 0) return;
            const double ramp = 1.0 / fade, mixed = v.v[2] / 100;
            const int type = I(v.v[3]);
            if (t.wet <= 0) t.a = 0, t.g = -1;
            for (int j = 0; j < m; ++j)
            {
                const double at = static_cast<double>(n0 + j - v.origin);
                const bool want = v.on && v.last - n0 - j > fade;
                t.wet = std::max(0.0, std::min(1.0, t.wet + (want ? ramp : -ramp)));
                if (t.wet <= 0) continue;
                if (((n0 + j) & 15) == 0 || t.g < 0)
                {
                    const double u = std::min(1.0, std::max(0.0, at / v.unit));
                    t.g = std::min(0.45, tuned(v.v[0] + (v.v[1] - v.v[0]) * u) / fs);
                }
                const double c = std::sin(2 * pi * t.a), g = type == 0 ? 1.3 * c : type == 1 ? std::max(-1.0, std::min(1.0, 5 * c)) : 0.65 + 0.65 * c;
                t.a += t.g;
                if (t.a >= 1) t.a -= 1;
                const double w = t.wet * mixed * (g - 1);
                x[J(j)] += w * x[J(j)], y[J(j)] += w * y[J(j)];
            }
            return;
        }
        if (l == Phaser) // six stages a side, the right a quarter of a turn behind, over the dry sound
        {
            if (!v.on && t.wet <= 0) return;
            auto& s = stages;
            const double ramp = 1.0 / fade, span = v.v[1] * 0.024, base = swept(v.v[2]), again = v.v[3] / 100, level = 0.68 * (1 - 0.2 * again), inc = per * 16 / unitsOf[Phaser][I(v.v[0])];
            const auto place = [&](double turn) {
                const double g = std::tan(pi * std::max(20.0, std::min(0.45 * fs, base * std::pow(2.0, -span * std::cos(2 * pi * turn)))) / fs);
                return (g - 1) / (g + 1);
            };
            if (t.wet <= 0) s.fill(0), t.g = -1;
            for (int j = 0; j < m; ++j)
            {
                const bool want = v.on && v.last - n0 - j > fade;
                t.wet = std::max(0.0, std::min(1.0, t.wet + (want ? ramp : -ramp)));
                if (((n0 + j) & 15) == 0 || t.g < 0)
                {
                    const double a = place(t.turn), b = place(t.turn - 0.25);
                    if (t.g < 0) t.a = a, t.b = b;
                    t.g = 1, t.c = (a - t.a) / 16, t.d = (b - t.b) / 16;
                }
                t.turn += inc;
                if (t.turn >= 1) t.turn -= 1;
                t.a += t.c, t.b += t.d;
                if (t.wet <= 0) continue;
                const double in1 = x[J(j)], in2 = y[J(j)];
                double p = in1 + again * blunt(s[12]), q = in2 + again * blunt(s[13]);
                for (std::size_t i = 0; i < 6; ++i)
                {
                    const double o = t.a * p + s[i], r = t.b * q + s[6 + i];
                    s[i] = p - t.a * o, s[6 + i] = q - t.b * r, p = o, q = r;
                }
                s[12] = p, s[13] = q;
                x[J(j)] += t.wet * (level * (in1 + p) - in1), y[J(j)] += t.wet * (level * (in2 + q) - in2);
            }
            return;
        }
        if (l == Mod) // a short delay that swings: a flanger when it is shortest, a chorus when it is long, and the longer the less, or it would sing out of tune
        {
            float *A = comb[0].data(), *B = comb[1].data();
            const auto k = static_cast<std::int64_t>(comb[0].size()) - 1;
            if (!v.on && t.wet <= 0) // it is never empty when it starts
            {
                for (int j = 0; j < m; ++j) A[(n0 + j) & k] = static_cast<float>(x[J(j)]), B[(n0 + j) & k] = static_cast<float>(y[J(j)]);
                return;
            }
            const double ramp = 1.0 / fade, late = wait(v.v[2]), base = late * fs / 1000, span = v.v[1] / 100 * 0.9 * 6 / (6 + late), again = v.v[3] / 100, level = 0.7 * (1 - 0.2 * std::abs(again)), inc = per * 16 / unitsOf[Mod][I(v.v[0])];
            constexpr double most = 0.7; // samples a sample: how fast it may run to another place
            const auto place = [&](double turn) { return std::max(2.0, base * (1 - span * std::cos(2 * pi * turn))); };
            if (t.wet <= 0) t.g = -1;
            for (int j = 0; j < m; ++j)
            {
                const std::int64_t at = n0 + j;
                const double atD = static_cast<double>(at), in1 = x[J(j)], in2 = y[J(j)];
                const bool want = v.on && v.last - at > fade;
                t.wet = std::max(0.0, std::min(1.0, t.wet + (want ? ramp : -ramp)));
                if ((at & 15) == 0 || t.g < 0)
                {
                    const double a = place(t.turn), b = place(t.turn - 0.25);
                    if (t.g < 0) t.a = a, t.b = b;
                    t.g = 1, t.c = std::max(-most, std::min(most, (a - t.a) / 16)), t.d = std::max(-most, std::min(most, (b - t.b) / 16));
                }
                t.turn += inc;
                if (t.turn >= 1) t.turn -= 1;
                t.a = std::max(2.0, t.a + t.c), t.b = std::max(2.0, t.b + t.d);
                tap(comb, atD - t.b, atD - 1, k);
                const double q = r1;
                tap(comb, atD - t.a, atD - 1, k);
                const double p = l1, f = again * t.wet;
                A[at & k] = static_cast<float>(in1 + f * blunt(p)), B[at & k] = static_cast<float>(in2 + f * blunt(q));
                x[J(j)] += t.wet * (level * (in1 + p) - in1), y[J(j)] += t.wet * (level * (in2 + q) - in2);
            }
            return;
        }
        if (l == Echo)
        {
            const double ramp = 1.0 / fade;
            for (int e = 0; e < 2; ++e)
            {
                auto& d = echoes[J(e)];
                const bool mine = e == echo && v.on;
                if (mine)
                {
                    if (d.live <= 0) d.from = n0; // it starts empty
                    d.live = d.length;
                }
                else if (d.live <= 0) continue;
                float *toL = d.L.data(), *toR = d.R.data();
                for (int j = 0; j < m; ++j)
                {
                    const std::int64_t at = n0 + j, i = at - d.time;
                    d.send = std::max(0.0, std::min(1.0, d.send + (mine && v.last - at > 0 ? ramp : -ramp)));
                    const double p = i < d.from ? 0.0 : static_cast<double>(toL[i & d.mask]), q = i < d.from ? 0.0 : static_cast<double>(toR[i & d.mask]);
                    d.a += d.tone * (p - d.a), d.b += d.tone * (q - d.b);
                    toL[at & d.mask] = static_cast<float>(d.send * x[J(j)] + d.again * d.b), toR[at & d.mask] = static_cast<float>(d.send * y[J(j)] + d.again * d.a); // from side to side
                    ex[J(j)] += d.level * d.a, ey[J(j)] += d.level * d.b;
                }
                if (!mine)
                {
                    d.live -= m;
                    if (d.live <= 0) d.a = d.b = d.send = 0;
                }
            }
            return;
        }
        auto& r = verb;
        if (v.on) r.live = r.length;
        else if (r.live <= 0) return;
        const bool frozen = v.on && r.hold;
        const double ramp = 1.0 / fade, taking = 0.08 * fs;
        for (int j = 0; j < m; ++j)
        {
            const std::int64_t at = n0 + j;
            const bool want = v.on && v.last - at > 0 && !(frozen && static_cast<double>(at - v.origin) > taking);
            r.send = std::max(0.0, std::min(1.0, r.send + (want ? ramp : -ramp)));
            double p = r.send * x[J(j)], q = r.send * y[J(j)];
            for (std::size_t i = 0; i < spread.size(); ++i)
            {
                auto& s = spread[i];
                const double z = s.buf[s.at], w = ((i & 1) != 0 ? q : p) + 0.6 * z;
                s.buf[s.at] = w;
                if (++s.at == s.buf.size()) s.at = 0;
                ((i & 1) != 0 ? q : p) = z - 0.6 * w;
            }
            double sum = 0;
            for (auto& c : room)
            {
                const double z = c.buf[c.at];
                if (frozen) c.out = at - v.origin < static_cast<std::int64_t>(c.buf.size()) ? z * (1 - 0.8 * smooth(static_cast<double>(at - v.origin) * ramp)) : z; // what it held before makes way for what it takes now
                else c.low += r.tone * (z - c.low), c.out = c.gain * c.low;
                sum += c.out;
            }
            sum *= 0.25;
            double L = 0, R = 0;
            for (std::size_t i = 0; i < room.size(); ++i)
            {
                auto& c = room[i];
                ((i & 1) != 0 ? R : L) += (i & 2) != 0 ? -c.out : c.out;
                c.buf[c.at] = c.out - sum + ((i & 1) != 0 ? q : p);
                if (++c.at == c.buf.size()) c.at = 0;
            }
            ex[J(j)] = 0.42 * r.level * L, ey[J(j)] = 0.42 * r.level * R;
        }
        if (!v.on)
        {
            r.live -= m;
            if (r.live <= 0) quietRoom();
        }
    }
    void quietRoom()
    {
        for (auto& c : room) std::fill(c.buf.begin(), c.buf.end(), 0.0), c.low = 0;
        for (auto& s : spread) std::fill(s.buf.begin(), s.buf.end(), 0.0);
        verb.live = 0, verb.send = 0;
    }
    void meter(int s, const Stretch& p, const Stretch& q, int m)
    {
        double k = peaks[J(s)];
        for (int j = 0; j < m; ++j) k = std::max({ k, std::abs(p[J(j)]), std::abs(q[J(j)]) });
        peaks[J(s)] = k;
    }

    struct Line // one of the echo's two
    {
        std::vector<float> L, R;
        std::int64_t mask = 0, from = 0, time = 0, live = 0, length = 0;
        double again = 0, tone = 1, level = 0, send = 0, a = 0, b = 0;
    };
    struct Comb
    {
        std::vector<double> buf;
        std::size_t at = 0;
        double low = 0, gain = 0, out = 0;
    };
    struct Reverb
    {
        std::int64_t live = 0, length = 0;
        double send = 0, level = 0, tone = 1;
        bool hold = false;
    };

    Bank bank {};
    std::array<std::array<std::int16_t, numLanes * steps>, numPatterns> map {}; // which block is over each step of each lane, or -1
    int rate = 1;
    double swing = 50, mix = 1, wet = 1, glide = 0, slew = 0;
    unsigned on = (1u << numLanes) - 1;
    std::int32_t seed = 1;
    bool moved = false, clock = false;
    int fade = 8, hand = 8, col = -1, echo = 0;
    unsigned acted = 0;
    double bpm = 120, per = 0, l1 = 0, r1 = 0;
    std::int64_t n = 0, K = 0, mask = 0;
    std::array<Tape, 4> tape;
    Tape comb;                       // mod's line
    std::array<double, 14> stages {}; // the phaser's six a side, and what it feeds back
    std::array<int, mostSlices> ends {};
    Stretch x {}, y {}, dx {}, dy {}, ex {}, ey {};
    std::array<double, numStages> peaks {};
    std::array<Line, 2> echoes;
    std::array<Comb, 8> room;
    std::array<Comb, 4> spread;
    Reverb verb;
};

// Something to draw with before anything has been heard: a plain beat, a hit on every step.
inline std::vector<float> beat(double fs, int count, double stepSamples)
{
    std::vector<float> out(static_cast<std::size_t>(count));
    std::uint32_t seed = 7;
    for (int i = 0; i < count; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        const int s = static_cast<int>(std::floor(i / stepSamples));
        const double t = (i - s * stepSamples) / fs, loud = s % 4 == 0 ? 1 : s % 2 == 0 ? 0.6 : 0.35;
        out[static_cast<std::size_t>(i)] = static_cast<float>(loud * std::exp(-t / 0.05) * (seed / 2147483648.0 - 1));
    }
    return out;
}
} // namespace mince
#if defined(__GNUC__)
 #pragma GCC diagnostic pop
#endif

// mince's face: an abacus. Ten rods, one to an effect, sixteen steps along each; a clip is the beads on its rod, and their size and
// their spacing are what it does. What comes out hangs under the frame. A pure drawing of the state it is given, on the sheet of
// Sheet.h. A line-for-line port of the site's public/js/mince-face.js: change that first, then this file, then regenerate
// Tests/FaceGolden.h, which holds the site's own drawing.
#pragma once
#include "Sheet.h"

namespace mince::face
{
constexpr Ink accent = 0xf0c27a, wood = 0xa07a52, white = 0xf4f4f4, cream = 0xefe6d2, light = 0xbcbcbc, grey = 0x7a7a7a, dark = 0x4a4a4a, faint = 0x2e2e2e;
constexpr const char* title = "Mince";
constexpr Ink titleInk = 0xececec;
constexpr int titleX = 3, headerY = 1, makerRightX = 128;
constexpr double titleSize = 18.72; // px at 100%

// The small grid: the steps start at column I0, PER of them to a step; the rods' rows start at line L0, EACH lines to one.
constexpr int I0 = 21, PER = 10, L0 = 10, EACH = 5, FULL = steps * PER, END = L0 + EACH * numLanes;
// The same in house cells, for the window.
constexpr double X = I0 * fineW / 8, P = PER * fineW / 8, Y = L0 / 2.0, tall = EACH / 2.0, deck = 38.25, line = 35.75;

// ================================ Where things are ================================
struct Spot // in house cells, whole or not
{
    double x, y, w, h;
};
constexpr int numDials = 4, places[] { 3, 19, 36, 52, 68, 84, 101, 117 };
constexpr Spot knobAt(int i) { return { static_cast<double>(places[i]), deck, 12, 8 }; }
constexpr Spot nameAt(int l) { return { 3, Y + tall * l, 9, tall }; }
constexpr Spot swingSpot = knobAt(4), mixSpot = knobAt(7), patternSpot { 84, deck + 3.5, 12, 1 }, stepSpot { 101, deck + 3.5, 12, 1 };
constexpr Spot rollSpot { 112, line, 4, 1 }, undoSpot { 118, line, 4, 1 }, clearSpot { 124, line, 5, 1 };

// Which knob sits in which of the four places: what a clip's own drag turns has no dial. -1: none.
constexpr int placeOf(int lane, int i)
{
    const int k = i < mainKnob[lane] ? i : i + 1;
    return k < knobsOf[lane] ? k : -1;
}
// What a knob says. A size says what will really play in the clip it belongs to, a speed-up the size it ends on.
inline std::string reading(int l, int k, const Values& v, int total)
{
    const auto& knobs = lanes()[static_cast<std::size_t>(l)].knobs;
    const bool sized = l == Repeat || l == Reverse || l == Gate;
    if (k == 0 && sized) return knobs[0].say(total != 0 ? fit(l, v[0], total) : v[0]);
    if (k == 1 && sized) return v[1] == 0 ? "off" : knobs[0].say(total != 0 ? fit(l, ending(l, v), total) : ending(l, v));
    return knobs[static_cast<std::size_t>(k)].say(v[static_cast<std::size_t>(k)]);
}
constexpr const char* says[numLanes] { "plays it again and again", "plays it backwards", "slows it to a halt", "plays it at half speed", "chops holes in it", "dips it on every beat", "muffles it, or lets it out", "grinds it to bits", "makes it answer back", "puts it in a big room" };
constexpr const char* unitSaid[numLanes] { "", "", "", "", "", "%", " Hz", "%", "", "" };

// ================================ What is drawn ================================
using Pictures = std::array<float, numStages * wide>;
constexpr double notHeld = -1;
struct State
{
    Bank patterns {};
    int playing = 0, queued = -1, rate = 1, swing = 50, mix = 100;
    unsigned on = (1u << numLanes) - 1;
    std::int32_t seed = 1;
    std::string preset;
    int lane = Repeat, sel = -1, over = -1; // whose knobs are out; the clip they turn, or -1: the lane's all; the clip under the pointer
    std::array<Values, numLanes> brush {};
    bool ghosted = false, turning = false; // turning: the outlined clip is being dragged up or down
    Block ghost;
    unsigned holds = 0;
    std::array<double, numLanes> since {}; // the step a held lane was placed on, or notHeld
    bool canUndo = false;
    std::array<std::string, 2> hot; // the control under the pointer, and the one with the keyboard's ring
    double now = -1;                // the playhead, 0 to 1, or -1 when stopped
    std::int64_t bar = 0, loop = 0;
    Pictures heard {}, guess {}; // this pass, and what is to come: peaks, drawn gain times as tall
    std::array<std::uint8_t, wide> stale {}; // columns that were heard before the last edit
    double gain = 1;
    bool marked(const std::string& id) const { return id == hot[0] || id == hot[1]; }
    bool held(int l) const { return (holds >> l & 1) != 0; }
    const Pattern& blocks() const { return patterns[static_cast<std::size_t>(playing)]; }
    const Block* clip(int i) const { return i >= 0 && i < blocks().count ? &blocks()[i] : nullptr; }
};

inline int col(double u) { return I0 + static_cast<int>(nearest(u * PER)); }
// The same throw of the dice for the same place, every time.
inline double chance(std::initializer_list<int> all)
{
    std::uint32_t h = 2166136261u;
    for (const int v : all) h = (h ^ static_cast<std::uint32_t>(v + 77)) * 16777619u, h ^= h >> 13;
    h *= 0x5bd1e995u;
    return (h ^ (h >> 15)) / 4294967296.0;
}

// ---- what does not move: the frame, the rods and a mark at every beat
inline void still(Sheet& g)
{
    for (int j = L0 - 2; j <= END + 1; ++j)
        for (const int i : { I0 - 4, I0 - 3, I0 + FULL + 1, I0 + FULL + 2 }) g.fine(i, j, '#', tone(wood, 0.75));
    for (int i = I0 - 4; i <= I0 + FULL + 2; ++i)
        for (const int j : { L0 - 2, END + 1 }) g.fine(i, j, '=', tone(wood, 0.9));
    for (int l = 0; l < numLanes; ++l)
        for (int i = I0 - 2; i <= I0 + FULL; ++i)
        {
            const bool step = (i - I0) % PER == 0;
            g.fine(i, L0 + EACH * l + 2, step ? '+' : '-', tone(wood, step ? 0.9 : 0.5));
        }
    for (int k = 0; k <= steps; k += 4)
        for (int j = L0 - 1; j <= END; ++j)
            if ((j - L0) % EACH != 2) g.fine(col(k), j, ':', tone(wood, 0.5));
}

// A bead on its rod, w characters wide and h lines high, lit from the left.
inline void bead(Sheet& g, int i, int j, int w, int h, Ink k, std::string_view fill = "#+:")
{
    if (w < 2) return g.fine(i, j + 2, '|', k);
    const int r = (h - 1) / 2;
    for (int q = -r; q <= r; ++q)
        for (int a = 0; a < w; ++a)
        {
            const bool end = a == 0 || a == w - 1, rim = std::abs(q) == r && h > 1;
            const auto in = std::min(fill.size() - 1, static_cast<std::size_t>(static_cast<double>(a) / w * static_cast<double>(fill.size())));
            g.fine(i + a, j + 2 + q, rim ? (end ? (q < 0 ? '.' : '\'') : '-') : end ? (a != 0 ? ')' : '(') : fill[in], k);
        }
}

struct Clip // a block, or a stretch that is held, which begins and ends anywhere
{
    int l;
    double at, len;
    Values v;
    explicit Clip(const Block& b) : l(b.l), at(b.at), len(b.len), v(b.v) {}
    Clip(int lane, double from, double length, const Values& values) : l(lane), at(from), len(length), v(values) {}
};
struct Thing // where it starts and ends, in steps, which one it is, how far into the clip, how big (0 to 1), and an answer's strength
{
    double a, z;
    int n;
    double p = 0, size = 1, gain = 0;
};
using Cuts = std::vector<std::pair<double, double>>;
inline std::vector<Thing> things(const Clip& b, int u, const Cuts& parts)
{
    std::vector<Thing> out;
    const auto& v = b.v;
    const auto even = [&](int n, const auto& size) {
        for (int k = 0; k < n; ++k)
        {
            const double p = (k + 0.5) / n;
            out.push_back({ b.at + b.len * k / n, b.at + b.len * (k + 1) / n, k, p, size(p) });
        }
    };
    const auto one = [](double) { return 1.0; };
    if (b.l == Repeat || b.l == Reverse || b.l == Gate)
        for (const auto& [a, z] : parts) out.push_back({ a, b.l == Gate ? a + (z - a) * v[2] / 100 : z, static_cast<int>(out.size()) });
    else if (b.l == Stop)
    {
        even(std::max(3, static_cast<int>(nearest(b.len / 0.75))), one);
        if (v[3] == 1)
            for (auto& e : out) e.p = 1 - e.p; // it comes up to speed, where it does not slow down
    }
    else if (b.l == Duck)
        even(std::max(1, static_cast<int>(nearest(b.len * 2))), [&](double p) {
            const double beat = static_cast<double>(unitsOf[Duck][v[0]]) / u;
            return 1 - v[1] / 100.0 * std::max(0.0, 1 - std::fmod(p * b.len / beat, 1.0) / (0.35 + v[2] / 160.0));
        });
    else if (b.l == Filter) even(std::max(1, static_cast<int>(nearest(b.len * 2))), [&](double p) { return (v[0] + (v[1] - v[0]) * p) / 100; });
    else even(b.l == Echo ? 1 : std::max(1, static_cast<int>(nearest(b.l == Half ? b.len / 2 : b.len))), one);
    return out;
}
inline void beads(Sheet& g, int l, const Thing& e, Ink k)
{
    const int j = L0 + EACH * l, i = col(e.a), i1 = col(e.z), w = i1 - i, a = i + (w > 3 ? 1 : 0), n = w > 3 ? w - 1 : std::max(1, std::min(2, w));
    const int h = e.size < 0.4 ? 1 : e.size < (l == Duck ? 0.75 : 0.72) ? 3 : 5;
    const auto box = [&](const auto& fn) {
        for (int q = j; q < j + EACH; ++q)
            for (int c = i + 1; c < i1; ++c)
                if (const char t = fn(c, q); t != 0) g.fine(c, q, t, k);
    };
    if (l == Reverse)
        for (int c = i + 1; c + 4 <= i1; c += 5)
        {
            int q = j;
            for (const char* r : { "  /", " /=", "<==", " \\=", "  \\" }) g.row(c, q++, r, k);
        }
    else if (l == Stop) bead(g, a, j, n, e.p < 0.3 ? 5 : e.p < 0.7 ? 3 : 1, k, e.p < 0.7 ? "=-" : "-");
    else if (l == Half) bead(g, a, j, n, 5, k, "#*++::.");
    else if (l == Gate) bead(g, i, j, std::max(2, w), 5, k);
    else if (l == Duck) bead(g, a, j, n, h, k, "o");
    else if (l == Filter) bead(g, a, j, n, h, k, h == 1 ? "=" : "#+:");
    else if (l == Crush) box([](int c, int q) { return chance({ c, q, 3 }) < 0.78 ? "#%@[]/"[static_cast<int>(chance({ c, q }) * 6)] : '\0'; });
    else if (l == Echo) bead(g, i + 1, j, e.gain > 0 ? 3 + static_cast<int>(nearest(5 * e.gain)) : 9, e.gain <= 0 || e.gain > 0.5 ? 5 : e.gain > 0.22 ? 3 : 1, k, "@+:");
    else if (l == Verb) box([&](int c, int q) { return (c + q) % 2 != 0 && chance({ c, q, 5 }) < 0.95 - 0.15 * e.n ? 'o' : '\0'; });
    else bead(g, a, j, n, 5, k);
}

// ---- the words: the header, the line that says what is being touched, and the deck
struct Touched
{
    int l;
    std::string says, hint;
};
inline Touched touched(const State& s) // what the pointer is on, or else what is chosen: its lane, and what it is set to
{
    for (int l = 0; l < numLanes; ++l)
        if (s.marked("lane" + std::to_string(l)) || s.held(l)) return { l, "", s.held(l) ? "" : ", hold to hear it" };
    const auto* const b = !s.turning && s.over >= 0 ? s.clip(s.over) : s.ghosted ? &s.ghost : s.clip(s.sel);
    if (b == nullptr) return { s.lane, "", "" };
    return { b->l, (b->l == Stop ? lanes()[Stop].knobs[0].say(b->v[0]) : label(*b, s.rate)) + unitSaid[b->l], s.over >= 0 && !s.turning ? ", drag up or down to change it" : s.ghosted ? ", click to add it" : "" };
}
inline void words(Sheet& g, const State& s)
{
    const auto& blocks = s.blocks();
    const auto* const b = s.clip(s.sel);
    const auto& v = b != nullptr ? b->v : s.brush[static_cast<std::size_t>(s.lane)];
    const auto t = touched(s);
    const std::string name = lanes()[static_cast<std::size_t>(t.l)].id;
    g.put(52, 1, "<", s.marked("prev") ? white : grey), g.centre(54, 24, 1, s.preset, white, true), g.put(79, 1, ">", s.marked("next") ? white : grey), g.right(makerRightX, 1, "maxout.cc", dark);
    for (int l = 0; l < numLanes; ++l)
    {
        const bool on = s.marked("lane" + std::to_string(l)) || s.held(l);
        g.put(3, Y + tall * (l + 0.5) - 0.45, lanes()[static_cast<std::size_t>(l)].id, on ? white : l == t.l ? accent : grey, on || l == t.l);
    }
    const auto n = static_cast<double>(name.size()), m = static_cast<double>(t.says.size());
    g.put(3, line, name, accent, true), g.put(4 + n, line, t.says, white, true), g.put(5 + n + (m > 0 ? m + 1 : 0), line, says[t.l] + t.hint, grey);
    const auto word = [&](const Spot& at, const std::string& id, bool live, bool strong) { g.put(at.x, line, id, !live ? dark : s.marked(id) ? white : light, strong); };
    word(rollSpot, "roll", true, true), word(undoSpot, "undo", s.canUndo, false), word(clearSpot, "clear", blocks.count > 0, false);
    const auto whose = t.l == s.lane ? std::string() : std::string(lanes()[static_cast<std::size_t>(s.lane)].id) + " "; // the dials are still the other one's
    g.put(3, 37, whose, accent);
    g.put(3 + static_cast<double>(whose.size()), 37, std::string(61 - whose.size(), '-'), faint), g.put(68, 37, std::string(45, '-'), faint), g.put(117, 37, std::string(12, '-'), faint);
    const auto dial = [&](const std::string& id, int x, const std::string& called, const std::string& value, double norm, bool centred) {
        g.centre(x, 12, deck, called, s.marked(id) ? white : light), g.dials.push_back({ id, x + 6, static_cast<int>(4 * deck + 15), norm, centred }), g.centre(x, 12, deck + 7, value, cream, true);
    };
    for (int i = 0; i < numDials; ++i)
        if (const int k = placeOf(s.lane, i); k >= 0)
        {
            const auto& knob = lanes()[static_cast<std::size_t>(s.lane)].knobs[static_cast<std::size_t>(k)];
            dial("knob" + std::to_string(i), places[i], knob.label, reading(s.lane, k, v, b != nullptr ? b->len * unitsInStep[s.rate] : 0), static_cast<double>(v[static_cast<std::size_t>(k)] - knob.min) / (knob.max - knob.min), knob.centred);
        }
    dial("swing", places[4], "swing", std::to_string(s.swing), (s.swing - 50) / 25.0, false), dial("mix", places[7], "mix", std::to_string(s.mix) + "%", s.mix / 100.0, false);
    const auto pick = [&](int x, const std::string& called, const std::string& big, double size, Ink k, const std::string& under, const std::string& id, bool left, bool right) {
        g.centre(x, 12, deck, called, light), g.type(8 * (x + 6) - size * static_cast<double>(big.size()) / 2, 16 * (deck + 4) - size, big, k, false, size);
        g.put(x, deck + 3.5, "<", left ? (s.marked(id + "-") ? white : grey) : dark), g.put(x + 11, deck + 3.5, ">", right ? (s.marked(id + "+") ? white : grey) : dark), g.centre(x, 12, deck + 7, under, grey);
    };
    const bool waits = s.queued >= 0;
    pick(places[5], "pattern", std::string(1, static_cast<char>('a' + (waits ? s.queued : s.playing))), 30, waits ? accent : cream, waits ? "next bar" : "", "pattern", true, true);
    pick(places[6], "step", rates[s.rate], 16, cream, "", "rate", s.rate > 0, s.rate < 2);
}

inline void draw(Sheet& g, const State& s)
{
    still(g), words(g, s);
    const bool running = s.now >= 0;
    const double at = running ? s.now * steps : -1;
    const int head = static_cast<int>(std::floor(at * wide / steps)), u = unitsInStep[s.rate];
    const auto& blocks = s.blocks();
    const auto loud = [&](int stage, int k, bool whole) { // one small column of a picture
        double v = 0;
        const int from = static_cast<int>(std::floor(static_cast<double>(k * wide) / FULL)), to = std::min(wide - 1, std::max(from, static_cast<int>(std::ceil(static_cast<double>((k + 1) * wide) / FULL)) - 1));
        for (int c = from; c <= to; ++c) v = std::max(v, static_cast<double>((c < head && (whole || s.stale[static_cast<std::size_t>(c)] == 0) ? s.heard : s.guess)[static_cast<std::size_t>(stage * wide + c)]));
        return std::min(1.0, s.gain * v);
    };
    const auto works = [&](const Block& b) { return !running || plays(s.seed, s.bar, s.loop, b.l, b.at, b.chance()); };
    const auto isOn = [&](int l) { return (s.on >> l & 1) != 0; };
    enum How { Plain, Chosen, Over, Ghost, Held };
    const auto clip = [&](const Clip& b, How how, bool sounds = true) {
        const bool off = !isOn(b.l) || (how != Held && !sounds), live = how == Held || (running && how != Ghost && !off && at >= b.at && at < b.at + b.len);
        const Ink rest = tone(accent, off ? 0.36 : how == Ghost ? 0.5 : 1);
        Cuts cut;
        if (b.l == Repeat || b.l == Reverse || b.l == Gate)
        {
            std::array<double, mostSlices> ends {};
            const int n = slices(b.l, b.v, b.len * u, ends);
            double a = 0;
            for (int i = 0; i < n; ++i) cut.push_back({ b.at + a / u, b.at + ends[static_cast<std::size_t>(i)] / u }), a = ends[static_cast<std::size_t>(i)];
        }
        const auto all = things(b, u, cut);
        for (std::size_t n = 0; n < all.size(); ++n) beads(g, b.l, all[n], live && at >= all[n].a && at < (n < cut.size() ? cut[n].second : all[n].z) ? white : rest);
        if (how != Chosen && how != Over) return;
        const Ink k = how == Chosen ? white : accent; // its box, a line clear of the beads
        const int i0 = col(b.at), i1 = std::max(i0 + 1, col(b.at + b.len)), t = L0 + EACH * b.l - 1, z = t + EACH + 1;
        for (int j = t; j <= z; ++j)
            for (int i = i0; i <= i1; ++i)
            {
                const bool side = i == i0 || i == i1, end = j == t || j == z;
                if (side || end) g.fine(i, j, side && end ? '+' : side ? '|' : '-', k);
            }
    };
    for (const auto& b : blocks) // an echo's answers, until they are too faint
        if (b.l == Echo && isOn(Echo) && works(b))
        {
            const double d = static_cast<double>(unitsOf[Echo][b.v[0]]) / u;
            double gain = b.v[3] / 100.0;
            for (int n = 1; n < 12 && gain > 0.08; ++n, gain *= std::max(0.3, b.v[1] / 100.0))
            {
                const double a = b.at + n * d;
                if (a + 1 > steps) break;
                beads(g, Echo, { a, a + 1, n, 0, gain, gain }, running && at >= a && at < a + 0.8 ? white : tone(accent, 0.22 + 0.7 * gain));
            }
        }
    for (int k = 1; k < FULL; ++k) // the room, wherever it rings
        if (const double w = loud(stageWet + Verb - Echo, k, false); w > 0.006 && k % PER != 0)
            for (int j = L0 + EACH * Verb + 1; j < END; ++j)
                if ((I0 + k + END - j) % 2 != 0 && chance({ I0 + k, END - j, 5 }) < 0.15 + 1.6 * w) g.fine(I0 + k, j, w > 0.2 ? 'o' : '.', tone(accent, std::min(0.8, 0.2 + 1.1 * w)));
    for (int n = 0; n < blocks.count; ++n)
        if (n != s.sel) clip(Clip(blocks[n]), n == s.over ? Over : Plain, works(blocks[n]));
    if (s.ghosted) clip(Clip(s.ghost), Ghost, works(s.ghost));
    if (const auto* const b = s.clip(s.sel)) clip(Clip(*b), Chosen, works(*b));
    if (running)
        for (int l = 0; l < numLanes; ++l) // held: a clip that grows under the playhead
            if (const double a = s.since[static_cast<std::size_t>(l)]; s.held(l) && a >= 0 && at > a) clip({ l, a, at - a, s.brush[static_cast<std::size_t>(l)] }, Held);
    for (int k = 0; k < FULL; k += 2) // what comes out, hanging under the frame
    {
        const double length = loud(stageOut, k, true) * 6;
        const bool past = !running || static_cast<double>(k) / PER < at;
        for (int q = 0; q < 6 && q < length; ++q) g.fine(I0 + k, END + 3 + q, q >= length - 1 || q == 5 ? 'o' : '|', tone(accent, (past ? 1 : 0.4) * (1 - 0.08 * q)));
    }
    if (running)
    {
        const int c = col(at);
        for (int j = L0 - 1; j <= END; ++j) g.fine(c, j, '|', white);
        g.row(c - 1, L0 - 3, "\\_/", white), g.row(c - 1, END + 2, "/-\\", white);
    }
}
} // namespace mince::face

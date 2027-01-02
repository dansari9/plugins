// mince's face: thirteen lanes between their lines, one to an effect, over sixteen steps. A block is as long as the effect lasts,
// says the time it works in, and is divided by it. What comes out runs along the bottom. A pure drawing of the state it is given,
// on the sheet of Sheet.h. A line-for-line port of the site's public/js/mince-face.js: change that first, then this file, then
// regenerate Tests/FaceGolden.h, which holds the site's own drawing.
#pragma once
#include "Sheet.h"

namespace mince::face
{
constexpr Ink accent = 0xf0c27a, wood = 0xa07a52, white = 0xf4f4f4, cream = 0xefe6d2, light = 0xbcbcbc, grey = 0x7a7a7a, dark = 0x4a4a4a, faint = 0x2e2e2e;
constexpr const char* title = "Mince";
constexpr Ink titleInk = 0xececec;
constexpr int titleX = 3, headerY = 1, makerRightX = 128;
constexpr double titleSize = 18.72; // px at 100%

// The small grid: the steps start at column I0, PER of them to a step; a lane is the three lines from L0 + EACH l, and a line to
// part it from the next.
constexpr int I0 = 21, PER = 10, L0 = 8, EACH = 4, FULL = steps * PER, END = L0 + EACH * numLanes - 1, WAVE = 65;
// The same in house cells, for the window.
constexpr double X = I0 * fineW / 8, P = PER * fineW / 8, Y = (L0 - 0.5) / 2, tall = EACH / 2.0, deck = 38.25, line = 35.75;

// ================================ Where things are ================================
struct Spot // in house cells, whole or not
{
    double x, y, w, h;
};
constexpr int numDials = 4, places[] { 3, 19, 36, 52, 68, 84, 101, 117 };
constexpr Spot knobAt(int i) { return { static_cast<double>(places[i]), deck, 12, 8 }; }
constexpr Spot nameAt(int l) { return { 3, Y + tall * l, 8, tall }; }
constexpr Spot dotAt(int l) { return { 11, Y + tall * l, 3, tall }; } // switches the lane on and off
constexpr Spot swingSpot = knobAt(4), mixSpot = knobAt(7), patternSpot { 84, deck + 3.5, 12, 1 }, stepSpot { 101, deck + 3.5, 12, 1 };
constexpr Spot rollSpot { 112, line, 4, 1 }, undoSpot { 118, line, 4, 1 }, clearSpot { 124, line, 5, 1 };

// Which knob sits in which of the four places: the first is on the block itself. -1: none.
constexpr int placeOf(int lane, int i) { return i + 1 < knobsOf[lane] ? i + 1 : -1; }
// What a knob says. A size says what will really play in the block it belongs to, a speed-up the size it ends on.
inline std::string reading(int l, int k, const Values& v, int total)
{
    const auto& knobs = lanes()[static_cast<std::size_t>(l)].knobs;
    const bool sized = l == Repeat || l == Reverse || l == Gate;
    if (k == 0 && sized) return knobs[0].say(total != 0 ? fit(l, v[0], total) : v[0]);
    if (k == 1 && sized) return v[1] == 0 ? "off" : knobs[0].say(total != 0 ? fit(l, ending(l, v), total) : ending(l, v));
    return knobs[static_cast<std::size_t>(k)].say(v[static_cast<std::size_t>(k)]);
}
constexpr const char* says[numLanes] { "plays it again and again", "plays it backwards", "slows it to a halt", "plays it at half speed", "chops holes in it", "dips it on every beat", "muffles it, or lets it out", "grinds it to bits",
                                       "turns it to metal", "sweeps through it", "thickens it, or makes it whoosh", "makes it answer back", "puts it in a big room" };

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
    int lane = Repeat, sel = -1, over = -1; // whose knobs are out; the block they turn, or -1: the lane's all; the block under the pointer
    std::array<Values, numLanes> brush {};
    bool ghosted = false, turning = false; // turning: the chosen block is being dragged up or down
    Block ghost;
    unsigned holds = 0;
    std::array<double, numLanes> since {}; // the step a held lane was placed on, or notHeld
    bool canUndo = false;
    std::array<std::string, 2> hot; // the control under the pointer, and the one with the keyboard's ring
    double now = -1;                // the playhead, 0 to 1, or -1 when stopped
    std::int64_t bar = 0, loop = 0;
    Pictures heard {}, guess {}; // this pass, and what is to come: peaks, drawn gain times as tall
    double gain = 1;
    bool marked(const std::string& id) const { return id == hot[0] || id == hot[1]; }
    bool held(int l) const { return (holds >> l & 1) != 0; }
    bool isOn(int l) const { return (on >> l & 1) != 0; }
    const Pattern& blocks() const { return patterns[static_cast<std::size_t>(playing)]; }
    const Block* block(int i) const { return i >= 0 && i < blocks().count ? &blocks()[i] : nullptr; }
};

inline int col(double u) { return I0 + static_cast<int>(nearest(u * PER)); }

// ---- what does not move: the lines
inline void still(Sheet& g)
{
    for (int j = L0 - 1; j <= END; ++j)
    {
        const bool between = (j - L0 + 1) % EACH == 0;
        for (int i = I0; i <= I0 + FULL; ++i)
        {
            const bool step = (i - I0) % PER == 0, beat = (i - I0) % (4 * PER) == 0;
            if (between) g.fine(i, j, step ? '+' : '-', tone(wood, beat ? 0.8 : 0.45));
            else if (step) g.fine(i, j, beat ? '|' : ':', tone(wood, beat ? 0.65 : 0.3));
        }
    }
}

// ---- a block, or a stretch that is held, which begins and ends anywhere
struct Stretch
{
    int l;
    double at, len;
    Values v;
    bool held = false;
    explicit Stretch(const Block& b) : l(b.l), at(b.at), len(b.len), v(b.v) {}
    Stretch(int lane, double from, double length, const Values& values) : l(lane), at(from), len(length), v(values), held(true) {}
};
struct Inks
{
    Ink edge, body, lit, words;
    double now;
    bool mute;
};
// Its box, a mark wherever its time comes round, and what it says. A gate is only filled where it lets sound through.
inline void box(Sheet& g, const Stretch& b, int rate, const std::vector<double>& cuts, const Inks& k)
{
    const int i0 = col(b.at), i1 = std::max(i0 + 1, col(b.at + b.len)), top = L0 + EACH * b.l - 1;
    const double px = (i1 - i0) * fineW;
    const auto what = k.mute ? std::string() : label(b, rate, static_cast<int>(std::floor((px - 10) / 8)), b.held);
    const auto letters = static_cast<double>(what.size());
    const double x = i0 * fineW + fineW / 2 + std::min(12.0, (px - 8 * letters) / 2), open = b.l == Gate ? b.v[2] / 100.0 : 1;
    const int from = static_cast<int>(std::floor((x - 4) / fineW)), to = static_cast<int>(std::ceil((x + 8 * letters + 4) / fineW));
    std::size_t n = 0;
    for (int i = i0 + 1; i < i1; ++i)
    {
        while (n + 1 < cuts.size() && i >= col(cuts[n + 1])) ++n;
        const bool more = n + 1 < cuts.size(), mark = n > 0 && i == col(cuts[n]), here = k.now >= cuts[n] && (!more || k.now < cuts[n + 1]), under = !what.empty() && i >= from && i < to;
        const int a = std::max(i0, col(cuts[n]));
        const bool shut = i - a >= open * ((more ? col(cuts[n + 1]) : i1) - a);
        for (int j = top + 1; j < top + EACH; ++j) g.fine(i, j, under || (shut && !mark) ? ' ' : mark ? '|' : '#', mark ? k.edge : here ? k.lit : k.body);
        g.fine(i, top, mark ? '+' : '-', k.edge), g.fine(i, top + EACH, mark ? '+' : '-', k.edge);
    }
    for (int j = top; j <= top + EACH; ++j)
        for (const int i : { i0, i1 }) g.fine(i, j, j == top || j == top + EACH ? '+' : '|', k.edge);
    g.type(x, fineH * (top + 2.5) - 8, what, k.words, true);
}

// ---- the words: the header, the steps, the lanes' names, the line that says what is being touched, and the deck
struct Touched
{
    int l;
    std::string says, hint;
};
inline Touched touched(const State& s) // what the pointer is on, or else what is chosen: its lane, and what it is set to
{
    for (int l = 0; l < numLanes; ++l)
    {
        if (s.marked("on" + std::to_string(l))) return { l, "", s.isOn(l) ? ", click to switch it off" : ", click to switch it on" };
        if (s.marked("lane" + std::to_string(l)) || s.held(l)) return { l, "", s.held(l) ? "" : ", hold to hear it" };
    }
    const auto* const b = !s.turning && s.over >= 0 ? s.block(s.over) : s.ghosted ? &s.ghost : s.block(s.sel);
    if (b == nullptr) return { s.lane, "", "" };
    return { b->l, label(*b, s.rate) + (b->l == Filter ? " Hz" : ""), s.over >= 0 && !s.turning ? ", drag up or down to change it" : s.ghosted ? ", click to add it" : "" };
}
inline void words(Sheet& g, const State& s, double at)
{
    const auto& blocks = s.blocks();
    const auto* const b = s.block(s.sel);
    const auto& v = b != nullptr ? b->v : s.brush[static_cast<std::size_t>(s.lane)];
    const auto t = touched(s);
    const auto id = [](int l) { return std::string(lanes()[static_cast<std::size_t>(l)].id); };
    const auto name = id(t.l);
    g.put(52, 1, "<", s.marked("prev") ? white : grey), g.centre(54, 24, 1, s.preset, white, true), g.put(79, 1, ">", s.marked("next") ? white : grey), g.right(makerRightX, 1, "maxout.cc", dark);
    for (int k = 0; k < steps; ++k)
    {
        const bool here = static_cast<int>(std::floor(at)) == k;
        g.centre(X + P * k, P, Y - 1.1, std::to_string(k + 1), here ? white : k % 4 == 0 ? light : dark, here);
    }
    for (int l = 0; l < numLanes; ++l)
    {
        const bool lit = s.marked("lane" + std::to_string(l)) || s.held(l), on = s.isOn(l);
        const double y = Y + tall * (l + 0.5) - 0.5;
        g.put(3, y, id(l), !on ? dark : lit ? white : l == t.l ? accent : light, lit || l == t.l);
        g.put(12, y, on ? "o" : "-", s.marked("on" + std::to_string(l)) ? white : on ? accent : dark, true);
    }
    g.put(3, WAVE / 2.0 - 0.5, "out", grey);
    const auto n = static_cast<double>(name.size()), m = static_cast<double>(t.says.size());
    g.put(3, line, name, accent, true), g.put(4 + n, line, t.says, white, true), g.put(5 + n + (m > 0 ? m + 1 : 0), line, says[t.l] + t.hint, grey);
    const auto word = [&](const Spot& where, const std::string& what, bool live, bool strong) { g.put(where.x, line, what, !live ? dark : s.marked(what) ? white : light, strong); };
    word(rollSpot, "roll", true, true), word(undoSpot, "undo", s.canUndo, false), word(clearSpot, "clear", blocks.count > 0, false);
    const auto whose = t.l == s.lane ? std::string() : id(s.lane) + " "; // the dials are still the other one's
    g.put(3, 37, whose, accent);
    g.put(3 + static_cast<double>(whose.size()), 37, std::string(61 - whose.size(), '-'), faint), g.put(68, 37, std::string(45, '-'), faint), g.put(117, 37, std::string(12, '-'), faint);
    const auto dial = [&](const std::string& which, int x, const std::string& called, const std::string& value, double norm, bool centred) {
        g.centre(x, 12, deck, called, s.marked(which) ? white : light), g.dials.push_back({ which, x + 6, static_cast<int>(4 * deck + 15), norm, centred }), g.centre(x, 12, deck + 7, value, cream, true);
    };
    for (int i = 0; i < numDials; ++i)
        if (const int k = placeOf(s.lane, i); k >= 0)
        {
            const auto& knob = lanes()[static_cast<std::size_t>(s.lane)].knobs[static_cast<std::size_t>(k)];
            dial("knob" + std::to_string(i), places[i], knob.label, reading(s.lane, k, v, b != nullptr ? b->len * unitsInStep[s.rate] : 0), static_cast<double>(v[static_cast<std::size_t>(k)] - knob.min) / (knob.max - knob.min), knob.centred);
        }
    dial("swing", places[4], "swing", std::to_string(s.swing), (s.swing - 50) / 25.0, false), dial("mix", places[7], "mix", std::to_string(s.mix) + "%", s.mix / 100.0, false);
    const auto pick = [&](int x, const std::string& called, const std::string& big, Ink k, const std::string& under, const std::string& which, bool left, bool right) {
        g.centre(x, 12, deck, called, light), g.type(8 * (x + 6) - 8 * static_cast<double>(big.size()), 16 * (deck + 4) - 16, big, k, false, 16);
        g.put(x, deck + 3.5, "<", left ? (s.marked(which + "-") ? white : grey) : dark), g.put(x + 11, deck + 3.5, ">", right ? (s.marked(which + "+") ? white : grey) : dark), g.centre(x, 12, deck + 7, under, grey);
    };
    const bool waits = s.queued >= 0;
    pick(places[5], "pattern", std::string(1, "ABCDEFGH"[waits ? s.queued : s.playing]), waits ? accent : cream, waits ? "next bar" : "", "pattern", true, true);
    pick(places[6], "step", rates[s.rate], cream, "", "rate", s.rate > 0, s.rate < 2);
}

inline void draw(Sheet& g, const State& s)
{
    const bool running = s.now >= 0;
    const double at = running ? s.now * steps : -1;
    const int head = static_cast<int>(std::floor(at * wide / steps)), u = unitsInStep[s.rate];
    const auto& blocks = s.blocks();
    still(g), words(g, s, at);
    const auto works = [&](const Block& b) { return !running || plays(s.seed, s.bar, s.loop, b.l, b.at, b.chance()); };
    const auto marks = [&](const Stretch& b) { // where its time comes round, in steps
        const int l = b.l;
        const double end = b.at + b.len, size = unitsOf[l][numUnits[l] > 0 ? b.v[0] : 0];
        const bool cut = l == Repeat || l == Reverse || l == Half || l == Gate;
        std::vector<double> out { b.at };
        if (b.held && cut) // as long as it takes, one size after another
        {
            const double d = (size > 0 ? size : 16) / u;
            do out.push_back(out.back() + d);
            while (out.back() < end);
        }
        else if (cut)
        {
            std::array<double, mostSlices> ends {};
            const int n = slices(l, b.v, b.len * u, ends);
            for (int i = 0; i + 1 < n; ++i) out.push_back(b.at + ends[static_cast<std::size_t>(i)] / u);
        }
        else if (l == Duck || l == Echo)
            for (double q = b.at + size / u; q < end; q += size / u) out.push_back(q);
        else if (l == Phaser || l == Mod) // these keep to the song
            for (double d = size / u, q = d * (std::floor(b.at / d) + 1); q < end; q += d) out.push_back(q);
        return out;
    };
    enum How { Plain, Chosen, Over, Ghost };
    const auto placed = [&](int l) { return s.since[static_cast<std::size_t>(l)]; };
    const auto ruled = [&](int l) { return running && s.held(l) && placed(l) >= 0 && at > placed(l); }; // a lane that is held plays that, and none of its blocks
    const auto block = [&](const Stretch& b, How how, bool sounds = true) {
        const bool off = !b.held && (!s.isOn(b.l) || !sounds || ruled(b.l)), live = b.held || (running && how != Ghost && !off && at >= b.at && at < b.at + b.len);
        const double t = off ? 0.4 : how == Ghost ? 0.55 : 1;
        box(g, b, s.rate, marks(b), { how == Chosen ? white : how == Over ? cream : tone(accent, 0.85 * t), tone(accent, (live ? 0.5 : 0.34) * t), tone(accent, 1), live || how == Chosen ? white : tone(accent, t), live ? at : -1, !b.held && ruled(b.l) && b.at < at && b.at + b.len > placed(b.l) });
    };
    for (int n = 0; n < blocks.count; ++n)
        if (n != s.sel) block(Stretch(blocks[n]), n == s.over ? Over : Plain, works(blocks[n]));
    if (s.ghosted) block(Stretch(s.ghost), Ghost, works(s.ghost));
    if (const auto* const b = s.block(s.sel)) block(Stretch(*b), Chosen, works(*b));
    for (int l = 0; l < numLanes; ++l) // held: a block that grows under the playhead
        if (ruled(l)) block({ l, placed(l), at - placed(l), s.brush[static_cast<std::size_t>(l)] }, Plain);
    for (int k = 0; k < FULL; ++k) // what comes out: as far as it has been heard, then as it will be
    {
        const int from = static_cast<int>(std::floor(static_cast<double>(k * wide) / FULL)), to = std::min(wide - 1, std::max(from, static_cast<int>(std::ceil(static_cast<double>((k + 1) * wide) / FULL)) - 1));
        const Ink ink = tone(accent, !running || static_cast<double>(k) / PER < at ? 0.9 : 0.4);
        double w = 0;
        for (int c = from; c <= to; ++c) w = std::max(w, static_cast<double>((c < head ? s.heard : s.guess)[static_cast<std::size_t>(stageOut * wide + c)]));
        const double high = 3 * std::min(1.0, s.gain * w);
        g.fine(I0 + k, WAVE - 1, high > 0.1 ? '|' : '-', high > 0.1 ? ink : tone(wood, 0.4)); // the middle line
        for (int q = 1; q < 3 && q < high + 0.5; ++q)
            for (const int j : { WAVE - 1 - q, WAVE - 1 + q }) g.fine(I0 + k, j, q < high - 0.5 ? '|' : j < WAVE ? '.' : '\'', ink);
    }
    if (running)
        for (int c = col(at), j = L0; j < WAVE + 2; ++j)
            if (j < END || j > END + 1) g.fine(c, j, '|', white);
}
} // namespace mince::face

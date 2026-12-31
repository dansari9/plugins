// mince's face: one lane per effect, every block a clip with its own sound in it. A pure drawing of the state it is given, in
// cells of 8 x 16 px, with no JUCE in it. A line-for-line port of the site's public/js/mince-face.js, of the parts of cells.js and
// grid.js it draws on, and of bigknob.js: change those first, then this file, then regenerate Tests/FaceGolden.h, which
// holds the site's own cells. Dots live in a 264 x 188 space, two across and four down per cell, each with its own ink and
// radius (percent of a cell's width).
#pragma once
#include "Engine.h"

namespace mince::face
{
constexpr int columns = 132, rows = 47;
constexpr int X = 17, P = 7, Y = 4, tall = 3, deck = 38; // the steps: first column, columns in one; the lanes: first row, rows in one
constexpr const char* title = "Mince";
constexpr int titleX = 3, headerY = 1, makerRightX = 128;
constexpr double titleSize = 18.72; // px at 100%

using Ink = std::uint32_t; // 0xRRGGBB
constexpr Ink none = 0xff000000;
namespace ink
{
constexpr Ink page = 0x0d0d0d, white = 0xececec, cream = 0xefe6d2, light = 0xbcbcbc, grey = 0x7a7a7a, dark = 0x454545, rule = 0x2c2c2c;
constexpr Ink lane[] { 0xff4f9a, 0xff6054, 0xff7f3f, 0xffa53d, 0xffc83d, 0x8fd66b, 0x4fd6c8, 0x5ec8ff, 0x6f8bff, 0xb08bff };
}
inline Ink mix(Ink a, Ink b, double t)
{
    Ink out = 0;
    for (int shift = 16; shift >= 0; shift -= 8)
    {
        const int p = static_cast<int>(a >> shift & 255), q = static_cast<int>(b >> shift & 255);
        out |= static_cast<Ink>(static_cast<int>(nearest(p + (q - p) * t))) << shift;
    }
    return out;
}
inline Ink lit(Ink c, double t) { return mix(ink::page, c, t); }

// ================================ The grid ================================
struct Spot
{
    int x, y, w, h;
};
struct Dot
{
    Ink ink = 0;
    std::uint8_t radius = 0; // 0: no dot
    bool operator==(const Dot& o) const { return ink == o.ink && radius == o.radius; }
};
struct Edge // a gap of page colour and then a line, on some of a cell's sides
{
    std::uint8_t sides = 0, gap = 0, halves = 0; // sides: 1 top, 2 right, 4 bottom, 8 left; halves: the line's width in half pixels
    Ink line = none;
    bool operator==(const Edge& o) const { return sides == o.sides && gap == o.gap && halves == o.halves && line == o.line; }
};
struct Cell
{
    char32_t c = U' ', left = 0; // left: half-cell centring, the previous glyph drawn in this cell's left half
    Ink ink = none, bg = none;
    bool bold = false;
    std::uint8_t line = 0; // 1: a rule through the middle
    Edge edge;
    std::array<Dot, 8> dots {};
    bool operator==(const Cell& o) const
    {
        return c == o.c && left == o.left && ink == o.ink && bg == o.bg && bold == o.bold && line == o.line && edge == o.edge && dots == o.dots;
    }
    bool operator!=(const Cell& o) const { return !(*this == o); }
};
inline std::u32string decode(const std::string& s) // UTF-8
{
    std::u32string out;
    for (std::size_t i = 0; i < s.size();)
    {
        const auto b = static_cast<unsigned char>(s[i++]);
        const int more = b < 0x80 ? 0 : b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
        char32_t c = more == 0 ? b : static_cast<char32_t>(b & (0x3f >> more));
        for (int k = 0; k < more && i < s.size(); ++k) c = (c << 6) | (static_cast<unsigned char>(s[i++]) & 0x3fu);
        out.push_back(c);
    }
    return out;
}
struct Box
{
    Ink bg = none, line = none;
    int gap = 1;
    double lw = 1;
};
struct Grid
{
    std::vector<Cell> cells = std::vector<Cell>(static_cast<std::size_t>(columns * rows));

    void clear() { std::fill(cells.begin(), cells.end(), Cell {}); }
    static bool inside(int x, int y) { return x >= 0 && x < columns && y >= 0 && y < rows; }
    Cell& at(int x, int y) { return cells[static_cast<std::size_t>(y * columns + x)]; }
    const Cell& at(int x, int y) const { return cells[static_cast<std::size_t>(y * columns + x)]; }

    void put(int x, int y, const std::u32string& s, Ink fg, bool bold = false, Ink bg = none) // it owns its cells: fill and dots go
    {
        for (const auto c : s)
            if (const int i = x++; inside(i, y))
            {
                auto& cell = at(i, y);
                cell.c = c, cell.ink = fg, cell.bg = bg, cell.bold = bold, cell.left = 0, cell.dots = {};
            }
    }
    void put(int x, int y, const std::string& s, Ink fg, bool bold = false) { put(x, y, decode(s), fg, bold); }
    // Centred in w cells; an odd remainder centres on the half cell.
    void centre(int x, int w, int y, const std::string& text, Ink fg, bool bold = false)
    {
        const auto s = decode(text).substr(0, static_cast<std::size_t>(w));
        const int len = static_cast<int>(s.size());
        x += (w - len) / 2;
        put(x, y, s, fg, bold);
        if ((w - len) % 2 == 0) return;
        for (int k = 0; k <= len; ++k)
            if (inside(x + k, y))
            {
                auto& cell = at(x + k, y);
                cell.c = k < len ? s[static_cast<std::size_t>(k)] : U' ', cell.left = k > 0 ? s[static_cast<std::size_t>(k - 1)] : U' ';
                cell.ink = fg, cell.bold = bold, cell.bg = none, cell.dots = {};
            }
    }
    void right(int x, int y, const std::string& text, Ink fg)
    {
        const auto s = decode(text);
        put(x - static_cast<int>(s.size()) + 1, y, s, fg);
    }
    void rule(int x0, int x1, int y)
    {
        for (int x = x0; x < x1; ++x)
            if (inside(x, y)) at(x, y).line = 1;
    }
    void dot(int dx, int dy, Ink fg, int radius)
    {
        if (dx < 0 || dx >= 2 * columns || dy < 0 || dy >= 4 * rows) return;
        at(dx >> 1, dy >> 2).dots[static_cast<std::size_t>((dy & 3) * 2 + (dx & 1))] = { fg, static_cast<std::uint8_t>(radius) };
    }
    void text(int x, int y, const std::string& s, Ink fg, bool bold = false) // over whatever fill is there
    {
        for (const auto c : decode(s))
            if (const int i = x++; inside(i, y))
            {
                auto& cell = at(i, y);
                cell.c = c, cell.ink = fg, cell.bold = bold, cell.left = 0;
            }
    }
    void box(int x, int y, int w, int h, const Box& o) // w x h cells filled, inside a gap of page colour and a line
    {
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                if (inside(x + i, y + j))
                {
                    auto& cell = at(x + i, y + j);
                    cell.bg = o.bg, cell.edge = {};
                    const int sides = (j == 0 ? 1 : 0) | (i == w - 1 ? 2 : 0) | (j == h - 1 ? 4 : 0) | (i == 0 ? 8 : 0);
                    if (sides == 0 || (o.gap == 0 && o.line == none)) continue;
                    cell.edge = { static_cast<std::uint8_t>(sides), static_cast<std::uint8_t>(o.gap), static_cast<std::uint8_t>(2 * o.lw), o.line };
                }
    }
};

// The house's dial (bigknob.js): the halftone face, 91 dots of ring in the value's arc, 25 ticks, a needle of dots in white.
// xc: its centre in cells (a cell boundary); cy: in dots down the grid.
inline void bigKnob(Grid& g, int xc, int cy, double norm, Ink ink, bool centred)
{
    constexpr double k = 0.62;
    const double cx = 2 * xc - 0.5, v = std::min(1.0, std::max(0.0, norm));
    const auto put = [&](double px, double py, Ink c, int r) { g.dot(static_cast<int>(nearest(cx + (px - 19.5) * k)), static_cast<int>(nearest(cy + (py - 20) * k)), c, r); };
    const auto mark = [&](double a, double r, Ink c, int size) { put(nearest(19.5 + r * std::sin(a)), nearest(20 - r * std::cos(a)), c, size); };
    const auto angle = [](double t) { return (t - 0.5) * pi * 1.5; };
    for (int dy = -14; dy <= 14; ++dy)
        for (int dx = -14; dx <= 14; ++dx)
            if (dx * dx + dy * dy <= 192 && (dx + dy) % 3 == 0) put(nearest(19.5 + dx), nearest(20.0 + dy), dx - dy > 3 ? 0x2d2c30 : 0x201f23, 8);
    for (int i = 0; i <= 90; ++i)
    {
        const double t = i / 90.0;
        mark(angle(t), 16, (centred ? t >= std::min(0.5, v) && t <= std::max(0.5, v) : t <= v) ? ink : ink::dark, 13);
    }
    for (int i = 0; i <= 24; ++i) mark(angle(i / 24.0), 18, i % 6 == 0 ? ink::grey : 0x2a2a2a, 8);
    for (int r = 1; r <= 12; ++r) mark(angle(v), r, ink::white, 12);
}

// ================================ Where things are ================================
constexpr Spot knobAt(int i) { return { 4 + 14 * i, deck, 12, 8 }; }
constexpr Spot padAt(int i) { return { 77 + (i % 4) * 5, deck + (i >> 2) * 2, 5, 2 }; }
constexpr Spot stepSpot { 77, 43, 10, 1 }, swingSpot { 90, 43, 8, 1 }, mixSpot { 115, deck, 12, 8 };
constexpr int words = 103, more = 109;
// Which knob sits in which of the five places: the chance is always the last. -1: none.
constexpr int placeOf(int lane, int i) { return i == 4 ? knobsOf[lane] - 1 : i < knobsOf[lane] - 1 ? i : -1; }

// What a knob says. A size says what will really play in the block it belongs to, a speed-up the size it ends on.
inline std::string reading(int l, int k, const Values& v, int total)
{
    const auto& knobs = lanes()[static_cast<std::size_t>(l)].knobs;
    if (k == 0 && (l == Repeat || l == Reverse || l == Gate)) return knobs[0].say(total != 0 ? fit(l, v[0], total) : v[0]);
    if (k == 1 && (l == Repeat || l == Reverse || l == Gate)) return v[1] == 0 ? "off" : knobs[0].say(total != 0 ? fit(l, ending(l, v), total) : ending(l, v));
    return knobs[static_cast<std::size_t>(k)].say(v[static_cast<std::size_t>(k)]);
}

using Pictures = std::array<float, numStages * wide>;
constexpr double notHeld = -1;
struct State
{
    Bank patterns {};
    int playing = 0, queued = -1, rate = 1, swing = 50, mix = 100;
    unsigned on = (1u << numLanes) - 1;
    std::int32_t seed = 1;
    std::string preset;
    int lane = Repeat, sel = -1; // whose knobs are out; the block they turn, or -1: the lane's all
    std::array<Values, numLanes> brush {};
    bool ghosted = false, turning = false; // turning: the outlined clip is being dragged up or down
    Block ghost;
    unsigned holds = 0;
    std::array<double, numLanes> since {}; // the step a held lane was placed on, or notHeld
    bool rec = false, latch = false, canUndo = false, canRedo = false;
    std::array<std::string, 2> hot; // the control under the pointer, and the one with the keyboard's ring
    double now = -1;                // the playhead, 0 to 1, or -1 when stopped
    std::int64_t bar = 0, loop = 0;
    Pictures heard {}, guess {}; // this pass, and what is to come: peaks, drawn gain times as tall
    std::array<std::uint8_t, wide> stale {}; // columns that were heard before the last edit
    double gain = 1;
    bool marked(const std::string& id) const { return id == hot[0] || id == hot[1]; }
    const Pattern& blocks() const { return patterns[static_cast<std::size_t>(playing)]; }
};

inline void draw(Grid& g, const State& s)
{
    using namespace ink;
    const auto pic = [](const Pictures& p, int stage, int c) { return static_cast<double>(p[static_cast<std::size_t>(stage * wide + c)]); };
    const bool running = s.now >= 0;
    const double at = running ? s.now * steps : -1;
    const auto& blocks = s.blocks();
    const int head = static_cast<int>(std::floor(at * wide / steps));
    const auto laneSound = [&](int stage, int c) { return pic(c < head && s.stale[static_cast<std::size_t>(c)] == 0 ? s.heard : s.guess, stage, c); };
    const auto whole = [&](int stage, int c) { return pic(c < head ? s.heard : s.guess, stage, c); };
    // the header
    g.put(52, 1, "<", s.marked("prev") ? white : grey), g.centre(54, 24, 1, s.preset, white, true), g.put(79, 1, ">", s.marked("next") ? white : grey);
    g.right(makerRightX, 1, "maxout.cc", dark);
    for (int k = 0; k < steps; ++k)
    {
        const bool onBeat = k % 4 == 0;
        g.put(X + k * P, 3, std::u32string(1, onBeat ? U'\u2538' : U'\u2534'), onBeat ? grey : dark);
        if (onBeat) g.put(X + k * P + 1, 3, std::to_string(k / 4 + 1), grey, true);
    }

    // A stretch of sound, mirrored about the middle of h rows; a column of dots is a column of the picture.
    const auto shape = [&](const auto& from, int stage, int y, int h, double a, double z, const auto& inkOf, int r) {
        const double mid = 4 * y + 2 * h - 0.5;
        for (int c = std::max(0, static_cast<int>(nearest(a * wide / steps))); c < std::min(wide, static_cast<int>(nearest(z * wide / steps))); ++c)
        {
            const double v = s.gain * from(stage, c);
            const int n = std::max(1, static_cast<int>(std::min(2.0 * h, nearest(std::pow(v, 1.2) * 2.2 * h))));
            const Ink col = v < 0.0025 ? mix(inkOf(c), page, 0.6) : inkOf(c);
            for (int k = 0; k < n; ++k) g.dot(2 * X + c, static_cast<int>(std::floor(mid - k)), col, r), g.dot(2 * X + c, static_cast<int>(std::ceil(mid + k)), col, r);
        }
    };
    for (int l = 0; l < numLanes; ++l)
    {
        const int y = Y + tall * l;
        const Ink own = lane[l];
        const bool out = l == s.lane, held = (s.holds >> l & 1) != 0, onNow = (s.on >> l & 1) != 0;
        const std::string id = lanes()[static_cast<std::size_t>(l)].id, n = std::to_string(l);
        if (out) g.put(3, y, std::u32string(12, U'\u2594'), own);
        if (held) g.put(3, y + 1, std::u32string(12, U' '), page, false, own), g.text(4, y + 1, id, page, true);
        else g.put(3, y + 1, id, !onNow ? dark : s.marked("lane" + n) ? white : own, true);
        g.put(3, y + 2, std::u32string(1, onNow ? U'\u25cf' : U'\u00b7'), s.marked("on" + n) ? white : onNow ? lit(own, 0.75) : grey);
        if (out) g.put(5, y + 2, "open", onNow ? white : grey);
        for (int k = 0; k < steps; ++k) g.box(X + k * P, y, P, tall, { k % 8 < 4 ? 0x141414u : 0x111111u });
        shape(laneSound, l + 1, y + 1, 2, 0, steps, [](int) { return Ink { 0x2b2b2b }; }, 11);
        if (l >= Echo)
            for (int c = 0; c < wide; ++c) // what rings on, wherever it rings, until it is 48 dB down
            {
                const double v = s.gain * laneSound(stageWet + l - Echo, c);
                if (v < 0.004) continue;
                const int height = std::max(1, static_cast<int>(std::min(4.0, nearest(4.4 * std::pow(v, 0.8)))));
                const Ink col = lit(own, v > 0.2 ? 0.75 : v > 0.05 ? 0.6 : v > 0.015 ? 0.45 : 0.3);
                const double m = 4 * y + 7.5;
                for (int k = 0; k < height; ++k) g.dot(2 * X + c, static_cast<int>(std::floor(m - k)), col, 15), g.dot(2 * X + c, static_cast<int>(std::ceil(m + k)), col, 15);
            }
    }
    const auto clip = [&](const Block& b, bool chosen) {
        const int y = Y + tall * b.l, x = X + b.at * P, w = b.len * P;
        const Ink own = lane[b.l];
        const bool sits = running && !plays(s.seed, s.bar, s.loop, b.l, b.at, b.chance()), off = (s.on >> b.l & 1) == 0 || sits, onNow = !off && running && at >= b.at && at < b.at + b.len;
        if (!off)
            for (int i = 0; i < w; ++i)
                for (int j = 1; j < tall; ++j) g.at(x + i, y + j).dots = {};
        g.box(x, y, w, tall, { off ? 0x141414 : lit(own, 0.2), chosen ? white : lit(own, off ? 0.35 : 0.75), 1, chosen ? 1.5 : 1.0 });
        if (!off)
            for (int i = 0; i < w; ++i) g.at(x + i, y).bg = onNow ? white : own;
        const auto full = s.turning && chosen && b.l == Stop ? lanes()[Stop].knobs[0].say(b.v[0]) : label(b, s.rate), text = static_cast<int>(full.size()) <= w - 2 ? full : full.substr(0, full.find('>'));
        g.text(x + 1, y, text, off ? lit(own, 0.6) : page, true);
        if (b.chance() < 100 && static_cast<int>(text.size()) <= w - 3) g.text(x + w - 2, y, "?", off ? lit(own, 0.6) : page, true);
        if (!off) shape(laneSound, b.l + 1, y + 1, 2, b.at + 0.1, b.at + b.len - 0.1, [&](int c) { return onNow && c < head ? white : own; }, 23);
    };
    for (int i = 0; i < blocks.count; ++i)
        if (i != s.sel) clip(blocks[i], s.sel < 0 && blocks[i].l == s.lane);
    if (s.ghosted)
    {
        const auto& b = s.ghost;
        const int x = X + b.at * P, y = Y + tall * b.l;
        const auto text = label(b, s.rate);
        g.box(x, y, b.len * P, tall, { 0x1c1c1c, lit(lane[b.l], 0.6) }), g.text(x + 1, y, text.substr(0, text.find('>')), lit(lane[b.l], 0.8), true);
    }
    const bool one = s.sel >= 0 && s.sel < blocks.count;
    if (one) clip(blocks[s.sel], true);
    // held: a clip that grows under the playhead
    if (running)
        for (int l = 0; l < numLanes; ++l)
            if (const double a = s.since[static_cast<std::size_t>(l)]; (s.holds >> l & 1) != 0 && a >= 0)
            {
                const int c0 = static_cast<int>(std::floor(2 * P * a)), w = std::max(1, static_cast<int>(std::ceil((head - c0) / 2.0))), x = X + (c0 >> 1), y = Y + tall * l;
                if (head < c0) continue;
                for (const auto& b : blocks) // what it covers loses its name, not half of it
                    if (b.l == l && X + P * b.at < x + w && X + P * (b.at + b.len) > x)
                        for (int i = 0; i < P * b.len; ++i) g.text(X + P * b.at + i, y, " ", page);
                g.box(x, y, w, tall, { lit(lane[l], 0.2), white, 0 });
                for (int i = 0; i < w; ++i)
                    if (Grid::inside(x + i, y))
                    {
                        g.at(x + i, y).bg = white;
                        for (int j = 1; j < tall; ++j) g.at(x + i, y + j).dots = {};
                        g.text(x + i, y, " ", page);
                    }
                const auto t = lanes()[static_cast<std::size_t>(l)].knobs[0].say(s.brush[static_cast<std::size_t>(l)][0]);
                if (static_cast<int>(t.size()) < w - 1) g.text(x + 1, y, t, page, true);
                shape(whole, l + 1, y + 1, 2, a, static_cast<double>(head) * steps / wide, [](int) { return Ink { white }; }, 23);
            }
    g.put(3, Y + tall * numLanes + 1, "out", cream, true);
    shape(whole, stageOut, Y + tall * numLanes, 3, 0, steps, [&](int c) { return !running || c < head ? cream : Ink { 0x4a463f }; }, 17);
    if (running)
        for (int y = 4 * Y; y < 4 * (Y + tall * numLanes + 3); ++y) g.dot(2 * X + std::min(wide - 1, head), y, white, 12);

    // the deck
    g.rule(3, 129, deck - 1);
    const auto dial = [&](const Spot& p, const std::string& id, const std::string& name, const std::string& value, double norm, Ink own, bool centred) {
        g.centre(p.x, p.w, p.y, name, s.marked(id) ? white : light), bigKnob(g, p.x + 6, 4 * (p.y + 4) - 1, norm, own, centred), g.centre(p.x, p.w, p.y + 7, value, cream, true);
    };
    const auto& v = one ? blocks[s.sel].v : s.brush[static_cast<std::size_t>(s.lane)];
    for (int i = 0; i < numKnobs; ++i)
    {
        const int k = placeOf(s.lane, i);
        if (k < 0) continue;
        const auto& n = lanes()[static_cast<std::size_t>(s.lane)].knobs[static_cast<std::size_t>(k)];
        dial(knobAt(i), "knob" + std::to_string(i), n.label, reading(s.lane, k, v, one ? blocks[s.sel].len * unitsInStep[s.rate] : 0), static_cast<double>(v[static_cast<std::size_t>(k)] - n.min) / (n.max - n.min), lane[s.lane], n.centred);
    }
    for (int i = 0; i < numPatterns; ++i)
    {
        const auto p = padAt(i);
        const bool onNow = i == s.playing, next = i == s.queued, full = s.patterns[static_cast<std::size_t>(i)].count > 0;
        g.box(p.x, p.y, p.w, p.h, { onNow ? cream : full ? 0x2b2b2bu : 0x171717u, next ? cream : none, 1, 1.5 });
        g.text(p.x + 2, p.y, std::string(1, static_cast<char>('a' + i)), onNow ? page : next || s.marked("pad" + std::to_string(i)) ? white : full ? light : dark, true);
    }
    const auto& t = stepSpot;
    g.put(t.x, t.y, "<", s.rate > 0 ? (s.marked("rate-") ? white : grey) : dark), g.centre(t.x + 1, t.w - 2, t.y, rates[s.rate], cream, true);
    g.put(t.x + t.w - 1, t.y, ">", s.rate < 2 ? (s.marked("rate+") ? white : grey) : dark);
    g.put(swingSpot.x, swingSpot.y, "swing", s.marked("swing") ? white : grey), g.put(swingSpot.x + 6, swingSpot.y, std::to_string(s.swing), cream, true);
    const auto word = [&](int x, int y, const std::string& id, bool live, bool strong = false) { g.put(x, y, id, !live ? dark : s.marked(id) || strong ? white : grey, strong); };
    const auto lamp = [&](int y, const std::string& id, bool onNow, Ink own) {
        g.put(words, y, std::u32string(1, onNow ? U'\u25cf' : U'\u00b7'), onNow ? own : grey), g.put(words + 2, y, id, onNow || s.marked(id) ? white : grey, onNow);
    };
    word(words, deck, "roll", true, true), word(more, deck, "clear", blocks.count > 0), word(words, deck + 2, "undo", s.canUndo), word(more, deck + 2, "redo", s.canRedo);
    lamp(deck + 4, "rec", s.rec, 0xff3d1f), lamp(deck + 6, "latch", s.latch, cream);
    dial(mixSpot, "mix", "mix", std::to_string(s.mix) + "%", s.mix / 100.0, cream, false);
}
} // namespace mince::face

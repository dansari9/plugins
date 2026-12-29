// The Starling face: the site panel's 132 x 47 character grid, its canopy, its murmuration and its ten knobs, with no JUCE
// in it. A line-by-line port of the site's js/starling (face.js, model.js, flock.js, treetops.js), the parts of
// js/liven/ascii/ascii.js it uses (Grid, drawDial) and dsp/starling-core.js's travel curves, so the plug-in and the site
// draw the same cells and dots and read the same labels: Tests/FaceGolden.h holds the site's own output.
// Change the site first, then this file, then regenerate the goldens. Dots live in a 264 x 188 space, two across and four
// down per cell, each with its own ink and radius (percent of a cell's width).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starling::face
{
constexpr int cols = 132, rows = 47;
constexpr double pi = 3.141592653589793, tau = 2 * pi;
using Ink = std::uint32_t; // 0xRRGGBB

namespace ink
{
constexpr Ink page = 0x0d0d0d, white = 0xececec, light = 0xbcbcbc, grey = 0x7a7a7a, dark = 0x454545, rule = 0x2a2a2a,
              grain = 0x72cfc8, voice = 0xa597ea, out = 0xff785b, pan = 0xff6a2f, mix = 0xe9cf8f, faceLight = 0x2d2c30, faceDark = 0x201f23;
}

// ---- JavaScript's numbers, exactly ----
inline double round(double x) // Math.round: the nearest whole number, halves up
{
    const double whole = std::floor(x);
    return x - whole >= .5 ? whole + 1 : whole;
}
inline int whole(double x) { return static_cast<int>(round(x)); }
inline double clamp(double x) { return std::max(0.0, std::min(1.0, x)); }
// Number.toFixed for x >= 0 as a whole number of 10^-digits: the exact binary value decides, and a tie goes up (printf's goes to even).
inline long long fixedUnits(double x, int digits)
{
    const double scale = digits == 2 ? 100 : digits == 1 ? 10 : 1, product = x * scale, error = std::fma(x, scale, -product), below = std::floor(product);
    return static_cast<long long>(below) + (product - below - .5 >= -error ? 1 : 0);
}
inline std::string toFixed(double x, int digits)
{
    const bool minus = x < 0;
    const long long units = fixedUnits(std::abs(x), digits), scale = digits == 2 ? 100 : digits == 1 ? 10 : 1;
    std::string s = (minus ? "-" : "") + std::to_string(units / scale);
    if (digits == 0) return s;
    const auto rest = std::to_string(units % scale);
    return s + "." + std::string(static_cast<std::size_t>(digits) - rest.size(), '0') + rest;
}
inline std::string shortest(double x, int digits) // String(Number(x.toFixed(digits)))
{
    auto s = toFixed(x, digits);
    if (digits > 0)
    {
        while (s.back() == '0') s.pop_back();
        if (s.back() == '.') s.pop_back();
    }
    return s == "-0" ? "0" : s;
}
inline std::string integer(double x) { return std::to_string(static_cast<long long>(round(x))); }

// ================================ The grid (ascii.js Grid) ================================
struct Dot
{
    Ink ink = 0;
    std::uint32_t radius = 0; // millionths of a percent of a cell's width; 0: no dot
    bool operator==(const Dot& o) const { return ink == o.ink && radius == o.radius; }
};
struct Cell
{
    char32_t c = U' ', left = 0; // left: half-cell centring, the previous glyph drawn in this cell's left half
    Ink ink = 0;
    bool bold = false;
    std::uint8_t line = 0; // 1: a rule through the middle; 3: a thin upright
    std::array<Dot, 8> dots {};
    bool operator==(const Cell& o) const { return c == o.c && left == o.left && ink == o.ink && bold == o.bold && line == o.line && dots == o.dots; }
    bool operator!=(const Cell& o) const { return !(*this == o); }
};
inline std::u32string decode(const std::string& s) // UTF-8
{
    std::u32string out;
    for (std::size_t i = 0; i < s.size();)
    {
        const auto b = static_cast<unsigned char>(s[i]);
        const int more = b < 0x80 ? 0 : b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
        char32_t c = more == 0 ? b : static_cast<char32_t>(b & (0x3f >> more));
        ++i;
        for (int k = 0; k < more && i < s.size(); ++k, ++i) c = (c << 6) | (static_cast<unsigned char>(s[i]) & 0x3fu);
        out.push_back(c);
    }
    return out;
}
struct Grid
{
    std::vector<Cell> cells = std::vector<Cell>(static_cast<std::size_t>(cols * rows));
    int oy = 0;

    void clear() { std::fill(cells.begin(), cells.end(), Cell {}); }
    static bool inside(int x, int y) { return x >= 0 && x < cols && y >= 0 && y < rows; }
    Cell& at(int x, int y) { return cells[static_cast<std::size_t>(y * cols + x)]; }
    const Cell& at(int x, int y) const { return cells[static_cast<std::size_t>(y * cols + x)]; }
    void letter(int x, int y, char32_t c, Ink fg, bool bold, char32_t left = 0) // text owns its cell: the dots under it go, a rule stays
    {
        if (!inside(x, y)) return;
        auto& cell = at(x, y);
        cell.c = c, cell.left = left, cell.ink = fg, cell.bold = bold, cell.dots = {};
    }
    void put(int x, int y, const std::u32string& s, Ink fg, bool bold = false)
    {
        for (const auto c : s) letter(x++, y + oy, c, fg, bold);
    }
    void put(int x, int y, const std::string& s, Ink fg, bool bold = false) { put(x, y, decode(s), fg, bold); }
    // Centred in w cells; an odd remainder centres on the half cell.
    void centre(int x, int w, int y, const std::string& text, Ink fg, bool bold = false)
    {
        const auto s = decode(text).substr(0, static_cast<std::size_t>(w));
        const int len = static_cast<int>(s.size());
        x += (w - len) / 2;
        put(x, y, s, fg, bold);
        if ((w - len) % 2 != 0)
            for (int k = 0; k <= len; ++k)
                letter(x + k, y + oy, k < len ? s[static_cast<std::size_t>(k)] : U' ', fg, bold, k > 0 ? s[static_cast<std::size_t>(k - 1)] : U' ');
    }
    void right(int x, int y, const std::string& text, Ink fg)
    {
        const auto s = decode(text);
        put(x - static_cast<int>(s.size()) + 1, y, s, fg);
    }
    void rule(int x0, int x1, int y)
    {
        for (int x = x0; x < x1; ++x) at(x, y + oy).line = 1;
    }
    void dot(int dx, int dy, Ink fg, double radius)
    {
        dy += 4 * oy;
        if (dx < 0 || dx >= 2 * cols || dy < 0 || dy >= 4 * rows) return;
        at(dx >> 1, dy >> 2).dots[static_cast<std::size_t>((dy & 3) * 2 + (dx & 1))] = { fg, static_cast<std::uint32_t>(round(radius * 1.0e6)) };
    }
};

// ================================ The model (model.js, starling-core.js) ================================
// The engine's parameters by their place in the frozen ID order (Starling.cpp).
enum Param { Mix, Output, Size, SizeSync, Density, Position, Scatter, Pitch, PitchMode, Trigger, ReverbOn, Reverb, Oversample, Freeze,
             Motion, Texture, Bloom, Chaos, Scan, Lock, Heads, Harmony, Shape, Tilt, Reverse, Detune, Scale, Drop, Repeat, Band, Centre,
             Spectra, Space, Width, Feedback, Filter, SprayDir, Onset, PitchSnap, Backwards, DetuneSpread, Voicing, Shimmer, numValues };
inline constexpr const char* ids[numValues] { "mix", "output", "size", "sizeSync", "density", "position", "scatter", "pitch", "pitchMode", "trigger",
    "reverbOn", "reverb", "oversample", "freeze", "motion", "texture", "bloom", "chaos", "scan", "lock", "heads", "harmony", "shape", "tilt",
    "reverse", "detune", "scale", "drop", "repeat", "band", "centre", "spectra", "space", "width", "feedback", "filter", "sprayDir", "onset",
    "pitchSnap", "backwards", "detuneSpread", "voicing", "shimmer" };
using Values = std::array<double, numValues>; // plain values, choices and switches by index
struct Value
{
    Param id;
    double v;
};

// What the site's recall() gives a preset besides its own values: the parameters its face has no control for. Only choosing a
// preset on the face applies them (StarlingProcessor::recall), and a new instance opens with them (its constructor);
// a loaded session keeps its own, and no knob writes any of them.
inline constexpr Value fixed[] { { SizeSync, 1 }, { Space, 0 }, { PitchMode, 0 }, { ReverbOn, 0 }, { Reverb, 0 }, { Repeat, 0 }, { Lock, 0 }, { Onset, 0 },
    { SprayDir, 0 }, { Scan, 100 }, { Scale, 0 }, { PitchSnap, 0 }, { Band, 0 }, { Spectra, 0 }, { Filter, 0 }, { Centre, 1200 } };

struct Travel
{
    double lo, hi, p;
    bool log;
    double from(double n) const
    {
        const double t = std::pow(clamp(n), p);
        return log ? lo * std::pow(hi / lo, t) : lo + (hi - lo) * t;
    }
    double to(double v) const
    {
        v = std::min(hi, std::max(lo, v));
        return std::pow(log ? std::log(v / lo) / std::log(hi / lo) : (v - lo) / (hi - lo), 1 / p);
    }
};
inline constexpr Travel sizeTravel { .5, 4000, .762, true }, densityTravel { 1, 64, 1.26, false };
// A parameter's float as the decimal it stands for (51.78f is 51.78), which is what the site calculates with: rounded to its step.
inline double decimal(Param id, double v)
{
    const double steps = id == Size || id == Pitch || id == DetuneSpread || id == Detune ? 100 : 10; // per unit; choices are whole
    return round(v * steps) / steps;
}

inline constexpr int numKnobs = 10;
enum Knob { SizeKnob, DensityKnob, ReachKnob, ScatterKnob, PitchKnob, DetuneKnob, VoicesKnob, ShapeKnob, WidthKnob, MixKnob };
inline constexpr const char* names[numKnobs] { "size", "density", "reach", "scatter", "pitch", "detune", "voices", "shape", "space", "mix" };
inline constexpr const char* titles[numKnobs] { "size", "density", "reach", "scatter", "pitch", "detune", "voices", "shape", "width", "mix" };

// What a knob at n sets.
inline std::vector<Value> curve(int knob, double n)
{
    switch (knob)
    {
        case SizeKnob: return { { Size, sizeTravel.from(n) } };
        case DensityKnob: return { { Density, densityTravel.from(n) } };
        case ReachKnob: return { { Position, 4000 * n } };
        case ScatterKnob: return { { Scatter, 100 * n }, { Drop, 60 * clamp((n - .4) / .6) }, { Reverse, 35 * clamp((n - .6) / .4) } };
        case PitchKnob: return { { Pitch, round(48 * n) - 24 } };
        case DetuneKnob: return { { DetuneSpread, 10 * n } };
        case VoicesKnob:
        {
            const double heads = round(3 * n);
            return { { Heads, heads }, { Harmony, heads < 2 ? 0.0 : 2.0 }, { Detune, 0 } };
        }
        case ShapeKnob: return { { Shape, 100 * n }, { Tilt, 0 } };
        case WidthKnob: return { { Width, 200 * clamp(n / .6) }, { Feedback, 60 * clamp((n - .6) / .4) } };
        default: return { { Mix, 100 * n } };
    }
}
inline double step(int knob) { return knob == VoicesKnob ? 1 / 3.0 : knob == PitchKnob ? 1 / 48.0 : .01; } // an arrow key's
inline double settle(int knob, double n) // where a knob lands for n
{
    n = clamp(n);
    return knob == VoicesKnob ? round(3 * n) / 3 : knob == PitchKnob ? round(48 * n) / 48 : n;
}
// The knob position closest to the values, within its travel.
inline double closest(int knob, const Values& p)
{
    const auto position = [&]() -> double {
        switch (knob)
        {
            case SizeKnob: return sizeTravel.to(p[Size]);
            case DensityKnob: return densityTravel.to(p[Density]);
            case ReachKnob: return p[Position] / 4000;
            case PitchKnob: return (p[Pitch] + 24) / 48;
            case DetuneKnob: return p[DetuneSpread] / 10;
            case VoicesKnob: return p[Heads] / 3;
            case ShapeKnob: return p[Shape] / 100;
            case MixKnob: return p[Mix] / 100;
            default: break;
        }
        // scatter and width drive several: compare in units of each parameter's full travel on this face.
        double best = 0, distance = std::numeric_limits<double>::infinity();
        for (int i = 0; i <= 1000; ++i)
        {
            const double n = i / 1000.0;
            double error = 0;
            for (const auto& [id, v] : curve(knob, n))
            {
                const double span = id == Scatter ? 100 : id == Reverse ? 35 : id == Width ? 200 : 60, d = (v - p[static_cast<std::size_t>(id)]) / span;
                error += d * d;
            }
            if (error < distance) best = n, distance = error;
        }
        return best;
    };
    return clamp(position());
}

inline double bloomFreeMs(double n) { return 40 * std::pow(100.0, clamp(n)); }
inline double bloomOverlap(double density) { return 4 + 12 * (density - 1) / 63; }
inline double bloomSmear(double scatter) { return std::pow(clamp(scatter / 100), 3.0); }
inline std::string milliseconds(double v) { return v >= 1000 ? toFixed(v / 1000, 2) + " s" : integer(v) + " ms"; }
// The site's label under each knob. A saved pitch between semitones, which the site's knob cannot make, reads as it plays:
// rounded with pitch snap at semi, two decimals at most with it free.
inline std::string label(int knob, const Values& p)
{
    const bool bloom = p[Voicing] > .5;
    switch (knob)
    {
        case SizeKnob: return bloom ? milliseconds(bloomFreeMs(sizeTravel.to(p[Size]))) : shortest(p[Size], 1) + " ms";
        case DensityKnob: return bloom ? "\xc3\x97" + shortest(bloomOverlap(p[Density]), 1) : shortest(p[Density], 1) + "/s";
        case ReachKnob: return toFixed(p[Position] / 1000, 2) + " s";
        case ScatterKnob: return bloom ? milliseconds(bloomSmear(p[Scatter]) * 500) : integer(p[Scatter]) + "%";
        case PitchKnob:
        {
            const double pitch = p[PitchSnap] > .5 ? p[Pitch] : std::round(p[Pitch]);
            return (pitch > 0 ? "+" : "") + shortest(pitch, 2) + " st";
        }
        case DetuneKnob: return "\xc2\xb1" + toFixed(p[DetuneSpread], 1) + "c";
        case VoicesKnob: return integer(p[Heads] + 1);
        case ShapeKnob: return integer(p[Shape]) + "%";
        case WidthKnob: return p[Feedback] > 0 ? integer(p[Feedback]) + "% fb" : integer(p[Width]) + "%";
        default: return integer(p[Mix]) + "%";
    }
}

struct State
{
    Values p {};
    std::array<double, numKnobs> knobs {};
};

// ================================ The canopy (treetops.js) ================================
struct Seeded // the site's seeded generator
{
    std::uint32_t a;
    double operator()()
    {
        a += 0x6D2B79F5u;
        std::uint32_t t = (a ^ (a >> 15)) * (1u | a);
        t = (t + (t ^ (t >> 7)) * (61u | t)) ^ t;
        return (t ^ (t >> 14)) / 4294967296.0;
    }
};
struct Clumps // smooth noise, 0..1, about one clump per unit
{
    std::array<double, 4096> v {};
    explicit Clumps(std::uint32_t seed)
    {
        Seeded random { seed };
        for (auto& x : v) x = random();
    }
    double operator()(double x, double y) const
    {
        const auto at = [this](int i, int j) { return v[static_cast<std::size_t>((i * 73 + j * 151) & 4095)]; };
        const auto soft = [](double t) { return t * t * (3 - 2 * t); };
        const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(y));
        const double a = soft(x - i), b = soft(y - j);
        return (at(i, j) * (1 - a) + at(i + 1, j) * a) * (1 - b) + (at(i, j + 1) * (1 - a) + at(i + 1, j + 1) * a) * b;
    }
};
struct Spot
{
    int x, y;
};
struct Treetops
{
    struct Mark
    {
        int col, row;
        char32_t ch;
        double v, late;
    };
    static constexpr int bottom = 32;
    std::vector<Mark> marks;
    std::vector<std::uint8_t> cover = std::vector<std::uint8_t>(264 * 132); // 1 at every dot behind a letter
    std::vector<Spot> perches;                                             // in the order they empty

    bool covered(int x, int y) const { return x >= 0 && x < 264 && y >= 0 && y < 132 && cover[static_cast<std::size_t>(y * 264 + x)] != 0; }

    Treetops()
    {
        Seeded random { 3 };
        const Clumps leaves(3), groups(12);
        // centre column, top row, half width, height in rows, brightness; the last ones stand in front
        constexpr double crowns[][5] { { 27.5, 25, 11, 7.4, .8 }, { 103.5, 25, 11, 7.4, .8 }, { 45, 23.7, 12.5, 8.6, 1 }, { 86, 23.7, 12.5, 8.6, 1 },
                                       { 7, 22.4, 13, 9.6, 1 }, { 65.5, 25.2, 12, 7.2, 1 }, { 124, 22.4, 13, 9.6, 1 } };
        constexpr const char32_t* letters = U".:;+o*x%&@";
        std::unordered_map<int, std::size_t> places; // a cell keeps the place it was first given, as a JavaScript Map does
        for (int k = 0; k < 7; ++k)
        {
            const double cx = crowns[k][0], y0 = crowns[k][1], half = crowns[k][2], tall = crowns[k][3], bright = crowns[k][4];
            for (int col = static_cast<int>(std::max(2.0, std::ceil(cx - half))); col <= std::min(129.0, cx + half); ++col)
            {
                const double u = std::abs(col - cx) / half, x = (col - cx) / half;
                if (!(u < 1)) continue;
                const double top = y0 + tall * (1 - std::sqrt(1 - std::pow(u, 2.3))) + .3 * (leaves(col / 1.7, cx) - .5);
                for (int row = static_cast<int>(std::floor(top)); row < bottom; ++row)
                {
                    const double filled = clamp(row + 1 - top), y = std::min(0.0, (row + .5 - y0) / tall - 1), z = std::sqrt(std::max(0.0, 1 - x * x - y * y));
                    if (filled < .12) continue;
                    const double sink = clamp((bottom + .2 - row) / 7.5), edge = clamp((1 - std::abs(x)) * half / 1.8);
                    const double lit = clamp(-.3 * x - .74 * y + .6 * z + .28 * (2 * leaves(col / 2.8 + 31 * k, row / 1.15 + 17 * k) - 1)) * (.3 + .7 * edge) * (.3 + .7 * sink);
                    // the crest is smoothed by the letter: a low one where the crown only just reaches into the cell
                    const char32_t ch = filled < .4 ? U'.' : filled < .72 ? U"oxa"[static_cast<int>(std::floor(3 * random()))]
                                                                         : letters[static_cast<int>(std::min(9.0, std::floor(10.5 * lit)))];
                    const Mark mark { col, row, ch, (.08 + .66 * lit) * (.1 + .9 * sink) * bright, 0 };
                    if (const auto [place, fresh] = places.try_emplace(row * cols + col, marks.size()); fresh) marks.push_back(mark);
                    else marks[place->second] = mark;
                }
            }
        }
        for (auto& m : marks)
        {
            m.late = 1.6 * random();
            for (int q = m.ch == U'.' ? 6 : m.ch == U'o' || m.ch == U'x' || m.ch == U'a' ? 2 : 0; q < 8; ++q)
                cover[static_cast<std::size_t>((4 * m.row + (q >> 1)) * 264 + 2 * m.col + (q & 1))] = 1;
        }
        // Where a bird can sit: under open sky, with a letter right below it or right beside it, gathered in loose groups.
        std::vector<std::pair<double, Spot>> spots;
        for (int x = 5; x < 258; ++x)
            for (int y = 0; y < 4 * bottom && !covered(x, y); ++y)
            {
                const double near = covered(x, y + 1) ? 1 : covered(x, y + 2) ? .7 : covered(x, y + 3) ? .25 : covered(x - 1, y) || covered(x + 1, y) ? .6 : 0;
                if (near > 0)
                {
                    const double r = random();
                    spots.push_back({ std::pow(r, 1 / (near * (.15 + groups(x / 7.0, 0)))), { x, y } });
                }
            }
        // Never closer than two dots, so every resting bird can be told apart; emptied by chance, so the whole crest lets go at once.
        std::stable_sort(spots.begin(), spots.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<Spot> kept;
        for (const auto& [weight, s] : spots)
        {
            const Spot spot = s;
            if (std::all_of(kept.begin(), kept.end(), [spot](const Spot& o) { return (o.x - spot.x) * (o.x - spot.x) + (o.y - spot.y) * (o.y - spot.y) >= 4; })) kept.push_back(spot);
        }
        std::vector<std::pair<double, Spot>> order;
        for (const auto& s : kept) order.push_back({ random(), s });
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [chance, s] : order) perches.push_back(s);
    }
    static Ink tone(double v)
    {
        const double i = round(40 * clamp(v));
        const auto channel = [i](int from, int to) { return static_cast<Ink>(round(from + (to - from) * i / 40)); };
        return channel(0x14, 0x92) << 16 | channel(0x13, 0x8a) << 8 | channel(0x17, 0x9e);
    }
    // The letters never move: a slow breeze only lifts or lowers their tone, each one a little late on its own.
    void draw(Grid& g, double t) const
    {
        const auto breeze = [](double x, double y, double at) { return std::sin(.031 * x - .62 * at + 1.7 * std::sin(.013 * x + .19 * at)) * std::sin(.017 * x + .05 * y + .27 * at + 1); };
        for (const auto& m : marks)
            g.letter(m.col, m.row + g.oy, m.ch, tone(m.v * (1 + .25 * breeze(2 * m.col, 4 * m.row, t - m.late))), false);
    }
};

// ================================ The murmuration (flock.js) ================================
class Flock
{
public:
    Flock()
    {
        std::uint32_t seed = 311;
        const auto random = [&seed] { return (seed = seed * 1664525u + 1013904223u) / 4294967296.0; };
        std::vector<bool> taken(trees.perches.size());
        for (auto& b : birds)
        {
            b.u = 2 * random() - 1;
            const double angle = tau * random(), radius = std::sqrt(random());
            b.y = radius * std::cos(angle), b.z = radius * std::sin(angle);
            b.beat = tau * random();
            b.lift = random();
            const double side = random();
            // Where it rests: the perch at about its own lift. One bird shows on each perch; the others wait among the leaves
            // just under it, and are first seen as they leave.
            const double at = b.lift + .1 * (b.beat / tau - .5);
            const auto perch = static_cast<std::size_t>(std::floor(std::min(.9999, std::max(0.0, at)) * static_cast<double>(trees.perches.size())));
            const auto& p = trees.perches[perch];
            b.sits = !taken[perch], taken[perch] = true;
            b.restX = b.sits ? p.x : p.x + (2 * side - 1) * 5;
            b.restY = b.sits ? p.y : p.y + (.3 + std::abs(b.y)) * 5;
        }
    }
    // wet 0: the whole flock rests in the treetops; each bird leaves its perch at its own share of it.
    void draw(Grid& g, double t, const State& s, double level, double pulse, double wet) const
    {
        trees.draw(g, t);
        const double size = s.knobs[SizeKnob], density = s.knobs[DensityKnob], reach = s.knobs[ReachKnob];
        const double scatter = s.p[Scatter] / 100, shape = s.p[Shape] / 100;
        const int groups = 1 + whole(s.p[Heads]), count = std::min(numBirds, whole(42 + 3458 * std::pow(density, .78)));
        const double altitude = s.p[Pitch] / 24, feedback = s.p[Feedback] / 60;
        const double width = 28 + 82 * (s.p[Width] / 200);
        const double centre = 132 + (1 - 2 * reach) * (81 - width * .32);
        const double leftSpan = (centre - 10) * (.56 + .42 * width / 110);
        const double rightSpan = (253 - centre) * (.38 + .48 * width / 110 + .12 * reach);
        for (const int echo : { 2, 1, 0 })
        {
            if (echo != 0 && !(feedback > 0)) continue;
            const double time = t - echo * feedback * 1.7;
            for (int i = 0; i < count; ++i)
            {
                const auto& b = birds[static_cast<std::size_t>(i)];
                const double lift = std::min(1.0, std::max(0.0, (wet * 1.16 - b.lift) * 6.25));
                const double rx = b.restX, ry = b.restY;
                if (!(lift > 0))
                {
                    if (echo == 0 && b.sits)
                    {
                        const double perch = ry + .65 * std::sin(time * 1.8 + b.beat);
                        dot(g, rx, perch, dry, 14, false);
                        dot(g, rx + 1, perch + 1, ink::dark, 11, false);
                    }
                    continue;
                }
                if (echo != 0 && i % (echo + 2) != 0) continue;
                const double u = b.u, turn = 3.8 * u - time * .56 + .5 * std::sin(time * .23);
                const double bank = 1.24 * std::sin(turn), across = b.y * std::sqrt(1 - u * u);
                const double group = (i % groups) - (groups - 1) / 2.0;
                const double taper = 1 + (shape - .5) * 1.8 * u;
                const double split = group * (8 + 4 * std::sin(time * .46 + u));
                const double away = u - .28 * std::sin(time * .34);
                const double gap = (4 + 11 * scatter * scatter + 10 * s.p[Drop] / 60) * std::exp(-(away * away) / .055);
                const double bend = 14 * std::sin(turn) + 7 * std::sin(2 * u + time * .31);
                const double depth = b.z * std::cos(bank) - across * std::sin(bank);
                const double wave = std::pow(.5 + .5 * std::cos(4 * u + .55 * across - time * .98), 5.0);
                // A rounded cap with a sparse extended tail on either side of the reach focus.
                const double shapedU = std::tanh((u + (shape - .5) * .85) * (1 + .24 * std::cos(time * .36)));
                const double stream = shapedU + .34 * std::pow(u, 5.0);
                const double cross = across * .11 * std::sin(bank) + split * .005 - echo * .05 * feedback;
                const double offset = stream + cross;
                const double along = offset / std::pow(1 + std::pow(offset, 6.0), 1 / 6.0);
                const double fx = centre + (along < 0 ? leftSpan : rightSpan) * along * (1 + .06 * level);
                const double rawY = 61 - 8 * level - 9 * pulse * (i % 5 == 0 ? 1 : 0) - 25 * altitude + bend + across * (14 + 23 * scatter) * std::cos(bank) * taper
                                  + gap * std::tanh(14 * across) + split + b.z * (2 + 7 * scatter) + wave * s.p[Reverse] * .22;
                const double fy = 61 + 54 * std::sin(std::atan((rawY - 61) / 68));
                const double ease = lift * lift * (3 - 2 * lift);
                const double x = rx + (fx - rx) * ease, y = ry + (fy - ry) * ease;
                const double shade = depth + pulse * .45 - wave * .94;
                const Ink colour = echo == 2 ? 0x342a36 : echo == 1 ? 0x58404b : shade < -.4 ? 0x5d557b : shade < .04 ? 0x97849f : shade < .3 ? 0xdc875b
                                 : shade < .54 ? ink::pan : ink::mix;
                const bool between = ease < 1; // on its way up or down: out of sight while there are leaves in front of it
                const Ink c = between ? fade(colour, ease) : colour;
                const double wing = std::sin(b.beat + time * (4.2 - 2.8 * size + altitude * .7));
                dot(g, x, y, c, echo != 0 ? 8 : 7 + size * 11, between);
                if (echo == 0 && i % 4 < 3 * size)
                {
                    const double span = 1 + size * 1.4;
                    dot(g, x - span, y + wing * span, c, 9, between);
                    dot(g, x + span, y + wing * span, c, 9, between);
                }
            }
        }
    }
    const Treetops trees;

private:
    static constexpr int numBirds = 3500;
    static constexpr Ink dry = 0x55525b;
    struct Bird
    {
        double u, y, z, beat, lift, restX, restY;
        bool sits;
    };
    std::vector<Bird> birds = std::vector<Bird>(static_cast<std::size_t>(numBirds));

    static Ink fade(Ink colour, double amount)
    {
        const auto channel = [&](int shift) { return static_cast<Ink>(round((dry >> shift & 255u) * (1 - amount) + (colour >> shift & 255u) * amount)) << shift; };
        return channel(16) | channel(8) | channel(0);
    }
    void dot(Grid& g, double x, double y, Ink c, double r, bool between) const
    {
        const int dx = whole(x), dy = whole(y);
        if (between && trees.covered(dx, dy)) return;
        g.dot(dx, dy, c, r);
    }
};

// ================================ The face (face.js) ================================
struct Rect // in cells
{
    int x, y, w, h;
};
inline constexpr int centres[numKnobs] { 9, 21, 33, 48, 60, 72, 84, 99, 111, 123 }; // 3-4-3, an exact mirror around col 66
inline constexpr Rect knobAt(int k) { return { centres[k] - 6, 38, 12, 8 }; }
inline constexpr Rect prevAt { 51, 1, 3, 1 }, presetAt { 54, 1, 24, 1 }, nextAt { 78, 1, 3, 1 }, settingsAt { 107, 1, 8, 1 },
                      backwardsAt { 110, 35, 11, 1 }, freezeAt { 121, 35, 9, 1 }, skyAt { 0, 2, cols, 34 }, // the sky: a double-click freezes
                      presetRoom { 52, 2, 120, 33 }, settingsRoom { 107, 2, 19, 14 };
struct Cycler
{
    const char* name;
    Param id;
    int count;
    const char* items[4];
};
inline constexpr Cycler cyclers[] { { "trig", Trigger, 3, { "clock", "transient", "sidechain", nullptr } }, { "os", Oversample, 4, { "off", "2x", "4x", "8x" } } };
// The title (set in Inter Medium by the editor's painter, as the site lays its own over the panel).
inline constexpr const char* title = "Starling";
inline constexpr int titleX = 3, titleY = 1, settingsRightX = 114, makerRightX = 128;
inline constexpr double titleSize = 18.72; // design px at 100% editor size

inline void drawDial(Grid& g, int column, double master, Ink colour, bool bipolar)
{
    constexpr double cx = 19.5, cy = 20;
    const auto put = [&](double dx, double dy, Ink c, int radius) { g.dot(whole(column * 2 - .5 + (dx - 19.5) * .62), whole(169 + (dy - 20) * .62), c, radius); };
    const auto mark = [&](double angle, double r, Ink c, int radius) { put(round(cx + r * std::sin(angle)), round(cy - r * std::cos(angle)), c, radius); };
    const auto angle = [](double t) { return (t - .5) * pi * 1.5; };
    // Sparse halftone on the dial face, leaving the needle at full contrast.
    for (int dy = -14; dy <= 14; ++dy)
        for (int dx = -14; dx <= 14; ++dx)
            if (dx * dx + dy * dy <= 192 && (dx + dy) % 3 == 0) put(round(cx + dx), round(cy + dy), dx - dy > 3 ? ink::faceLight : ink::faceDark, 8);
    for (int i = 0; i <= 90; ++i) mark(angle(i / 90.0), 16, !bipolar && i / 90.0 <= master ? colour : ink::dark, 13);
    for (int i = 0; bipolar && i <= 90; ++i)
        if (std::abs(i / 90.0 - .5) * 2 <= master + 1e-6) mark(angle(i / 90.0), 16, colour, 13);
    for (int i = 0; i <= 24; ++i) mark(angle(i / 24.0), 18, i % 6 == 0 ? ink::grey : ink::rule, 8);
    for (int r = 1; r <= 12; ++r) mark(bipolar ? 0 : angle(master), r, ink::white, 12);
}

// One frame of the face. active: the knob being dragged, -1 for none.
inline void compose(Grid& g, const Flock& flock, const State& state, const std::string& presetName, double time, int active, double level, double pulse, double wet)
{
    g.clear();
    g.put(52, 1, "<", ink::grey);
    g.centre(54, 24, 1, presetName, ink::out, true);
    g.put(79, 1, ">", ink::grey);
    g.right(settingsRightX, 1, "settings", ink::grey);
    g.right(makerRightX, 1, "maxout.cc", ink::dark);
    g.oy = 2;
    flock.draw(g, time, state, level, pulse, wet);
    g.oy = 0;
    constexpr const char* seconds[] { "8 s", "6 s", "4 s", "2 s", "now" };
    for (int i = 0; i < 5; ++i) g.put(2 + i * 25, 35, seconds[i], ink::grey);
    const auto toggle = [&](int x, const char* name, bool on) { g.right(x, 35, (on ? "\xe2\x97\x8f " : "\xc2\xb7 ") + std::string(name), on ? ink::white : ink::grey); };
    toggle(119, "reverse", state.p[Backwards] > .5);
    toggle(129, "freeze", state.p[Freeze] > .5);
    struct Section { const char* name; int x0, x1; };
    for (const auto& [name, x0, x1] : { Section { "grain", 3, 39 }, Section { "voice", 42, 90 }, Section { "out", 93, 129 } })
    {
        const auto text = " " + std::string(name) + " ";
        g.rule(x0, x1, 37);
        g.put(x0 + 1, 37, text, ink::grey);
        for (int k = 0; k < static_cast<int>(text.size()); ++k) g.at(x0 + 1 + k, 37).line = 0;
    }
    for (const int x : { 40, 91 })
        for (int y = 38; y <= 45; ++y) g.at(x, y).line = 3;
    for (int i = 0; i < numKnobs; ++i)
    {
        const int x = centres[i];
        g.centre(x - 6, 12, 38, titles[i], active == i ? ink::white : ink::light, active == i);
        drawDial(g, x, state.knobs[static_cast<std::size_t>(i)], i < 3 ? ink::grain : i < 7 ? ink::voice : ink::out, i == DetuneKnob);
        g.centre(x - 6, 12, 45, label(i, state.p), ink::white, true);
    }
    g.rule(2, 130, 46);
}
} // namespace starling::face

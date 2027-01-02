// The sheet mince is typed on: small characters in a fine grid (5.6 x 8 px), larger text anywhere on top, and the house's dials.
// Every character on it is one of the 95 of a keyboard. No JUCE in it. A line-for-line port of the site's public/js/mince-sheet.js
// (what is laid out, not how it is painted: that is Painter in MinceEditor.cpp) and of bigknob.js.
#pragma once
#include "Engine.h"

namespace mince::face
{
constexpr int columns = 132, rows = 47; // the window, in the house's cells of 8 x 16 px
constexpr double fineW = 5.6, fineH = 8;
constexpr int fineColumns = 189, fineRows = 2 * rows; // 132 x 8 / 5.6, and the one that is cut off

// ---- inks: SHADES + 1 tones of a colour, from the paper up
using Ink = std::uint32_t; // 0xRRGGBB
constexpr Ink paper = 0x0d0d0d;
constexpr int shades = 20;
inline Ink tone(Ink colour, double t)
{
    const int n = std::max(0, std::min(shades, static_cast<int>(nearest(t * shades))));
    Ink out = 0;
    for (int shift = 16; shift >= 0; shift -= 8)
    {
        const int p = static_cast<int>(paper >> shift & 255), v = static_cast<int>(colour >> shift & 255);
        out |= static_cast<Ink>(static_cast<int>(nearest(p + (v - p) * n / static_cast<double>(shades)))) << shift;
    }
    return out;
}

struct Letter // one character: the left of its advance and the top of its line, in px, and its advance
{
    double x = 0, y = 0;
    char c = ' ';
    Ink ink = 0;
    bool bold = false;
    double size = 8;
};
struct Dial // xc: its centre in cells; cy: in dots of 4 px down the sheet
{
    std::string id;
    int xc = 0, cy = 0;
    double norm = 0;
    bool centred = false;
};
struct Sheet
{
    std::vector<char> code = std::vector<char>(static_cast<std::size_t>(fineColumns * fineRows), ' ');
    std::vector<Ink> ink = std::vector<Ink>(static_cast<std::size_t>(fineColumns * fineRows), 0);
    std::vector<Letter> words;
    std::vector<Dial> dials;

    void clear() { std::fill(code.begin(), code.end(), ' '), words.clear(), dials.clear(); }
    static bool typed(char c) { return c >= 32 && c <= 126; }
    // One small character, which hides what was there.
    void fine(int i, int j, char c, Ink k)
    {
        if (i < 0 || j < 0 || i >= fineColumns || j >= fineRows || !typed(c)) return;
        const auto n = static_cast<std::size_t>(j * fineColumns + i);
        code[n] = c, ink[n] = k;
    }
    void row(int i, int j, const char* s, Ink k)
    {
        for (; *s != 0; ++s, ++i)
            if (*s != ' ') fine(i, j, *s, k);
    }
    // Text of any size, at pixels.
    void type(double x, double y, const std::string& s, Ink k, bool bold = false, double size = 8)
    {
        for (std::size_t n = 0; n < s.size(); ++n)
            if (s[n] != ' ' && typed(s[n])) words.push_back({ x + static_cast<double>(n) * size, y, s[n], k, bold, size });
    }
    // Text in the house's cells, whole or not.
    void put(double x, double y, const std::string& s, Ink k, bool bold = false) { type(8 * x, 16 * y, s, k, bold); }
    void centre(double x, double w, double y, const std::string& s, Ink k, bool bold = false) { put(x + (w - static_cast<double>(s.size())) / 2, y, s, k, bold); }
    void right(double x, double y, const std::string& s, Ink k) { put(x - static_cast<double>(s.size()) + 1, y, s, k); }
};

// The house's dial: the halftone face, 91 dots of ring in the value's arc, 25 ticks, a needle of dots in white.
// dot(dx, dy, ink, radius): a dot of the 264 x 188 that the window has, its radius in percent of a cell's width.
template <class Dot> void bigKnob(Dot&& dot, const Dial& d, Ink lit)
{
    constexpr double k = 0.62;
    constexpr Ink dark = 0x454545, grey = 0x7a7a7a, rule = 0x2a2a2a, white = 0xececec;
    const double cx = 2 * d.xc - 0.5, v = std::min(1.0, std::max(0.0, d.norm));
    const auto put = [&](double px, double py, Ink c, int r) { dot(static_cast<int>(nearest(cx + (px - 19.5) * k)), static_cast<int>(nearest(d.cy + (py - 20) * k)), c, r); };
    const auto mark = [&](double a, double r, Ink c, int size) { put(nearest(19.5 + r * std::sin(a)), nearest(20 - r * std::cos(a)), c, size); };
    const auto angle = [](double t) { return (t - 0.5) * pi * 1.5; };
    for (int dy = -14; dy <= 14; ++dy)
        for (int dx = -14; dx <= 14; ++dx)
            if (dx * dx + dy * dy <= 192 && (dx + dy) % 3 == 0) put(nearest(19.5 + dx), nearest(20.0 + dy), dx - dy > 3 ? 0x2d2c30 : 0x201f23, 8);
    for (int i = 0; i <= 90; ++i)
    {
        const double t = i / 90.0;
        mark(angle(t), 16, (d.centred ? t >= std::min(0.5, v) && t <= std::max(0.5, v) : t <= v) ? lit : dark, 13);
    }
    for (int i = 0; i <= 24; ++i) mark(angle(i / 24.0), 18, i % 6 == 0 ? grey : rule, 8);
    for (int r = 1; r <= 12; ++r) mark(angle(v), r, white, 12);
}
} // namespace mince::face

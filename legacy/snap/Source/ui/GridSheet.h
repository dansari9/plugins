#pragma once
#include "Style.h"
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// Family cell-grid and dot-matrix renderer (matches RustEditor.cpp, PitchEditor.cpp, ArsonistEditor.cpp and site grid.js):
// 8 x 16 px cells on #0d0d0d, Geist Mono text, vector squares/arrows/rules, and per-dot hard-edged pixel discs (2 x 4
// dots per cell, each with its own colour and radius). Only changed cells redraw into the cached backing image.
namespace snap::ui
{
inline int jsRound(double v) { return (int) std::floor(v + 0.5); }

struct GridDot
{
    juce::Colour fg;
    juce::uint8 radius = 0; // % of cell width; 0 = empty
    bool operator!=(const GridDot& o) const { return radius != o.radius || (radius != 0 && fg != o.fg); }
};

struct GridCell
{
    juce::juce_wchar c = ' ';
    juce::Colour fg, bg;
    bool bold = false;
    juce::uint8 edge = 0; // 1: horizontal mid rule, 2: top edge rule, 3: vertical centre rule
    juce::juce_wchar left = 0; // half-cell centring
    bool hasDots = false;
    std::array<GridDot, 8> dots {};

    bool operator!=(const GridCell& o) const
    {
        if (c != o.c || fg != o.fg || bg != o.bg || bold != o.bold || edge != o.edge || left != o.left || hasDots != o.hasDots)
            return true;
        if (hasDots)
            for (size_t q = 0; q < 8; ++q)
                if (dots[q] != o.dots[q])
                    return true;
        return false;
    }
};

enum class DotMode { under, over };

struct CellGrid
{
    int cols, rows;
    std::vector<GridCell> cells;

    CellGrid(int c, int r) : cols(c), rows(r), cells((size_t) (c * r)) {}
    GridCell& cell(int x, int y) { return cells[(size_t) (y * cols + x)]; }
    const GridCell& cell(int x, int y) const { return cells[(size_t) (y * cols + x)]; }

    void clear() { std::fill(cells.begin(), cells.end(), GridCell {}); }

    void put(int x, int y, const juce::String& s, juce::Colour fg, bool bold = false, juce::Colour bg = {})
    {
        for (auto p = s.getCharPointer(); !p.isEmpty(); ++x)
            if (const auto ch = p.getAndAdvance(); juce::isPositiveAndBelow(x, cols) && juce::isPositiveAndBelow(y, rows))
            {
                auto& dst = cell(x, y);
                dst.c = ch;
                dst.fg = fg;
                dst.bg = bg;
                dst.bold = bold;
                dst.left = 0;
                dst.hasDots = false;
                dst.dots = {};
            }
    }

    void right(int x, int y, const juce::String& s, juce::Colour fg, bool bold = false)
    {
        put(x - s.length() + 1, y, s, fg, bold);
    }

    void centre(int x, int w, int y, juce::String s, juce::Colour fg, bool bold = false)
    {
        s = s.substring(0, w);
        x += (w - s.length()) / 2;
        put(x, y, s, fg, bold);
        if ((w - s.length()) % 2 != 0)
            for (int k = 0; k <= s.length(); ++k)
                if (juce::isPositiveAndBelow(x + k, cols) && juce::isPositiveAndBelow(y, rows))
                {
                    auto& dst = cell(x + k, y);
                    dst.c = k < s.length() ? s[k] : ' ';
                    dst.fg = fg;
                    dst.bg = {};
                    dst.bold = bold;
                    dst.left = k > 0 ? s[k - 1] : ' ';
                    dst.hasDots = false;
                    dst.dots = {};
                }
    }

    void hRule(int x0, int x1, int y)
    {
        for (int x = x0; x < x1; ++x)
            if (juce::isPositiveAndBelow(x, cols) && juce::isPositiveAndBelow(y, rows))
                cell(x, y).edge = 1;
    }

    void vRule(int x, int y0, int y1)
    {
        for (int y = y0; y < y1; ++y)
            if (juce::isPositiveAndBelow(x, cols) && juce::isPositiveAndBelow(y, rows))
                cell(x, y).edge = 3;
    }

    void underlineBar(int x, int w, int y, juce::Colour fg)
    {
        for (int k = 0; k < w; ++k)
            if (juce::isPositiveAndBelow(x + k, cols) && juce::isPositiveAndBelow(y, rows))
            {
                auto& dst = cell(x + k, y);
                dst.c = 0x2594;
                dst.fg = fg;
                dst.bg = {};
                dst.bold = false;
                dst.left = 0;
            }
    }

    void dot(int dx, int dy, juce::Colour fg, juce::uint8 radius = 12, DotMode mode = DotMode::over)
    {
        if (!juce::isPositiveAndBelow(dx, 2 * cols) || !juce::isPositiveAndBelow(dy, 4 * rows))
            return;
        auto& dst = cell(dx / 2, dy / 4);
        if (mode == DotMode::under && dst.c != ' ')
            return;
        dst.hasDots = true;
        auto& d = dst.dots[(size_t) ((dy & 3) * 2 + (dx & 1))];
        if (d.radius == 0 || mode == DotMode::over)
            d = { fg, radius };
    }
};

// Family bigKnob dial (matches site bigknob.js, RustEditor.cpp, ArsonistEditor.cpp and PitchEditor.cpp):
// halftone face, 91-dot 270 deg ring, optional inner ring (sub/hiss dual ring), 25 outer ticks, dotted cream needle.
inline void drawBigKnob(CellGrid& g, int xc, int cy, double norm, double scale, bool centred, juce::Colour ink, bool isOff,
                        double innerNorm = -1.0, juce::Colour innerInk = {}, bool innerActive = false)
{
    using namespace colours;
    const double cx = 2.0 * (double) xc - 0.5;
    const double v = juce::jlimit(0.0, 1.0, norm);
    const juce::Colour unlit = isOff ? rule2 : dim;
    const juce::Colour lit = isOff ? dim : ink;
    const juce::Colour needle = isOff ? muted : cream;
    const auto putDot = [&](int px, int py, juce::Colour col, juce::uint8 r) {
        g.dot(jsRound(cx + ((double) px - 19.5) * scale), jsRound((double) cy + ((double) py - 20.0) * scale), col, r);
    };
    const auto mark = [&](double a, double r, juce::Colour col, juce::uint8 size) {
        putDot(jsRound(19.5 + r * std::sin(a)), jsRound(20.0 - r * std::cos(a)), col, size);
    };
    const auto angle = [](double t) { return (t - 0.5) * juce::MathConstants<double>::pi * 1.5; };

    // Halftone circular face
    for (int dy = -14; dy <= 14; ++dy)
        for (int dx = -14; dx <= 14; ++dx)
        {
            if (dx * dx + dy * dy > 192 || (dx + dy) % 3 != 0)
                continue;
            putDot(jsRound(19.5 + (double) dx), jsRound(20.0 + (double) dy), dx - dy > 3 ? faceHi : faceLo, 8);
        }

    // Outer 91-dot ring
    for (int i = 0; i <= 90; ++i)
    {
        const double t = (double) i / 90.0;
        const bool on = centred ? (t >= juce::jmin(0.5, v) && t <= juce::jmax(0.5, v)) : t <= v;
        mark(angle(t), 16.0, on ? lit : unlit, 13);
    }

    // Optional inner ring (dual-ring sub/hiss dial: outer = sub, inner = hiss)
    if (innerNorm >= 0.0)
    {
        const double iv = juce::jlimit(0.0, 1.0, innerNorm);
        const juce::Colour ilit = isOff ? dim : (innerInk.isTransparent() ? hissInk : innerInk);
        const juce::Colour iunlit = isOff ? rule2 : rule;
        for (int i = 0; i <= 60; ++i)
        {
            const double t = (double) i / 60.0;
            mark(angle(t), 10.5, t <= iv ? ilit : iunlit, 11);
        }
    }

    // 25 outer ticks
    for (int i = 0; i <= 24; ++i)
        mark(angle((double) i / 24.0), 18.0, i % 6 == 0 ? muted : rule2, 8);

    // Dotted needle pointing to active ring
    const double nv = (innerNorm >= 0.0 && innerActive) ? juce::jlimit(0.0, 1.0, innerNorm) : v;
    const int needleMax = (innerNorm >= 0.0 && innerActive) ? 8 : 12;
    for (int r = 1; r <= needleMax; ++r)
        mark(angle(nv), (double) r, needle, 12);
}

// Cached full-face cell-grid sheet, redrawing only changed cells at physical pixel resolution.
struct GridSheet
{
    int cols, rows;
    juce::Rectangle<int> design;
    CellGrid shown;
    juce::Image image;
    juce::Font fonts[2] { mono(1, false), mono(1, true) };
    float lastScale = 1.0f;

    GridSheet(int c, int r, juce::Rectangle<int> d) : cols(c), rows(r), design(d), shown(c, r) {}

    juce::Rectangle<int> pixelsOf(int i, int j) const
    {
        const auto px = [this](int k) { return juce::roundToInt((float) k * (float) image.getWidth() / (float) cols); };
        const auto py = [this](int k) { return juce::roundToInt((float) k * (float) image.getHeight() / (float) rows); };
        return juce::Rectangle<int>::leftTopRightBottom(px(i), py(j), px(i + 1), py(j + 1));
    }

    void drawCell(juce::Graphics& g, int i, int j)
    {
        using namespace colours;
        const auto& c = shown.cell(i, j);
        const auto r = pixelsOf(i, j);
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(r);
        g.setColour(c.bg.isTransparent() ? bg : c.bg);
        g.fillRect(r);

        const float w = (float) image.getWidth() / (float) cols;
        const float h = (float) image.getHeight() / (float) rows;
        const float x = (float) r.getX(), y = (float) r.getY();
        const float cx = x + (float) r.getWidth() * 0.5f;
        const float cy = y + (float) r.getHeight() * 0.5f;
        const int lw = juce::jmax(1, juce::roundToInt(w * 0.12f));
        const int thin = juce::jmax(1, juce::roundToInt(lastScale));

        if (c.edge == 3)
        {
            g.setColour(rule);
            g.fillRect(juce::roundToInt(x + (float) (r.getWidth() - thin) * 0.5f), r.getY(), thin, r.getHeight());
        }
        else if (c.edge != 0)
        {
            g.setColour(rule);
            g.fillRect(r.getX(), c.edge == 2 ? r.getY() : juce::roundToInt(y + (float) r.getHeight() * 0.5f), r.getWidth(), thin);
        }

        if (c.c != ' ' || c.left > ' ')
        {
            g.setColour(c.fg);
            if (c.left == 0 && (c.c == 0x25a0 || c.c == 0x25a1)) // ■ / □
            {
                const float bw = 0.72f * w, bh = 0.36f * h;
                if (c.c == 0x25a0)
                    g.fillRect(cx - bw * 0.5f, cy - bh * 0.5f, bw, bh);
                else
                    g.drawRect(cx - bw * 0.5f, cy - bh * 0.5f, bw, bh, (float) lw);
            }
            else if (c.left == 0 && c.c == 0x2594) // ▔
            {
                g.fillRect(r.getX(), r.getY(), r.getWidth(), juce::jmax(1, juce::roundToInt(0.125f * (float) r.getHeight())));
            }
            else if (c.left == 0 && c.c == 0x2192) // →
            {
                juce::Path p;
                p.startNewSubPath(cx - 0.32f * w, cy + 0.04f * h);
                p.lineTo(cx + 0.30f * w, cy + 0.04f * h);
                p.startNewSubPath(cx + 0.08f * w, cy - 0.08f * h);
                p.lineTo(cx + 0.30f * w, cy + 0.04f * h);
                p.lineTo(cx + 0.08f * w, cy + 0.16f * h);
                g.strokePath(p, juce::PathStrokeType((float) lw));
            }
            else if (c.left == 0 && c.c == 0x00d7) // ×
            {
                const float a = 0.26f * w;
                juce::Path p;
                p.startNewSubPath(cx - a, cy - a);
                p.lineTo(cx + a, cy + a);
                p.startNewSubPath(cx + a, cy - a);
                p.lineTo(cx - a, cy + a);
                g.strokePath(p, juce::PathStrokeType((float) lw));
            }
            else if (c.left == 0 && c.c == 0x25cf) // ●
            {
                const float rr = 0.30f * w;
                g.fillEllipse(cx - rr, cy - rr, 2.0f * rr, 2.0f * rr);
            }
            else if (c.left == 0 && c.c >= 0x2800 && c.c <= 0x28ff)
            {
                const float rad = 0.15f * w;
                for (int q = 0; q < 8; ++q)
                    if ((c.c - 0x2800) & (q / 2 == 3 ? (0x40 << (q % 2)) : (1 << (q / 2 + 3 * (q % 2)))))
                        g.fillEllipse(x + (float) r.getWidth() * (0.3f + 0.4f * (float) (q % 2)) - rad,
                                      y + (float) r.getHeight() * (0.125f + 0.25f * (float) (q / 2)) - rad, 2.0f * rad, 2.0f * rad);
            }
            else
            {
                const auto glyph = [&](juce::juce_wchar code, float offset) {
                    const float gx = (c.left != 0 ? (float) i * w : x + ((float) r.getWidth() - w) * 0.5f) + offset;
                    if (const auto id = fonts[c.bold ? 1 : 0].getTypefacePtr()->getNominalGlyphForCodepoint(code))
                    {
                        const float size = w / 0.6f; // Geist Mono: advance 0.6 em, ascent 1.005 + descent 0.295 em
                        const uint16_t at = (uint16_t) *id;
                        const juce::Point<float> origin { gx, y + (h - 1.3f * size) * 0.5f + 1.005f * size };
                        g.setFont(fonts[c.bold ? 1 : 0]);
                        g.getInternalContext().drawGlyphs({ &at, 1 }, { &origin, 1 }, {});
                    }
                };
                if (c.left != 0)
                    glyph(c.left, -w * 0.5f), glyph(c.c, w * 0.5f);
                else
                    glyph(c.c, 0.0f);
            }
        }

        if (c.hasDots)
        {
            const int x0 = r.getX(), y0 = r.getY(), x1 = r.getRight(), y1 = r.getBottom();
            for (int q = 0; q < 8; ++q)
            {
                const auto& d = c.dots[(size_t) q];
                if (d.radius == 0)
                    continue;
                const float rad = juce::jmax(0.6f, w * (float) d.radius / 100.0f);
                const float dx = ((float) (2 * i + (q & 1)) + 0.5f) * w * 0.5f;
                const float dy = ((float) (4 * j + (q >> 1)) + 0.5f) * h * 0.25f;
                const int px0 = (int) std::floor(dx - rad), px1 = (int) std::floor(dx + rad);
                const int py0 = (int) std::floor(dy - rad), py1 = (int) std::floor(dy + rad);
                const float a = (float) (px1 - px0 + 1) * 0.5f, b = (float) (py1 - py0 + 1) * 0.5f;
                g.setColour(d.fg);
                for (int row = juce::jmax(py0, y0); row <= juce::jmin(py1, y1 - 1); ++row)
                {
                    const int edge = juce::jmin(row - py0, py1 - row);
                    int inset = 0;
                    if (px1 - px0 >= 2 && py1 - py0 >= 2)
                    {
                        if (px1 - px0 <= 5)
                            inset = edge == 0 ? (px1 - px0 == 5 && py1 - py0 >= 5 ? 2 : 1)
                                              : (edge == 1 && px1 - px0 == 5 && py1 - py0 >= 5 ? 1 : 0);
                        else
                        {
                            const float v = ((float) row + 0.5f - (float) py0 - b) / b;
                            inset = jsRound((double) a * (1.0 - std::sqrt((double) juce::jmax(0.0f, 1.0f - v * v))));
                        }
                    }
                    const int leftPx = juce::jmax(x0, px0 + inset), rightPx = juce::jmin(x1, px1 + 1 - inset);
                    if (rightPx > leftPx)
                        g.fillRect(leftPx, row, rightPx - leftPx, 1);
                }
            }
        }
    }

    void show(const CellGrid& g, juce::Component& owner, juce::Rectangle<int> localArea)
    {
        std::optional<juce::Graphics> context;
        if (image.isValid())
            context.emplace(image);
        const auto area = localArea.toFloat();
        const float sx = area.getWidth() / (float) cols, sy = area.getHeight() / (float) rows;
        const auto cellArea = [&](int i, int j) { return juce::Rectangle<float>(area.getX() + sx * (float) i, area.getY() + sy * (float) j, sx, sy); };
        for (int j = 0; j < rows; ++j)
            for (int i = 0, first = -1, last = -1; i <= cols; ++i)
            {
                if (i < cols && g.cell(i, j) != shown.cell(i, j))
                {
                    shown.cell(i, j) = g.cell(i, j);
                    first = first < 0 ? i : first;
                    last = i;
                    if (context)
                        drawCell(*context, i, j);
                }
                else if (first >= 0 && (i == cols || i - last > 8))
                {
                    owner.repaint(cellArea(first, j).getUnion(cellArea(last, j)).getSmallestIntegerContainer());
                    first = -1;
                }
            }
    }

    void paint(juce::Graphics& g, juce::Rectangle<int> localArea)
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int iw = juce::jmax(1, juce::roundToInt((float) localArea.getWidth() * scale));
        const int ih = juce::jmax(1, juce::roundToInt((float) localArea.getHeight() * scale));
        if (image.getWidth() != iw || image.getHeight() != ih)
        {
            lastScale = (float) iw / (float) juce::jmax(1, design.getWidth());
            image = juce::Image(juce::Image::RGB, iw, ih, false, juce::SoftwareImageType());
            const float fontSize = (float) iw / (float) cols / 0.6f;
            fonts[0] = mono(fontSize, false);
            fonts[1] = mono(fontSize, true);
            juce::Graphics ig(image);
            ig.fillAll(colours::bg);
            for (int j = 0; j < rows; ++j)
                for (int i = 0; i < cols; ++i)
                    drawCell(ig, i, j);
        }
        g.drawImageTransformed(image, juce::AffineTransform::scale((float) localArea.getWidth() / (float) iw,
                                                                   (float) localArea.getHeight() / (float) ih)
                                          .translated((float) localArea.getX(), (float) localArea.getY()));
    }
};
} // namespace snap::ui

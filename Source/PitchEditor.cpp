// Pitch's editor: compact 464 x 368 (58 x 23 cells of 8 x 16, Geist Mono on #0d0d0d) family ASCII face ported
// directly from tool.html?o=final (tfinal.js + grid.js dialKnob/bigKnob), with David's mandatory removal of the
// header (row 2) and row-20 hairlines and no host bar (exact 16 px / 1-row / 2-col symmetric margins & gaps).
// Header: Inter Medium "Pitch", centered fixed-width < preset > stepper with 4-group 16-preset dropdown, 5-cell
// sky-cyan braille level meter, daveydidit.
// Controls: hero BIG stepped pitch dial (scale 0.90, -24..+24 st) with mirror-symmetric -12/+12 and -24/+24 marks,
// three small dials (scale 0.50: formant, fine, mix), and two symmetric < value > menus (formant follow/free,
// quality ultra/high/medium/low) with ASCII popup lists. Zero sliders; scaled 50-200% with fixed aspect ratio.
#include "BinaryData.h"
#include "Pitch.h"
#include "PresetMenu.h"
#include <array>
#include <cmath>
#include <cstring>
#include <optional>
#include <vector>

using namespace juce;

namespace
{
using namespace pitchplugin;

constexpr int COLS = gridCols; // 58
constexpr int ROWS = gridRows; // 23
constexpr int W = editorDesignWidth;  // 464
constexpr int H = editorDesignHeight; // 368
constexpr float cw = (float) cellW;   // 8.0f
constexpr float ch = (float) cellH;   // 16.0f

// Header geometry on row 1 (exact center = 29.0)
constexpr int headerRow = 1;
constexpr int titleCol = 2;
constexpr int prevCol = 21;
constexpr int nameCol = 22;
constexpr int nameW = 14;
constexpr int nextCol = 36;
constexpr int meterCol = 39;
constexpr int meterW = 5;
constexpr int brandRightCol = 55;

const Colour page       { 0xff0d0d0d };
const Colour primary    { 0xffececec };
const Colour cream      { 0xffefe6d2 };
const Colour light      { 0xffbcbcbc };
const Colour muted      { 0xff7a7a7a };
const Colour dim        { 0xff454545 };
const Colour rule       { 0xff2a2a2a };
const Colour faceHi     { 0xff2d2c30 };
const Colour faceLo     { 0xff201f23 };

const Colour inkPitch   { 0xff5ec8ff };
const Colour inkFormant { 0xffff6054 };
const Colour inkFine    { 0xffff9a35 };
const Colour inkMix     { 0xffffc83d };

String u(const char* s) { return String::fromUTF8(s); }
String minus(const String& s) { return s.replace("-", u("−")); }
Rectangle<int> cells(int x, int y, int w, int h) { return { x * cellW, y * cellH, w * cellW, h * cellH }; }
constexpr uint8 brailleBit(int dx, int dy) { return (uint8) (dy == 3 ? 0x40 << dx : 1 << (dy + 3 * dx)); }
int jsRound(double v) { return (int) std::floor(v + 0.5); }

Typeface::Ptr monoFace(bool bold)
{
    static const Typeface::Ptr faces[] {
        Typeface::createSystemTypefaceFor(BinaryData::GeistMonoRegular_ttf, BinaryData::GeistMonoRegular_ttfSize),
        Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize),
    };
    return faces[bold ? 1 : 0];
}
Typeface::Ptr titleFace()
{
    static const Typeface::Ptr face = Typeface::createSystemTypefaceFor(BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
    return face;
}
Font mono(float size, bool bold) { return Font(FontOptions(monoFace(bold)).withPointHeight(size)); }

struct KnobSpec
{
    const char* id;
    const char* label;
    Colour ink;
    int xc, labelRow, cy, valRow;
    double scale;
    bool centred;
    int span, hitW, hitH;
    int lo, hi, def;
    int dragSensitivity;
    std::array<double, 5> sweetSpots;
    int numSweetSpots;
};

const KnobSpec knobSpecs[] = {
    {
        "pitch", "pitch", inkPitch,
        29, 3, 33, 12,
        0.90, true, 14, 18, 10,
        -24, 24, 0, 240,
        { 0.25, (24.0 - 7.0) / 48.0, 0.5, (24.0 + 7.0) / 48.0, 0.75 }, 5
    },
    {
        "formant", "formant", inkFormant,
        13, 14, 69, 19,
        0.50, true, 12, 10, 6,
        -24, 24, 0, 200,
        { 0.25, 0.5, 0.75, 0.0, 0.0 }, 3
    },
    {
        "fine", "fine", inkFine,
        29, 14, 69, 19,
        0.50, true, 12, 10, 6,
        -50, 50, 0, 200,
        { 0.5, 0.0, 0.0, 0.0, 0.0 }, 1
    },
    {
        "mix", "mix", inkMix,
        45, 14, 69, 19,
        0.50, false, 12, 10, 6,
        0, 100, 100, 200,
        { 0.5, 0.0, 0.0, 0.0, 0.0 }, 1
    },
};
constexpr int numKnobs = (int) std::size(knobSpecs);

struct SelectorSpec
{
    const char* id;
    const char* label;
    StringArray names;
    int labelCol, atCol, slot, row;
    Rectangle<int> popupRoom;
};
const SelectorSpec selectorSpecs[] = {
    { "fmode",   "formant", { "follow", "free" },                  4, 12, 10, 21, { 10, 15, 14, 6 } },
    { "quality", "quality", { "ultra", "high", "medium", "low" }, 36, 44, 10, 21, { 42, 13, 14, 8 } },
};
constexpr int numSelectors = (int) std::size(selectorSpecs);

struct Dot
{
    Colour fg;
    uint8 radius = 0; // % of cell width; 0 = empty
    bool operator!=(const Dot& o) const { return radius != o.radius || (radius != 0 && fg != o.fg); }
};
struct Cell
{
    juce_wchar c = ' ';
    Colour fg, bg;
    bool bold = false;
    uint8 edge = 0;
    juce_wchar left = 0; // half-cell centring
    bool hasDots = false;
    std::array<Dot, 8> dots {};
    bool operator!=(const Cell& o) const
    {
        if (c != o.c || fg != o.fg || bg != o.bg || bold != o.bold || edge != o.edge || left != o.left || hasDots != o.hasDots)
            return true;
        if (hasDots)
            for (size_t q = 0; q < 8; ++q)
                if (dots[q] != o.dots[q]) return true;
        return false;
    }
};
enum Mode { merge, under, over };
using Dots = std::vector<std::pair<int, int>>;

struct Grid
{
    int cols, rows;
    std::vector<Cell> cells;

    Grid(int c, int r) : cols(c), rows(r), cells((size_t) (c * r)) {}
    Cell& cell(int x, int y) { return cells[(size_t) (y * cols + x)]; }
    const Cell& cell(int x, int y) const { return cells[(size_t) (y * cols + x)]; }

    void put(int x, int y, const String& s, Colour fg, bool bold = false, Colour bg = {})
    {
        for (auto p = s.getCharPointer(); !p.isEmpty(); ++x)
            if (const auto chCode = p.getAndAdvance(); isPositiveAndBelow(x, cols) && isPositiveAndBelow(y, rows))
            {
                auto& dst = cell(x, y);
                dst.c = chCode; dst.fg = fg; dst.bg = bg; dst.bold = bold;
                dst.left = 0; dst.hasDots = false; dst.dots = {};
            }
    }
    void right(int x, int y, const String& s, Colour fg, bool bold = false) { put(x - s.length() + 1, y, s, fg, bold); }
    void centre(int x, int w, int y, String s, Colour fg, bool bold = false)
    {
        s = s.substring(0, w);
        x += (w - s.length()) / 2;
        put(x, y, s, fg, bold);
        if ((w - s.length()) % 2 != 0)
            for (int k = 0; k <= s.length(); ++k)
                if (isPositiveAndBelow(x + k, cols) && isPositiveAndBelow(y, rows))
                {
                    auto& dst = cell(x + k, y);
                    dst.c = k < s.length() ? s[k] : ' ';
                    dst.fg = fg; dst.bg = {}; dst.bold = bold;
                    dst.left = k > 0 ? s[k - 1] : ' ';
                    dst.hasDots = false; dst.dots = {};
                }
    }
    void braille(int x, int y, int w, int h, const Dots& pts, Colour fg, Mode mode = merge)
    {
        std::vector<uint8> bits((size_t) (w * h));
        for (auto [dx, dy] : pts)
            if (isPositiveAndBelow(dx, 2 * w) && isPositiveAndBelow(dy, 4 * h))
                bits[(size_t) (dy / 4 * w + dx / 2)] |= brailleBit(dx % 2, dy % 4);
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                if (int v = bits[(size_t) (j * w + i)]; v != 0 && isPositiveAndBelow(x + i, cols) && isPositiveAndBelow(y + j, rows))
                {
                    auto& dst = cell(x + i, y + j);
                    const bool old = dst.c >= 0x2800 && dst.c <= 0x28ff;
                    if (old && mode == under) continue;
                    const int prevBits = old && mode == merge ? (int) dst.c - 0x2800 : 0;
                    const uint8 prevEdge = dst.edge;
                    dst = {};
                    dst.c = (juce_wchar) (0x2800 + (v | prevBits));
                    dst.fg = fg;
                    dst.edge = prevEdge;
                }
    }
    void dot(int dx, int dy, Colour fg, uint8 radius = 12, Mode mode = over)
    {
        if (!isPositiveAndBelow(dx, 2 * cols) || !isPositiveAndBelow(dy, 4 * rows)) return;
        auto& dst = cell(dx / 2, dy / 4);
        if (mode == under && dst.c != ' ') return;
        dst.hasDots = true;
        auto& d = dst.dots[(size_t) ((dy & 3) * 2 + (dx & 1))];
        if (d.radius == 0 || mode == over) d = { fg, radius };
    }
    void meter(int x, int y, int w, int h, int from, int to, double fraction, Colour on)
    {
        const int lit = jsRound(jlimit(0.0, 1.0, fraction) * (double) (2 * w));
        Dots off, lights;
        for (int k = 0; k < 2 * w; ++k)
            for (int t = from; t < to; ++t)
                (k < lit ? lights : off).push_back({ k, t });
        braille(x, y, w, h, off, rule);
        braille(x, y, w, h, lights, on, over);
    }
};

// Murmur/Crumb bigKnob dial (identical to grid.js at scale 1.0 / 0.50).
void bigKnob(Grid& g, int xc, int cy, double norm, double scale, bool centred, Colour ink, bool isOff)
{
    const double k = scale;
    const double cx = 2.0 * (double) xc - 0.5;
    const double v = jlimit(0.0, 1.0, norm);
    const Colour unlit = isOff ? rule : dim;
    const Colour lit = isOff ? dim : ink;
    const Colour needle = isOff ? muted : cream;
    const auto putDot = [&](int px, int py, Colour col, uint8 r) {
        g.dot(jsRound(cx + ((double) px - 19.5) * k), jsRound((double) cy + ((double) py - 20.0) * k), col, r);
    };
    const auto mark = [&](double a, double r, Colour col, uint8 size) {
        putDot(jsRound(19.5 + r * std::sin(a)), jsRound(20.0 - r * std::cos(a)), col, size);
    };
    const auto angle = [](double t) { return (t - 0.5) * MathConstants<double>::pi * 1.5; };

    for (int dy = -14; dy <= 14; ++dy)
        for (int dx = -14; dx <= 14; ++dx)
        {
            if (dx * dx + dy * dy > 192 || (dx + dy) % 3 != 0) continue;
            putDot(jsRound(19.5 + (double) dx), jsRound(20.0 + (double) dy), dx - dy > 3 ? faceHi : faceLo, 8);
        }
    for (int i = 0; i <= 90; ++i)
    {
        const double t = (double) i / 90.0;
        const bool on = centred ? (t >= jmin(0.5, v) && t <= jmax(0.5, v)) : t <= v;
        mark(angle(t), 16.0, on ? lit : unlit, 13);
    }
    for (int i = 0; i <= 24; ++i)
        mark(angle((double) i / 24.0), 18.0, i % 6 == 0 ? muted : rule, 8);
    for (int r = 1; r <= 12; ++r)
        mark(angle(v), (double) r, needle, 12);
}

bool isNativeScale(double scale)
{
    return std::abs(scale - 1.0) < 1e-9 || std::abs(scale - 0.5) < 1e-9;
}

double dialTickRadius(double scale)
{
    if (isNativeScale(scale)) return 18.0 * scale;
    const double rDisc = (double) jmax(4, jsRound(13.8 * scale));
    const double rArc = jmax(rDisc + 1.5, 16.0 * scale);
    return jmax(rArc + 1.6, 18.0 * scale);
}

// Arbitrary-scale dial helper built directly on bigKnob geometry (identical to grid.js dialKnob).
void dialKnob(Grid& g, int xc, int cy, double norm, double scale, bool centred, Colour ink, bool isOff)
{
    if (isNativeScale(scale))
    {
        bigKnob(g, xc, cy, norm, scale, centred, ink, isOff);
        return;
    }
    const double k = scale;
    const double cx = 2.0 * (double) xc - 0.5;
    const double v = jlimit(0.0, 1.0, norm);
    const Colour unlit = isOff ? rule : dim;
    const Colour lit = isOff ? dim : ink;
    const Colour needle = isOff ? muted : cream;
    const auto angle = [](double t) { return (t - 0.5) * MathConstants<double>::pi * 1.5; };
    const auto mark = [&](double a, double r, Colour col, uint8 size) {
        g.dot(jsRound(cx + r * std::sin(a)), jsRound((double) cy - r * std::cos(a)), col, size);
    };

    const int rDisc = jmax(4, jsRound(13.8 * k));
    const double rArc = jmax((double) rDisc + 1.5, 16.0 * k);
    const double rTick = jmax(rArc + 1.6, 18.0 * k);
    const int rNeedle = jmax(3, jsRound(12.0 * k));
    const double rDisc2 = (double) (rDisc * rDisc) + (double) rDisc * 0.35;
    const int stride = k >= 0.72 ? 3 : 2;

    for (int dy = -rDisc; dy <= rDisc; ++dy)
        for (int dx = -rDisc; dx <= rDisc; ++dx)
        {
            if ((double) (dx * dx + dy * dy) > rDisc2 || (dx + dy) % stride != 0) continue;
            g.dot(jsRound(cx + (double) dx), jsRound((double) cy + (double) dy), dx - dy > 2 ? faceHi : faceLo, 8);
        }
    for (int i = 0; i <= 90; ++i)
    {
        const double t = (double) i / 90.0;
        const bool on = centred ? (t >= jmin(0.5, v) && t <= jmax(0.5, v)) : t <= v;
        mark(angle(t), rArc, on ? lit : unlit, 13);
    }
    for (int i = 0; i <= 24; ++i)
        mark(angle((double) i / 24.0), rTick, i % 6 == 0 ? muted : rule, 8);
    for (int r = 1; r <= rNeedle; ++r)
        mark(angle(v), (double) r, needle, 12);
}

void drawSweetSpots(Grid& g, const KnobSpec& k, double norm, bool isOff)
{
    if (k.numSweetSpots <= 0) return;
    const double cx = 2.0 * (double) k.xc - 0.5;
    const double rTick = dialTickRadius(k.scale);
    for (int i = 0; i < k.numSweetSpots; ++i)
    {
        const double s = k.sweetSpots[(size_t) i];
        const double a = (s - 0.5) * MathConstants<double>::pi * 1.5;
        const bool near = std::abs(norm - s) < 0.015;
        const Colour col = isOff ? dim : (near ? k.ink : light);
        const int px = jsRound(cx + rTick * std::sin(a));
        const int py = jsRound((double) k.cy - rTick * std::cos(a));
        g.dot(px, py, col, near ? 12 : 9);
    }
}

// Cached full-face cell-grid sheet, redrawing only changed cells at physical pixel resolution.
struct Sheet
{
    int cols, rows;
    Rectangle<int> design;
    Grid shown;
    Image image;
    Font fonts[2] { mono(1, false), mono(1, true) };
    float lastScale = 1.0f;

    Sheet(int c, int r, Rectangle<int> d) : cols(c), rows(r), design(d), shown(c, r) {}

    Rectangle<int> pixelsOf(int i, int j) const
    {
        const auto px = [this](int k) { return roundToInt((float) k * (float) image.getWidth() / (float) cols); };
        const auto py = [this](int k) { return roundToInt((float) k * (float) image.getHeight() / (float) rows); };
        return Rectangle<int>::leftTopRightBottom(px(i), py(j), px(i + 1), py(j + 1));
    }

    void drawCell(Graphics& g, int i, int j)
    {
        const auto& c = shown.cell(i, j);
        const auto r = pixelsOf(i, j);
        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(r);
        g.setColour(c.bg.isTransparent() ? page : c.bg);
        g.fillRect(r);

        const float w = (float) image.getWidth() / (float) cols;
        const float h = (float) image.getHeight() / (float) rows;
        const float x = (float) r.getX(), y = (float) r.getY();
        const int thin = jmax(1, roundToInt(lastScale));

        if (c.edge == 3)
        {
            g.setColour(rule);
            g.fillRect(roundToInt(x + (float) (r.getWidth() - thin) * 0.5f), r.getY(), thin, r.getHeight());
        }
        else if (c.edge != 0)
        {
            g.setColour(rule);
            g.fillRect(r.getX(), c.edge == 2 ? r.getY() : roundToInt(y + (float) r.getHeight() * 0.5f), r.getWidth(), thin);
        }

        if (c.c != ' ' || c.left > ' ')
        {
            g.setColour(c.fg);
            if (c.c >= 0x2800 && c.c <= 0x28ff)
            {
                const float rad = 0.15f * w;
                for (int q = 0; q < 8; ++q)
                    if ((c.c - 0x2800) & brailleBit(q % 2, q / 2))
                        g.fillEllipse(x + (float) r.getWidth() * (0.3f + 0.4f * (float) (q % 2)) - rad,
                                      y + (float) r.getHeight() * (0.125f + 0.25f * (float) (q / 2)) - rad,
                                      2.0f * rad, 2.0f * rad);
            }
            else
            {
                const auto glyph = [&](juce_wchar code, float offset) {
                    const float gx = (c.left != 0 ? (float) i * w : x + ((float) r.getWidth() - w) * 0.5f) + offset;
                    if (const auto id = fonts[c.bold ? 1 : 0].getTypefacePtr()->getNominalGlyphForCodepoint(code))
                    {
                        const float size = w / 0.6f; // Geist Mono: advance 0.6 em, ascent 1.005 + descent 0.295 em
                        const uint16_t at = (uint16_t) *id;
                        const Point<float> origin { gx, y + (h - 1.3f * size) * 0.5f + 1.005f * size };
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
                if (d.radius == 0) continue;
                const float rad = jmax(0.6f, w * (float) d.radius / 100.0f);
                const float dx = ((float) (2 * i + (q & 1)) + 0.5f) * w * 0.5f;
                const float dy = ((float) (4 * j + (q >> 1)) + 0.5f) * h * 0.25f;
                const int px0 = (int) std::floor(dx - rad), px1 = (int) std::floor(dx + rad);
                const int py0 = (int) std::floor(dy - rad), py1 = (int) std::floor(dy + rad);
                const float a = (float) (px1 - px0 + 1) * 0.5f, b = (float) (py1 - py0 + 1) * 0.5f;
                g.setColour(d.fg);
                for (int row = jmax(py0, y0); row <= jmin(py1, y1 - 1); ++row)
                {
                    const int edge = jmin(row - py0, py1 - row);
                    int inset = 0;
                    if (px1 - px0 >= 2 && py1 - py0 >= 2)
                    {
                        if (px1 - px0 <= 5)
                            inset = edge == 0 ? (px1 - px0 == 5 && py1 - py0 >= 5 ? 2 : 1)
                                              : (edge == 1 && px1 - px0 == 5 && py1 - py0 >= 5 ? 1 : 0);
                        else
                        {
                            const float v = ((float) row + 0.5f - (float) py0 - b) / b;
                            inset = jsRound((double) a * (1.0 - std::sqrt((double) jmax(0.0f, 1.0f - v * v))));
                        }
                    }
                    const int leftPx = jmax(x0, px0 + inset), rightPx = jmin(x1, px1 + 1 - inset);
                    if (rightPx > leftPx) g.fillRect(leftPx, row, rightPx - leftPx, 1);
                }
            }
        }
    }

    void show(const Grid& g, Component& owner, Rectangle<int> localArea)
    {
        std::optional<Graphics> context;
        if (image.isValid()) context.emplace(image);
        const auto area = localArea.toFloat();
        const float sx = area.getWidth() / (float) cols, sy = area.getHeight() / (float) rows;
        const auto cellArea = [&](int i, int j) { return Rectangle<float>(area.getX() + sx * (float) i, area.getY() + sy * (float) j, sx, sy); };
        for (int j = 0; j < rows; ++j)
            for (int i = 0, first = -1, last = -1; i <= cols; ++i)
            {
                if (i < cols && g.cell(i, j) != shown.cell(i, j))
                {
                    shown.cell(i, j) = g.cell(i, j);
                    first = first < 0 ? i : first;
                    last = i;
                    if (context) drawCell(*context, i, j);
                }
                else if (first >= 0 && (i == cols || i - last > 8))
                {
                    owner.repaint(cellArea(first, j).getUnion(cellArea(last, j)).getSmallestIntegerContainer());
                    first = -1;
                }
            }
    }

    void paint(Graphics& g, Rectangle<int> localArea)
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int iw = jmax(1, roundToInt((float) localArea.getWidth() * scale));
        const int ih = jmax(1, roundToInt((float) localArea.getHeight() * scale));
        if (image.getWidth() != iw || image.getHeight() != ih)
        {
            lastScale = (float) iw / (float) jmax(1, design.getWidth());
            image = Image(Image::RGB, iw, ih, false, SoftwareImageType());
            const float fontSize = (float) iw / (float) cols / 0.6f;
            fonts[0] = mono(fontSize, false);
            fonts[1] = mono(fontSize, true);
            Graphics ig(image);
            ig.fillAll(page);
            for (int j = 0; j < rows; ++j)
                for (int i = 0; i < cols; ++i)
                    drawCell(ig, i, j);
        }
        g.drawImageTransformed(image,
                               AffineTransform::scale((float) localArea.getWidth() / (float) iw, (float) localArea.getHeight() / (float) ih)
                                   .translated((float) localArea.getX(), (float) localArea.getY()));
    }
};

struct Look : LookAndFeel_V4
{
    Font getLabelFont(Label&) override { return mono(cw / 0.6f, false); }
    void drawLabel(Graphics&, Label&) override {}
    void drawRotarySlider(Graphics&, int, int, int, int, float, float, float, Slider&) override {}
    Label* createSliderTextBox(Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox(s);
        l->setColour(Label::backgroundWhenEditingColourId, page);
        l->setColour(Label::textWhenEditingColourId, cream);
        l->setColour(Label::outlineWhenEditingColourId, {});
        l->setColour(TextEditor::highlightColourId, inkPitch.withAlpha(0.4f));
        l->setColour(TextEditor::highlightedTextColourId, cream);
        l->setColour(CaretComponent::caretColourId, inkPitch);
        return l;
    }
};

struct Key : Button
{
    std::function<void(int)> onStep;
    float wheel = 0.0f;
    explicit Key(const String& id) : Button(id)
    {
        setComponentID(id);
        setRepaintsOnMouseActivity(false);
    }
    void paintButton(Graphics&, bool, bool) override {}
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& w) override
    {
        if (!onStep) return Button::mouseWheelMove(e, w);
        wheel += (std::abs(w.deltaY) > 0 ? w.deltaY : -w.deltaX) * (w.isReversed ? -1.0f : 1.0f);
        if (std::abs(wheel) >= 0.12f) onStep(wheel > 0 ? 1 : -1), wheel = 0.0f;
    }
    bool keyPressed(const KeyPress& k) override
    {
        const int code = k.getKeyCode();
        if (onStep && (code == KeyPress::upKey || code == KeyPress::rightKey || code == KeyPress::downKey || code == KeyPress::leftKey))
            return onStep(code == KeyPress::upKey || code == KeyPress::rightKey ? 1 : -1), true;
        return Button::keyPressed(k);
    }
};

struct Editor : AudioProcessorEditor, Timer
{
    PitchProcessor& proc;
    Look look;
    Component layer; // controls in design pixels (464 x 368)
    Slider knobs[numKnobs];
    Key prev { "prev" }, next { "next" }, presetBtn { "preset" };
    OwnedArray<Key> selArrows;
    OwnedArray<Key> selMenuBtns;

    PresetMenu presetMenu { "presetMenu", "presets", "preset" };
    PresetMenu fmodeMenu  { "fmodeMenu",  "formant", "fmode:" };
    PresetMenu qualityMenu { "qualityMenu", "quality", "quality:" };

    bool held = false;
    PictureHold holdState {};
    uint32_t seenBlocks = 0;
    double heard = -1e9, peakAt = 0.0;
    float outPeak = 0.0f;
    bool flat = true;

    Sheet face { COLS, ROWS, { 0, 0, W, H } };

    explicit Editor(PitchProcessor& p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true);
        setLookAndFeel(&look);
        addAndMakeVisible(layer);
        layer.setBounds(0, 0, W, H);

        // Stepped integer rotary dials (zero sliders)
        for (int i = 0; i < numKnobs; ++i)
        {
            auto& k = knobs[i];
            const auto& s = knobSpecs[i];
            k.setSliderStyle(Slider::RotaryVerticalDrag);
            k.setTextBoxStyle(Slider::TextBoxBelow, false, 80, 16);
            k.setTitle(s.label);
            k.setComponentID(s.id);
            k.setRepaintsOnMouseActivity(false);
            k.setRange((double) s.lo, (double) s.hi, 1.0);
            k.setMouseDragSensitivity(s.dragSensitivity);
            k.textFromValueFunction = [this, i](double) { return knobText(i); };
            k.valueFromTextFunction = [this, i](const String& t) { return knobFromText(i, t); };
            k.setDoubleClickReturnValue(true, (double) s.def);
            k.setValue((double) knobIntValue(i), dontSendNotification);
            k.onDragStart = [this, i] { gesture(i, true); };
            k.onDragEnd = [this, i] { gesture(i, false); };
            k.onValueChange = [this, i] { setKnob(i, knobs[i].getValue()); };
            k.setBounds(cells(s.xc - s.hitW / 2, s.labelRow, s.hitW, s.hitH));
            layer.addAndMakeVisible(k);
        }

        // Header fixed-width < preset > stepper + grouped dropdown
        prev.onClick = [this] { closeMenus(); proc.stepPreset(-1); refreshSheet(); };
        next.onClick = [this] { closeMenus(); proc.stepPreset(1); refreshSheet(); };
        prev.onStep = next.onStep = presetBtn.onStep = [this](int by) { closeMenus(); proc.stepPreset(by); refreshSheet(); };
        presetBtn.onClick = [this] { showPresets(); };
        prev.setTitle("previous preset");
        presetBtn.setTitle("presets");
        next.setTitle("next preset");
        prev.setBounds(cells(prevCol - 1, headerRow, 2, 1));
        presetBtn.setBounds(cells(nameCol, headerRow, nameW, 1));
        next.setBounds(cells(nextCol, headerRow, 2, 1));
        layer.addAndMakeVisible(prev);
        layer.addAndMakeVisible(presetBtn);
        layer.addAndMakeVisible(next);

        // Two symmetric bottom < value > menus with popup lists
        for (int i = 0; i < numSelectors; ++i)
        {
            const auto& s = selectorSpecs[i];
            auto* dec = selArrows.add(new Key(String(s.id) + "-"));
            auto* inc = selArrows.add(new Key(String(s.id) + "+"));
            auto* mid = selMenuBtns.add(new Key(String(s.id) + ":menu"));

            dec->setBounds(cells(s.atCol, s.row, 2, 1));
            mid->setBounds(cells(s.atCol + 2, s.row, jmax(2, s.slot - 4), 1));
            inc->setBounds(cells(s.atCol + s.slot - 2, s.row, 2, 1));

            dec->onClick = [this, i] { closeMenus(); stepSelector(i, -1); refreshSheet(); };
            inc->onClick = [this, i] { closeMenus(); stepSelector(i, 1); refreshSheet(); };
            dec->onStep = inc->onStep = mid->onStep = [this, i](int d) { closeMenus(); stepSelector(i, d); refreshSheet(); };
            mid->onClick = [this, i] { showSelectorMenu(i); };

            dec->setTitle(String("previous ") + s.label);
            mid->setTitle(String(s.label) + " menu");
            inc->setTitle(String("next ") + s.label);

            layer.addAndMakeVisible(dec);
            layer.addAndMakeVisible(mid);
            layer.addAndMakeVisible(inc);
        }

        // ASCII popup menus (preset dropdown, formant mode popup, quality popup)
        for (auto* m : { &presetMenu, &fmodeMenu, &qualityMenu })
        {
            layer.addChildComponent(*m);
            m->font = [](float size, bool bold) { return mono(size, bold); };
            m->drop = 0.5f;
        }
        presetMenu.onChoose = [this](int id) { proc.setCurrentProgram(id); refreshSheet(); };
        fmodeMenu.onChoose = [this](int id) { setChoiceParam(0, id); refreshSheet(); };
        qualityMenu.onChoose = [this](int id) { setChoiceParam(1, id); refreshSheet(); };

        const int stored = proc.editorWidth.load(std::memory_order_relaxed);
        setResizable(true, false);
        setResizeLimits(W / 2, H / 2, W * 2, H * 2);
        getConstrainer()->setFixedAspectRatio((double) W / (double) H);
        const int width = stored > 0 ? jlimit(W / 2, W * 2, stored) : W;
        setSize(width, roundToInt((double) width * (double) H / (double) W));

        seenBlocks = proc.meter.blocks.load(std::memory_order_relaxed);
        heard = peakAt = proc.meter.clock();
        startTimerHz(30);
        timerCallback();
    }

    ~Editor() override { setLookAndFeel(nullptr); }

    float rawValue(const char* id) const { return proc.apvts.getRawParameterValue(id)->load(std::memory_order_relaxed); }
    int intValue(const char* id) const { return roundToInt(rawValue(id)); }
    int knobIntValue(int i) const { return jlimit(knobSpecs[i].lo, knobSpecs[i].hi, intValue(knobSpecs[i].id)); }

    double knobNorm(int i) const
    {
        const auto& s = knobSpecs[i];
        return (double) (knobIntValue(i) - s.lo) / (double) (s.hi - s.lo);
    }

    String knobText(int i) const
    {
        const auto* p = proc.apvts.getParameter(knobSpecs[i].id);
        return minus(p->getCurrentValueAsText());
    }

    double knobFromText(int i, const String& t) const
    {
        const auto* p = proc.apvts.getParameter(knobSpecs[i].id);
        const float norm = p->getValueForText(t);
        return (double) roundToInt(p->convertFrom0to1(norm));
    }

    void gesture(int i, bool begin)
    {
        auto* p = proc.apvts.getParameter(knobSpecs[i].id);
        begin ? p->beginChangeGesture() : p->endChangeGesture();
    }

    void setKnob(int i, double v)
    {
        const auto& s = knobSpecs[i];
        auto* p = proc.apvts.getParameter(s.id);
        const int snapped = jlimit(s.lo, s.hi, roundToInt(v));
        const float norm = p->convertTo0to1((float) snapped);
        if (std::abs(norm - p->getValue()) > 1e-7f)
            p->setValueNotifyingHost(norm);
    }

    void setChoiceParam(int selIdx, int choiceVal)
    {
        const auto& s = selectorSpecs[selIdx];
        const int clamped = jlimit(0, s.names.size() - 1, choiceVal);
        auto* p = proc.apvts.getParameter(s.id);
        const float norm = p->convertTo0to1((float) clamped);
        if (std::abs(norm - p->getValue()) > 1e-7f)
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost(norm);
            p->endChangeGesture();
        }
    }

    void stepSelector(int selIdx, int by)
    {
        const auto& s = selectorSpecs[selIdx];
        const int cur = jlimit(0, s.names.size() - 1, intValue(s.id));
        const int nextVal = (cur + by + s.names.size()) % s.names.size();
        setChoiceParam(selIdx, nextVal);
    }

    void closeMenus()
    {
        presetMenu.close();
        fmodeMenu.close();
        qualityMenu.close();
    }

    void showPresets()
    {
        fmodeMenu.close();
        qualityMenu.close();
        if (presetMenu.isVisible())
            return presetMenu.close();

        std::vector<PresetMenu::Group> groups;
        for (const auto& g : pitchplugin::presetGroups())
        {
            groups.push_back({ g.name, {} });
            for (int idx : g.presets)
                groups.back().items.push_back({ proc.getProgramName(idx), idx });
        }
        presetMenu.open(std::move(groups), proc.preset.load(std::memory_order_relaxed), { 7, 2, 44, 19 });
    }

    void showSelectorMenu(int selIdx)
    {
        presetMenu.close();
        auto& target = selIdx == 0 ? fmodeMenu : qualityMenu;
        auto& other  = selIdx == 0 ? qualityMenu : fmodeMenu;
        other.close();
        if (target.isVisible())
            return target.close();

        const auto& s = selectorSpecs[selIdx];
        std::vector<PresetMenu::Group> groups;
        groups.push_back({ s.label, {} });
        for (int k = 0; k < s.names.size(); ++k)
            groups.back().items.push_back({ s.names[k], k });
        target.open(std::move(groups), jlimit(0, s.names.size() - 1, intValue(s.id)), s.popupRoom);
    }

    void resized() override
    {
        layer.setTransform(AffineTransform::scale((float) getWidth() / (float) W, (float) getHeight() / (float) H));
        proc.editorWidth.store(getWidth(), std::memory_order_relaxed);
    }

    void hold(const PictureHold* h)
    {
        held = h != nullptr;
        if (held)
            holdState = *h;
        timerCallback();
    }

    void timerCallback() override
    {
        const double now = proc.meter.clock();
        const auto b = proc.meter.blocks.load(std::memory_order_relaxed);
        const bool fresh = b != seenBlocks;
        seenBlocks = b;
        if (fresh) heard = now, flat = false;
        else if (!flat && now - heard > 150.0) proc.meter.peak.store(0.0f, std::memory_order_relaxed), outPeak = 0.0f, flat = true;

        const double decaySec = jmax(0.0, (now - peakAt) / 1000.0);
        outPeak = jmax(proc.meter.peak.exchange(0.0f, std::memory_order_relaxed),
                       outPeak * Decibels::decibelsToGain((float) (-20.0 * decaySec)));
        if (outPeak < 1e-5f) outPeak = 0.0f;
        peakAt = now;

        for (int i = 0; i < numKnobs; ++i)
            if (auto& k = knobs[i]; !k.isMouseButtonDown())
                if (const double v = (double) knobIntValue(i); std::abs(v - k.getValue()) > 1e-6)
                    k.setValue(v, dontSendNotification);

        refreshSheet();
    }

    void refreshSheet()
    {
        Grid g(COLS, ROWS);

        // Row 1: Compact family header — Pitch | fixed < preset > | 5-cell sky-cyan braille meter | daveydidit
        // (NO row-2 hairline per David's mandatory change.)
        const bool prevHot = prev.isMouseOver() || prev.hasKeyboardFocus(true);
        const bool nextHot = next.isMouseOver() || next.hasKeyboardFocus(true);
        g.put(prevCol, headerRow, "<", prevHot ? primary : muted);
        const String presetLabel = (held && holdState.customLabel.isNotEmpty()) ? holdState.customLabel : proc.presetName();
        g.centre(nameCol, nameW, headerRow, presetLabel, primary, true);
        g.put(nextCol, headerRow, ">", nextHot ? primary : muted);

        const double meterFrac = (held && holdState.meterLevel >= 0.0)
            ? holdState.meterLevel
            : (double) std::sqrt(jmax(0.0f, outPeak));
        g.meter(meterCol, headerRow, meterW, 1, 1, 3, meterFrac, inkPitch);
        g.right(brandRightCol, headerRow, "daveydidit", dim);

        // Mirror-symmetric flanking octave ticks around big pitch dial (xc = 29)
        g.right(18, 7, u("−12"), dim);
        g.put(39, 7, "+12", dim);
        g.right(19, 11, u("−24"), dim);
        g.put(38, 11, "+24", dim);

        // Hero BIG pitch dial + 3 small dials (formant, fine, mix)
        for (int i = 0; i < numKnobs; ++i)
        {
            const auto& k = knobSpecs[i];
            const double norm = knobNorm(i);
            const bool active = knobs[i].isMouseOver() || knobs[i].isMouseButtonDown() || knobs[i].hasKeyboardFocus(true);

            dialKnob(g, k.xc, k.cy, norm, k.scale, k.centred, k.ink, false);
            drawSweetSpots(g, k, norm, false);

            const int x0 = jsRound((double) k.xc - (double) k.span * 0.5);
            g.centre(x0, k.span, k.labelRow, k.label, active ? primary : muted, active);
            g.centre(x0, k.span, k.valRow, knobText(i), cream, true);
        }

        // Row 21: Two symmetric compact < value > menus directly beneath formant & mix
        // (NO row-20 hairline and NO bottom row-22 hairline on native.)
        for (int i = 0; i < numSelectors; ++i)
        {
            const auto& s = selectorSpecs[i];
            const int chosen = jlimit(0, s.names.size() - 1, intValue(s.id));
            const bool decHot = selArrows[2 * i]->isMouseOver() || selArrows[2 * i]->hasKeyboardFocus(true);
            const bool incHot = selArrows[2 * i + 1]->isMouseOver() || selArrows[2 * i + 1]->hasKeyboardFocus(true);
            const bool midHot = selMenuBtns[i]->isMouseOver() || selMenuBtns[i]->hasKeyboardFocus(true);

            g.put(s.labelCol, s.row, s.label, muted);
            g.put(s.atCol, s.row, "<", decHot ? primary : muted);
            g.put(s.atCol + s.slot - 1, s.row, ">", incHot ? primary : muted);
            g.centre(s.atCol + 1, s.slot - 2, s.row, s.names[chosen], midHot ? primary : cream, true);
        }

        face.show(g, *this, getLocalBounds());
    }

    void paint(Graphics& g) override
    {
        face.paint(g, getLocalBounds());

        // Inter Medium "Pitch" title at col 2, row 1 (matching .ptitle in tool.css)
        const float sx = (float) getWidth() / (float) COLS;
        const float sy = (float) getHeight() / (float) ROWS;
        const Rectangle<float> titleArea((float) titleCol * sx, (float) headerRow * sy, 18.0f * sx, sy);
        g.setColour(primary);
        g.setFont(Font(FontOptions(titleFace()).withPointHeight(1.8f * sx)));
        g.drawText("Pitch", titleArea, Justification::centredLeft, false);
    }
};
} // namespace

AudioProcessorEditor* PitchProcessor::createEditor() { return new Editor(*this); }

namespace pitchplugin
{
void holdPicture(AudioProcessorEditor& e, const PictureHold* h)
{
    if (auto* editor = dynamic_cast<Editor*>(&e))
        editor->hold(h);
}
} // namespace pitchplugin

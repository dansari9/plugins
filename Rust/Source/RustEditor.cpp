// rust's editor: Option 7 ("Dusk Meadow Estate", Wagon.h / Wagon.Paint.h) on top (1120 x 512, 176 x 44 ASCII-riso +
// dual-subdot halftone blend), PB-31 standard header overlaid on row 1 (Inter Medium "Rust", centred < preset > with
// grouped dropdown, output dB + live 7-cell braille meter, daveydidit), 1120 x 240 Murmur big-knob control deck
// (scale 0.50, 15 knobs across 5 riso-ink sections + 5 selectors, bottom hairline rule), and bottom name row
// (Rust 0.1.0 Bitcrusher with packet loss and filters.; no play/join-beta buttons on native, no A/B, no randomize).
// Scaled 50-200 % with fixed aspect (1120 x 816 design px). Controls are invisible Sliders and Buttons on their hit
// cells (drag, double-click = default, click value to type, wheel/arrows on steppers).
#include "BinaryData.h"
#include "PresetMenu.h"
#include "Rust.h"
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wsign-conversion", "-Wfloat-equal", "-Wshadow", "-Wconversion", "-Wfloat-conversion", "-Wimplicit-int-conversion", "-Wshorten-64-to-32")
#include "Wagon.Paint.h"
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
#include <array>
#include <cstring>
#include <optional>
#include <vector>

using namespace juce;

namespace
{
constexpr int W = rust::editorDesignWidth;   // 1120
constexpr int H = rust::editorDesignHeight;  // 816
constexpr int VIZ_H = rust::vizDesignHeight; // 512
constexpr float cw = 8.0f, ch = 16.0f;

// Header sheet: row 1 (y = 16..32), cols 3..136, sitting inside o7's pure #0d0d0d upper margin (y = 0..34).
constexpr int headX = 3, headY = 16, headCols = 134, headRows = 1;
constexpr int prevX = 56, slotX = 58, slotW = 24, nextX = 83;
constexpr int outRightX = 116, meterX = 118, meterW = 7, makerRightX = 136;

// Control deck + bottom name row sheet: rows 32..50 (y = 512..816), 140 cols x 19 rows.
constexpr int deckTopRow = 32;
constexpr int deckCols = 140, deckRows = 19;

const Colour page         { 0xff0d0d0d };
const Colour primary      { 0xffececec };
const Colour cream        { 0xffefe6d2 };
const Colour light        { 0xffbcbcbc };
const Colour muted        { 0xff7a7a7a };
const Colour dim          { 0xff454545 };
const Colour rule         { 0xff2a2a2a };
const Colour headerAccent { 0xffff6a2f };
const Colour faceHi       { 0xff2d2c30 };
const Colour faceLo       { 0xff201f23 };

String u(const char* s) { return String::fromUTF8(s); }
String minus(const String& s) { return s.replace("-", u("−")); }
Rectangle<int> cells(int x, int y, int w, int h) { return { x * (int) cw, y * (int) ch, w * (int) cw, h * (int) ch }; }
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

struct SectionSpec
{
    const char* name;
    int x, w;
    int centers[3];
    Colour ink;
};
const SectionSpec sections[] = {
    { "in",     3,   10, { 8, 0, 0 },       Colour(0xffff4f9a) },
    { "crush",  16,  33, { 21, 32, 43 },    Colour(0xffff6054) },
    { "loss",   52,  30, { 57, 67, 77 },    Colour(0xffff6a2f) },
    { "filter", 86,  30, { 91, 101, 111 },  Colour(0xffff9a35) },
    { "out",    119, 18, { 123, 133, 0 },   Colour(0xffffc83d) },
};
constexpr int dividers[] = { 14, 50, 84, 117 };

struct KnobSpec
{
    const char* id;
    const char* name;
    int section, slot, row;
    bool centred;
};
const KnobSpec knobSpecs[] = {
    { "preamp",      "drive",       0, 0, 0, false },
    { "bits",        "bits",        1, 0, 0, false },
    { "rate",        "rate",        1, 1, 0, false },
    { "jitter",      "jitter",      1, 2, 0, false },
    { "dither",      "dither",      1, 0, 1, false },
    { "approxDev",   "anti-alias",  1, 1, 1, true  },
    { "imagesShift", "anti-image",  1, 2, 1, false },
    { "loss",        "loss",        2, 0, 0, false },
    { "speed",       "speed",       2, 1, 0, false },
    { "drop",        "packet loss", 2, 2, 0, false },
    { "lowCut",      "low cut",     3, 0, 0, false },
    { "highCut",     "high cut",    3, 1, 0, false },
    { "reso",        "resonance",   3, 2, 0, false },
    { "mix",         "mix",         4, 0, 0, false },
    { "output",      "output",      4, 1, 0, false },
};
constexpr int numKnobs = (int) std::size(knobSpecs);

struct SelectorSpec
{
    const char* id;
    const char* label;
    StringArray names;
    int section, deckRow;
};
const SelectorSpec selectorSpecs[] = {
    { "stereo", "",          { "stereo", "joint", "mono" },                                          0, 10 },
    { "ear",    "weighting", { "perceptual", "flat" },                                               2,  8 },
    { "fill",   "packets",   { "drop", "repeat" },                                                   2, 10 },
    { "keep",   "delta",     { "off", "on" },                                                        2, 12 },
    { "slope",  "slope",     { "6 dB", "12 dB", "18 dB", "24 dB", "36 dB", "48 dB", "72 dB", "96 dB" }, 3, 10 },
};
constexpr int numSelectors = (int) std::size(selectorSpecs);

int slotWidth(const SelectorSpec& s)
{
    int longest = 0;
    for (const auto& n : s.names) longest = jmax(longest, n.length());
    return longest + 4;
}
std::pair<int, int> selectorX(const SelectorSpec& s) // { labelX, slotX }
{
    int label = 0, slot = 0;
    for (const auto& o : selectorSpecs)
        if (o.section == s.section)
            label = jmax(label, (int) std::strlen(o.label)), slot = jmax(slot, slotWidth(o));
    if (label > 0) ++label;
    const int x = sections[s.section].x + (sections[s.section].w - label - slot) / 2;
    return { x, x + label };
}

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
    uint8 edge = 0; // 1: horizontal middle rule, 2: top edge rule, 3: vertical centre rule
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
    void hRule(int x0, int x1, int y)
    {
        for (int x = x0; x < x1; ++x)
            if (isPositiveAndBelow(x, cols) && isPositiveAndBelow(y, rows))
                cell(x, y).edge = 1;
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
                    const uint8 prevEdge = dst.edge;
                    dst = {};
                    dst.c = (juce_wchar) (0x2800 + (v | (old && mode == merge ? (int) dst.c - 0x2800 : 0)));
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

// Murmur's bigKnob dial (identical to /workspace/rust-viz/www/js/grid.js at scale 0.50).
void bigKnob(Grid& g, int xc, int cy, double norm, bool centred, Colour ink, bool isOff)
{
    constexpr double k = 0.50;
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

// Cached cell-grid sheet (header or deck), redrawing only cells that changed.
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
        const float cx = x + (float) r.getWidth() * 0.5f;
        const float cy = y + (float) r.getHeight() * 0.5f;
        const int lw = jmax(1, roundToInt(w * 0.12f));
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
            else if (c.left == 0 && c.c == 0x2192) // →
            {
                Path p;
                p.startNewSubPath(cx - 0.32f * w, cy + 0.04f * h);
                p.lineTo(cx + 0.30f * w, cy + 0.04f * h);
                p.startNewSubPath(cx + 0.08f * w, cy - 0.08f * h);
                p.lineTo(cx + 0.30f * w, cy + 0.04f * h);
                p.lineTo(cx + 0.08f * w, cy + 0.16f * h);
                g.strokePath(p, PathStrokeType((float) lw));
            }
            else if (c.left == 0 && c.c == 0x2500) // ─
            {
                g.fillRect(r.getX(), roundToInt(cy - (float) lw * 0.5f), r.getWidth(), lw);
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
        l->setColour(TextEditor::highlightColourId, headerAccent.withAlpha(0.4f));
        l->setColour(TextEditor::highlightedTextColourId, cream);
        l->setColour(CaretComponent::caretColourId, headerAccent);
        return l;
    }
};

struct Key : Button
{
    std::function<void(int)> onStep;
    float wheel = 0;
    explicit Key(const String& id) : Button(id) { setComponentID(id), setRepaintsOnMouseActivity(false); }
    void paintButton(Graphics&, bool, bool) override {}
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& w) override
    {
        if (!onStep) return Button::mouseWheelMove(e, w);
        wheel += (std::abs(w.deltaY) > 0 ? w.deltaY : -w.deltaX) * (w.isReversed ? -1.0f : 1.0f);
        if (std::abs(wheel) >= 0.12f) onStep(wheel > 0 ? 1 : -1), wheel = 0;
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
    RustProcessor& proc;
    Look look;
    Component layer; // controls in design pixels (1120 x 816)
    Slider knobs[numKnobs];
    Key prev { "prev" }, next { "next" }, name { "preset" };
    PresetMenu menu;
    OwnedArray<Key> arrows;

    // o7 wagon visualizer
    rust::wagon::Engine wagon;
    rust::wagon::Painter wagonPainter { monoFace(true) };
    std::unique_ptr<rust::wagon::Grid> drawnWagon = std::make_unique<rust::wagon::Grid>();
    bool wagonPrimed = false;

    // timing & live audio peak meter
    bool held = false;
    rust::PictureHold holdState {};
    double simTime = 0.4;
    double tickAt = 0.0;
    uint32_t seenScope = 0;
    double heard = -1e9, peakAt = 0.0;
    float outPeak = 0.0f;
    bool flat = true;

    // cell sheets
    Sheet head { headCols, headRows, { headX * (int) cw, headY, headCols * (int) cw, headRows * (int) ch } };
    Sheet deck { deckCols, deckRows, { 0, VIZ_H, W, H - VIZ_H } };

    static constexpr int userId = 1000, saveId = 999;
    StringArray listed;

    explicit Editor(RustProcessor& p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true);
        setLookAndFeel(&look);
        addAndMakeVisible(layer);
        layer.setBounds(0, 0, W, H);

        for (int i = 0; i < numKnobs; ++i)
        {
            auto& k = knobs[i];
            const auto& s = knobSpecs[i];
            const int xc = sections[s.section].centers[s.slot];
            const int topRow = deckTopRow + (s.row == 0 ? 1 : 8);

            k.setSliderStyle(Slider::RotaryVerticalDrag);
            k.setTextBoxStyle(Slider::TextBoxBelow, false, 80, 16);
            k.setTitle(s.name);
            k.setComponentID(s.id);
            k.setRepaintsOnMouseActivity(false);
            const auto range = knobRange(i);
            k.setRange(range.getStart(), range.getEnd(), 0);
            k.textFromValueFunction = [this, i](double) { return knobText(i); };
            k.valueFromTextFunction = [this, i](const String& t) { return knobFromText(i, t); };
            k.setDoubleClickReturnValue(true, knobDefault(i));
            k.setValue(knobValue(i), dontSendNotification);
            k.onDragStart = [this, i] { gesture(i, true); };
            k.onDragEnd = [this, i] { gesture(i, false); };
            k.onValueChange = [this, i] { setKnob(i, knobs[i].getValue()); };
            k.setBounds(cells(xc - 5, topRow, 10, 6));
            layer.addAndMakeVisible(k);
        }

        prev.onClick = [this] { proc.stepPreset(-1); };
        next.onClick = [this] { proc.stepPreset(1); };
        prev.onStep = next.onStep = [this](int by) { proc.stepPreset(by); };
        name.onClick = [this] { showPresets(); };
        prev.setTitle("previous preset");
        name.setTitle("presets");
        next.setTitle("next preset");
        for (auto [key, x, w] : { std::tuple { &prev, prevX - 1, 3 }, { &name, slotX, slotW }, { &next, nextX - 1, 3 } })
            layer.addAndMakeVisible(*key), key->setBounds(cells(x, 1, w, 1));

        for (int i = 0; i < numSelectors; ++i)
            for (int by : { -1, 1 })
            {
                const auto& s = selectorSpecs[i];
                auto* key = arrows.add(new Key(String(s.id) + (by < 0 ? "-" : "+")));
                const int at = selectorX(s).second;
                const int w = slotWidth(s);
                key->setBounds(cells(by < 0 ? at : at + w - 2, deckTopRow + s.deckRow, 2, 1));
                key->onClick = [this, i, by] { stepSelector(i, by); };
                key->onStep = [this, i](int d) { stepSelector(i, d); };
                key->setTitle(String(by < 0 ? "previous " : "next ") + (s.label[0] != 0 ? s.label : s.id));
                layer.addAndMakeVisible(key);
            }

        layer.addChildComponent(menu);
        menu.font = [](float size, bool bold) { return mono(size, bold); };
        menu.onChoose = [this](int id) {
            if (id == saveId) proc.saveUserPreset();
            else if (id >= userId) proc.loadUserPreset(listed[id - userId]);
            else proc.setCurrentProgram(id);
        };

        const int stored = proc.editorWidth;
        setResizable(true, false);
        setResizeLimits(W / 2, H / 2, W * 2, H * 2);
        getConstrainer()->setFixedAspectRatio((double) W / (double) H);
        const int width = stored > 0 ? jlimit(W / 2, W * 2, stored) : W;
        setSize(width, roundToInt(width * (double) H / (double) W));

        seenScope = proc.scope.write.load(std::memory_order_acquire);
        tickAt = heard = peakAt = proc.scope.clock();
        startTimerHz(30);
        timerCallback();
    }
    ~Editor() override { setLookAndFeel(nullptr); }

    // ---- parameter helpers (identical mechanics to Crumb 0.7.0)
    float value(const char* id) const { return proc.apvts.getRawParameterValue(id)->load(); }
    int index(const char* id) const { return roundToInt(value(id)); }
    void setParam(const char* id, float v)
    {
        auto* p = proc.apvts.getParameter(id);
        p->beginChangeGesture(), p->setValueNotifyingHost(p->convertTo0to1(v)), p->endChangeGesture();
    }
    static bool is(const KnobSpec& s, const char* id) { return std::strcmp(s.id, id) == 0; }
    static constexpr double offAt = 0.06;
    static Range<double> knobRange(int i)
    {
        const auto& s = knobSpecs[i];
        return { is(s, "approxDev") || is(s, "imagesShift") ? -offAt : 0.0, is(s, "bits") ? 1.0 + offAt : 1.0 };
    }
    double knobValue(int i) const
    {
        const auto& s = knobSpecs[i];
        const auto* p = proc.apvts.getParameter(s.id);
        if (is(s, "bits")) return index("bits") == 0 ? 1.0 + offAt : (index("bits") - 1) / 23.0;
        if (is(s, "approxDev")) return value("approxOn") > 0.5f ? (double) p->getValue() : -offAt;
        if (is(s, "imagesShift")) return value("imagesOn") > 0.5f ? (double) p->getValue() : -offAt;
        if (is(s, "lowCut")) return (double) p->convertTo0to1(proc.band().low);
        if (is(s, "highCut")) return (double) p->convertTo0to1(proc.band().high);
        return is(s, "rate") ? 1.0 - (double) p->getValue() : (double) p->getValue();
    }
    double knobDefault(int i) const
    {
        const auto& s = knobSpecs[i];
        if (is(s, "bits")) return 11.0 / 23.0;
        if (is(s, "imagesShift")) return -offAt;
        if (is(s, "rate")) return 1.0 - (double) proc.apvts.getParameter(s.id)->getDefaultValue();
        return (double) proc.apvts.getParameter(s.id)->getDefaultValue();
    }
    String knobText(int i) const
    {
        const auto& s = knobSpecs[i];
        const auto* p = proc.apvts.getParameter(s.id);
        if (is(s, "bits")) return index("bits") == 0 ? String("off") : String(index("bits"));
        if ((is(s, "approxDev") && value("approxOn") < 0.5f) || (is(s, "imagesShift") && value("imagesOn") < 0.5f))
            return "off";
        if (is(s, "lowCut") || is(s, "highCut")) return minus(p->getText((float) knobValue(i), 0));
        return minus(p->getCurrentValueAsText());
    }
    double knobFromText(int i, const String& t) const
    {
        const auto& s = knobSpecs[i];
        const bool off = t.containsIgnoreCase("off");
        if (is(s, "bits")) return off || t.getIntValue() == 0 ? 1.0 + offAt : (jlimit(1, 24, t.getIntValue()) - 1) / 23.0;
        if (off && knobRange(i).getStart() < 0.0) return -offAt;
        const float v = proc.apvts.getParameter(s.id)->getValueForText(t);
        return is(s, "rate") ? 1.0 - (double) v : (double) v;
    }
    const char* switchOf(int i) const
    {
        return is(knobSpecs[i], "approxDev") ? "approxOn" : is(knobSpecs[i], "imagesShift") ? "imagesOn" : nullptr;
    }
    void gesture(int i, bool begin)
    {
        const auto& s = knobSpecs[i];
        if (begin && (is(s, "lowCut") || is(s, "highCut"))) proc.adoptBand();
        for (auto* id : { s.id, switchOf(i) })
            if (id != nullptr)
            {
                auto* p = proc.apvts.getParameter(id);
                begin ? p->beginChangeGesture() : p->endChangeGesture();
            }
    }
    void setKnob(int i, double v)
    {
        const auto& s = knobSpecs[i];
        auto* p = proc.apvts.getParameter(s.id);
        const auto put = [](RangedAudioParameter* q, float n) {
            if (const float legal = q->convertTo0to1(q->convertFrom0to1(jlimit(0.0f, 1.0f, n))); std::abs(legal - q->getValue()) > 1e-7f)
                q->setValueNotifyingHost(legal);
        };
        if (is(s, "bits"))
            put(p, p->convertTo0to1(v > 1.0 + offAt / 2.0 ? 0.0f : (float) (1 + roundToInt(jmin(1.0, v) * 23.0))));
        else
        {
            if (const auto* sw = switchOf(i))
                put(proc.apvts.getParameter(sw), v < -offAt / 2.0 ? 0.0f : 1.0f);
            if (v >= 0.0 || switchOf(i) == nullptr)
                put(p, is(s, "rate") ? 1.0f - (float) v : (float) v);
        }
    }
    void stepSelector(int i, int by)
    {
        const auto& s = selectorSpecs[i];
        if (std::strcmp(s.id, "slope") == 0) proc.adoptBand();
        setParam(s.id, (float) ((index(s.id) + by + s.names.size()) % s.names.size()));
    }

    void showPresets()
    {
        if (menu.isVisible()) return menu.close();
        std::vector<PresetMenu::Group> groups;
        for (const auto& g : rust::presetGroups())
        {
            groups.push_back({ g.name, {} });
            for (int i : g.presets) groups.back().items.push_back({ proc.getProgramName(i), i });
        }
        listed = proc.userPresets();
        groups.push_back({ "user", {} });
        for (int k = 0; k < listed.size(); ++k) groups.back().items.push_back({ listed[k], userId + k });
        groups.back().items.push_back({ "save", saveId });
        const int user = listed.indexOf(proc.presetName());
        menu.drop = 0.5f;
        menu.open(std::move(groups), proc.preset >= 0 ? proc.preset.load() : user >= 0 ? userId + user : -1, { 3, 2, 134, 28 });
    }

    void resized() override
    {
        layer.setTransform(AffineTransform::scale((float) getWidth() / (float) W, (float) getHeight() / (float) H));
        proc.editorWidth = getWidth();
    }
    Rectangle<int> vizArea() const { return { 0, 0, getWidth(), roundToInt((float) getHeight() * (float) VIZ_H / (float) H) }; }
    Rectangle<int> deckArea() const { return getLocalBounds().withTop(vizArea().getBottom()); }
    Rectangle<int> designToLocal(Rectangle<int> d) const
    {
        const float sx = (float) getWidth() / (float) W, sy = (float) getHeight() / (float) H;
        return Rectangle<int>::leftTopRightBottom(roundToInt((float) d.getX() * sx), roundToInt((float) d.getY() * sy),
                                                  roundToInt((float) d.getRight() * sx), roundToInt((float) d.getBottom() * sy));
    }

    rust::wagon::RawParams readWagonParams() const
    {
        rust::wagon::RawParams p;
        p.preamp      = value("preamp");
        p.bits        = value("bits");
        p.dither      = value("dither");
        p.rate        = value("rate");
        p.jitter      = value("jitter");
        p.approxOn    = value("approxOn");
        p.approxDev   = value("approxDev");
        p.imagesOn    = value("imagesOn");
        p.imagesShift = value("imagesShift");
        p.fType       = value("fType");
        p.cutoff      = value("cutoff");
        p.reso        = value("reso");
        p.mix         = value("mix");
        p.output      = value("output");
        p.loss        = value("loss");
        p.speed       = value("speed");
        p.drop        = value("drop");
        p.fill        = value("fill");
        p.keep        = value("keep");
        p.ear         = value("ear");
        p.stereo      = value("stereo");
        p.lowCut      = value("lowCut");
        p.highCut     = value("highCut");
        p.slope       = value("slope");
        return p;
    }

    void hold(const rust::PictureHold* h)
    {
        held = h != nullptr;
        if (held)
        {
            holdState = *h;
            simTime = h->time;
            wagonPrimed = false;
        }
        timerCallback();
    }

    void timerCallback() override
    {
        const double now = proc.scope.clock();
        const double dt = tickAt > 0.0 ? jlimit(0.0, 0.1, (now - tickAt) / 1000.0) : 0.0;
        tickAt = now;

        // Live output peak meter (exact Crumb 0.7.0 decay & 150 ms silence gate)
        const auto w = proc.scope.write.load(std::memory_order_acquire);
        const bool fresh = w != seenScope;
        seenScope = w;
        if (fresh) heard = now, flat = false;
        else if (!flat && now - heard > 150.0) proc.scope.peak = outPeak = 0.0f, flat = true;

        const double decaySec = jmax(0.0, (now - peakAt) / 1000.0);
        outPeak = jmax(proc.scope.peak.exchange(0.0f, std::memory_order_relaxed),
                       outPeak * Decibels::decibelsToGain((float) (-20.0 * decaySec)));
        if (outPeak < 1e-5f) outPeak = 0.0f;
        peakAt = now;

        for (int i = 0; i < numKnobs; ++i)
            if (auto& k = knobs[i]; !k.isMouseButtonDown())
                if (const double v = knobValue(i); std::abs(v - k.getValue()) > 1e-6)
                    k.setValue(v, dontSendNotification);

        if (held)
            simTime = holdState.time;
        else
            simTime += dt;

        // Update o7 wagon grid and repaint changed rows only
        const auto fx = rust::wagon::deriveEffects(readWagonParams());
        const auto& g = wagon.frame(fx, simTime);
        int top = rust::wagon::ROWS, bottom = -1;
        if (!wagonPrimed)
        {
            top = 0;
            bottom = rust::wagon::ROWS - 1;
            wagonPrimed = true;
        }
        else
        {
            constexpr int cols = rust::wagon::COLS;
            for (int r = 0; r < rust::wagon::ROWS; ++r)
            {
                if (std::memcmp(g.glyph + r * cols, drawnWagon->glyph + r * cols, (size_t) cols) != 0
                    || std::memcmp(g.dotStep + r * cols, drawnWagon->dotStep + r * cols, (size_t) cols) != 0
                    || std::memcmp(g.dotShape + r * cols, drawnWagon->dotShape + r * cols, (size_t) cols) != 0
                    || std::memcmp(g.ink + 3 * r * cols, drawnWagon->ink + 3 * r * cols, (size_t) (3 * cols)) != 0
                    || std::memcmp(g.dot + 3 * r * cols, drawnWagon->dot + 3 * r * cols, (size_t) (3 * cols)) != 0)
                {
                    top = jmin(top, r);
                    bottom = r;
                }
            }
        }
        if (bottom >= 0)
        {
            *drawnWagon = g;
            const float rowH = (float) vizArea().getHeight() / (float) rust::wagon::ROWS;
            repaint(Rectangle<float>(0.0f, rowH * (float) top, (float) getWidth(), rowH * (float) (bottom + 1 - top)).getSmallestIntegerContainer());
        }

        refreshSheets();
    }

    void refreshSheets()
    {
        // Header row (cols 3..136, row 1)
        Grid hg(headCols, headRows);
        hg.put(prevX - headX, 0, "<", prev.isMouseOver() ? primary : muted);
        const String presetLabel = (held && holdState.customLabel.isNotEmpty()) ? holdState.customLabel : proc.presetName();
        hg.centre(slotX - headX, slotW, 0, presetLabel, primary, true);
        hg.put(nextX - headX, 0, ">", next.isMouseOver() ? primary : muted);
        const auto* outParam = proc.apvts.getParameter("output");
        hg.right(outRightX - headX, 0, minus(outParam->getCurrentValueAsText()), light);
        const double meterFrac = (held && holdState.meterLevel >= 0.0)
            ? holdState.meterLevel
            : (double) std::sqrt(jmax(0.0f, outPeak));
        hg.meter(meterX - headX, 0, meterW, 1, 1, 3, meterFrac, headerAccent);
        hg.right(makerRightX - headX, 0, "daveydidit", dim);
        head.show(hg, *this, designToLocal(head.design));

        // Deck + bottom name row (140 x 19)
        Grid dg(deckCols, deckRows);
        for (const auto& s : sections)
        {
            dg.put(s.x, 0, s.name, cream);
            dg.hRule(s.x + (int) std::strlen(s.name) + 1, s.x + s.w, 0);
        }
        for (int dx : dividers)
        {
            dg.put(dx, 0, u("→"), muted);
            for (int y = 1; y <= 13; ++y) dg.cell(dx, y).edge = 3;
        }

        for (int i = 0; i < numKnobs; ++i)
        {
            const auto& s = knobSpecs[i];
            const auto& sec = sections[s.section];
            const int xc = sec.centers[s.slot];
            const int labelY = s.row == 0 ? 1 : 8;
            const int cy = s.row == 0 ? 17 : 45;
            const int valY = s.row == 0 ? 6 : 13;

            const bool isOff = (is(s, "bits") && index("bits") == 0)
                || (is(s, "approxDev") && value("approxOn") < 0.5f)
                || (is(s, "imagesShift") && value("imagesOn") < 0.5f);
            const double dialNorm = jlimit(0.0, 1.0, knobValue(i));
            const bool active = knobs[i].isMouseOver() || knobs[i].isMouseButtonDown();

            bigKnob(dg, xc, cy, dialNorm, s.centred, sec.ink, isOff);

            const int span = 11;
            const int x0 = jsRound((double) xc - (double) span * 0.5);
            dg.centre(x0, span, labelY, s.name, active ? primary : muted, active);
            dg.centre(x0, span, valY, knobText(i), isOff ? muted : cream, true);
        }

        for (int i = 0; i < numSelectors; ++i)
        {
            const auto& s = selectorSpecs[i];
            const auto [x, at] = selectorX(s);
            const int w = slotWidth(s);
            const int y = s.deckRow;
            const int chosen = jlimit(0, s.names.size() - 1, index(s.id));
            if (s.label[0] != 0) dg.put(x, y, s.label, muted);
            dg.put(at, y, "<", arrows[2 * i]->isMouseOver() ? primary : muted);
            dg.put(at + w - 1, y, ">", arrows[2 * i + 1]->isMouseOver() ? primary : muted);
            dg.centre(at + 1, w - 2, y, s.names[chosen], cream, true);
        }

        // Bottom hairline rule (deck row 14 = editor row 46)
        dg.hRule(3, 137, 14);

        // Name row (deck row 16 = editor row 48): [Rust] [0.1.0] [Bitcrusher with packet loss and filters.]
        dg.put(3, 16, "Rust", cream, true);
        dg.put(8, 16, JucePlugin_VersionString, dim, false);
        dg.put(15, 16, "Bitcrusher with packet loss and filters.", muted, false);

        deck.show(dg, *this, deckArea());
    }

    void paint(Graphics& g) override
    {
        wagonPainter.paint(g, vizArea(), *drawnWagon);
        const auto headLocal = designToLocal(head.design);
        head.paint(g, headLocal);
        {
            const float cellW = (float) headLocal.getWidth() / (float) headCols;
            g.setColour(primary);
            g.setFont(Font(FontOptions(titleFace()).withPointHeight(1.8f * cellW)));
            g.drawText("Rust", headLocal, Justification::centredLeft, false);
        }
        deck.paint(g, deckArea());
    }
};
} // namespace

AudioProcessorEditor* RustProcessor::createEditor() { return new Editor(*this); }

namespace rust
{
void holdPicture(AudioProcessorEditor& e, const PictureHold* h)
{
    if (auto* editor = dynamic_cast<Editor*>(&e))
        editor->hold(h);
}
} // namespace rust

// rust's editor: Option 8 ("Dusk Meadow Estate — Pure ASCII-Only", Wagon.h / Wagon.Paint.h) on top (1120 x 512,
// 176 x 44 pure Geist Mono glyphs on #0d0d0d, zero halftone underlay), PB-31 standard header overlaid on row 1 (Inter Medium "Rust", centred < preset > with
// grouped dropdown, daveydidit), 1120 x 192 single-row Murmur big-knob control deck
// (scale 0.68, 6 equal knobs drive/crush/loss/filter/mix/output + 2 centred steppers, no section headers or dividers,
// bottom hairline rule), and bottom name row (Rust 0.2.1 Bitcrusher with packet loss and filters.; no play/join-beta
// buttons on native, no A/B, no randomize). Scaled 50-200 % with fixed aspect (1120 x 768 design px). Controls are
// invisible Sliders and Buttons on their hit cells (drag, double-click = default, click value to type, wheel/arrows on steppers).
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
constexpr int H = rust::editorDesignHeight;  // 768
constexpr int VIZ_H = rust::vizDesignHeight; // 512
constexpr float cw = 8.0f, ch = 16.0f;
constexpr double bypassTransitionSec = 0.5;  // 0.5 s calm ease to grayscale + freeze on bypass (mirrors site)
double bypassEase(double u)
{
    const double x = jlimit(0.0, 1.0, u);
    return x * x * (3.0 - 2.0 * x);
}

// Header sheet: row 1 (y = 16..32), cols 3..136, sitting inside o7's pure #0d0d0d upper margin (y = 0..34).
constexpr int headX = 3, headY = 16, headCols = 134, headRows = 1;
constexpr int titleX = 3, headerY = 1;
constexpr double titleSize = 18.72; // design px at 100% editor size, matching Liven
constexpr int prevX = 56, slotX = 58, slotW = 24, nextX = 83;
constexpr int makerRightX = 136;

// Control deck + bottom name row sheet: rows 32..47 (y = 512..768), 140 cols x 16 rows.
constexpr int deckTopRow = 32;
constexpr int deckCols = 140, deckRows = 16, totalRows = H / (int) ch;

const Colour page         { 0xff0d0d0d };
const Colour primary      { 0xffececec };
const Colour cream        { 0xffefe6d2 };
const Colour muted        { 0xff7a7a7a };
const Colour dim          { 0xff454545 };
const Colour rule         { 0xff2a2a2a };
const Colour headerAccent { 0xffff6a2f };
const Colour faceHi       { 0xff2d2c30 };
const Colour faceLo       { 0xff201f23 };

String u(const char* s) { return String::fromUTF8(s); }
String minus(const String& s) { return s.replace("-", u("−")); }
Rectangle<int> cells(int x, int y, int w, int h) { return { x * (int) cw, y * (int) ch, w * (int) cw, h * (int) ch }; }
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

// Six equal knobs centred symmetrically across 140 cols: equal pitch 22, 15 cells from each edge.
// Matches site/public/js/rust-panel.js W layout identically (no section headers or vertical dividers).
struct KnobSpec
{
    const char* id;
    const char* name;
    int xc;
    Colour ink;
    bool centred;
};
const KnobSpec knobSpecs[] = {
    { "preamp",   "drive",  15,  Colour(0xffff4f9a), false },
    { "crushAmt", "crush",  37,  Colour(0xffff6054), false },
    { "lossAmt",  "loss",   59,  Colour(0xffff6a2f), false },
    { "djFilter", "filter", 81,  Colour(0xffff9a35), true  },
    { "mix",      "mix",    103, Colour(0xffffc83d), false },
    { "output",   "output", 125, Colour(0xffffc83d), false },
};
constexpr int numKnobs = (int) std::size(knobSpecs);
constexpr int knobSpan = 14, knobHitH = 8, knobLabelY = 1, knobCyOffset = 18, knobValOffset = 7;

// Two small steppers centred under Drive (xc = 15) and Loss (xc = 59)
struct SelectorSpec
{
    const char* id;
    const char* label;
    StringArray names;
    int xc, deckRow, slot;
};
const SelectorSpec selectorSpecs[] = {
    { "stereo",    "stereo mode", { "stereo", "joint", "mono" },    15, 10, 12 },
    { "lossStyle", "loss style",  { "repeat", "silence", "smear" }, 59, 10, 12 },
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
    void dot(int dx, int dy, Colour fg, uint8 radius = 12, Mode mode = over)
    {
        if (!isPositiveAndBelow(dx, 2 * cols) || !isPositiveAndBelow(dy, 4 * rows)) return;
        auto& dst = cell(dx / 2, dy / 4);
        if (mode == under && dst.c != ' ') return;
        dst.hasDots = true;
        auto& d = dst.dots[(size_t) ((dy & 3) * 2 + (dx & 1))];
        if (d.radius == 0 || mode == over) d = { fg, radius };
    }
};

// Family bigKnob dial (identical to site/public/js/bigknob.js at scale 0.68).
void bigKnob(Grid& g, int xc, int cy, double norm, bool centred, Colour ink, bool isOff)
{
    constexpr double k = 0.68;
    const double cx = 2.0 * (double) xc - 0.5;
    const double v = jlimit(0.0, 1.0, norm);
    const Colour unlit = isOff ? rule : dim;
    const Colour lit = isOff ? dim : ink;
    const Colour needle = isOff ? muted : primary;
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
            if (c.left == 0 && c.c == 0x2192) // →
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

    // o8 wagon visualizer
    rust::wagon::Engine wagon;
    rust::wagon::Painter wagonPainter { monoFace(true) };
    std::unique_ptr<rust::wagon::Grid> drawnWagon = std::make_unique<rust::wagon::Grid>();
    bool wagonPrimed = false;
    rust::macros::Derived lastWagonDerived {};
    double lastWagonTime = -1.0;
    double lastWagonDesat = -1.0;

    // timing & bypass visual transition (0 = active colour + motion, 1 = bypassed grayscale + frozen)
    bool held = false;
    rust::PictureHold holdState {};
    double simTime = 0.4;
    double tickAt = 0.0;
    bool hasTick = false;
    double bypassRaw = 0.0;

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
            const int topRow = deckTopRow + knobLabelY;

            k.setSliderStyle(Slider::RotaryVerticalDrag);
            k.setTextBoxStyle(Slider::TextBoxBelow, false, knobSpan * (int) cw, (int) ch);
            k.setTitle(s.name);
            k.setComponentID(s.id);
            k.setRepaintsOnMouseActivity(false);
            k.setRange(0.0, 1.0, 0);
            k.textFromValueFunction = [this, i](double) { return knobText(i); };
            k.valueFromTextFunction = [this, i](const String& t) { return knobFromText(i, t); };
            k.setDoubleClickReturnValue(true, knobDefault(i));
            k.setValue(knobValue(i), dontSendNotification);
            k.onDragStart = [this, i] { gesture(i, true); };
            k.onDragEnd = [this, i] { gesture(i, false); };
            k.onValueChange = [this, i] { setKnob(i, knobs[i].getValue()); };
            k.setBounds(cells(s.xc - knobSpan / 2, topRow, knobSpan, knobHitH));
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
                const int at = s.xc - s.slot / 2;
                key->setBounds(cells(by < 0 ? at : at + s.slot - 3, deckTopRow + s.deckRow, 3, 1));
                key->onClick = [this, i, by] { stepSelector(i, by); };
                key->onStep = [this, i](int d) { stepSelector(i, d); };
                key->setTitle(String(by < 0 ? "previous " : "next ") + s.label);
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

        bypassRaw = value("bypass") > 0.5f ? 1.0 : 0.0;
        tickAt = proc.scope.clock();
        hasTick = true;
        startTimerHz(30);
        timerCallback();
    }
    ~Editor() override { setLookAndFeel(nullptr); }

    // ---- parameter helpers (Rust 0.2.0 6-knob + 2-stepper macro controls)
    float value(const char* id) const { return proc.apvts.getRawParameterValue(id)->load(); }
    int index(const char* id) const { return roundToInt(value(id)); }
    void setParam(const char* id, float v)
    {
        auto* p = proc.apvts.getParameter(id);
        p->beginChangeGesture(), p->setValueNotifyingHost(p->convertTo0to1(v)), p->endChangeGesture();
    }
    static bool is(const KnobSpec& s, const char* id) { return std::strcmp(s.id, id) == 0; }
    double knobValue(int i) const { return (double) proc.apvts.getParameter(knobSpecs[i].id)->getValue(); }
    double knobDefault(int i) const { return (double) proc.apvts.getParameter(knobSpecs[i].id)->getDefaultValue(); }
    String knobText(int i) const { return minus(proc.apvts.getParameter(knobSpecs[i].id)->getCurrentValueAsText()); }
    double knobFromText(int i, const String& t) const { return (double) proc.apvts.getParameter(knobSpecs[i].id)->getValueForText(t); }
    void gesture(int i, bool begin)
    {
        auto* p = proc.apvts.getParameter(knobSpecs[i].id);
        begin ? p->beginChangeGesture() : p->endChangeGesture();
    }
    void setKnob(int i, double v)
    {
        auto* p = proc.apvts.getParameter(knobSpecs[i].id);
        if (const float legal = p->convertTo0to1(p->convertFrom0to1(jlimit(0.0f, 1.0f, (float) v))); std::abs(legal - p->getValue()) > 1e-7f)
            p->setValueNotifyingHost(legal);
    }
    void stepSelector(int i, int by)
    {
        const auto& s = selectorSpecs[i];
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
        const auto m = proc.derivedParams();
        rust::wagon::RawParams p;
        p.preamp      = m.preamp;
        p.bits        = (double) m.bits;
        p.dither      = m.dither;
        p.rate        = m.rate;
        p.jitter      = m.jitter;
        p.approxOn    = (double) m.approxOn;
        p.approxDev   = m.approxDev;
        p.imagesOn    = (double) m.imagesOn;
        p.imagesShift = m.imagesShift;
        p.fType       = (double) m.fType;
        p.cutoff      = m.cutoff;
        p.reso        = m.reso;
        p.mix         = m.mix;
        p.output      = m.output;
        p.loss        = m.loss;
        p.speed       = m.speed;
        p.drop        = m.drop;
        p.fill        = (double) m.fill;
        p.keep        = (double) m.keep;
        p.ear         = (double) m.ear;
        p.stereo      = (double) m.stereo;
        p.lowCut      = m.lowCut;
        p.highCut     = m.highCut;
        p.slope       = (double) m.slope;
        return p;
    }

    void hold(const rust::PictureHold* h)
    {
        held = h != nullptr;
        if (held)
        {
            holdState = *h;
            simTime = h->time;
            bypassRaw = value("bypass") > 0.5f ? 1.0 : 0.0;
            wagonPrimed = false;
        }
        else
        {
            tickAt = proc.scope.clock();
            hasTick = true;
        }
        timerCallback();
    }

    void timerCallback() override
    {
        const double now = proc.scope.clock();
        const double dt = hasTick ? jlimit(0.0, 0.1, (now - tickAt) / 1000.0) : 0.0;
        tickAt = now;
        hasTick = true;

        for (int i = 0; i < numKnobs; ++i)
            if (auto& k = knobs[i]; !k.isMouseButtonDown())
                if (const double v = knobValue(i); std::abs(v - k.getValue()) > 1e-6)
                    k.setValue(v, dontSendNotification);

        const bool bypassed = value("bypass") > 0.5f;
        if (held)
        {
            simTime = holdState.time;
            bypassRaw = bypassed ? 1.0 : 0.0;
        }
        else
        {
            if (bypassed)
                bypassRaw = jmin(1.0, bypassRaw + dt / bypassTransitionSec);
            else
                bypassRaw = jmax(0.0, bypassRaw - dt / bypassTransitionSec);
            const double motionScale = 1.0 - bypassEase(bypassRaw);
            if (motionScale > 0.0)
                simTime += dt * motionScale;
        }

        const double desat = bypassEase(bypassRaw);

        // Update o8 pure-ASCII wagon grid and repaint changed rows only (skip recompute when frozen & unchanged)
        const auto m = proc.derivedParams();
        const auto sameDerived = [](const rust::macros::Derived& a, const rust::macros::Derived& b) {
            return exactlyEqual(a.preamp, b.preamp) && a.bits == b.bits && exactlyEqual(a.dither, b.dither)
                && exactlyEqual(a.rate, b.rate) && exactlyEqual(a.jitter, b.jitter) && a.approxOn == b.approxOn
                && exactlyEqual(a.approxDev, b.approxDev) && a.imagesOn == b.imagesOn
                && exactlyEqual(a.imagesShift, b.imagesShift) && a.fType == b.fType
                && exactlyEqual(a.cutoff, b.cutoff) && exactlyEqual(a.reso, b.reso)
                && exactlyEqual(a.mix, b.mix) && exactlyEqual(a.output, b.output)
                && exactlyEqual(a.loss, b.loss) && exactlyEqual(a.speed, b.speed)
                && exactlyEqual(a.drop, b.drop) && a.fill == b.fill && a.keep == b.keep && a.ear == b.ear
                && a.stereo == b.stereo && exactlyEqual(a.lowCut, b.lowCut) && exactlyEqual(a.highCut, b.highCut)
                && a.slope == b.slope;
        };
        if (!wagonPrimed || !exactlyEqual(simTime, lastWagonTime) || !exactlyEqual(desat, lastWagonDesat) || !sameDerived(m, lastWagonDerived))
        {
            const auto fx = rust::wagon::deriveEffects(readWagonParams());
            const auto& g = wagon.frame(fx, simTime, desat);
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
                        || std::memcmp(g.ink + 3 * r * cols, drawnWagon->ink + 3 * r * cols, (size_t) (3 * cols)) != 0)
                    {
                        top = jmin(top, r);
                        bottom = r;
                    }
                }
            }
            lastWagonDerived = m;
            lastWagonTime = simTime;
            lastWagonDesat = desat;
            if (bottom >= 0)
            {
                *drawnWagon = g;
                const float rowH = (float) vizArea().getHeight() / (float) rust::wagon::ROWS;
                repaint(Rectangle<float>(0.0f, rowH * (float) top, (float) getWidth(), rowH * (float) (bottom + 1 - top)).getSmallestIntegerContainer());
            }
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
        hg.right(makerRightX - headX, 0, "daveydidit", dim);
        head.show(hg, *this, designToLocal(head.design));

        // Deck + bottom name row (140 x 16): six equal big knobs in one symmetric row + 2 steppers
        Grid dg(deckCols, deckRows);
        constexpr int halfSpan = knobSpan / 2;
        for (int i = 0; i < numKnobs; ++i)
        {
            const auto& s = knobSpecs[i];
            const int labelY = knobLabelY;
            const int cy = 4 * labelY + knobCyOffset;
            const int valY = labelY + knobValOffset;

            const double dialNorm = jlimit(0.0, 1.0, knobValue(i));
            const bool active = knobs[i].isMouseOver() || knobs[i].isMouseButtonDown();
            const bool filterOff = is(s, "djFilter") && std::abs((double) value("djFilter")) <= rust::macros::Curve::FILTER_DEAD;

            bigKnob(dg, s.xc, cy, dialNorm, s.centred, s.ink, false);

            const int x0 = s.xc - halfSpan;
            dg.centre(x0, knobSpan, labelY, s.name, active ? primary : muted, active);
            dg.centre(x0, knobSpan, valY, knobText(i), filterOff ? muted : cream, true);
        }

        for (int i = 0; i < numSelectors; ++i)
        {
            const auto& s = selectorSpecs[i];
            const int at = s.xc - s.slot / 2;
            const int y = s.deckRow;
            const int chosen = jlimit(0, s.names.size() - 1, index(s.id));
            dg.put(at, y, "<", arrows[2 * i]->isMouseOver() ? primary : muted);
            dg.put(at + s.slot - 1, y, ">", arrows[2 * i + 1]->isMouseOver() ? primary : muted);
            dg.centre(at + 1, s.slot - 2, y, s.names[chosen], cream, true);
        }

        // Bottom hairline rule (deck row 11 = editor row 43, matching site DECK_ROWS=12)
        dg.hRule(3, 137, 11);

        // Name row (deck row 13 = editor row 45): [Rust] [0.2.0] [Bitcrusher with packet loss and filters.]
        dg.put(3, 13, "Rust", cream, true);
        dg.put(8, 13, JucePlugin_VersionString, dim, false);
        dg.put(15, 13, "Bitcrusher with packet loss and filters.", muted, false);

        deck.show(dg, *this, deckArea());
    }

    void paint(Graphics& g) override
    {
        wagonPainter.paint(g, vizArea(), *drawnWagon);
        const auto headLocal = designToLocal(head.design);
        head.paint(g, headLocal);
        // Header title matching Liven (LivenEditor.cpp / Reeds.h): 18.72 px (at 100%) of Inter Medium at col 3, row 1,
        // vertically centred in one row using CSS Inter Medium metrics (ascent 0.96875 em + descent 0.2412109375 em).
        {
            const double w = (double) getWidth() / (double) deckCols;
            const double h = (double) getHeight() / (double) totalRows;
            const double em = titleSize * ((double) getWidth() / (double) W);
            GlyphArrangement glyphs;
            glyphs.addLineOfText(Font(FontOptions(titleFace()).withPointHeight((float) em)), "Rust",
                                 (float) (titleX * w),
                                 (float) (headerY * h + (h - (0.96875 + 0.2412109375) * em) / 2.0 + 0.96875 * em));
            g.setColour(primary);
            glyphs.draw(g);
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

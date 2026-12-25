// arsonist's editor: Astra's cabin on top (Cabin.h, 160 x 53 cells of 7 x 14), and one row under it in the family's
// 8 x 16 cells (9 rows, 1120 x 886 design pixels, scaled 50-200 % with fixed aspect): the type of distortion (a window
// on the engine's curve over `< name >`, the name opening a grouped list over the cabin's foot) and six big dials
// (murmur's dial at 0.68): drive, feedback, fat, tone, mix, output, evenly spaced across the strip. The standard header
// stands on the cabin's top line (row 1, cols 3..136): the title "Arsonist" in Inter Medium, `< preset >` centred (the
// name opening the grouped preset list below it), and daveydidit. No
// A/B on the page. Controls are invisible Sliders and Buttons on their hit cells (drag, double-click = default, click
// the value to type). Matches the site's public/js/arsonist-panel.js.
#include "ArsonistEditor.h"
#include "Arsonist.h"
#include "BinaryData.h"
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wsign-conversion", "-Wfloat-equal", "-Wshadow", "-Wconversion", "-Wfloat-conversion", "-Wimplicit-int-conversion", "-Wshorten-64-to-32")
#include "Cabin.Paint.h"
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
#include "Curve.h"
#include "PresetMenu.h"
#include "../../shared/HummingbirdLogo.h"
#include <array>
#include <cstring>
#include <optional>
#include <vector>

using namespace juce;

namespace
{
constexpr int W = arsonist::editorWidth, H = arsonist::editorHeight, cabinH = arsonist::cabinHeight;
constexpr float cw = 8.0f, ch = 16.0f;

// Header sheet: on the cabin's top line (y = 16..32 design px, cols 3..136).
constexpr int headX = 3, headY = 16, headCols = 134, headRows = 1;
constexpr int titleX = 3, headerY = 1;
constexpr double titleSize = 18.72; // design px at 100% editor size, matching Liven
constexpr int prevX = 56, slotX = 58, slotW = 24, nextX = 83;
constexpr int makerRightX = 136;

// Strip sheet: half a row down into the 9-row strip (y = cabinH + 8 .. cabinH + 136, cols 5..134).
constexpr int dialsX = 5, dialsY = cabinH + 8, dialsCols = 130, dialsRows = 8;
constexpr int typeX = 8, typeW = 12, typeH = 7;

// The seven dials mapped to their parameter indices (drive, tone, output, feedback, fuel, mix, trash); on the page
// they stand left to right in symmetric 16-col steps: type (8..20, centre 14), drive (26, centre 30), feedback (42, 46),
// fat (58, 62), tone (74, 78), trash (90, 94), mix (106, 110), output (122, 126).
constexpr int numDials = 7;
constexpr int dialParam[numDials] { arsonist::Drive, arsonist::Tone, arsonist::Output, arsonist::Feedback, arsonist::Fuel, arsonist::Mix, arsonist::Trash };
constexpr int dialX[numDials] { 26, 74, 122, 42, 58, 106, 90 };
constexpr const char* dialNames[numDials] { "drive", "tone", "output", "feedback", "fat", "mix", "trash" };

const Colour page { 0xff0d0d0d }, primary { 0xffececec }, muted { 0xff7a7a7a };
const Colour dim { 0xff454545 }, rule2 { 0xff2a2a2a }, accent { 0xffff3d1f };
const Colour faceHi { 0xff2d2c30 }, faceLo { 0xff201f23 };

String u(const char* s) { return String::fromUTF8(s); }
String minus(const String& s) { return s.replace("-", u("−")); }
constexpr uint8 brailleBit(int dx, int dy) { return (uint8) (dy == 3 ? 0x40 << dx : 1 << (dy + 3 * dx)); }
int jsRound(double x) { return (int) std::floor(x + 0.5); }

Typeface::Ptr monoFace(bool bold)
{
    static const Typeface::Ptr faces[] { Typeface::createSystemTypefaceFor(BinaryData::GeistMonoRegular_ttf, BinaryData::GeistMonoRegular_ttfSize),
                                         Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize) };
    return faces[bold ? 1 : 0];
}
Typeface::Ptr titleFace()
{
    static const Typeface::Ptr face = Typeface::createSystemTypefaceFor(BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
    return face;
}
Font mono(float size, bool bold) { return Font(FontOptions(monoFace(bold)).withPointHeight(size)); }

struct Dot
{
    Colour fg;
    uint8 radius = 0; // % of cell width; 0 = empty
    bool operator!=(const Dot& o) const { return radius != o.radius || (radius != 0 && fg != o.fg); }
};
struct Cell
{
    juce_wchar c = ' ';
    Colour fg, bg; // bg transparent: the page
    bool bold = false;
    juce_wchar left = 0; // nonzero: half-cell centring, with the previous glyph's right half clipped to this cell
    std::array<Dot, 8> dots {}; // per-dot colours and radii (2 across x 4 down, grid.js dot())
    bool operator!=(const Cell& o) const
    {
        if (c != o.c || fg != o.fg || bg != o.bg || bold != o.bold || left != o.left)
            return true;
        for (size_t q = 0; q < 8; ++q)
            if (dots[q] != o.dots[q])
                return true;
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
                cell(x, y) = { chCode, fg, bg, bold, 0, {} };
    }
    void right(int x, int y, const String& s, Colour fg, bool bold = false) { put(x - s.length() + 1, y, s, fg, bold); }
    void centre(int x, int w, int y, String s, Colour fg, bool bold = false)
    {
        s = s.substring(0, w), x += (w - s.length()) / 2;
        put(x, y, s, fg, bold);
        if ((w - s.length()) % 2 != 0)
            for (int k = 0; k <= s.length(); ++k)
                if (isPositiveAndBelow(x + k, cols) && isPositiveAndBelow(y, rows))
                    cell(x + k, y) = { k < s.length() ? s[k] : ' ', fg, {}, bold, k > 0 ? s[k - 1] : ' ', {} };
    }
    void dot(int dx, int dy, Colour fg, uint8 radius = 12, Mode mode = over)
    {
        if (!isPositiveAndBelow(dx, 2 * cols) || !isPositiveAndBelow(dy, 4 * rows))
            return;
        auto& dst = cell(dx / 2, dy / 4);
        if (mode == under && dst.c != ' ')
            return;
        auto& d = dst.dots[(size_t) ((dy & 3) * 2 + (dx & 1))];
        if (d.radius == 0 || mode == over)
            d = { fg, radius };
    }
};

// Murmur's big dial (site public/js/bigknob.js at scale 0.68): halftone face, 91-dot value ring, 25 ticks, white needle.
void bigKnob(Grid& g, int xc, int cy, double norm, double scale = 0.68)
{
    const double cx = 2.0 * xc - 0.5, v = jlimit(0.0, 1.0, norm);
    const auto putDot = [&](int px, int py, Colour col, uint8 r) {
        g.dot(jsRound(cx + ((double) px - 19.5) * scale), jsRound((double) cy + ((double) py - 20.0) * scale), col, r);
    };
    const auto mark = [&](double a, double r, Colour col, uint8 size) {
        putDot(jsRound(19.5 + r * std::sin(a)), jsRound(20.0 - r * std::cos(a)), col, size);
    };
    const auto angle = [](double t) { return (t - 0.5) * arsonist::pi * 1.5; };
    for (int dy = -14; dy <= 14; ++dy)
        for (int dx = -14; dx <= 14; ++dx)
        {
            if (dx * dx + dy * dy > 192 || (dx + dy) % 3 != 0)
                continue;
            putDot(jsRound(19.5 + dx), jsRound(20.0 + dy), dx - dy > 3 ? faceHi : faceLo, 8);
        }
    for (int i = 0; i <= 90; ++i)
    {
        const double t = (double) i / 90.0;
        mark(angle(t), 16.0, t <= v ? accent : dim, 13);
    }
    for (int i = 0; i <= 24; ++i)
        mark(angle((double) i / 24.0), 18.0, i % 6 == 0 ? muted : rule2, 8);
    for (int r = 1; r <= 12; ++r)
        mark(angle(v), (double) r, primary, 12);
}

// One rendered cell-grid sheet (head or strip), caching its device-pixel image and redrawing only changed cells.
struct Sheet
{
    int cols, rows;
    Rectangle<int> design;
    Grid shown;
    Image image;
    Font fonts[2] { mono(1, false), mono(1, true) };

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
        g.setColour(c.bg.isTransparent() ? page : c.bg), g.fillRect(r);
        const float w = (float) image.getWidth() / (float) cols, h = (float) image.getHeight() / (float) rows;
        const float x = (float) r.getX(), y = (float) r.getY();
        if (c.c != ' ' || c.left > ' ')
        {
            g.setColour(c.fg);
            if (c.c >= 0x2800 && c.c <= 0x28ff)
            {
                const float rad = 0.15f * w;
                for (int q = 0; q < 8; ++q)
                    if ((c.c - 0x2800) & brailleBit(q % 2, q / 2))
                        g.fillEllipse(x + (float) r.getWidth() * (0.3f + 0.4f * (float) (q % 2)) - rad, y + (float) r.getHeight() * (0.125f + 0.25f * (float) (q / 2)) - rad, 2 * rad, 2 * rad);
            }
            else
            {
                const auto glyph = [&](juce_wchar code, float offset) {
                    const float gx = (c.left != 0 ? (float) i * w : x + ((float) r.getWidth() - w) / 2.0f) + offset;
                    if (const auto id = fonts[c.bold ? 1 : 0].getTypefacePtr()->getNominalGlyphForCodepoint(code))
                    {
                        const float size = w / 0.6f; // Geist Mono: advance 0.6 em, ascent 1.005 + descent 0.295 em
                        const uint16_t at = (uint16_t) *id;
                        const Point<float> origin { gx, y + (h - 1.3f * size) / 2.0f + 1.005f * size };
                        g.setFont(fonts[c.bold ? 1 : 0]);
                        g.getInternalContext().drawGlyphs({ &at, 1 }, { &origin, 1 }, {});
                    }
                };
                if (c.left != 0)
                    glyph(c.left, -w / 2.0f), glyph(c.c, w / 2.0f);
                else
                    glyph(c.c, 0.0f);
            }
        }
        // Per-dot hard-edged pixel discs (site grid.js lines 225-243)
        const int x0 = r.getX(), y0 = r.getY(), x1 = r.getRight(), y1 = r.getBottom();
        for (int q = 0; q < 8; ++q)
        {
            const auto& d = c.dots[(size_t) q];
            if (d.radius == 0)
                continue;
            const float rad = jmax(0.6f, w * (float) d.radius / 100.0f);
            const float dx = ((float) (2 * i + (q & 1)) + 0.5f) * w / 2.0f;
            const float dy = ((float) (4 * j + (q >> 1)) + 0.5f) * h / 4.0f;
            const int px0 = (int) std::floor(dx - rad), px1 = (int) std::floor(dx + rad);
            const int py0 = (int) std::floor(dy - rad), py1 = (int) std::floor(dy + rad);
            const float a = (float) (px1 - px0 + 1) / 2.0f, b = (float) (py1 - py0 + 1) / 2.0f;
            g.setColour(d.fg);
            for (int row = jmax(py0, y0); row <= jmin(py1, y1 - 1); ++row)
            {
                const int edge = jmin(row - py0, py1 - row);
                int inset = 0;
                if (px1 - px0 >= 2 && py1 - py0 >= 2)
                {
                    if (px1 - px0 <= 5)
                        inset = edge == 0 ? (px1 - px0 == 5 && py1 - py0 >= 5 ? 2 : 1) : edge == 1 && px1 - px0 == 5 && py1 - py0 >= 5 ? 1 : 0;
                    else
                    {
                        const float v = ((float) row + 0.5f - (float) py0 - b) / b;
                        inset = jsRound((double) a * (1.0 - std::sqrt((double) jmax(0.0f, 1.0f - v * v))));
                    }
                }
                const int left = jmax(x0, px0 + inset), right = jmin(x1, px1 + 1 - inset);
                if (right > left)
                    g.fillRect(left, row, right - left, 1);
            }
        }
    }
    void show(const Grid& g, Component& owner, Rectangle<int> localArea)
    {
        std::optional<Graphics> context;
        if (image.isValid())
            context.emplace(image);
        const auto area = localArea.toFloat();
        const float sx = area.getWidth() / (float) cols, sy = area.getHeight() / (float) rows;
        const auto cellArea = [&](int i, int j) { return Rectangle<float>(area.getX() + sx * (float) i, area.getY() + sy * (float) j, sx, sy); };
        for (int j = 0; j < rows; ++j)
            for (int i = 0, first = -1, last = -1; i <= cols; ++i)
            {
                if (i < cols && g.cell(i, j) != shown.cell(i, j))
                {
                    shown.cell(i, j) = g.cell(i, j), first = first < 0 ? i : first, last = i;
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
    void paint(Graphics& g, Rectangle<int> localArea)
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int iw = jmax(1, roundToInt((float) localArea.getWidth() * scale));
        const int ih = jmax(1, roundToInt((float) localArea.getHeight() * scale));
        if (image.getWidth() != iw || image.getHeight() != ih)
        {
            image = Image(Image::RGB, iw, ih, false, SoftwareImageType());
            const float fontSize = (float) iw / (float) cols / 0.6f;
            fonts[0] = mono(fontSize, false), fonts[1] = mono(fontSize, true);
            Graphics ig(image);
            ig.fillAll(page);
            for (int j = 0; j < rows; ++j)
                for (int i = 0; i < cols; ++i)
                    drawCell(ig, i, j);
        }
        g.drawImageTransformed(image, AffineTransform::scale((float) localArea.getWidth() / (float) iw, (float) localArea.getHeight() / (float) ih)
                                          .translated((float) localArea.getX(), (float) localArea.getY()));
    }
};

// Controls draw nothing: the grid shows them. The value box only appears while a value is typed.
struct Look : LookAndFeel_V4
{
    Font getLabelFont(Label&) override { return mono(cw / 0.6f, false); }
    void drawLabel(Graphics&, Label&) override {}
    void drawRotarySlider(Graphics&, int, int, int, int, float, float, float, Slider&) override {}
    Label* createSliderTextBox(Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox(s);
        l->setColour(Label::backgroundWhenEditingColourId, page), l->setColour(Label::textWhenEditingColourId, primary);
        l->setColour(Label::outlineWhenEditingColourId, {}), l->setColour(TextEditor::highlightColourId, accent.withAlpha(0.4f));
        l->setColour(TextEditor::highlightedTextColourId, primary), l->setColour(CaretComponent::caretColourId, accent);
        return l;
    }
};
struct Key : Button
{
    std::function<void(int)> onStep; // the stepper's arrows and curve window: wheel and arrow keys step too
    float wheel = 0;
    explicit Key(const String& id) : Button(id) { setComponentID(id), setRepaintsOnMouseActivity(false); }
    void paintButton(Graphics&, bool, bool) override {}
    void mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& w) override
    {
        if (!onStep)
            return Button::mouseWheelMove(e, w);
        wheel += (std::abs(w.deltaY) > 0 ? w.deltaY : -w.deltaX) * (w.isReversed ? -1.0f : 1.0f);
        if (std::abs(wheel) >= 0.12f)
            onStep(wheel > 0 ? 1 : -1), wheel = 0;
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
    ArsonistProcessor& proc;
    Look look;
    Component layer; // the controls, in design pixels
    Slider knobs[numDials];
    Key prev { "prev" }, next { "next" }, name { "preset" };
    Key typeWindow { "typeWindow" }, typePrev { "typePrev" }, typeName { "type" }, typeNext { "typeNext" };
    PresetMenu menu;
    PresetMenu typeMenu { "typeMenu", "types", "type" };

    // the picture
    arsonist::cabin::FxCabin cabin;
    arsonist::cabin::Painter cabinPainter { monoFace(true) };
    std::unique_ptr<arsonist::cabin::Grid> drawn = std::make_unique<arsonist::cabin::Grid>();
    arsonist::Picture picture;
    bool held = false, started = false;
    double tickAt = 0, heardAt = -1e9;
    uint32_t seenBlocks = 0;
    double riderLevel = 0;

    // the two cell sheets
    Sheet head { headCols, headRows, { headX * (int) cw, headY, headCols * (int) cw, headRows * (int) ch } };
    Sheet dials { dialsCols, dialsRows, { dialsX * (int) cw, dialsY, dialsCols * (int) cw, dialsRows * (int) ch } };
    maxout::HummingbirdLogo hummingbird;

    explicit Editor(ArsonistProcessor& p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true), setLookAndFeel(&look);
        addAndMakeVisible(layer);
        layer.setBounds(0, 0, W, H);
        for (int i = 0; i < numDials; ++i)
        {
            auto& k = knobs[i];
            const int pIdx = dialParam[i];
            auto* param = proc.apvts.getParameter(arsonist::ids[pIdx]);
            k.setSliderStyle(Slider::RotaryVerticalDrag), k.setTextBoxStyle(Slider::TextBoxBelow, false, 14 * (int) cw, (int) ch);
            k.setTitle(dialNames[i]), k.setComponentID(arsonist::ids[pIdx]), k.setRepaintsOnMouseActivity(false);
            k.setRange(0, 1, 0);
            k.textFromValueFunction = [param](double) { return minus(param->getCurrentValueAsText()); };
            k.valueFromTextFunction = [param](const String& t) { return (double) param->getValueForText(t); };
            k.setDoubleClickReturnValue(true, param->getDefaultValue());
            k.setValue(param->getValue(), dontSendNotification);
            k.onDragStart = [param] { param->beginChangeGesture(); };
            k.onDragEnd = [param] { param->endChangeGesture(); };
            k.onValueChange = [this, i, param] {
                if (const float legal = param->convertTo0to1(param->convertFrom0to1(jlimit(0.0f, 1.0f, (float) knobs[i].getValue()))); std::abs(legal - param->getValue()) > 1e-7f)
                    param->setValueNotifyingHost(legal);
            };
            k.setBounds((dialX[i] - 3) * (int) cw, dialsY, 14 * (int) cw, dialsRows * (int) ch);
            layer.addAndMakeVisible(k);
        }
        // Header preset stepper
        prev.onClick = [this] { proc.stepPreset(-1); };
        next.onClick = [this] { proc.stepPreset(1); };
        prev.onStep = next.onStep = [this](int by) { proc.stepPreset(by); };
        name.onClick = [this] { showPresets(); };
        prev.setTitle("previous preset"), name.setTitle("presets"), next.setTitle("next preset");
        for (auto [key, x, w] : { std::tuple { &prev, prevX - 1, 3 }, { &name, slotX, slotW }, { &next, nextX - 1, 3 } })
            layer.addAndMakeVisible(*key), key->setBounds(x * (int) cw, headY, w * (int) cw, (int) ch);

        // Type curve window and stepper
        typeWindow.onClick = [this] { proc.stepType(1); };
        typePrev.onClick = [this] { proc.stepType(-1); };
        typeNext.onClick = [this] { proc.stepType(1); };
        typeWindow.onStep = typePrev.onStep = typeNext.onStep = [this](int by) { proc.stepType(by); };
        typeName.onClick = [this] { showTypes(); };
        typeWindow.setTitle("next type (the curve)"), typePrev.setTitle("previous type"), typeName.setTitle("types"), typeNext.setTitle("next type");
        layer.addAndMakeVisible(typeWindow), typeWindow.setBounds(typeX * (int) cw, dialsY, typeW * (int) cw, typeH * (int) ch);
        const int typeRowY = dialsY + typeH * (int) ch;
        for (auto [key, x, w] : { std::tuple { &typePrev, typeX - 1, 3 }, { &typeName, typeX + 2, typeW - 4 }, { &typeNext, typeX + typeW - 2, 3 } })
            layer.addAndMakeVisible(*key), key->setBounds(x * (int) cw, typeRowY, w * (int) cw, (int) ch);

        layer.addChildComponent(menu);
        menu.font = [](float size, bool bold) { return mono(size, bold); };
        menu.onChoose = [this](int id) { proc.setCurrentProgram(id); };

        layer.addChildComponent(typeMenu);
        typeMenu.font = [](float size, bool bold) { return mono(size, bold); };
        typeMenu.onChoose = [this](int id) { proc.setType(id); };

        const int stored = proc.editorWidth; // read first: setting the limits already resizes
        setResizable(true, false);
        setResizeLimits(W / 2, H / 2, W * 2, H * 2);
        getConstrainer()->setFixedAspectRatio((double) W / H);
        const int width = stored > 0 ? jlimit(W / 2, W * 2, stored) : W;
        setSize(width, roundToInt(width * (double) H / W));
        startTimerHz(30);
        timerCallback();
    }
    ~Editor() override { setLookAndFeel(nullptr); }

    float value(int i) const { return proc.apvts.getRawParameterValue(arsonist::ids[i])->load(); }

    // The preset list opens downward under the header, half a row clear (row 2.5 = y 40 px).
    void showPresets()
    {
        typeMenu.close();
        if (menu.isVisible())
            return menu.close();
        std::vector<PresetMenu::Group> groups;
        for (const auto& g : arsonist::presetGroups())
        {
            groups.push_back({ g.name, {} });
            for (int i : g.presets)
                groups.back().items.push_back({ proc.getProgramName(i), i });
        }
        menu.drop = 0.5f;
        menu.open(std::move(groups), proc.preset.load(), { headX, 2, headCols, 7 });
    }
    // The types list opens upward on the cabin's foot, over the curve window (y = cabinH - 96 = 646 px).
    void showTypes()
    {
        menu.close();
        if (typeMenu.isVisible())
            return typeMenu.close();
        std::vector<PresetMenu::Group> groups;
        for (const auto& g : arsonist::typeGroups())
        {
            groups.push_back({ g.name, {} });
            for (int i : g.types)
                groups.back().items.push_back({ arsonist::typeNames[i], i });
        }
        constexpr int tall = 6;
        const float top = (float) cabinH / ch - (float) tall;
        typeMenu.drop = top - std::floor(top);
        typeMenu.open(std::move(groups), proc.type(), { typeX, (int) std::floor(top), 38, tall });
    }
    void resized() override
    {
        layer.setTransform(AffineTransform::scale((float) getWidth() / W, (float) getHeight() / H));
        proc.editorWidth = getWidth();
    }
    Rectangle<int> cabinArea() const { return { 0, 0, getWidth(), roundToInt((float) getHeight() * cabinH / H) }; }
    Rectangle<int> stripArea() const { return getLocalBounds().withTop(cabinArea().getBottom()); }
    Rectangle<int> designToLocal(Rectangle<int> d) const
    {
        const float sx = (float) getWidth() / (float) W, sy = (float) getHeight() / (float) H;
        return Rectangle<int>::leftTopRightBottom(roundToInt((float) d.getX() * sx), roundToInt((float) d.getY() * sy),
                                                  roundToInt((float) d.getRight() * sx), roundToInt((float) d.getBottom() * sy));
    }

    // ---- the picture and riders
    void hold(const arsonist::Picture* p)
    {
        held = p != nullptr;
        if (held)
            picture = *p, riderLevel = p->level;
        timerCallback();
    }
    void advance(double seconds, double now)
    {
        if (const auto blocks = proc.blocks.load(std::memory_order_relaxed); blocks != seenBlocks)
            seenBlocks = blocks, heardAt = now;
        const bool live = now - heardAt < 150 && !proc.bypassed.load(std::memory_order_relaxed);
        const double energy = live ? (double) proc.feed.energy.load(std::memory_order_relaxed) : 0.0;
        const double onset = live ? (double) proc.feed.hit.load(std::memory_order_relaxed) : 0.0;
        const double target[numDials] { value(arsonist::Drive) / 100.0, value(arsonist::Tone) / 100.0, (double) value(arsonist::Output),
                                        value(arsonist::Feedback) / 100.0, value(arsonist::Fuel) / 100.0, value(arsonist::Mix) / 100.0, value(arsonist::Trash) / 100.0 };
        double* at[numDials] { &picture.drive, &picture.tone, &picture.outputDb, &picture.feedback, &picture.fuel, &picture.mix, &picture.trash };
        const double ease = started ? 1.0 - std::exp(-seconds / 0.08) : 1.0;
        for (int i = 0; i < numDials; ++i)
        {
            *at[i] += (target[i] - *at[i]) * ease;
            if (std::abs(target[i] - *at[i]) < (i == 2 ? 0.01 : 0.0005))
                *at[i] = target[i];
        }
        if (!live)
        {
            picture.swell = -1.0, picture.fbFreq = -1.0, picture.dropout = -1.0, picture.crackle = -1.0, picture.sag = -1.0;
        }
        else
        {
            const double swTo = jlimit(0.0, 1.0, (double) proc.feed.swell.load(std::memory_order_relaxed));
            picture.swell = picture.swell < 0 ? swTo : picture.swell + (swTo - picture.swell) * (1.0 - std::exp(-seconds / 0.12));
            const double ffTo = jlimit(0.0, 1.0, (double) proc.feed.fbFreq.load(std::memory_order_relaxed));
            picture.fbFreq = picture.fbFreq < 0 ? ffTo : picture.fbFreq + (ffTo - picture.fbFreq) * (1.0 - std::exp(-seconds / 0.09));
            const double drTo = jlimit(0.0, 1.0, (double) proc.feed.dropout.load(std::memory_order_relaxed));
            if (picture.dropout < 0)
                picture.dropout = drTo;
            else
                picture.dropout += (drTo - picture.dropout) * (1.0 - std::exp(-seconds / (drTo > picture.dropout ? 0.015 : 0.06)));
            if (picture.dropout < 1e-4 && drTo <= 0.0)
                picture.dropout = 0.0;
            const double crTo = jlimit(0.0, 1.0, (double) proc.feed.crackle.load(std::memory_order_relaxed));
            picture.crackle = picture.crackle < 0 ? crTo : jmax(crTo, picture.crackle * std::exp(-seconds / 0.07));
            if (picture.crackle < 1e-3 && crTo <= 0.0)
                picture.crackle = 0.0;
            const double sgTo = jlimit(0.0, 1.0, (double) proc.feed.sag.load(std::memory_order_relaxed));
            picture.sag = picture.sag < 0 ? sgTo : picture.sag + (sgTo - picture.sag) * (1.0 - std::exp(-seconds / 0.045));
            if (picture.sag < 1e-4 && sgTo <= 0.0)
                picture.sag = 0.0;
        }
        picture.env += (energy - picture.env) * (1.0 - std::pow(0.31, seconds / 0.05));
        if (picture.env < 1e-4 && energy <= 0.0)
            picture.env = 0.0;
        picture.hit = jmax(onset, picture.hit * std::pow(0.62, seconds / 0.05));
        if (picture.hit < 1e-3)
            picture.hit = 0.0;
        picture.seconds += seconds;

        // Curve riders: input's swing (sqrt(2) * feed.env), 20 ms attack, 150 ms release.
        const double rideTo = live ? std::sqrt(2.0) * (double) proc.feed.env.load(std::memory_order_relaxed) : 0.0;
        riderLevel += (rideTo - riderLevel) * (1.0 - std::exp(-seconds / (rideTo > riderLevel ? 0.02 : 0.15)));
        if (riderLevel < 1e-4 && rideTo <= 0.0)
            riderLevel = 0.0;

        started = true;
    }
    void timerCallback() override
    {
        const double now = Time::getMillisecondCounterHiRes();
        const double seconds = tickAt > 0 ? jlimit(0.0, 0.1, (now - tickAt) / 1000.0) : 0.0;
        tickAt = now;
        for (int i = 0; i < numDials; ++i)
            if (auto& k = knobs[i]; !k.isMouseButtonDown())
                if (const double v = proc.apvts.getParameter(arsonist::ids[dialParam[i]])->getValue(); std::abs(v - k.getValue()) > 1e-6)
                    k.setValue(v, dontSendNotification);
        if (!held)
            advance(seconds, now);
        arsonist::cabin::Fx fx;
        fx.feedback = picture.feedback, fx.fuel = picture.fuel, fx.mix = picture.mix, fx.swell = picture.swell;
        fx.trash = picture.trash, fx.fbFreq = picture.fbFreq, fx.dropout = picture.dropout, fx.crackle = picture.crackle, fx.sag = picture.sag;
        const auto& g = cabin.frame(picture.drive, picture.tone, picture.outputDb, picture.env, picture.hit, picture.seconds, fx);
        int top = arsonist::cabin::rows, bottom = -1;
        const int cols = arsonist::cabin::cols;
        for (int r = 0; r < arsonist::cabin::rows; ++r)
            if (std::memcmp(g.glyph + r * cols, drawn->glyph + r * cols, (size_t) cols) != 0 || std::memcmp(g.ink + 3 * r * cols, drawn->ink + 3 * r * cols, (size_t) (3 * cols)) != 0
                || std::memcmp(g.bg + 3 * r * cols, drawn->bg + 3 * r * cols, (size_t) (3 * cols)) != 0)
                top = jmin(top, r), bottom = r;
        if (bottom >= 0)
        {
            *drawn = g;
            const float rowHigh = (float) cabinArea().getHeight() / (float) arsonist::cabin::rows;
            repaint(Rectangle<float>(0.0f, rowHigh * (float) top, (float) getWidth(), rowHigh * (float) (bottom + 1 - top)).getSmallestIntegerContainer());
        }
        refresh();
    }

    // ---- header and strip sheets
    void refresh()
    {
        // Header row (cols 3..136, row 1 from top of editor)
        Grid hg(headCols, headRows);
        hg.put(prevX - headX, 0, "<", prev.isMouseOver() ? primary : muted);
        hg.centre(slotX - headX, slotW, 0, proc.presetName(), primary, true);
        hg.put(nextX - headX, 0, ">", next.isMouseOver() ? primary : muted);
        hg.right(makerRightX - headX, 0, "maxout.cc", dim);
        head.show(hg, *this, designToLocal(head.design));

        // Strip (cols 5..134, 8 rows centred in the 9-row strip)
        Grid dg(dialsCols, dialsRows);
        const int tx = typeX - dialsX;
        const int t = proc.type();
        const auto dots = arsonist::curve_view::windowDots(typeW, typeH, t, (double) value(arsonist::Drive) / 100.0, riderLevel);
        const auto putDots = [&](const Dots& list, Colour ink, uint8 radius) {
            for (auto [dx, dy] : list)
                dg.dot(2 * tx + dx, dy, ink, radius);
        };
        putDots(dots.frame, typeWindow.isMouseOver() ? muted : dim, 12);
        putDots(dots.curve, accent, 12);
        putDots(dots.riders, primary, 20);
        dg.put(tx, typeH, "<", typePrev.isMouseOver() ? primary : muted);
        dg.centre(tx + 2, typeW - 4, typeH, arsonist::typeNames[t], primary, true);
        dg.put(tx + typeW - 1, typeH, ">", typeNext.isMouseOver() ? primary : muted);

        for (int i = 0; i < numDials; ++i)
        {
            const auto* param = proc.apvts.getParameter(arsonist::ids[dialParam[i]]);
            const int xc = dialX[i] + 4 - dialsX;
            bigKnob(dg, xc, 18, (double) param->getValue());
            dg.centre(xc - 7, 14, 0, dialNames[i], muted);
            dg.centre(xc - 7, 14, 7, minus(param->getCurrentValueAsText()), primary, true);
        }
        dials.show(dg, *this, designToLocal(dials.design));
    }
    void paint(Graphics& g) override
    {
        cabinPainter.paint(g, cabinArea(), *drawn);
        g.setColour(page), g.fillRect(stripArea());
        const auto headLocal = designToLocal(head.design);
        head.paint(g, headLocal);
        // Header title matching Liven (LivenEditor.cpp / Reeds.h): 18.72 px (at 100%) of Inter Medium at col 3, row 1,
        // vertically centred in one row using CSS Inter Medium metrics (ascent 0.96875 em + descent 0.2412109375 em).
        {
            const double w = (double) getWidth() / 140.0;
            const double h = 2.0 * w;
            const double em = titleSize * ((double) getWidth() / (double) W);
            GlyphArrangement glyphs;
            glyphs.addLineOfText(Font(FontOptions(titleFace()).withPointHeight((float) em)), "Arsonist",
                                 (float) (titleX * w),
                                 (float) (headerY * h + (h - (0.96875 + 0.2412109375) * em) / 2.0 + 0.96875 * em));
            g.setColour(primary);
            glyphs.draw(g);
        }
        hummingbird.paint(g, makerRightX, headerY, (double) cw, (double) ch, (double) getWidth() / (double) W, (double) getHeight() / (double) H);
        dials.paint(g, designToLocal(dials.design));
    }
};
} // namespace

AudioProcessorEditor* ArsonistProcessor::createEditor() { return new Editor(*this); }

namespace arsonist
{
void holdPicture(AudioProcessorEditor& e, const Picture* p)
{
    if (auto* editor = dynamic_cast<Editor*>(&e))
        editor->hold(p);
}
} // namespace arsonist

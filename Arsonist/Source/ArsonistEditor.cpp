// arsonist's editor: Astra's cabin on top (Cabin.h, 160 x 53 cells of 7 x 14), and one slim row under it in the family's
// 8 x 16 cells: `< preset >`, A B, and six dials: drive, feedback, fat, tone, mix, output (the site's order and
// columns: rings on one pitch of 18 cells, at 39, 57, 75, 93, 111, 129). 1120 x 854 design pixels, scaled with the
// window (50-200 %, fixed aspect) as crumb's. The row is crumb's: text is Geist Mono in its cells, the dials are its
// braille rings, the controls are invisible Sliders and Buttons on their hit cells (drag, double-click = default, click
// the value to type), the preset's name opens the family's list. Nothing else is on the page.
// At 30 Hz the editor reads what the audio thread left in the processor's feed, moves the picture's inputs toward
// the parameters, and asks the cabin for its grid; only cells that changed are composited and repainted. The spark
// column (feedback) glows with the engine's own tone (feed.swell) while audio runs, and breathes by itself otherwise.
#include "ArsonistEditor.h"
#include "Arsonist.h"
#include "BinaryData.h"
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE("-Wsign-conversion", "-Wfloat-equal", "-Wshadow", "-Wconversion", "-Wfloat-conversion", "-Wimplicit-int-conversion", "-Wshorten-64-to-32")
#include "Cabin.Paint.h"
JUCE_END_IGNORE_WARNINGS_GCC_LIKE
#include "PresetMenu.h"
#include <cstring>
#include <optional>

using namespace juce;

namespace
{
constexpr int W = arsonist::editorWidth, H = arsonist::editorHeight, cabinH = arsonist::cabinHeight, stripH = H - cabinH;
constexpr int C = 140, R = 7; // the row's cells: row 0 is the stepper's, rows 1..6 a dial's label, ring and value
constexpr float cw = 8, ch = 16;
constexpr int stepperY = 48, dialsY = 8; // design pixels under the cabin: the stepper on the row's middle, the dials half a row off it
constexpr int prevX = 3, slotX = 5, slotW = 14, nextX = 20, abX = 24; // `<` and `>` stand still: the slot holds the longest name and two cells either side
// by parameter (drive, tone, output, feedback, fuel, mix); on the page they read drive, feedback, fat, tone, mix, output
// (0.2.1: the fuel parameter's dial is labelled "fat"; its id is still `fuel`)
constexpr int dialX[arsonist::numParams] { 39, 93, 129, 57, 75, 111 };
constexpr const char* dialNames[arsonist::numParams] { "drive", "tone", "output", "feedback", "fat", "mix" };
const Colour page { 0xff0d0d0d }, primary { 0xffececec }, muted { 0xff7a7a7a }, dim { 0xff454545 }, accent { 0xffff3d1f };
String u(const char* s) { return String::fromUTF8(s); }
String minus(const String& s) { return s.replace("-", u("−")); }
constexpr uint8 brailleBit(int dx, int dy) { return (uint8) (dy == 3 ? 0x40 << dx : 1 << (dy + 3 * dx)); }
Typeface::Ptr face(bool bold)
{
    static const Typeface::Ptr faces[] { Typeface::createSystemTypefaceFor(BinaryData::GeistMonoRegular_ttf, BinaryData::GeistMonoRegular_ttfSize),
                                         Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize) };
    return faces[bold ? 1 : 0];
}
Font mono(float size, bool bold) { return Font(FontOptions(face(bold)).withPointHeight(size)); }
int rowTop(int row) { return row == 0 ? stepperY : dialsY + (row - 1) * (int) ch; } // a row's top, in design pixels under the cabin
constexpr int split = 28; // the stepper's row has the cells left of this column, the dials' rows the ones right of it (the two lattices overlap)
bool used(int i, int j) { return (j == 0) == (i < split); }

struct Cell
{
    juce_wchar c = ' ';
    Colour fg, bg; // bg transparent: the page
    bool bold = false;
    juce_wchar left = 0; // nonzero: half-cell centring, with the previous glyph's right half clipped to this cell
    bool operator!=(const Cell& o) const { return c != o.c || fg != o.fg || bg != o.bg || bold != o.bold || left != o.left; }
};
enum Mode { merge, under, over }; // braille onto braille: or the dots, keep the old cell, replace it
using Dots = std::vector<std::pair<int, int>>;
struct Grid // crumb's
{
    Cell at[R][C];
    void put(int x, int y, const String& s, Colour fg, bool bold = false, Colour bg = {})
    {
        for (auto p = s.getCharPointer(); !p.isEmpty(); ++x)
            if (const auto c = p.getAndAdvance(); isPositiveAndBelow(x, C) && isPositiveAndBelow(y, R))
                at[y][x].c = c, at[y][x].fg = fg, at[y][x].bg = bg, at[y][x].bold = bold, at[y][x].left = 0;
    }
    void centre(int x, int w, int y, String s, Colour fg, bool bold = false)
    {
        s = s.substring(0, w), x += (w - s.length()) / 2;
        put(x, y, s, fg, bold);
        if ((w - s.length()) % 2 != 0)
            for (int k = 0; k <= s.length(); ++k)
                if (isPositiveAndBelow(x + k, C) && isPositiveAndBelow(y, R))
                    at[y][x + k] = { k < s.length() ? s[k] : ' ', fg, {}, bold, k > 0 ? s[k - 1] : ' ' };
    }
    void braille(int x, int y, int w, int h, const Dots& dots, Colour fg, Mode mode = merge) // dots in a 2w x 4h space
    {
        std::vector<uint8> bits((size_t) (w * h));
        for (auto [dx, dy] : dots)
            if (isPositiveAndBelow(dx, 2 * w) && isPositiveAndBelow(dy, 4 * h))
                bits[(size_t) (dy / 4 * w + dx / 2)] |= brailleBit(dx % 2, dy % 4);
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                if (int v = bits[(size_t) (j * w + i)]; v != 0 && isPositiveAndBelow(x + i, C) && isPositiveAndBelow(y + j, R))
                {
                    auto& cell = at[y + j][x + i];
                    const bool old = cell.c >= 0x2800 && cell.c <= 0x28ff;
                    if (old && mode == under) continue;
                    cell = { (juce_wchar) (0x2800 + (v | (old && mode == merge ? (int) cell.c - 0x2800 : 0))), fg, {}, false, 0 };
                }
    }
};
// gulp's dial, as crumb draws it: a round braille ring of 16 x 16 dots, the value's arc and a two-dot needle, its name
// over it and its value under it.
void knob(Grid& g, int x, int y, double norm, const String& label, const String& text)
{
    Dots track, arc, needle;
    norm = jlimit(0.0, 1.0, norm);
    const double c = 7.5, r = 7.2, v = 270 * norm;
    for (int t = 0; t <= 270; t += 3)
    {
        const double a = degreesToRadians(225.0 + t);
        (t <= v ? arc : track).push_back({ (int) (c + r * std::sin(a)), (int) (c - r * std::cos(a)) });
    }
    const double a = degreesToRadians(225 + v), sn = std::sin(a), cs = std::cos(a);
    for (auto [x0, y0, len] : { std::tuple { c, c, r - 2 }, { c + 0.5, c + 0.5, r - 2.5 } })
    {
        const int steps = (int) jmax(std::abs(len * sn), std::abs(len * cs)) + 1;
        for (int k = 0; k < steps; ++k)
            needle.push_back({ (int) std::nearbyint(x0 + len * sn * k / jmax(1, steps - 1)), (int) std::nearbyint(y0 - len * cs * k / jmax(1, steps - 1)) });
    }
    g.braille(x, y, 8, 4, track, dim), g.braille(x, y, 8, 4, arc, accent), g.braille(x, y, 8, 4, needle, primary, over);
    g.centre(x - 3, 14, y - 1, label, muted), g.centre(x - 3, 14, y + 4, text, primary, true);
}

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
    std::function<void(int)> onStep; // the stepper's arrows: the wheel and the arrow keys step too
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
    ArsonistProcessor& proc;
    Look look;
    Component layer; // the controls, in design pixels
    Slider knobs[arsonist::numParams];
    Key prev { "prev" }, next { "next" }, name { "preset" }, slotA { "A" }, slotB { "B" };
    PresetMenu menu;

    // the picture
    arsonist::cabin::FxCabin cabin;
    arsonist::cabin::Painter cabinPainter { face(true) };
    std::unique_ptr<arsonist::cabin::Grid> drawn = std::make_unique<arsonist::cabin::Grid>(); // the cabin as last asked for
    arsonist::Picture picture;
    bool held = false, started = false;
    double tickAt = 0, heardAt = -1e9;
    uint32_t seenBlocks = 0;

    // the row
    Grid shown;
    Image image; // the shown row, in device pixels
    Font fonts[2] { mono(1, false), mono(1, true) };

    explicit Editor(ArsonistProcessor& p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true), setLookAndFeel(&look);
        addAndMakeVisible(layer);
        layer.setBounds(0, 0, W, H);
        for (int i = 0; i < arsonist::numParams; ++i)
        {
            auto& k = knobs[i];
            auto* param = proc.apvts.getParameter(arsonist::ids[i]);
            k.setSliderStyle(Slider::RotaryVerticalDrag), k.setTextBoxStyle(Slider::TextBoxBelow, false, 80, 16);
            k.setTitle(dialNames[i]), k.setComponentID(arsonist::ids[i]), k.setRepaintsOnMouseActivity(false);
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
            k.setBounds((dialX[i] - 1) * (int) cw, cabinH + dialsY, 10 * (int) cw, 6 * (int) ch);
            layer.addAndMakeVisible(k);
        }
        prev.onClick = [this] { proc.stepPreset(-1); };
        next.onClick = [this] { proc.stepPreset(1); };
        prev.onStep = next.onStep = [this](int by) { proc.stepPreset(by); };
        name.onClick = [this] { showPresets(); };
        slotA.onClick = [this] { proc.selectAb(0); };
        slotB.onClick = [this] { proc.selectAb(1); };
        for (auto [key, x, w] : { std::tuple { &prev, prevX - 1, 3 }, { &name, slotX, slotW }, { &next, nextX - 1, 3 }, { &slotA, abX, 1 }, { &slotB, abX + 2, 1 } })
            layer.addAndMakeVisible(*key), key->setBounds(x * (int) cw, cabinH + stepperY, w * (int) cw, (int) ch);
        prev.setTitle("previous preset"), next.setTitle("next preset"), name.setTitle("presets"), slotA.setTitle("slot A"), slotB.setTitle("slot B");
        layer.addChildComponent(menu);
        menu.font = [](float size, bool bold) { return mono(size, bold); };
        menu.onChoose = [this](int id) { proc.setCurrentProgram(id); };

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
    // The preset list opens upward and stands wholly on the cabin, its foot on the row's top edge (so it never covers
    // the drive dial): a head and four names a group.
    void showPresets()
    {
        if (menu.isVisible()) return menu.close();
        std::vector<PresetMenu::Group> groups;
        for (const auto& g : arsonist::presetGroups())
        {
            groups.push_back({ g.name, {} });
            for (int i : g.presets) groups.back().items.push_back({ proc.getProgramName(i), i });
        }
        constexpr int tall = 7; // three groups of four side by side, and the box
        const float top = (float) cabinH / ch - tall;
        menu.drop = top - std::floor(top);
        menu.open(std::move(groups), proc.preset.load(), { prevX, (int) std::floor(top), C - 2 * prevX, tall });
    }
    void resized() override
    {
        layer.setTransform(AffineTransform::scale((float) getWidth() / W, (float) getHeight() / H));
        proc.editorWidth = getWidth();
    }
    Rectangle<int> cabinArea() const { return { 0, 0, getWidth(), roundToInt((float) getHeight() * cabinH / H) }; }
    Rectangle<int> stripArea() const { return getLocalBounds().withTop(cabinArea().getBottom()); }

    // ---- the picture
    void hold(const arsonist::Picture* p)
    {
        held = p != nullptr;
        if (held) picture = *p;
        timerCallback();
    }
    // The picture's inputs: the parameters, eased (80 ms) so a preset's jump is a move; the input's breathing with the
    // design's own smoothing (31 % of the last value per 50 ms) and its onsets with the design's fall (to 62 % per 50 ms).
    // The spark column's glow follows the engine's feedback tone (feed.swell, eased over 120 ms) while something plays,
    // and breathes on its own otherwise (the host stopped calling, or bypassed).
    void advance(double seconds, double now)
    {
        if (const auto blocks = proc.blocks.load(std::memory_order_relaxed); blocks != seenBlocks) seenBlocks = blocks, heardAt = now;
        const bool live = now - heardAt < 150 && !proc.bypassed.load(std::memory_order_relaxed); // the host stopped calling, or bypasses: nothing is heard
        const double energy = live ? (double) proc.feed.energy.load(std::memory_order_relaxed) : 0, onset = live ? (double) proc.feed.hit.load(std::memory_order_relaxed) : 0;
        const double target[6] { value(arsonist::Drive) / 100.0, value(arsonist::Tone) / 100.0, (double) value(arsonist::Output),
                                 value(arsonist::Feedback) / 100.0, value(arsonist::Fuel) / 100.0, value(arsonist::Mix) / 100.0 };
        double* at[6] { &picture.drive, &picture.tone, &picture.outputDb, &picture.feedback, &picture.fuel, &picture.mix };
        const double ease = started ? 1 - std::exp(-seconds / 0.08) : 1;
        for (int i = 0; i < 6; ++i)
        {
            *at[i] += (target[i] - *at[i]) * ease;
            if (std::abs(target[i] - *at[i]) < (i == 2 ? 0.01 : 0.0005)) *at[i] = target[i];
        }
        if (!live) picture.swell = -1;
        else
        {
            const double to = jlimit(0.0, 1.0, (double) proc.feed.swell.load(std::memory_order_relaxed));
            picture.swell = picture.swell < 0 ? to : picture.swell + (to - picture.swell) * (1 - std::exp(-seconds / 0.12));
        }
        picture.env += (energy - picture.env) * (1 - std::pow(0.31, seconds / 0.05));
        if (picture.env < 1e-4 && energy <= 0) picture.env = 0;
        picture.hit = jmax(onset, picture.hit * std::pow(0.62, seconds / 0.05));
        if (picture.hit < 1e-3) picture.hit = 0;
        picture.seconds += seconds;
        started = true;
    }
    void timerCallback() override
    {
        const double now = Time::getMillisecondCounterHiRes();
        const double seconds = tickAt > 0 ? jlimit(0.0, 0.1, (now - tickAt) / 1000) : 0;
        tickAt = now;
        for (int i = 0; i < arsonist::numParams; ++i) // the parameters move the dials (also while one is typed into: not its text)
            if (auto& k = knobs[i]; !k.isMouseButtonDown())
                if (const double v = proc.apvts.getParameter(arsonist::ids[i])->getValue(); std::abs(v - k.getValue()) > 1e-6) k.setValue(v, dontSendNotification);
        if (!held) advance(seconds, now);
        // the cabin: the rows whose cells changed are repainted (the painter composites only those cells)
        arsonist::cabin::Fx fx;
        fx.feedback = picture.feedback, fx.fuel = picture.fuel, fx.mix = picture.mix, fx.swell = picture.swell;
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
            repaint(Rectangle<float>(0, rowHigh * (float) top, (float) getWidth(), rowHigh * (float) (bottom + 1 - top)).getSmallestIntegerContainer());
        }
        refresh();
    }

    // ---- the row
    void refresh()
    {
        Grid g;
        g.put(prevX, 0, "<", prev.isMouseOver() ? primary : muted), g.centre(slotX, slotW, 0, proc.presetName(), primary, true), g.put(nextX, 0, ">", next.isMouseOver() ? primary : muted);
        for (int k = 0; k < 2; ++k)
            if (proc.abSlot() == k) g.put(abX + 2 * k, 0, k == 0 ? "A" : "B", page, true, primary);
            else g.put(abX + 2 * k, 0, k == 0 ? "A" : "B", (k == 0 ? slotA : slotB).isMouseOver() ? primary : dim);
        for (int i = 0; i < arsonist::numParams; ++i)
        {
            const auto* param = proc.apvts.getParameter(arsonist::ids[i]);
            knob(g, dialX[i], 2, param->getValue(), dialNames[i], minus(param->getCurrentValueAsText()));
        }
        show(g);
    }
    Rectangle<float> cellArea(int i, int j) const // a cell of the row, in the editor's own pixels
    {
        const auto strip = stripArea().toFloat();
        const float sx = strip.getWidth() / C, sy = strip.getHeight() / stripH;
        return { sx * (float) i, strip.getY() + sy * (float) rowTop(j), sx, sy * ch };
    }
    // Cells that differ from the shown grid are redrawn into the image; runs of them on a row are repainted.
    void show(const Grid& g)
    {
        std::optional<Graphics> context;
        if (image.isValid()) context.emplace(image);
        for (int j = 0; j < R; ++j)
            for (int i = 0, first = -1, last = -1; i <= C; ++i)
            {
                if (i < C && used(i, j) && g.at[j][i] != shown.at[j][i])
                {
                    shown.at[j][i] = g.at[j][i], first = first < 0 ? i : first, last = i;
                    if (context) drawCell(*context, i, j);
                }
                else if (first >= 0 && (i == C || i - last > 8))
                {
                    repaint(cellArea(first, j).getUnion(cellArea(last, j)).getSmallestIntegerContainer());
                    first = -1;
                }
            }
    }
    void paint(Graphics& g) override
    {
        cabinPainter.paint(g, cabinArea(), *drawn);
        const auto strip = stripArea();
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int iw = jmax(1, roundToInt((float) strip.getWidth() * scale)), ih = jmax(1, roundToInt((float) strip.getHeight() * scale));
        if (image.getWidth() != iw || image.getHeight() != ih)
        {
            image = Image(Image::RGB, iw, ih, false, SoftwareImageType());
            fonts[0] = mono((float) iw / C / 0.6f, false), fonts[1] = mono((float) iw / C / 0.6f, true);
            Graphics ig(image);
            ig.fillAll(page);
            for (int j = 0; j < R; ++j)
                for (int i = 0; i < C; ++i) drawCell(ig, i, j);
        }
        g.drawImageTransformed(image, AffineTransform::scale((float) strip.getWidth() / (float) iw, (float) strip.getHeight() / (float) ih).translated(0.0f, (float) strip.getY()));
    }
    Rectangle<int> pixelsOf(int i, int j) const // a cell in the image's pixels, snapped to whole pixels
    {
        const auto px = [this](int k) { return roundToInt((float) k * (float) image.getWidth() / C); };
        const auto py = [this](int y) { return roundToInt((float) y * (float) image.getHeight() / stripH); };
        return Rectangle<int>::leftTopRightBottom(px(i), py(rowTop(j)), px(i + 1), py(rowTop(j) + (int) ch));
    }
    // One cell as the family draws it (the site's grid.js): Geist Mono at a cell's width / 0.6, braille as round dots.
    void drawCell(Graphics& g, int i, int j)
    {
        if (!used(i, j)) return;
        const auto& c = shown.at[j][i];
        const auto r = pixelsOf(i, j);
        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(r); // nothing spills into a neighbour, which may be redrawn alone
        g.setColour(c.bg.isTransparent() ? page : c.bg), g.fillRect(r);
        if (c.c == ' ' && c.left <= ' ') return;
        const float w = (float) image.getWidth() / C, h = (float) image.getHeight() * ch / stripH, x = (float) r.getX(), y = (float) r.getY();
        g.setColour(c.fg);
        if (c.c >= 0x2800 && c.c <= 0x28ff)
        {
            const float rad = 0.15f * w;
            for (int q = 0; q < 8; ++q)
                if ((c.c - 0x2800) & brailleBit(q % 2, q / 2))
                    g.fillEllipse(x + (float) r.getWidth() * (0.3f + 0.4f * (float) (q % 2)) - rad, y + (float) r.getHeight() * (0.125f + 0.25f * (float) (q / 2)) - rad, 2 * rad, 2 * rad);
            return;
        }
        const auto glyph = [&](juce_wchar code, float offset) {
            const float gx = (c.left != 0 ? (float) i * w : x + ((float) r.getWidth() - w) / 2) + offset;
            if (const auto id = fonts[c.bold ? 1 : 0].getTypefacePtr()->getNominalGlyphForCodepoint(code))
            {
                const float size = w / 0.6f; // Geist Mono: advance 0.6 em, ascent 1.005 + descent 0.295 em
                const uint16_t at = (uint16_t) *id;
                const Point<float> origin { gx, y + (h - 1.3f * size) / 2 + 1.005f * size };
                g.setFont(fonts[c.bold ? 1 : 0]);
                g.getInternalContext().drawGlyphs({ &at, 1 }, { &origin, 1 }, {});
            }
        };
        if (c.left != 0) glyph(c.left, -w / 2), glyph(c.c, w / 2);
        else glyph(c.c, 0);
    }
};
} // namespace

AudioProcessorEditor* ArsonistProcessor::createEditor() { return new Editor(*this); }

namespace arsonist
{
void holdPicture(AudioProcessorEditor& e, const Picture* p)
{
    if (auto* editor = dynamic_cast<Editor*>(&e)) editor->hold(p);
}
} // namespace arsonist

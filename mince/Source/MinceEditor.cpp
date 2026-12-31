// mince's window: the site's face, cell for cell, and the site's gestures (public/js/mince-panel.js). Face.h lays the grid out,
// Painter turns it into pixels as the site's canvas does, Editor is the panel.
//   the steps: click or drag an empty stretch to paint, drag a clip sideways to move it or by either end to resize it, click it
//   twice to remove it; dragged up or down, from the very press that paints it, a clip turns what its label says
//   to remove it. The knobs turn the clip that is outlined; after a click on a lane's name they turn the whole lane.
//   a lane's name plays its effect for as long as it is held; its dot switches the lane off and on
#include "BinaryData.h"
#include "Face.h"
#include "Forecast.h"
#include "Mince.h"
#include "PresetMenu.h"
#include "Probe.h"
#include "Text.h"
#include "../../shared/HummingbirdLogo.h"
#include <map>
#include <tuple>

using namespace juce;
namespace
{
namespace face = mince::face;
constexpr int W = 8 * face::columns, H = 16 * face::rows; // 1056 x 752 at 100%: the site's 8 x 16 px cells
int whole(double x) { return static_cast<int>(mince::nearest(x)); }

Font mono(float size, bool bold)
{
    static const Typeface::Ptr faces[] { Typeface::createSystemTypefaceFor(BinaryData::GeistMonoRegular_ttf, BinaryData::GeistMonoRegular_ttfSize),
                                         Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize) };
    return Font(FontOptions(faces[bold ? 1 : 0]).withPointHeight(size));
}

// The site's CellPainter: a cell is its fill or the page, a rule, its glyph (clipped to the cell), its dots as hard-edged pixel
// discs, then its edges. Drawn at the display's own pixels, never coarser than two per design pixel (as the site's canvas), then averaged down
// for a display that has fewer. Only the cells that changed are drawn again.
class Painter
{
public:
    const Image& draw(const face::Grid& grid, int wide, int high)
    {
        const bool fine = wide >= 2 * W;
        const int rw = fine ? wide : 2 * W, rh = fine ? high : 2 * H;
        const bool fresh = raster.getWidth() != rw || raster.getHeight() != rh;
        if (fresh)
        {
            raster = Image(Image::ARGB, rw, rh, false, SoftwareImageType());
            w = (double) rw / face::columns, h = (double) rh / face::rows;
            masks.clear(), small = {};
        }
        const bool all = fresh || (!fine && (small.getWidth() != wide || small.getHeight() != high));
        changed.clear();
        {
            const Image::BitmapData to(raster, Image::BitmapData::readWrite);
            for (int j = 0, k = 0; j < face::rows; ++j)
                for (int i = 0; i < face::columns; ++i, ++k)
                {
                    const auto& cell = grid.cells[(size_t) k];
                    const bool redraw = fresh || cell != shown[(size_t) k];
                    if (redraw) drawCell(to, cell, i, j);
                    if (redraw || all) changed.push_back({ i, j });
                }
        }
        if (fresh) drawTitle();
        shown = grid.cells;
        if (fine) return raster;
        if (all) small = Image(Image::ARGB, wide, high, false, SoftwareImageType()), across = spans(rw, wide), down = spans(rh, high);
        reduce();
        return small;
    }

private:
    struct Mask // a glyph's coverage of its cell
    {
        int wide = 0, high = 0;
        std::vector<uint8> a;
    };
    struct Span // the source pixels under one target pixel, their shares adding up to 256
    {
        int from;
        std::vector<int> share;
    };
    std::map<std::tuple<char32_t, bool, bool, int, int, int>, Mask> masks;
    std::vector<face::Cell> shown;
    std::vector<Point<int>> changed;
    std::vector<Span> across, down;
    Image raster, small;
    double w = 0, h = 0;

    static PixelARGB pixel(face::Ink c) { return PixelARGB(255, (uint8) (c >> 16), (uint8) (c >> 8), (uint8) c); }
    static PixelARGB* line(const Image::BitmapData& to, int y) { return reinterpret_cast<PixelARGB*>(to.getLinePointer(y)); }
    static void fill(const Image::BitmapData& to, int x0, int y0, int x1, int y1, face::Ink c)
    {
        for (int y = y0; y < y1; ++y) std::fill(line(to, y) + x0, line(to, y) + jmax(x0, x1), pixel(c));
    }
    static void stamp(const Image::BitmapData& to, const Mask& m, int x0, int y0, face::Ink c)
    {
        const auto mix = [](int from, int into, int a) { return (uint8) ((into * a + from * (255 - a) + 127) / 255); };
        for (int y = 0; y < m.high; ++y)
        {
            auto* p = line(to, y0 + y) + x0;
            for (int x = 0; x < m.wide; ++x, ++p)
                if (const int a = m.a[(size_t) (y * m.wide + x)]; a > 0)
                    p->setARGB(255, mix(p->getRed(), c >> 16 & 255, a), mix(p->getGreen(), c >> 8 & 255, a), mix(p->getBlue(), c & 255, a));
        }
    }
    // The outline in its cell. `drawn`: the canvas code's own strokes for the marks, which a half-cell-centred line has not.
    Path outline(char32_t c, bool bold, bool drawn, double x, int wide, int high) const
    {
        const double size = w / .6, base = mince::nearest((h - 1.3 * size) / 2 + 1.005 * size), cx = wide / 2.0, cy = high / 2.0;
        Path p;
        if (drawn && c == 0x25cf)
        {
            p.addEllipse((float) (cx - .3 * w), (float) (cy - .3 * w), (float) (.6 * w), (float) (.6 * w));
            return p;
        }
        if (drawn && (c == 0x2534 || c == 0x2538)) // the ruler's ticks, a beat's as tall as the row
        {
            const int thin = jmax(1, whole(.12 * w)), hx = whole(cx - thin / 2.0), hy = whole(cy - thin / 2.0), top = c == 0x2534 ? whole(hy / 2.0) : 0;
            p.addRectangle(0, hy, wide, thin), p.addRectangle(hx, top, thin, hy + thin - top);
            return p;
        }
        if (drawn && c == 0x2594)
        {
            p.addRectangle(0, 0, wide, jmax(1, whole(.125 * high)));
            return p;
        }
        GlyphArrangement glyph;
        glyph.addLineOfText(mono((float) size, bold), String::charToString((juce_wchar) c), (float) x, (float) base);
        glyph.createPath(p);
        return p;
    }
    const Mask& mask(char32_t c, bool bold, bool drawn, double x, int wide, int high)
    {
        auto& m = masks[{ c, bold, drawn, roundToInt(64 * x), wide, high }];
        if (m.a.empty())
        {
            Image image(Image::SingleChannel, wide, high, true, SoftwareImageType());
            {
                Graphics g(image);
                g.setColour(Colours::white), g.fillPath(outline(c, bold, drawn, x, wide, high));
            }
            const Image::BitmapData from(image, Image::BitmapData::readOnly);
            m.wide = wide, m.high = high;
            for (int y = 0; y < high; ++y) m.a.insert(m.a.end(), from.getLinePointer(y), from.getLinePointer(y) + wide);
        }
        return m;
    }
    void drawCell(const Image::BitmapData& to, const face::Cell& cell, int i, int j)
    {
        const int x0 = whole(i * w), y0 = whole(j * h), x1 = whole((i + 1) * w), y1 = whole((j + 1) * h), wide = x1 - x0, high = y1 - y0;
        fill(to, x0, y0, x1, y1, cell.bg == face::none ? face::ink::page : cell.bg);
        const auto px = [this](double v) { return jmax(1, whole(v * w / 8)); };
        if (cell.line != 0)
        {
            const int y = whole(y0 + high / 2.0);
            fill(to, x0, y, x1, jmin(y1, y + px(1)), face::ink::rule);
        }
        if (cell.left != 0)
        {
            if (cell.left != U' ') stamp(to, mask(cell.left, cell.bold, false, i * w - w / 2 - x0, wide, high), x0, y0, cell.ink);
            if (cell.c != U' ') stamp(to, mask(cell.c, cell.bold, false, i * w + w / 2 - x0, wide, high), x0, y0, cell.ink);
        }
        else if (cell.c != U' ') stamp(to, mask(cell.c, cell.bold, true, (wide - w) / 2, wide, high), x0, y0, cell.ink);
        for (int q = 0; q < 8; ++q)
        {
            const auto& dot = cell.dots[(size_t) q];
            if (dot.radius == 0) continue;
            const double r = jmax(.6, w * dot.radius / 100), x = (2 * i + (q & 1) + .5) * w / 2, y = (4 * j + (q >> 1) + .5) * h / 4;
            const int px0 = (int) std::floor(x - r), px1 = (int) std::floor(x + r), py0 = (int) std::floor(y - r), py1 = (int) std::floor(y + r);
            const double a = (px1 - px0 + 1) / 2.0, b = (py1 - py0 + 1) / 2.0;
            for (int row = jmax(py0, y0); row <= jmin(py1, y1 - 1); ++row)
            {
                const int edge = jmin(row - py0, py1 - row);
                int inset = 0;
                if (px1 - px0 >= 2 && py1 - py0 >= 2)
                {
                    if (px1 - px0 <= 5) inset = edge == 0 ? (px1 - px0 == 5 && py1 - py0 >= 5 ? 2 : 1) : edge == 1 && px1 - px0 == 5 && py1 - py0 >= 5 ? 1 : 0;
                    else
                    {
                        const double v = (row + .5 - py0 - b) / b;
                        inset = whole(a * (1 - std::sqrt(jmax(0.0, 1 - v * v))));
                    }
                }
                fill(to, jmax(x0, px0 + inset), row, jmin(x1, px1 + 1 - inset), row + 1, dot.ink);
            }
        }
        const auto& e = cell.edge;
        if (e.sides == 0) return;
        const int gap = e.gap != 0 ? px(e.gap) : 0;
        const auto bar = [&](int from, int upTo, face::Ink c) {
            if ((e.sides & 1) != 0) fill(to, x0, y0 + from, x1, y0 + upTo, c);
            if ((e.sides & 2) != 0) fill(to, x1 - upTo, y0, x1 - from, y1, c);
            if ((e.sides & 4) != 0) fill(to, x0, y1 - upTo, x1, y1 - from, c);
            if ((e.sides & 8) != 0) fill(to, x0 + from, y0, x0 + upTo, y1, c);
        };
        if (e.line != face::none) bar(gap, gap + px(e.halves / 2.0), e.line);
        if (gap != 0) bar(0, gap, face::ink::page);
    }
    // The site lays the title over its panel: Inter Medium, 18.72 px at 100%, in a line one row (16 px) high on the header row. A
    // browser rounds the face's ascent and descent (18 and 5 px) and centres them in it, which puts the baseline 14 px down.
    void drawTitle()
    {
        static const auto medium = Typeface::createSystemTypefaceFor(BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
        const double em = face::titleSize * w / 8;
        GlyphArrangement title;
        title.addLineOfText(Font(FontOptions(medium).withPointHeight((float) em)), face::title, (float) (face::titleX * w), (float) mince::nearest(face::headerY * h + 14 * w / 8));
        Path p;
        title.createPath(p);
        Graphics g(raster);
        g.setColour(Colour(0xff000000u | face::ink::white)), g.fillPath(p);
    }
    static std::vector<Span> spans(int source, int target)
    {
        std::vector<Span> out;
        const double step = (double) source / target;
        for (int t = 0; t < target; ++t)
        {
            const double from = t * step, to = from + step;
            Span s { (int) std::floor(from + 1.0e-9), {} };
            int given = 0;
            for (int x = s.from; x < jmin(source, (int) std::ceil(to - 1.0e-9)); ++x)
            {
                const int sum = roundToInt(256 * (jmin(to, x + 1.0) - from) / step);
                s.share.push_back(sum - given), given = sum;
            }
            out.push_back(std::move(s));
        }
        return out;
    }
    void reduce()
    {
        const Image::BitmapData from(raster, Image::BitmapData::readOnly), to(small, Image::BitmapData::readWrite);
        const double sx = (double) small.getWidth() / face::columns, sy = (double) small.getHeight() / face::rows;
        for (const auto cell : changed)
            for (int y = (int) std::floor(cell.y * sy); y < jmin(small.getHeight(), (int) std::ceil((cell.y + 1) * sy)); ++y)
                for (int x = (int) std::floor(cell.x * sx); x < jmin(small.getWidth(), (int) std::ceil((cell.x + 1) * sx)); ++x)
                {
                    const auto &u = across[(size_t) x], &v = down[(size_t) y];
                    int r = 1 << 15, g = 1 << 15, b = 1 << 15;
                    for (size_t j = 0; j < v.share.size(); ++j)
                    {
                        const auto* p = line(from, v.from + (int) j) + u.from;
                        for (size_t i = 0; i < u.share.size(); ++i, ++p)
                        {
                            const int share = u.share[i] * v.share[j];
                            r += share * p->getRed(), g += share * p->getGreen(), b += share * p->getBlue();
                        }
                    }
                    line(to, y)[x].setARGB(255, (uint8) (r >> 16), (uint8) (g >> 16), (uint8) (b >> 16));
                }
    }
};

// What every control on the face tells the window: the pointer is on it, or the keyboard is.
struct Marks
{
    std::function<void(const String&, bool)> hover, ring;
};

// A button of the face: the face draws it, this only takes the click.
struct Hit final : Button
{
    const Marks& marks;
    Hit(const Marks& m, const String& id, const String& label) : Button(label), marks(m)
    {
        setComponentID(id), setTitle(label), setMouseCursor(MouseCursor::PointingHandCursor);
        setWantsKeyboardFocus(true), setMouseClickGrabsKeyboardFocus(false);
    }
    void paintButton(Graphics&, bool, bool) override {}
    void mouseEnter(const MouseEvent& e) override { marks.hover(getComponentID(), true), Button::mouseEnter(e); }
    void mouseExit(const MouseEvent& e) override { marks.hover(getComponentID(), false), Button::mouseExit(e); }
    void focusGained(FocusChangeType cause) override { Button::focusGained(cause), marks.ring(getComponentID(), cause == focusChangedByTabKey); }
    void focusLost(FocusChangeType cause) override { Button::focusLost(cause), marks.ring(getComponentID(), false); }
};

// A dial: 200 screen px of drag for the whole travel, up raises, shift is ten times finer; the arrow keys step, page up and down
// are a tenth, home and end the ends; delete, backspace or a double-click go back to where it starts.
struct Knob final : Component
{
    const Marks& marks;
    const bool sideways;
    std::function<double()> read;
    std::function<void(double)> write;
    std::function<void()> reset;
    std::function<void(int)> step;
    std::function<String()> text;
    std::function<void(bool)> onHold; // a drag, or one key, is one stroke

    Knob(const Marks& m, const String& id, const String& label, bool across = false) : marks(m), sideways(across)
    {
        setComponentID(id), setTitle(label);
        setMouseCursor(across ? MouseCursor::LeftRightResizeCursor : MouseCursor::UpDownResizeCursor), setWantsKeyboardFocus(true);
    }
    void mouseEnter(const MouseEvent&) override { marks.hover(getComponentID(), true); }
    void mouseExit(const MouseEvent&) override { marks.hover(getComponentID(), false); }
    void mouseDown(const MouseEvent& e) override
    {
        if (!e.mods.isLeftButtonDown() || e.mods.isPopupMenu()) return;
        held = true, from = read(), start = place(e), marks.ring(getComponentID(), false), onHold(true);
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (held) write(jlimit(0.0, 1.0, from + (place(e) - start) / 200 * (e.mods.isShiftDown() ? 0.1 : 1)));
    }
    void mouseUp(const MouseEvent&) override
    {
        if (std::exchange(held, false)) onHold(false);
    }
    void mouseDoubleClick(const MouseEvent& e) override
    {
        if (held) reset(), from = read(), start = place(e);
    }
    bool keyPressed(const KeyPress& k) override
    {
        const int code = k.getKeyCode();
        const bool up = code == KeyPress::upKey || code == KeyPress::rightKey, down = code == KeyPress::downKey || code == KeyPress::leftKey;
        const auto to = [this](double n) { write(jlimit(0.0, 1.0, n)); };
        if (!(up || down || code == KeyPress::pageUpKey || code == KeyPress::pageDownKey || code == KeyPress::homeKey || code == KeyPress::endKey || code == KeyPress::deleteKey || code == KeyPress::backspaceKey)) return false;
        onHold(true);
        if (up || down) step(up ? 1 : -1);
        else if (code == KeyPress::pageUpKey || code == KeyPress::pageDownKey) to(read() + (code == KeyPress::pageUpKey ? 0.1 : -0.1));
        else if (code == KeyPress::homeKey || code == KeyPress::endKey) to(code == KeyPress::homeKey ? 0 : 1);
        else reset();
        onHold(false), marks.ring(getComponentID(), true);
        return true;
    }
    void focusGained(FocusChangeType cause) override { marks.ring(getComponentID(), cause == focusChangedByTabKey); }
    void focusLost(FocusChangeType) override { marks.ring(getComponentID(), false); }
    std::unique_ptr<AccessibilityHandler> createAccessibilityHandler() override
    {
        struct Value final : AccessibilityValueInterface
        {
            Knob& knob;
            explicit Value(Knob& k) : knob(k) {}
            bool isReadOnly() const override { return false; }
            double getCurrentValue() const override { return 100 * knob.read(); }
            String getCurrentValueAsString() const override { return knob.text(); }
            void setValue(double v) override { knob.onHold(true), knob.write(jlimit(0.0, 1.0, v / 100)), knob.onHold(false); }
            void setValueAsString(const String& s) override { setValue(s.getDoubleValue()); }
            AccessibleValueRange getRange() const override { return { { 0, 100 }, 1 }; }
        };
        return std::make_unique<AccessibilityHandler>(*this, AccessibilityRole::slider, AccessibilityActions(), AccessibilityHandler::Interfaces { std::make_unique<Value>(*this) });
    }

private:
    bool held = false;
    double from = 0, start = 0;
    double place(const MouseEvent& e)
    {
        const auto at = localPointToGlobal(e.getEventRelativeTo(this).position);
        return static_cast<double>(sideways ? at.x : -at.y);
    }
};

// A lane's name: press it to have its knobs, and for as long as it is held its effect plays.
struct Name final : Component
{
    const Marks& marks;
    std::function<void()> onDown, onUp, onOpen;
    Name(const Marks& m, const String& id, const String& label) : marks(m)
    {
        setComponentID(id), setTitle(label + ": open its knobs, or hold to play"), setMouseCursor(MouseCursor::PointingHandCursor);
        setWantsKeyboardFocus(true), setMouseClickGrabsKeyboardFocus(false);
    }
    void mouseEnter(const MouseEvent&) override { marks.hover(getComponentID(), true); }
    void mouseExit(const MouseEvent&) override { marks.hover(getComponentID(), false); }
    void mouseDown(const MouseEvent& e) override
    {
        if (e.mods.isLeftButtonDown() && !e.mods.isPopupMenu()) onDown();
    }
    void mouseUp(const MouseEvent&) override { onUp(); }
    bool keyPressed(const KeyPress& k) override { return k.getKeyCode() == KeyPress::returnKey && (onOpen(), true); }
    void focusGained(FocusChangeType cause) override { marks.ring(getComponentID(), cause == focusChangedByTabKey); }
    void focusLost(FocusChangeType) override { marks.ring(getComponentID(), false); }
    std::unique_ptr<AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<AccessibilityHandler>(*this, AccessibilityRole::button, AccessibilityActions().addAction(AccessibilityActionType::press, [this] { onOpen(); }));
    }
};

// The steps: one component takes every press and asks what is under it.
struct Steps final : Component
{
    const Marks& marks;
    std::function<void(const MouseEvent&)> onDown, onDrag, onMove, onUp;
    std::function<void()> onLeave;
    std::function<bool(const KeyPress&)> onKey;
    explicit Steps(const Marks& m) : marks(m)
    {
        setComponentID("grid"), setTitle("Steps"), setWantsKeyboardFocus(true), setMouseCursor(MouseCursor::CrosshairCursor);
    }
    void mouseDown(const MouseEvent& e) override { onDown(e); }
    void mouseDrag(const MouseEvent& e) override { onDrag(e); }
    void mouseMove(const MouseEvent& e) override { onMove(e); }
    void mouseUp(const MouseEvent& e) override { onUp(e); }
    void mouseExit(const MouseEvent&) override { onLeave(); }
    bool keyPressed(const KeyPress& k) override { return onKey(k); }
    void focusGained(FocusChangeType cause) override { marks.ring("grid", cause == focusChangedByTabKey); }
    void focusLost(FocusChangeType) override { marks.ring("grid", false); }
    std::unique_ptr<AccessibilityHandler> createAccessibilityHandler() override { return std::make_unique<AccessibilityHandler>(*this, AccessibilityRole::group); }
};

// What stands on the face, in its design pixels. The keyboard's place is ringed as the site's is.
struct Layer final : Component
{
    Component::SafePointer<Component> ringed;
    void paintOverChildren(Graphics& g) override
    {
        if (ringed != nullptr) g.setColour(Colour(0xffff7f6a)), g.drawRect(ringed->getBounds().expanded(1), 1);
    }
};

class Editor final : public AudioProcessorEditor, private Timer, public mince::Probe
{
public:
    explicit Editor(MinceProcessor& p) : AudioProcessorEditor(p), proc(p), forecast(p.capture)
    {
        setOpaque(true);
        marks.hover = [this](const String& id, bool on) {
            auto& hot = s.hot[0];
            if (on) hot = id.toStdString();
            else if (hot == id.toStdString()) hot.clear();
            wanted = true;
        };
        marks.ring = [this](const String& id, bool on) {
            auto* const c = layer.findChildWithID(id);
            const bool was = c != nullptr && layer.ringed == c;
            if (on == was) return;
            layer.ringed = on ? c : nullptr, s.hot[1] = on ? id.toStdString() : std::string(), wanted = true, layer.repaint();
        };
        layer.setInterceptsMouseClicks(false, true), layer.setBounds(0, 0, W, H), addAndMakeVisible(layer);
        for (int l = 0; l < mince::numLanes; ++l) s.brush[static_cast<std::size_t>(l)] = mince::startsOf(l);
        s.since.fill(face::notHeld), s.stale.fill(1);
        s.patterns = proc.patterns(), s.seed = proc.seed(), revision = proc.revision(), s.playing = proc.value(MinceProcessor::PatternParam);
        build(), sync();
        if (list().count > 0) select(list().count - 1);

        setResizable(true, false);
        setResizeLimits(W * 5 / 8, H * 5 / 8, 2 * W, 2 * H);
        getConstrainer()->setFixedAspectRatio(static_cast<double>(W) / H);
        const int saved = proc.editorWidth, width = saved > 0 ? jlimit(W * 5 / 8, 2 * W, saved) : W;
        setSize(width, roundToInt(width * static_cast<double>(H) / W));
        sized = true;
        proc.frames.fetch(), follow(proc.clockMs()), foresee(), flags(), refresh();
        startTimerHz(60);
    }
    ~Editor() override { stopTimer(), quiet(); }

    void resized() override
    {
        layer.setTransform(AffineTransform::scale(static_cast<float>(getWidth()) / W, static_cast<float>(getHeight()) / H));
        if (sized) proc.editorWidth = getWidth();
    }
    void paint(Graphics& g) override
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor(), w = static_cast<float>(getWidth()), h = static_cast<float>(getHeight());
        const int wide = jmax(1, roundToInt(w * scale)), high = jmax(1, roundToInt(h * scale));
        g.setImageResamplingQuality(Graphics::lowResamplingQuality); // the picture has the display's own pixels
        g.drawImageTransformed(painter.draw(grid, wide, high), AffineTransform::scale(w / static_cast<float>(wide), h / static_cast<float>(high)));
        hummingbird.paint(g, face::makerRightX, face::headerY, 8.0, 16.0, static_cast<double>(w) / W, static_cast<double>(h) / H);
    }
    bool keyPressed(const KeyPress& k) override
    {
        if (!k.getModifiers().isCommandDown() || (k.getKeyCode() != 'Z' && k.getKeyCode() != 'z')) return false;
        k.getModifiers().isShiftDown() ? redo() : undo();
        return true;
    }
    void focusOfChildComponentChanged(FocusChangeType) override
    {
        if (!hasKeyboardFocus(true) && holding >= 0) letGo(holding); // the window went to the back under the finger; what is latched stays
    }

    const face::State& state() const override { return s; }
    const face::Grid& cells() const override { return posted; }
    bool settled() const override { return forecast.settled(); }

private:
    using Shot = MinceProcessor::Shot;
    static constexpr double heldLong = 150, again = 350; // ms before a hold is kept, between clicks
    static constexpr double farEnough = 4, sure = 10, notch = 20; // px before a press is a drag, and before a slanted one is; px to a notch

    // ================================ The state, and its way back ================================
    mince::Pattern& list() { return s.patterns[static_cast<std::size_t>(s.playing)]; }
    int total(const mince::Block& b) const { return b.len * mince::unitsInStep[s.rate]; }
    void send() { proc.write(s.patterns), heardIsOld(), dirty = true; }
    void heardIsOld() { s.stale.fill(1), foresee(), wanted = true; }
    Shot shot() const
    {
        Shot now;
        now.patterns = s.patterns, now.pattern = s.playing, now.rate = s.rate, now.swing = s.swing, now.mix = s.mix, now.on = s.on, now.preset = proc.preset;
        return now;
    }
    void flags() { s.canUndo = !proc.back.empty(), s.canRedo = !proc.forward.empty(), wanted = true; }
    void keep(const Shot& before) // one step of undo, if anything changed
    {
        if (std::exchange(dirty, false)) proc.touched();
        if (before == shot()) return;
        proc.back.push_back(before), proc.forward.clear();
        if (proc.back.size() > 64) proc.back.erase(proc.back.begin());
        flags();
    }
    template <class Fn> void edit(Fn&& fn)
    {
        const auto was = shot();
        fn(), keep(was);
    }
    void switchTo(int pattern) // seen at once; a block that began before this knows nothing of it
    {
        s.playing = pattern, s.queued = -1, s.sel = -1, drag = nullptr, s.turning = false, due.pattern = -1, switched = proc.clockMs();
    }
    void adopt(const Shot& to) // what the processor has just been given, all of it at once
    {
        s.patterns = to.patterns, revision = proc.revision(), dirty = true;
        switchTo(to.pattern), sync(), heardIsOld();
    }
    void travel(std::vector<Shot>& from, std::vector<Shot>& to)
    {
        if (from.empty()) return;
        to.push_back(shot());
        const auto then = from.back();
        from.pop_back(), proc.recall(then), adopt(then), flags();
        if (std::exchange(dirty, false)) proc.touched();
    }
    void undo() { travel(proc.back, proc.forward); }
    void redo() { travel(proc.forward, proc.back); }
    void load(int index)
    {
        const int n = proc.getNumPrograms();
        proc.setCurrentProgram((index + n) % n);
        adopt(MinceProcessor::shotOf(proc.preset));
        if (list().count > 0) select(list().count - 1);
    }
    void go(int pattern) // at the next bar line, or at once when nothing moves
    {
        proc.set(MinceProcessor::PatternParam, pattern);
        sync();
    }

    int over(int l, int step, int but = -1) const
    {
        const auto& p = s.blocks();
        for (int i = 0; i < p.count; ++i)
            if (i != but && p[i].l == l && step >= p[i].at && step < p[i].at + p[i].len) return i;
        return -1;
    }
    void select(int i)
    {
        s.sel = i, wanted = true;
        if (i < 0) return;
        const auto& b = list()[i];
        s.lane = b.l, brush() = b.v;
    }
    mince::Values& brush() { return s.brush[static_cast<std::size_t>(s.lane)]; }
    void change(int at, int len)
    {
        auto& b = list()[s.sel];
        if (b.at == at && b.len == len) return;
        b.at = static_cast<std::int8_t>(at), b.len = static_cast<std::int8_t>(len), send();
    }

    // ================================ The knobs: of the clip that is outlined, or of all the lane's ================================
    const mince::Block* chosen() const { return s.sel >= 0 && s.sel < s.blocks().count ? &s.blocks()[s.sel] : nullptr; }
    const mince::Values& value() const { return chosen() != nullptr ? chosen()->v : s.brush[static_cast<std::size_t>(s.lane)]; }
    const mince::Knob* knobAt(int place) const
    {
        const int k = face::placeOf(s.lane, place);
        return k < 0 ? nullptr : &mince::lanes()[static_cast<std::size_t>(s.lane)].knobs[static_cast<std::size_t>(k)];
    }
    void turn(int place, int to)
    {
        const auto* const knob = knobAt(place);
        if (knob == nullptr) return;
        const int l = s.lane, k = face::placeOf(l, place);
        const auto* const b = chosen();
        to = jmax(b != nullptr && k == 0 && l == mince::Repeat ? mince::fit(l, 0, total(*b)) : knob->min, jmin(knob->max, to)); // no dead travel: a size the clip has no room for is not on its dial
        const auto n = static_cast<std::size_t>(k);
        if (b != nullptr && value()[n] == to) return;
        const auto v = static_cast<std::int8_t>(to);
        brush() = value(), brush()[n] = v;
        bool any = false;
        for (int i = 0; i < list().count; ++i)
            if (b != nullptr ? i == s.sel : list()[i].l == l) any = any || list()[i].v[n] != v, list()[i].v[n] = v;
        if (any) send();
        if ((s.holds >> l & 1) != 0) press(l);
        wanted = true;
    }

    static double each(int l) // px: a hundred values take what a dial takes
    {
        const auto& k = mince::lanes()[static_cast<std::size_t>(l)].knobs[static_cast<std::size_t>(mince::mainKnob[l])];
        return k.max - k.min > 10 ? 2 : notch;
    }
    void lift(mince::Block b, int by) // the clip that is outlined, `by` notches up from what it was, b
    {
        int room = b.len;
        while (b.at + room < mince::steps && over(b.l, b.at + room, s.sel) < 0) ++room;
        const auto to = mince::turned(b, s.rate, room, by);
        auto& now = list()[s.sel];
        if (now == to) return;
        now = to, s.brush[static_cast<std::size_t>(b.l)] = to.v, send();
        if ((s.holds >> b.l & 1) != 0) press(b.l);
    }

    // ================================ Playing a lane by hand ================================
    void press(int l) { proc.holds[static_cast<std::size_t>(l)] = mince::packed(&s.brush[static_cast<std::size_t>(l)]); }
    void hold(int l)
    {
        pressed[static_cast<std::size_t>(l)] = proc.clockMs(), s.holds |= 1u << l, s.since[static_cast<std::size_t>(l)] = face::notHeld, press(l), wanted = true;
    }
    void letGo(int l)
    {
        if ((s.holds >> l & 1) == 0) return;
        const auto n = static_cast<std::size_t>(l);
        lasted[n] = proc.clockMs() - pressed[n], s.holds &= ~(1u << l), s.since[n] = face::notHeld, proc.holds[n] = 0;
        if (holding == l) holding = -1;
        foresee(), wanted = true;
    }
    void quiet()
    {
        for (int l = 0; l < mince::numLanes; ++l) letGo(l);
    }
    // What was held, from the step the engine placed it on to the one it was let go on: kept as a clip, on whole steps.
    void take(const mince::Take& t)
    {
        using namespace mince;
        if (!s.rec || t.to <= t.from || lasted[static_cast<std::size_t>(t.lane)] < heldLong) return; // a click opens the lane, it is not a take
        const auto was = shot();
        const int l = t.lane;
        auto from = static_cast<std::int64_t>(std::floor(t.from + 1e-6));
        const auto to = jmax(from + 1, static_cast<std::int64_t>(nearest(t.to)));
        if (to - from > steps) from = to - steps;
        const auto lay = [&](int at, int end) {
            Pattern p;
            for (auto b : list()) // what it covers gives way, what sticks out stays
            {
                if (b.l != l || b.at >= end || b.at + b.len <= at) { p.push(b); continue; }
                const int first = b.at, last = b.at + b.len;
                if (first < at) b.len = static_cast<std::int8_t>(at - first), p.push(b);
                if (last > end) b.at = static_cast<std::int8_t>(end), b.len = static_cast<std::int8_t>(last - end), p.push(b);
            }
            Block b;
            b.l = static_cast<std::int8_t>(l), b.at = static_cast<std::int8_t>(at), b.len = static_cast<std::int8_t>(end - at), b.v = t.v;
            if (l == Reverse && b.v[0] == 0) b.v[0] = 1; // held, it ran in quarters
            if (l == Stop) b.v[0] = static_cast<std::int8_t>(jlimit(0, 3, whole(64.0 / total(b)) - 1)); // and took a beat to stop
            p.push(b), list() = p;
        };
        const int a = static_cast<int>(((from % steps) + steps) % steps), len = static_cast<int>(to - from);
        if (a + len <= steps) lay(a, a + len);
        else lay(a, steps), lay(0, a + len - steps);
        send(), select(list().count - 1), keep(was);
    }

    // ================================ The controls ================================
    void place(Component& c, face::Spot r) { c.setBounds(8 * r.x, 16 * r.y, 8 * r.w, 16 * r.h), layer.addAndMakeVisible(c); }
    Hit& button(const String& id, const String& label, face::Spot at, std::function<void()> fn)
    {
        auto& b = *buttons.emplace_back(std::make_unique<Hit>(marks, id, label));
        b.onClick = std::move(fn), place(b, at);
        return b;
    }
    Knob& dial(const String& id, const String& label, face::Spot at, bool sideways = false)
    {
        auto& k = *knobs.emplace_back(std::make_unique<Knob>(marks, id, label, sideways));
        k.onHold = [this](bool on) {
            if (on && !stroke) stroke = std::make_unique<Shot>(shot());
            if (!on && stroke) keep(*stroke), stroke = nullptr;
        };
        place(k, at);
        return k;
    }
    // A dial that is a parameter: the host sees one gesture from press to release.
    void parameterDial(const String& id, const String& label, face::Spot at, int p, int low, int high, int start, const String& unit, bool sideways)
    {
        auto& k = dial(id, label, at, sideways);
        auto* const param = proc.apvts.getParameter(MinceProcessor::ids[static_cast<std::size_t>(p)]);
        const auto put = [this, param, p, low, high](int v) {
            v = jlimit(low, high, v);
            if (v == proc.value(p)) return;
            if (stroke != nullptr && gesture == nullptr) gesture = param, param->beginChangeGesture();
            param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(v))), sync();
        };
        k.read = [this, p, low, high] { return static_cast<double>(proc.value(p) - low) / (high - low); };
        k.write = [put, low, high](double n) { put(whole(low + n * (high - low))); };
        k.step = [this, put, p](int d) { put(proc.value(p) + d); };
        k.reset = [put, start] { put(start); };
        k.text = [this, p, unit] { return String(proc.value(p)) + unit; };
        k.onHold = [this, then = k.onHold](bool on) {
            if (!on && gesture != nullptr) std::exchange(gesture, nullptr)->endChangeGesture();
            then(on);
        };
    }
    void build()
    {
        using namespace mince;
        const auto stepPreset = [this](int d) { edit([&] { load(proc.preset + d); }); };
        button("prev", "Previous preset", { 51, 1, 3, 1 }, [stepPreset] { stepPreset(-1); }), button("next", "Next preset", { 78, 1, 3, 1 }, [stepPreset] { stepPreset(1); });
        presetMenu.font = mono, layer.addChildComponent(presetMenu);
        presetMenu.onChoose = [this](int index) { edit([&] { load(index); }); };
        button("preset", "Preset", { 54, 1, 24, 1 }, [this] {
            if (presetMenu.isVisible()) return presetMenu.close();
            std::vector<PresetMenu::Group> groups;
            for (int i = 0; i < proc.getNumPrograms(); ++i)
            {
                const auto& p = presets()[static_cast<std::size_t>(i)];
                auto at = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.name == p.group; });
                if (at == groups.end()) at = groups.insert(groups.end(), { p.group, {} });
                at->items.push_back({ p.name, i });
            }
            presetMenu.open(std::move(groups), proc.preset, { 42, 2, 48, 34 });
        });
        for (int l = 0; l < numLanes; ++l)
        {
            const String n(l), id = lanes()[static_cast<std::size_t>(l)].id;
            auto& name = *names.emplace_back(std::make_unique<Name>(marks, "lane" + n, id));
            place(name, { 3, face::Y + face::tall * l, 13, 2 });
            name.onOpen = [this, l] { s.lane = l, s.sel = -1, wanted = true; };
            name.onDown = [this, l, open = name.onOpen] {
                open();
                if (!running) return;
                if (s.latch && (s.holds >> l & 1) != 0) return letGo(l);
                hold(l);
                if (!s.latch) holding = l;
            };
            name.onUp = [this, l] { if (holding == l) letGo(l); };
            button("on" + n, id + " on", { 3, face::Y + face::tall * l + 2, 3, 1 }, [this, l] { edit([&] { proc.set(MinceProcessor::FirstLane + l, static_cast<int>(~s.on >> l & 1)), sync(); }); });
        }
        place(stepsArea, { face::X, face::Y, steps * face::P, face::tall * numLanes }), gestures();
        for (int i = 0; i < numKnobs; ++i)
        {
            auto& k = dial("knob" + String(i), "Knob", face::knobAt(i));
            const auto at = [this, i] { return static_cast<int>(value()[static_cast<std::size_t>(face::placeOf(s.lane, i))]); };
            k.read = [this, i, at] { const auto* n = knobAt(i); return n == nullptr ? 0.0 : static_cast<double>(at() - n->min) / (n->max - n->min); };
            k.write = [this, i](double v) { if (const auto* n = knobAt(i)) turn(i, whole(n->min + v * (n->max - n->min))); };
            k.reset = [this, i] { if (const auto* n = knobAt(i)) turn(i, n->start); };
            k.step = [this, i, at](int d) { if (knobAt(i) != nullptr) turn(i, at() + d); };
            k.text = [this, i] { return knobAt(i) == nullptr ? String() : String(face::reading(s.lane, face::placeOf(s.lane, i), value(), chosen() != nullptr ? total(*chosen()) : 0)); };
        }
        parameterDial("mix", "Mix", face::mixSpot, MinceProcessor::Mix, 0, 100, 100, "%", false);
        parameterDial("swing", "Swing", face::swingSpot, MinceProcessor::Swing, 50, 75, 50, {}, false);
        for (int i = 0; i < numPatterns; ++i)
            button("pad" + String(i), "Pattern " + String::charToString(static_cast<juce_wchar>('a' + i)), face::padAt(i), [this, i] {
                edit([&] {
                    if (s.patterns[static_cast<std::size_t>(i)].count == 0 && list().count > 0) s.patterns[static_cast<std::size_t>(i)] = list(), send(); // an empty one starts as a copy
                    go(i);
                });
            });
        const auto rate = [this](int d) { edit([&] { proc.set(MinceProcessor::Rate, jlimit(0, 2, s.rate + d)), sync(); }); };
        const auto& t = face::stepSpot;
        button("rate-", "Longer steps", { t.x - 1, t.y, 3, 1 }, [rate] { rate(-1); }), button("rate+", "Shorter steps", { t.x + t.w - 2, t.y, 3, 1 }, [rate] { rate(1); });
        button("roll", "Roll a new pattern", { face::words, face::deck, 5, 1 }, [this] {
            edit([&] {
                const auto rolled = roll(s.on, [this] { return random.nextDouble(); });
                Pattern p;
                for (const auto& b : list())
                    if ((s.on >> b.l & 1) == 0) p.push(b); // a lane that is off is left alone
                const int first = p.count;
                for (const auto& b : rolled) p.push(b);
                list() = p, send(), select(rolled.count > 0 ? first : -1);
            });
        });
        button("clear", "Clear the pattern", { face::more, face::deck, 5, 1 }, [this] { edit([&] { if (list().count > 0) list().count = 0, s.sel = -1, send(); }); });
        button("undo", "Undo", { face::words, face::deck + 2, 5, 1 }, [this] { undo(); }), button("redo", "Redo", { face::more, face::deck + 2, 5, 1 }, [this] { redo(); });
        button("rec", "Record what is held", { face::words, face::deck + 4, 6, 1 }, [this] { s.rec = !s.rec, wanted = true; });
        button("latch", "Latch held lanes", { face::words, face::deck + 6, 8, 1 }, [this] {
            s.latch = !s.latch, wanted = true;
            if (!s.latch) quiet();
        });
    }

    // ================================ Painting ================================
    enum class Part { Empty, From, To, Body };
    struct Found
    {
        Part part = Part::Empty;
        int l = 0, step = 0, i = -1;
    };
    juce::Point<double> onScreen(const MouseEvent& e) const { return e.position.toDouble() * getWidth() / W; } // in px as they are seen
    static double across(const MouseEvent& e) { return static_cast<double>(e.position.x) / 8; } // in cells
    Found find(const MouseEvent& e) const
    {
        Found f;
        const double x = across(e);
        f.l = jlimit(0, mince::numLanes - 1, static_cast<int>(std::floor(e.position.y / (16.0f * face::tall)))), f.step = jlimit(0, mince::steps - 1, static_cast<int>(std::floor(x / face::P))), f.i = over(f.l, f.step);
        if (f.i < 0) return f;
        const auto& b = s.blocks()[f.i];
        f.part = x - b.at * face::P < 1.6 ? Part::From : (b.at + b.len) * face::P - x < 1.6 ? Part::To : Part::Body;
        return f;
    }
    void look(const Found& f) { stepsArea.setMouseCursor(f.part == Part::Empty ? MouseCursor::CrosshairCursor : f.part == Part::Body ? MouseCursor::UpDownLeftRightResizeCursor : MouseCursor::LeftRightResizeCursor); }
    struct Drag
    {
        Found h;
        Shot was;
        mince::Block orig;
        juce::Point<double> from, last; // on the screen
        double up = 0;
        enum { Unsure, Along, Up } way = Unsure;
    };
    struct Click
    {
        double t = -1.0e9;
        mince::Block block;
        mince::Values brush {};
    };
    void gestures()
    {
        using namespace mince;
        stepsArea.onDown = [this](const MouseEvent& e) {
            if (!e.mods.isLeftButtonDown() || e.mods.isPopupMenu()) return;
            const auto h = find(e);
            const auto was = shot();
            s.ghosted = false, wanted = true, marks.ring("grid", false);
            if (h.part == Part::Empty) // one step now, more as it is dragged
            {
                Block b;
                b.l = static_cast<std::int8_t>(h.l), b.at = static_cast<std::int8_t>(h.step), b.v = s.brush[static_cast<std::size_t>(h.l)];
                list().push(b), send(), select(list().count - 1), click = {};
            }
            else
            {
                const auto b = list()[h.i];
                const double t = proc.clockMs();
                const bool same = click.block == b;
                if (same && t - click.t < again) // twice, on a clip that was already there
                {
                    s.brush[static_cast<std::size_t>(b.l)] = click.brush, list().remove(h.i), s.sel = -1, send(), keep(was), drag = nullptr, click = {};
                    return;
                }
                click = { t, b, same ? click.brush : s.brush[static_cast<std::size_t>(b.l)] }, select(h.i);
            }
            drag = std::make_unique<Drag>(Drag { h, was, list()[s.sel], onScreen(e), onScreen(e) });
        };
        stepsArea.onMove = [this](const MouseEvent& e) {
            if (drag) return;
            const auto h = find(e);
            look(h);
            const auto was = s.ghost;
            const bool shown = s.ghosted;
            s.ghosted = h.part == Part::Empty;
            if (s.ghosted) s.ghost = {}, s.ghost.l = static_cast<std::int8_t>(h.l), s.ghost.at = static_cast<std::int8_t>(h.step), s.ghost.v = s.brush[static_cast<std::size_t>(h.l)]; // the clip a click would paint
            wanted = wanted || shown != s.ghosted || was != s.ghost;
        };
        stepsArea.onDrag = [this](const MouseEvent& e) {
            if (!drag) return;
            if (s.sel < 0 || s.sel >= list().count || list()[s.sel].l != drag->h.l) return s.turning = false, drag.reset(); // the host changed it under the pointer
            const auto& h = drag->h;
            const auto& o = drag->orig;
            const auto at = onScreen(e), gone = at - drag->from;
            if (drag->way == Drag::Unsure) // the way it sets off is the way it goes on, until it is let go
            {
                const double a = std::abs(gone.x), b = std::abs(gone.y), most = jmax(a, b);
                if (most < farEnough || (most < sure && most < 1.5 * jmin(a, b))) return;
                drag->way = b > a ? Drag::Up : Drag::Along, click = {};
                if (b > a) s.turning = wanted = true, stepsArea.setMouseCursor(MouseCursor::UpDownResizeCursor);
            }
            if (drag->way == Drag::Up)
            {
                drag->up += (drag->last.y - at.y) * (e.mods.isShiftDown() ? 0.1 : 1), drag->last = at;
                return lift(o, whole(drag->up / each(o.l)));
            }
            const int i = s.sel, by = whole(gone.x * W / getWidth() / (8.0 * face::P));
            if (h.part == Part::Empty)
            {
                const int to = jlimit(0, steps - 1, static_cast<int>(std::floor(across(e) / face::P))), dir = to < h.step ? -1 : 1;
                int end = h.step;
                while (end != to && over(h.l, end + dir, i) < 0) end += dir; // up to the next clip, never through it
                change(jmin(h.step, end), std::abs(end - h.step) + 1);
                return;
            }
            int a = o.at, z = o.at + o.len;
            if (h.part == Part::Body) a = jlimit(0, steps - o.len, a + by), z = a + o.len;
            else if (h.part == Part::From) a = jlimit(0, z - 1, a + by);
            else z = jlimit(a + 1, steps, z + by);
            if (isFree(list(), o.l, a, z - a, i)) change(a, z - a);
        };
        stepsArea.onUp = [this](const MouseEvent& e) {
            if (!drag) return;
            const auto was = std::move(drag);
            s.turning = false, keep(was->was), look(find(e)), wanted = true;
        };
        stepsArea.onLeave = [this] {
            if (!drag && s.ghosted) s.ghosted = false, wanted = true;
        };
        stepsArea.onKey = [this](const KeyPress& k) {
            const int code = k.getKeyCode(), up = code == KeyPress::downKey ? -1 : code == KeyPress::upKey ? 1 : 0, d = code == KeyPress::leftKey ? -1 : code == KeyPress::rightKey ? 1 : 0;
            const auto* const b = chosen();
            if (b == nullptr) return false;
            const auto was = shot();
            if (code == KeyPress::deleteKey || code == KeyPress::backspaceKey) list().remove(s.sel), s.sel = -1, send();
            else if (up != 0) lift(*b, up);
            else if (d == 0) return false;
            else if (isFree(list(), b->l, b->at + d, b->len, s.sel)) change(b->at + d, b->len);
            keep(was);
            return true;
        };
    }

    // ================================ What is coming, drawn by the engine itself on another thread ================================
    void foresee()
    {
        mince::Forecast::Question q;
        q.blocks = s.blocks(), q.rate = s.rate, q.swing = s.swing, q.mix = s.mix, q.on = s.on, q.seed = s.seed, q.bar = s.bar, q.loop = s.loop, q.bpm = proc.frames.front().bpm, q.live = running;
        if (!running)
            for (int i = 0; i < q.blocks.count; ++i) q.blocks[i].v[static_cast<std::size_t>(mince::knobsOf[q.blocks[i].l] - 1)] = 100; // stopped: every chance comes off
        forecast.ask(q);
    }

    // ================================ The picture ================================
    // The parameters as they are now, whoever moved them, and a project or a program that the host has put in place.
    void sync()
    {
        const int rate = proc.value(MinceProcessor::Rate), swing = proc.value(MinceProcessor::Swing), mix = proc.value(MinceProcessor::Mix), pattern = proc.value(MinceProcessor::PatternParam);
        const unsigned on = proc.lanesOn();
        if (rate != s.rate || swing != s.swing || mix != s.mix || on != s.on) s.rate = rate, s.swing = swing, s.mix = mix, s.on = on, heardIsOld();
        if (revision != proc.revision())
            revision = proc.revision(), s.patterns = proc.patterns(), s.seed = proc.seed(), stroke = nullptr, switchTo(pattern), heardIsOld();
        if (!running && s.playing != pattern) switchTo(pattern), heardIsOld();
        if (const int queued = pattern == s.playing ? -1 : pattern; queued != s.queued) s.queued = queued, wanted = true;
        if (const auto& name = mince::presets()[static_cast<std::size_t>(proc.preset.load())].name; s.preset != name) s.preset = name, wanted = true;
    }
    void follow(double t)
    {
        const auto& f = proc.frames.front();
        const bool now = f.active && t - f.ms < jmax(250.0, 3 * f.block);
        if (now != running)
        {
            running = now, s.bar = s.loop = 0, due.pattern = -1, s.stale.fill(1), wanted = true;
            if (now) s.heard.fill(0), s.now = 0;
            else quiet(), s.now = -1, sync();
            foresee();
        }
        for (std::size_t c = 0; c < mince::wide; ++c)
            if (proc.columns.fresh[c].exchange(false, std::memory_order_acquire) && running)
            {
                for (std::size_t k = 0; k < mince::numStages; ++k) s.heard[k * mince::wide + c] = proc.columns.pic[k * mince::wide + c].load(std::memory_order_relaxed);
                s.stale[c] = 0;
            }
        if (!running) return;
        wanted = true;
        const auto barOf = [this](double q) { return static_cast<std::int64_t>(std::floor(mince::toSteps(q, s.rate, s.swing) / mince::steps)); };
        const double q = f.ppq + jlimit(0.0, 0.3, (t - f.ms) / 1000) * f.bpm / 60, u = mince::toSteps(q, s.rate, s.swing); // the frame was true at f.ms
        const auto bar = barOf(q);
        const double first = static_cast<double>(bar) * mince::steps;
        s.now = u / mince::steps - static_cast<double>(bar);
        for (std::size_t l = 0; l < s.since.size(); ++l)
            s.since[l] = f.held[l] >= mince::nowhere || (s.holds >> l & 1) == 0 ? face::notHeld : jlimit(0.0, static_cast<double>(mince::steps), f.held[l] - first);
        if (due.pattern < 0 && f.pattern != s.playing && f.ms > switched) due = { f.pattern, barOf(f.end) };
        if (due.pattern >= 0 && bar >= due.bar) switchTo(due.pattern), s.stale.fill(1), sync(), s.bar = bar - 1;
        if (bar != s.bar || f.loop != s.loop || std::abs(f.bpm - bpm) > 0.01) s.bar = bar, s.loop = f.loop, bpm = f.bpm, foresee();
    }
    void timerCallback() override { tick(); }
    void tick() override
    {
        proc.frames.fetch(), sync(), follow(proc.clockMs());
        for (mince::Take t; proc.takes.pop(t);) take(t);
        if (forecast.answer(s.guess, s.gain)) wanted = true;
        if (wanted) refresh();
    }
    void refresh()
    {
        wanted = false;
        for (int i = 0; i < mince::numKnobs; ++i)
        {
            const auto* const n = knobAt(i);
            auto& k = *knobs[static_cast<std::size_t>(i)];
            k.setVisible(n != nullptr);
            if (n != nullptr) k.setTitle(String(mince::lanes()[static_cast<std::size_t>(s.lane)].id) + " " + n->label);
        }
        grid.clear(), face::draw(grid, s);
        const float sx = static_cast<float>(getWidth()) / face::columns, sy = static_cast<float>(getHeight()) / face::rows;
        for (int y = 0; y < face::rows; ++y)
        {
            int from = face::columns, to = -1;
            for (int x = 0; x < face::columns; ++x)
                if (grid.at(x, y) != posted.at(x, y)) from = jmin(from, x), to = x;
            if (to >= 0) repaint(Rectangle<float>(static_cast<float>(from) * sx, static_cast<float>(y) * sy, static_cast<float>(to - from + 1) * sx, sy).getSmallestIntegerContainer());
        }
        posted = grid;
    }

    MinceProcessor& proc;
    face::State s;
    mince::Forecast forecast;
    Marks marks;
    Layer layer;
    std::vector<std::unique_ptr<Hit>> buttons;
    std::vector<std::unique_ptr<Knob>> knobs;
    std::vector<std::unique_ptr<Name>> names;
    Steps stepsArea { marks };
    PresetMenu presetMenu;
    face::Grid grid, posted;
    Painter painter;
    maxout::HummingbirdLogo hummingbird;
    Random random { Time::getHighResolutionTicks() };
    std::unique_ptr<Shot> stroke; // as it was when a dial was taken
    RangedAudioParameter* gesture = nullptr;
    std::unique_ptr<Drag> drag;
    Click click;
    std::array<double, mince::numLanes> pressed {}, lasted {};
    struct
    {
        int pattern = -1; // the one the engine has gone over to
        std::int64_t bar = 0; // and the bar in which that is seen
    } due;
    double bpm = 0, switched = -1.0e9;
    int holding = -1, revision = 0;
    bool running = false, wanted = true, dirty = false, sized = false;
};
} // namespace

AudioProcessorEditor* MinceProcessor::createEditor() { return new Editor(*this); }

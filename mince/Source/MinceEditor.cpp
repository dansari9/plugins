// mince's window: the site's face, letter for letter, and the site's gestures (public/js/mince-panel.js). Face.h lays the sheet out,
// Painter turns it into pixels as the site's canvas does, Editor is the panel.
//   the steps: click or drag an empty stretch to paint, drag a block sideways to move it or by either end to resize it, click it
//   twice to remove it. Dragged up or down, from the very press that paints it, a block turns what is written on it: a time
//   wherever there is one. The knobs turn the block that is outlined; after a click on a lane's name they turn the whole lane.
//   a lane's name plays its effect for as long as it is held; the dot beside it switches the lane on and off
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

// What of a sheet's lines looks different from another's: from where to where, in design px.
using Lines = std::array<Range<double>, face::fineRows>;
face::Letter small(const face::Sheet& s, int i, int j) // the centre of a line is the centre of its letters
{
    const auto n = (size_t) (j * face::fineColumns + i);
    return { i * face::fineW, (j + 0.5) * face::fineH - face::fineW, s.code[n], s.ink[n], false, face::fineW };
}
Rectangle<double> boxOf(const face::Letter& t) // all that a letter can cover, and a little more
{
    const double w = 0.65 * t.size + 1.5, h = 1.125 * t.size + 1.5;
    return { t.x + t.size / 2 - w, t.y + t.size - h, 2 * w, 2 * h };
}
Rectangle<double> boxOf(const face::Dial& d) { return { 8.0 * d.xc - 56, 4.0 * d.cy - 56, 112, 112 }; }
bool same(const face::Letter& a, const face::Letter& b) { return a.c == b.c && a.ink == b.ink && a.bold == b.bold && exactlyEqual(a.x, b.x) && exactlyEqual(a.y, b.y) && exactlyEqual(a.size, b.size); }
bool same(const face::Dial& a, const face::Dial& b) { return a.id == b.id && a.xc == b.xc && a.cy == b.cy && a.centred == b.centred && exactlyEqual(a.norm, b.norm); }
Lines changes(const face::Sheet& was, const face::Sheet& now)
{
    Lines out;
    const auto mark = [&](const Rectangle<double>& r) {
        for (int j = jmax(0, (int) std::floor(r.getY() / face::fineH)); j < jmin(face::fineRows, (int) std::ceil(r.getBottom() / face::fineH)); ++j)
        {
            auto& range = out[(size_t) j];
            const Range<double> here(r.getX(), r.getRight());
            range = range.isEmpty() ? here : range.getUnionWith(here);
        }
    };
    for (int j = 0; j < face::fineRows; ++j)
        for (int i = 0; i < face::fineColumns; ++i)
            if (const auto n = (size_t) (j * face::fineColumns + i); was.code[n] != now.code[n] || (now.code[n] != ' ' && was.ink[n] != now.ink[n])) mark(boxOf(small(now, i, j)));
    const auto compare = [&](const auto& a, const auto& b) { // alike from the front and from the back: what is between is new
        size_t first = 0, last = 0;
        const size_t most = jmin(a.size(), b.size());
        while (first < most && same(a[first], b[first])) ++first;
        while (last < most - first && same(a[a.size() - 1 - last], b[b.size() - 1 - last])) ++last;
        for (const auto* const list : { &a, &b })
            for (size_t n = first; n < list->size() - last; ++n) mark(boxOf((*list)[n]));
    };
    compare(was.words, now.words), compare(was.dials, now.dials);
    return out;
}

// The site's SheetPainter: every letter is set once in its size, as a mask, and stamped on whole pixels in its ink; a dial is kept
// until it turns. Drawn at the display's own pixels, never coarser than two per design pixel, then averaged down for a display
// that has fewer. Only the stretches of the lines that changed are drawn again.
class Painter
{
public:
    const Image& draw(const face::Sheet& sheet, int wide, int high)
    {
        const bool fine = wide >= 2 * W;
        const int rw = fine ? wide : 2 * W, rh = fine ? high : 2 * H;
        const bool fresh = raster.getWidth() != rw || raster.getHeight() != rh, all = fresh || (!fine && (reduced.getWidth() != wide || reduced.getHeight() != high));
        if (fresh) raster = Image(Image::ARGB, rw, rh, false, SoftwareImageType()), k = (double) rw / W, masks.clear(), dials.clear(), setTitle();
        Lines lines;
        if (all) lines.fill({ 0.0, (double) W });
        else lines = changes(shown, sheet);
        {
            const Image::BitmapData to(raster, Image::BitmapData::readWrite);
            for (int j = 0; j < face::fineRows; ++j)
                if (!lines[(size_t) j].isEmpty()) drawLine(to, sheet, j, lines[(size_t) j]);
        }
        shown = sheet;
        if (fine) return raster;
        if (all) reduced = Image(Image::ARGB, wide, high, false, SoftwareImageType()), across = spans(rw, wide), down = spans(rh, high);
        reduce(lines);
        return reduced;
    }

private:
    struct Mask // how much of each pixel a letter covers
    {
        int wide = 0, high = 0;
        std::vector<uint8> a;
    };
    struct Kept
    {
        face::Dial dial;
        Image image;
    };
    struct Span // the source pixels under one target pixel, their shares adding up to 256
    {
        int from;
        std::vector<int> share;
    };
    std::map<std::tuple<char, bool, int>, Mask> masks;
    std::map<std::string, Kept> dials;
    Mask title;
    face::Sheet shown;
    std::vector<Span> across, down;
    Image raster, reduced;
    double k = 0; // pixels to a design px

    static PixelARGB* line(const Image::BitmapData& to, int y) { return reinterpret_cast<PixelARGB*>(to.getLinePointer(y)); }
    template <class Draw> static Mask cut(int wide, int high, Draw&& path)
    {
        Image image(Image::SingleChannel, wide, high, true, SoftwareImageType());
        {
            Graphics g(image);
            g.setColour(Colours::white), g.fillPath(path());
        }
        const Image::BitmapData from(image, Image::BitmapData::readOnly);
        Mask m { wide, high, {} };
        for (int y = 0; y < high; ++y) m.a.insert(m.a.end(), from.getLinePointer(y), from.getLinePointer(y) + wide);
        return m;
    }
    const Mask& mask(const face::Letter& t)
    {
        auto& m = masks[{ t.c, t.bold, roundToInt(64 * t.size) }];
        if (m.a.empty())
        {
            const double px = t.size / 0.6 * k;
            const int wide = (int) std::ceil(t.size * k * 1.3) + 2, high = (int) std::ceil(px * 1.35) + 2;
            m = cut(wide, high, [&] {
                GlyphArrangement glyph;
                glyph.addLineOfText(mono((float) px, t.bold), String::charToString((juce_wchar) t.c), (float) ((wide - t.size * k) / 2), (float) whole(high / 2.0 + 0.355 * px)); // a browser puts a baseline on a whole pixel
                Path p;
                return glyph.createPath(p), p;
            });
        }
        return m;
    }
    static void stamp(const Image::BitmapData& to, const Rectangle<int>& clip, const Mask& m, int x0, int y0, face::Ink c)
    {
        const auto mix = [](int from, int into, int a) { return (uint8) ((into * a + from * (255 - a) + 127) / 255); };
        const int left = jmax(clip.getX(), x0), right = jmin(clip.getRight(), x0 + m.wide);
        for (int y = jmax(clip.getY(), y0); y < jmin(clip.getBottom(), y0 + m.high); ++y)
        {
            const auto* a = m.a.data() + (y - y0) * m.wide - x0;
            auto* const p = line(to, y);
            for (int x = left; x < right; ++x)
                if (a[x] > 0) p[x].setARGB(255, mix(p[x].getRed(), c >> 16 & 255, a[x]), mix(p[x].getGreen(), c >> 8 & 255, a[x]), mix(p[x].getBlue(), c & 255, a[x]));
        }
    }
    void stamp(const Image::BitmapData& to, const Rectangle<int>& clip, const face::Letter& t)
    {
        const auto& m = mask(t);
        stamp(to, clip, m, whole(t.x * k + (t.size * k - m.wide) / 2), whole(t.y * k + (2 * t.size * k - m.high) / 2), t.ink);
    }
    const Image& turned(const face::Dial& d, int x0, int y0)
    {
        auto& kept = dials[d.id];
        if (kept.image.isValid() && same(kept.dial, d)) return kept.image;
        const int size = (int) std::ceil(112 * k);
        kept = { d, Image(Image::ARGB, size, size, true, SoftwareImageType()) };
        Graphics g(kept.image);
        face::Ink ink = 0;
        Path dots; // those of one ink that come one after another
        const auto fill = [&] { g.setColour(Colour(0xff000000u | ink)), g.fillPath(dots), dots.clear(); };
        face::bigKnob([&](int dx, int dy, face::Ink c, int radius) {
            if (c != ink) fill(), ink = c;
            const double r = 1.08 * jmax(0.6, 8 * k * radius / 100), x = (dx + 0.5) * 4 * k - x0, y = (dy + 0.5) * 4 * k - y0;
            dots.addEllipse((float) (x - r), (float) (y - r), (float) (2 * r), (float) (2 * r));
        }, d, face::accent);
        fill();
        return kept.image;
    }
    void drawDial(const Image::BitmapData& to, const Rectangle<int>& clip, const face::Dial& d)
    {
        const int x0 = whole((8 * d.xc - 56) * k), y0 = whole((4 * d.cy - 56) * k);
        const auto& image = turned(d, x0, y0);
        const Image::BitmapData from(image, Image::BitmapData::readOnly);
        const auto r = clip.getIntersection({ x0, y0, from.width, from.height });
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x) line(to, y)[x].blend(line(from, y - y0)[x - x0]);
    }
    void drawLine(const Image::BitmapData& to, const face::Sheet& sheet, int j, const Range<double>& range)
    {
        const auto clip = Rectangle<int>::leftTopRightBottom((int) std::floor(range.getStart() * k), whole(j * face::fineH * k), (int) std::ceil(range.getEnd() * k), j == face::fineRows - 1 ? to.height : whole((j + 1) * face::fineH * k)).getIntersection({ to.width, to.height });
        for (int y = clip.getY(); y < clip.getBottom(); ++y) std::fill(line(to, y) + clip.getX(), line(to, y) + clip.getRight(), PixelARGB(255, (uint8) (face::paper >> 16), (uint8) (face::paper >> 8), (uint8) face::paper));
        const Rectangle<double> here(range.getStart(), j * face::fineH, range.getLength(), face::fineH);
        const int from = jmax(0, (int) std::floor(range.getStart() / face::fineW) - 1), upTo = jmin(face::fineColumns, (int) std::ceil(range.getEnd() / face::fineW) + 1);
        for (int q = jmax(0, j - 1); q <= jmin(face::fineRows - 1, j + 1); ++q) // a letter reaches into the lines beside its own
            for (int i = from; i < upTo; ++i)
                if (sheet.code[(size_t) (q * face::fineColumns + i)] != ' ') stamp(to, clip, small(sheet, i, q));
        for (const auto& d : sheet.dials)
            if (boxOf(d).intersects(here)) drawDial(to, clip, d);
        for (const auto& t : sheet.words)
            if (boxOf(t).intersects(here)) stamp(to, clip, t);
        stamp(to, clip, title, whole(8 * face::titleX * k), whole((16 * face::headerY - 4) * k), face::titleInk);
    }
    // The site lays the title over its panel: Inter Medium, 18.72 px at 100%, in a line one row (16 px) high on the header row. A
    // browser rounds the face's ascent and descent (18 and 5 px) and centres them in it, which puts the baseline 14 px down.
    void setTitle()
    {
        static const auto medium = Typeface::createSystemTypefaceFor(BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
        title = cut(whole(90 * k), whole(26 * k), [&] {
            GlyphArrangement text;
            text.addLineOfText(Font(FontOptions(medium).withPointHeight((float) (face::titleSize * k))), face::title, 0, (float) (whole((16 * face::headerY + 14) * k) - whole((16 * face::headerY - 4) * k)));
            Path p;
            return text.createPath(p), p;
        });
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
    void reduce(const Lines& lines)
    {
        const Image::BitmapData from(raster, Image::BitmapData::readOnly), to(reduced, Image::BitmapData::readWrite);
        const double sx = (double) to.width / W, sy = (double) to.height / H;
        for (int j = 0; j < face::fineRows; ++j)
        {
            const auto& range = lines[(size_t) j];
            if (range.isEmpty()) continue;
            for (int y = (int) std::floor(j * face::fineH * sy); y < jmin(to.height, (int) std::ceil((j + 1) * face::fineH * sy)); ++y)
                for (int x = jmax(0, (int) std::floor(range.getStart() * sx)); x < jmin(to.width, (int) std::ceil(range.getEnd() * sx)); ++x)
                {
                    const auto &u = across[(size_t) x], &v = down[(size_t) y];
                    int r = 1 << 15, g = 1 << 15, b = 1 << 15;
                    for (size_t q = 0; q < v.share.size(); ++q)
                    {
                        const auto* p = line(from, v.from + (int) q) + u.from;
                        for (size_t i = 0; i < u.share.size(); ++i, ++p)
                        {
                            const int share = u.share[i] * v.share[q];
                            r += share * p->getRed(), g += share * p->getGreen(), b += share * p->getBlue();
                        }
                    }
                    line(to, y)[x].setARGB(255, (uint8) (r >> 16), (uint8) (g >> 16), (uint8) (b >> 16));
                }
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
        if (ringed != nullptr) g.setColour(Colour(0xff000000u | face::accent)), g.drawRect(ringed->getBounds().expanded(1), 1);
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
        s.since.fill(face::notHeld);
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
        g.drawImageTransformed(painter.draw(sheet, wide, high), AffineTransform::scale(w / static_cast<float>(wide), h / static_cast<float>(high)));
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
        if (!hasKeyboardFocus(true) && holding >= 0) letGo(holding); // the window went to the back under the finger
    }

    const face::State& state() const override { return s; }
    const face::Sheet& sheetSeen() const override { return posted; }
    bool settled() const override { return forecast.settled(); }

private:
    using Shot = MinceProcessor::Shot;
    static constexpr double again = 350; // ms between clicks
    static constexpr double farEnough = 4, sure = 10, notch = 20; // px before a press is a drag, and before a slanted one is; px to a notch

    // ================================ The state, and its way back ================================
    mince::Pattern& list() { return s.patterns[static_cast<std::size_t>(s.playing)]; }
    int total(const mince::Block& b) const { return b.len * mince::unitsInStep[s.rate]; }
    void send() { proc.write(s.patterns), foreseeNow(), dirty = true; }
    void foreseeNow() { foresee(), wanted = true; }
    Shot shot() const
    {
        Shot now;
        now.patterns = s.patterns, now.pattern = s.playing, now.rate = s.rate, now.swing = s.swing, now.mix = s.mix, now.on = s.on, now.preset = proc.preset;
        return now;
    }
    void flags() { s.canUndo = !proc.back.empty(), wanted = true; }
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
        s.playing = pattern, s.queued = -1, s.sel = s.over = -1, drag = nullptr, s.turning = false, due.pattern = -1, switched = proc.clockMs();
    }
    void adopt(const Shot& to) // what the processor has just been given, all of it at once
    {
        s.patterns = to.patterns, revision = proc.revision(), dirty = true;
        switchTo(to.pattern), sync(), foreseeNow();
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

    // ================================ The knobs: of the block that is outlined, or of all the lane's ================================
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
        to = jlimit(knob->min, knob->max, to);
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
        const auto& k = mince::lanes()[static_cast<std::size_t>(l)].knobs[0];
        return k.max - k.min > 10 ? 2 : notch;
    }
    void lift(mince::Block b, int by) // the block that is outlined, `by` notches up from what it was, b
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
        s.holds |= 1u << l, s.since[static_cast<std::size_t>(l)] = face::notHeld, press(l), wanted = true;
    }
    void letGo(int l)
    {
        if ((s.holds >> l & 1) == 0) return;
        const auto n = static_cast<std::size_t>(l);
        s.holds &= ~(1u << l), s.since[n] = face::notHeld, proc.holds[n] = 0;
        if (holding == l) holding = -1;
        foresee(), wanted = true;
    }
    void quiet()
    {
        for (int l = 0; l < mince::numLanes; ++l) letGo(l);
    }

    // ================================ The controls ================================
    void place(Component& c, face::Spot r) { c.setBounds(Rectangle<double>(8 * r.x, 16 * r.y, 8 * r.w, 16 * r.h).getSmallestIntegerContainer()), layer.addAndMakeVisible(c); }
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
            place(name, face::nameAt(l));
            name.onOpen = [this, l] { s.lane = l, s.sel = -1, wanted = true; };
            name.onDown = [this, l, open = name.onOpen] {
                open();
                if (running) hold(l), holding = l;
            };
            name.onUp = [this, l] { if (holding == l) letGo(l); };
            button("on" + n, id + " on or off", face::dotAt(l), [this, l] { edit([&] { proc.set(MinceProcessor::switchOf(l), (s.on >> l & 1) != 0 ? 0 : 1), sync(); }); });
        }
        place(stepsArea, { face::X, face::Y, steps * face::P, face::tall * numLanes }), gestures();
        for (int i = 0; i < face::numDials; ++i)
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
        const auto stepper = [this](const String& id, const face::Spot& at, const String& less, const String& more, const std::function<void(int)>& fn) {
            button(id + "-", less, { at.x - 1, at.y, 3, 1 }, [fn] { fn(-1); }), button(id + "+", more, { at.x + at.w - 2, at.y, 3, 1 }, [fn] { fn(1); });
        };
        stepper("pattern", face::patternSpot, "Previous pattern", "Next pattern", [this](int d) {
            edit([&] {
                const int i = ((s.queued >= 0 ? s.queued : s.playing) + d + numPatterns) % numPatterns;
                if (auto& next = s.patterns[static_cast<std::size_t>(i)]; next.count == 0 && list().count > 0) next = list(), send(); // an empty one starts as a copy
                go(i);
            });
        });
        stepper("rate", face::stepSpot, "Longer steps", "Shorter steps", [this](int d) { edit([&] { proc.set(MinceProcessor::Rate, jlimit(0, 2, s.rate + d)), sync(); }); });
        button("roll", "Roll a new pattern", face::rollSpot, [this] {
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
        button("clear", "Clear the pattern", face::clearSpot, [this] { edit([&] { if (list().count > 0) list().count = 0, s.sel = -1, send(); }); });
        button("undo", "Undo", face::undoSpot, [this] { undo(); });
    }

    // ================================ Painting ================================
    enum class Part { Empty, From, To, Body };
    struct Found
    {
        Part part = Part::Empty;
        int l = 0, step = 0, i = -1;
    };
    juce::Point<double> onScreen(const MouseEvent& e) const { return e.position.toDouble() * getWidth() / W; } // in px as they are seen
    double across(const MouseEvent& e) const { return static_cast<double>(static_cast<float>(stepsArea.getX()) + e.position.x) / 8 - face::X; } // in cells from the first step
    Found find(const MouseEvent& e) const
    {
        Found f;
        const double x = across(e);
        f.l = jlimit(0, mince::numLanes - 1, static_cast<int>(std::floor(e.position.y / (16 * face::tall)))), f.step = jlimit(0, mince::steps - 1, static_cast<int>(std::floor(x / face::P))), f.i = over(f.l, f.step);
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
                if (same && t - click.t < again) // twice, on a block that was already there
                {
                    s.brush[static_cast<std::size_t>(b.l)] = click.brush, list().remove(h.i), s.sel = s.over = -1, send(), keep(was), drag = nullptr, click = {};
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
            const bool shown = s.ghosted, moved = s.over != h.i;
            s.over = h.i;
            s.ghosted = h.part == Part::Empty;
            if (s.ghosted) s.ghost = {}, s.ghost.l = static_cast<std::int8_t>(h.l), s.ghost.at = static_cast<std::int8_t>(h.step), s.ghost.v = s.brush[static_cast<std::size_t>(h.l)]; // the block a click would paint
            wanted = wanted || moved || shown != s.ghosted || was != s.ghost;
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
                while (end != to && over(h.l, end + dir, i) < 0) end += dir; // up to the next block, never through it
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
            if (!drag && (s.ghosted || s.over >= 0)) s.ghosted = false, s.over = -1, wanted = true;
        };
        stepsArea.onKey = [this](const KeyPress& k) {
            const int code = k.getKeyCode(), up = code == KeyPress::downKey ? -1 : code == KeyPress::upKey ? 1 : 0, d = code == KeyPress::leftKey ? -1 : code == KeyPress::rightKey ? 1 : 0;
            const auto* const b = chosen();
            if (b == nullptr) return false;
            const auto was = shot();
            if (code == KeyPress::deleteKey || code == KeyPress::backspaceKey) list().remove(s.sel), s.sel = s.over = -1, send();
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
        if (rate != s.rate || swing != s.swing || mix != s.mix || on != s.on) s.rate = rate, s.swing = swing, s.mix = mix, s.on = on, foreseeNow();
        if (revision != proc.revision())
            revision = proc.revision(), s.patterns = proc.patterns(), s.seed = proc.seed(), stroke = nullptr, switchTo(pattern), foreseeNow();
        if (!running && s.playing != pattern) switchTo(pattern), foreseeNow();
        if (const int queued = pattern == s.playing ? -1 : pattern; queued != s.queued) s.queued = queued, wanted = true;
        if (const auto& name = mince::presets()[static_cast<std::size_t>(proc.preset.load())].name; s.preset != name) s.preset = name, wanted = true;
    }
    void follow(double t)
    {
        const auto& f = proc.frames.front();
        const bool now = f.active && t - f.ms < jmax(250.0, 3 * f.block);
        if (now != running)
        {
            running = now, s.bar = s.loop = 0, due.pattern = -1, wanted = true;
            if (now) s.heard.fill(0), s.now = 0;
            else quiet(), s.now = -1, sync();
            foresee();
        }
        for (std::size_t c = 0; c < mince::wide; ++c)
            if (proc.columns.fresh[c].exchange(false, std::memory_order_acquire) && running)
                for (std::size_t k = 0; k < mince::numStages; ++k) s.heard[k * mince::wide + c] = proc.columns.pic[k * mince::wide + c].load(std::memory_order_relaxed);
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
        if (due.pattern >= 0 && bar >= due.bar) switchTo(due.pattern), sync(), s.bar = bar - 1;
        if (bar != s.bar || f.loop != s.loop || std::abs(f.bpm - bpm) > 0.01) s.bar = bar, s.loop = f.loop, bpm = f.bpm, foresee();
    }
    void timerCallback() override { tick(); }
    void tick() override
    {
        proc.frames.fetch(), sync(), follow(proc.clockMs());
        if (forecast.answer(s.guess, s.gain)) wanted = true;
        if (wanted) refresh();
    }
    void refresh()
    {
        wanted = false;
        for (int i = 0; i < face::numDials; ++i)
        {
            const auto* const n = knobAt(i);
            auto& k = *knobs[static_cast<std::size_t>(i)];
            k.setVisible(n != nullptr);
            if (n != nullptr) k.setTitle(String(mince::lanes()[static_cast<std::size_t>(s.lane)].id) + " " + n->label);
        }
        sheet.clear(), face::draw(sheet, s);
        const auto lines = changes(posted, sheet);
        const double sx = static_cast<double>(getWidth()) / W, sy = static_cast<double>(getHeight()) / H;
        for (int j = 0; j < face::fineRows; ++j)
            if (const auto& r = lines[static_cast<std::size_t>(j)]; !r.isEmpty()) repaint(Rectangle<double>(r.getStart() * sx, j * face::fineH * sy, r.getLength() * sx, face::fineH * sy).getSmallestIntegerContainer());
        posted = sheet;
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
    face::Sheet sheet, posted;
    Painter painter;
    maxout::HummingbirdLogo hummingbird;
    Random random { Time::getHighResolutionTicks() };
    std::unique_ptr<Shot> stroke; // as it was when a dial was taken
    RangedAudioParameter* gesture = nullptr;
    std::unique_ptr<Drag> drag;
    Click click;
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

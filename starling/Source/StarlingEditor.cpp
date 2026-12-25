// Starling's editor: the site's face, cell for cell. Face.h (no JUCE) lays the 132 x 47 grid out: header, canopy, murmuration,
// ten knobs. Painter turns it into pixels as the site's canvas does; Editor is the site's js/starling-panel.js: the hit boxes, the
// 40 ms clock and the two menus. The birds rest in the treetops while the host is stopped, the plug-in is bypassed or mix is 0,
// and rise when the host plays (see listen()). Nothing is on this face that is not on the site's: the parameters it does not
// show stay automatable and keep what a session has; only choosing a preset here gives them the values the site fixes.
#include "BinaryData.h"
#include "Face.h"
#include "PresetMenu.h"
#include "Starling.h"
#include "../../shared/HummingbirdLogo.h"
#include <map>
#include <tuple>

using namespace juce;
namespace
{
namespace face = starling::face;
constexpr int W = 8 * face::cols, H = 16 * face::rows; // 1056 x 752 at 100%: the site panel, 8 x 16 px cells
constexpr double storedUnits = 1024;                    // StarlingProcessor::editorWidth at 100%, whatever the face's own width

Font mono(float size, bool bold)
{
    static const Typeface::Ptr faces[] { Typeface::createSystemTypefaceFor(BinaryData::GeistMonoRegular_ttf, BinaryData::GeistMonoRegular_ttfSize),
                                         Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize) };
    return Font(FontOptions(faces[bold ? 1 : 0]).withPointHeight(size));
}

// The site's Painter.drawCell: a cell is the page, a rule, its glyph (clipped to the cell), then its dots as hard-edged pixel
// discs. Drawn at the display's own pixels, never coarser than two per design pixel (as the site's canvas), then averaged down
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
            w = (double) rw / face::cols, h = (double) rh / face::rows;
            masks.clear(), small = {};
        }
        const bool all = fresh || (!fine && (small.getWidth() != wide || small.getHeight() != high));
        changed.clear();
        {
            const Image::BitmapData to(raster, Image::BitmapData::readWrite);
            for (int j = 0, k = 0; j < face::rows; ++j)
                for (int i = 0; i < face::cols; ++i, ++k)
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
    // The outline in its cell. `drawn`: the canvas code's own strokes for a dot and a cross, which a half-cell-centred line has not.
    Path outline(char32_t c, bool bold, bool drawn, double x, int wide, int high) const
    {
        const double size = w / .6, base = face::round((h - 1.3 * size) / 2 + 1.005 * size), cx = wide / 2.0, cy = high / 2.0;
        Path p;
        if (drawn && c == 0x25cf)
        {
            p.addEllipse((float) (cx - .3 * w), (float) (cy - .3 * w), (float) (.6 * w), (float) (.6 * w));
            return p;
        }
        if (drawn && c == 0xd7)
        {
            const double a = .26 * w;
            Path cross;
            cross.startNewSubPath((float) (cx - a), (float) (cy - a)), cross.lineTo((float) (cx + a), (float) (cy + a));
            cross.startNewSubPath((float) (cx + a), (float) (cy - a)), cross.lineTo((float) (cx - a), (float) (cy + a));
            PathStrokeType((float) jmax(1.0, face::round(.12 * w)), PathStrokeType::mitered, PathStrokeType::butt).createStrokedPath(p, cross);
            return p;
        }
        if (c == 0xb1 || c == 0xd7) // Geist Mono has neither: the bold fallback the site's browser takes, in 2048ths of an em
        {
            using Outline = std::vector<std::vector<Point<int>>>;
            static const Outline plusMinus { { { 735, 1284 }, { 735, 930 }, { 1145, 930 }, { 1145, 694 }, { 735, 694 }, { 735, 340 }, { 498, 340 }, { 498, 694 },
                                               { 88, 694 }, { 88, 930 }, { 498, 930 }, { 498, 1284 } }, { { 88, 238 }, { 1145, 238 }, { 1145, 0 }, { 88, 0 } } },
                                 times { { { 1112, 971 }, { 782, 643 }, { 1112, 313 }, { 944, 147 }, { 614, 475 }, { 287, 147 }, { 119, 313 }, { 449, 643 },
                                           { 119, 971 }, { 287, 1139 }, { 614, 811 }, { 944, 1139 } } };
            for (const auto& ring : c == 0xb1 ? plusMinus : times)
            {
                bool first = true;
                for (const auto q : ring)
                {
                    const auto at = Point<double>(x + q.x * size / 2048, base - q.y * size / 2048).toFloat();
                    if (std::exchange(first, false)) p.startNewSubPath(at);
                    else p.lineTo(at);
                }
                p.closeSubPath();
            }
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
        const int x0 = face::whole(i * w), y0 = face::whole(j * h), x1 = face::whole((i + 1) * w), y1 = face::whole((j + 1) * h), wide = x1 - x0, high = y1 - y0;
        fill(to, x0, y0, x1, y1, face::ink::page);
        const int thin = jmax(1, face::whole(w / 8));
        if (cell.line == 3)
        {
            const int x = face::whole(x0 + (wide - thin) / 2.0);
            fill(to, x, y0, jmin(x1, x + thin), y1, face::ink::rule);
        }
        else if (cell.line != 0)
        {
            const int y = face::whole(y0 + high / 2.0);
            fill(to, x0, y, x1, jmin(y1, y + thin), face::ink::rule);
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
            const double r = jmax(.6, w * (dot.radius / 1.0e6) / 100), x = (2 * i + (q & 1) + .5) * w / 2, y = (4 * j + (q >> 1) + .5) * h / 4;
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
                        inset = face::whole(a * (1 - std::sqrt(jmax(0.0, 1 - v * v))));
                    }
                }
                fill(to, jmax(x0, px0 + inset), row, jmin(x1, px1 + 1 - inset), row + 1, dot.ink);
            }
        }
    }
    // The site lays the title over its panel: Inter Medium, 18.72 px at 100%, in a line one row (16 px) high on the header row. A
    // browser rounds the face's ascent and descent (18 and 5 px) and centres them in it, which puts the baseline 14 px down.
    void drawTitle()
    {
        static const auto medium = Typeface::createSystemTypefaceFor(BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
        const double em = face::titleSize * w / 8;
        GlyphArrangement title;
        title.addLineOfText(Font(FontOptions(medium).withPointHeight((float) em)), face::title, (float) (face::titleX * w), (float) face::round(face::titleY * h + 14 * w / 8));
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
        const double sx = (double) small.getWidth() / face::cols, sy = (double) small.getHeight() / face::rows;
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

// A button of the face: the face draws it, this only takes the click.
struct Hit final : Button
{
    std::function<void(bool)> onRing; // keyboard focus came or went
    Hit(const String& id, const String& label) : Button(label)
    {
        setComponentID(id), setTitle(label);
        setMouseCursor(MouseCursor::PointingHandCursor);
        setWantsKeyboardFocus(true), setMouseClickGrabsKeyboardFocus(false);
    }
    void paintButton(Graphics&, bool, bool) override {}
    void focusGained(FocusChangeType cause) override { Button::focusGained(cause), onRing(cause == focusChangedByTabKey); }
    void focusLost(FocusChangeType cause) override { Button::focusLost(cause), onRing(false); }
};

// A knob of the face, likewise: 150 screen px of drag for the whole travel, up raises; the arrow keys step, home and end go to
// the ends, delete, backspace or a double-click go back to the preset's (detune: to 0).
struct Knob final : Component
{
    std::function<double()> read, reset;
    std::function<void(double)> write;
    std::function<String()> text;
    std::function<void(bool)> onHold, onRing;
    const double step;

    Knob(const String& id, const String& label, double keyStep) : step(keyStep)
    {
        setComponentID(id), setTitle(label);
        setMouseCursor(MouseCursor::UpDownResizeCursor);
        setWantsKeyboardFocus(true);
    }
    void mouseDown(const MouseEvent& e) override
    {
        if (!e.mods.isLeftButtonDown() || e.mods.isPopupMenu()) return;
        held = true, grab(e), onRing(false), onHold(true);
    }
    void mouseDrag(const MouseEvent& e) override
    {
        if (held) write(from + (y - screenY(e)) / 150);
    }
    void mouseUp(const MouseEvent&) override
    {
        if (std::exchange(held, false)) onHold(false);
    }
    void mouseDoubleClick(const MouseEvent& e) override
    {
        if (held) write(reset()), grab(e);
    }
    bool keyPressed(const KeyPress& k) override
    {
        const int code = k.getKeyCode();
        if (code == KeyPress::deleteKey || code == KeyPress::backspaceKey) write(reset());
        else if (code == KeyPress::homeKey) write(0);
        else if (code == KeyPress::endKey) write(1);
        else if (code == KeyPress::upKey || code == KeyPress::rightKey) write(read() + step);
        else if (code == KeyPress::downKey || code == KeyPress::leftKey) write(read() - step);
        else return false;
        onRing(true);
        return true;
    }
    void focusGained(FocusChangeType cause) override { onRing(cause == focusChangedByTabKey); }
    void focusLost(FocusChangeType) override { onRing(false); }
    std::unique_ptr<AccessibilityHandler> createAccessibilityHandler() override
    {
        struct Value final : AccessibilityValueInterface
        {
            Knob& knob;
            explicit Value(Knob& k) : knob(k) {}
            bool isReadOnly() const override { return false; }
            double getCurrentValue() const override { return 100 * knob.read(); }
            String getCurrentValueAsString() const override { return knob.text(); }
            void setValue(double v) override { knob.write(v / 100); }
            void setValueAsString(const String& s) override { setValue(s.getDoubleValue()); }
            AccessibleValueRange getRange() const override { return { { 0, 100 }, 1 }; }
        };
        return std::make_unique<AccessibilityHandler>(*this, AccessibilityRole::slider, AccessibilityActions(), AccessibilityHandler::Interfaces { std::make_unique<Value>(*this) });
    }

private:
    bool held = false;
    double from = 0, y = 0;
    double screenY(const MouseEvent& e) { return (double) localPointToGlobal(e.getEventRelativeTo(this).position).y; }
    void grab(const MouseEvent& e) { from = read(), y = screenY(e); }
};

// What stands on the face, in its design pixels: the hit boxes and the menus. The keyboard's place is ringed as the site's is.
struct Layer final : Component
{
    Component::SafePointer<Component> ringed;
    void ring(Component& c, bool on)
    {
        if (on == (ringed == &c)) return;
        if (on) ringed = &c;
        else if (ringed == &c) ringed = nullptr;
        repaint(c.getBounds().expanded(1));
    }
    void paintOverChildren(Graphics& g) override
    {
        if (ringed != nullptr) g.setColour(Colour(0xffff7f6a)), g.drawRect(ringed->getBounds().expanded(1), 1);
    }
};

class Editor final : public AudioProcessorEditor, public Timer, public starling::FaceProbe
{
public:
    explicit Editor(StarlingProcessor& p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true);
        for (size_t i = 0; i < face::numValues; ++i) params[i] = proc.apvts.getParameter(face::ids[i]), raw[i] = proc.apvts.getRawParameterValue(face::ids[i]);
        layer.setInterceptsMouseClicks(false, true), layer.setBounds(0, 0, W, H);
        addAndMakeVisible(layer);
        const auto place = [this](Component& c, face::Rect r) { c.setBounds(8 * r.x, 16 * r.y, 8 * r.w, 16 * r.h), layer.addAndMakeVisible(c); };
        place(prev, face::prevAt), place(next, face::nextAt), place(preset, face::presetAt), place(settings, face::settingsAt);
        place(backwards, face::backwardsAt), place(freeze, face::freezeAt);
        for (auto* b : { &prev, &next, &preset, &settings, &backwards, &freeze }) b->onRing = [this, b](bool on) { layer.ring(*b, on); };
        prev.onClick = [this] { load(proc.preset - 1); }; // the 32 presets, round and round; a sound of the user's own steps onto them
        next.onClick = [this] { load(proc.preset + 1); };
        backwards.onClick = [this] { flip(face::Backwards); };
        freeze.onClick = [this] { flip(face::Freeze); };
        for (int k = 0; k < face::numKnobs; ++k)
        {
            auto& knob = *knobs.emplace_back(std::make_unique<Knob>(face::names[k], face::titles[k], face::step(k)));
            place(knob, face::knobAt(k));
            knob.read = [this, k] { return state.knobs[(size_t) k]; };
            knob.write = [this, k](double n) { turn(k, n); };
            knob.reset = [this, k] { return home(k); };
            knob.text = [this, k] { return String::fromUTF8(face::label(k, state.p).c_str()); };
            knob.onHold = [this, k](bool on) { hold(k, on); };
            knob.onRing = [this, &knob](bool on) { layer.ring(knob, on); };
        }

        for (auto* menu : { &presetMenu, &settingsMenu }) menu->font = mono, layer.addChildComponent(menu);
        presetMenu.onChoose = [this](int index) { load(index); };
        preset.onClick = [this] {
            if (presetMenu.isVisible()) return presetMenu.close();
            std::vector<PresetMenu::Group> groups;
            for (const auto& g : starling::presetGroups())
            {
                groups.push_back({ g.name, {} });
                for (const int i : g.presets) groups.back().items.push_back({ String::fromUTF8(starling::presets[i].name), i });
            }
            presetMenu.open(std::move(groups), proc.preset, area(face::presetRoom));
        };
        // trig and os, in one list that stays open so both can be set; rows are numbered 10 to a parameter
        settingsMenu.prefix = "setting:", settingsMenu.keepOpen = true;
        settingsMenu.checked = [this](int id) { return roundToInt(state.p[face::cyclers[id / 10].id]) == id % 10; };
        settingsMenu.onChoose = [this](int id) { set(face::cyclers[id / 10].id, id % 10), sync(), refresh(); };
        settings.onClick = [this] {
            if (settingsMenu.isVisible()) return settingsMenu.close();
            std::vector<PresetMenu::Group> groups;
            int base = 0;
            for (const auto& c : face::cyclers)
            {
                groups.push_back({ c.name, {} });
                for (int i = 0; i < c.count; ++i) groups.back().items.push_back({ c.items[i], base + i, String(face::ids[c.id]) + ":" + String(i) });
                base += 10;
            }
            settingsMenu.open(std::move(groups), -1, area(face::settingsRoom));
        };

        setResizable(true, false);
        setResizeLimits(W / 2, H / 2, 2 * W, 2 * H);
        getConstrainer()->setFixedAspectRatio((double) W / H);
        const int saved = proc.editorWidth, width = saved > 0 ? jlimit(W / 2, 2 * W, roundToInt(saved * W / storedUnits)) : W;
        setSize(width, roundToInt(width * (double) H / W));
        sized = true;

        at = proc.feed.at.load(), clock = proc.feed.time.load(), events = proc.feed.events.load();
        listen(), sync(true);
        now.gate = active ? 1 : 0;
        refresh();
        startTimerHz(25); // the site draws every 40 ms
    }
    ~Editor() override
    {
        stopTimer();
        if (holding >= 0) hold(holding, false);
    }

    void resized() override
    {
        layer.setTransform(AffineTransform::scale((float) getWidth() / W, (float) getHeight() / H));
        if (sized) proc.editorWidth = roundToInt(getWidth() * storedUnits / W);
    }
    void paint(Graphics& g) override
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int wide = jmax(1, roundToInt((float) getWidth() * scale)), high = jmax(1, roundToInt((float) getHeight() * scale));
        g.setImageResamplingQuality(Graphics::lowResamplingQuality); // the picture has the display's own pixels
        g.drawImageTransformed(painter.draw(grid, wide, high), AffineTransform::scale((float) getWidth() / (float) wide, (float) getHeight() / (float) high));
        hummingbird.paint(g, face::makerRightX, face::titleY, 8.0, 16.0, (double) getWidth() / (double) W, (double) getHeight() / (double) H);
    }
    void mouseDoubleClick(const MouseEvent& e) override // the sky
    {
        const float row = e.position.y * face::rows / (float) getHeight();
        if (row >= face::skyAt.y && row < face::skyAt.y + face::skyAt.h) flip(face::Freeze);
    }
    void timerCallback() override
    {
        const double t = Time::getMillisecondCounterHiRes(), dt = last < 0 ? 0 : jlimit(0.0, .1, (t - last) / 1000);
        last = t;
        advance(dt);
    }

    // FaceProbe; advance() is the site's tick.
    void advance(double dt) override
    {
        listen(), sync();
        constexpr double landing = .6; // s, for the whole flock to land or leave
        const double target = active ? 1 : 0, step = dt / landing;
        now.gate = now.gate < target ? jmin(target, now.gate + step) : jmax(target, now.gate - step);
        const auto count = proc.feed.events.load(std::memory_order_acquire), started = count >= events ? count - events : count;
        events = count;
        if (state.p[face::Freeze] < .5)
        {
            const double peak = active ? .9 * (double) jmax(proc.feed.meter[0].load(), proc.feed.meter[1].load()) : 0; // .9: the site's player
            now.time += dt * (running ? 1 : .36) * (state.p[face::Backwards] > .5 ? -1 : 1);
            now.level += (face::clamp(std::sqrt(peak)) - now.level) * (1 - std::exp(-10 * dt));
            now.pulse *= std::exp(-7 * dt);
            if (active) now.pulse = jmin(1.0, now.pulse + .26 * (double) started);
        }
        refresh();
    }
    void pose(const Motion& m) override { stopTimer(), now = m, sync(), refresh(); }
    Motion motion() const override { return now; }
    const face::Grid& cells() const override { return grid; }

private:
    static Rectangle<int> area(face::Rect r) { return { r.x, r.y, r.w, r.h }; }

    // Is the host playing? Its playhead says so. A host without one, or one that only counts samples, is taken to be playing while
    // sound comes in: a slice of the capture over -60 dB in the last quarter second, or, frozen, when nothing is captured, any audio.
    void listen()
    {
        const auto& feed = proc.feed;
        const auto& transport = proc.transport;
        const double t = starling::Transport::clock(), rate = proc.getSampleRate(), patience = jmax(starling::Transport::fresh, rate > 0 ? 3000.0 * proc.getBlockSize() / rate : 0.0);
        const int newest = feed.at.load(std::memory_order_acquire);
        float loudest = 0;
        for (; at != newest; at = (at + 1) % starling::Feed::bins) loudest = jmax(loudest, feed.wave[(size_t) at].load(std::memory_order_relaxed));
        const auto audio = feed.time.load(std::memory_order_relaxed);
        if (loudest > 1.0e-3f || (audio != clock && feed.frozen.load(std::memory_order_relaxed))) heard = t;
        clock = audio;
        running = transport.known(patience) ? transport.isPlaying() : t - heard < jmax(250.0, patience);
        active = running && !transport.isBypassed(patience);
    }
    // The parameters as they are now. A knob keeps the place it was turned to until something else moves what it drives.
    void sync(bool all = false)
    {
        face::Values values;
        for (size_t i = 0; i < values.size(); ++i) values[i] = face::decimal((face::Param) i, (double) raw[i]->load());
        for (int k = 0; k < face::numKnobs; ++k)
        {
            bool moved = all;
            for (const auto& v : face::curve(k, 0)) moved = moved || !exactlyEqual(values[(size_t) v.id], state.p[(size_t) v.id]);
            if (moved) state.knobs[(size_t) k] = face::closest(k, values);
        }
        state.p = values;
    }
    void refresh()
    {
        const int index = proc.preset;
        const auto name = index >= 0 ? String(index + 1).paddedLeft('0', 2) + " " + String::fromUTF8(starling::presets[index].name) : "-- " + proc.presetName();
        if (name != shownName) shownName = name, preset.setTitle("Preset " + name);
        face::compose(grid, flock, state, name.toStdString(), now.time, holding, now.level, now.pulse, state.p[face::Mix] / 100 * now.gate);
        const float sx = (float) getWidth() / face::cols, sy = (float) getHeight() / face::rows;
        for (int y = 0; y < face::rows; ++y)
        {
            int from = face::cols, to = -1;
            for (int x = 0; x < face::cols; ++x)
                if (grid.at(x, y) != posted.at(x, y)) from = jmin(from, x), to = x;
            if (to >= 0) repaint(Rectangle<float>((float) from * sx, (float) y * sy, (float) (to - from + 1) * sx, sy).getSmallestIntegerContainer());
        }
        posted = grid;
    }

    void set(face::Param id, double value) // one gesture
    {
        auto* const p = params[(size_t) id];
        if (const float to = p->convertTo0to1((float) value); !exactlyEqual(to, p->getValue())) p->beginChangeGesture(), p->setValueNotifyingHost(to), p->endChangeGesture();
    }
    void flip(face::Param id) { set(id, state.p[(size_t) id] > .5 ? 0 : 1), sync(), refresh(); }
    void load(int index) { proc.recall((index + (index < -1 ? 1 : 0) + starling::numPresets) % starling::numPresets), sync(true), refresh(); }
    double home(int k) const // where the preset has it
    {
        if (k == face::DetuneKnob) return 0;
        const int index = proc.preset;
        face::Values values;
        for (size_t i = 0; i < values.size(); ++i) values[i] = face::decimal((face::Param) i, (double) starling::presets[index >= 0 ? index : 20].v[i]);
        return face::closest(k, values);
    }
    void turn(int k, double n)
    {
        n = face::settle(k, n);
        const auto values = face::curve(k, n);
        for (const auto& v : values)
        {
            auto* const p = params[(size_t) v.id];
            if (exactlyEqual(p->convertTo0to1((float) v.v), p->getValue())) continue;
            if (holding != k) { set(v.id, v.v); continue; }
            if (!std::exchange(gesturing, true)) // a drag is one gesture for each parameter the knob drives, from its first move
                for (const auto& q : values) params[(size_t) q.id]->beginChangeGesture();
            p->setValueNotifyingHost(p->convertTo0to1((float) v.v));
        }
        sync();
        state.knobs[(size_t) k] = n;
        refresh();
    }
    void hold(int k, bool on)
    {
        if (!on && std::exchange(gesturing, false))
            for (const auto& v : face::curve(k, 0)) params[(size_t) v.id]->endChangeGesture();
        holding = on ? k : -1;
        refresh();
    }

    StarlingProcessor& proc;
    std::array<RangedAudioParameter*, face::numValues> params {};
    std::array<std::atomic<float>*, face::numValues> raw {};
    Layer layer;
    Hit prev { "prev", "Previous preset" }, next { "next", "Next preset" }, preset { "preset", "Preset" }, settings { "settings", "Settings" },
        backwards { "backwards", "Reverse grains" }, freeze { "freeze", "Freeze flock" };
    std::vector<std::unique_ptr<Knob>> knobs;
    PresetMenu presetMenu, settingsMenu { "settingsMenu", "settings" };
    const face::Flock flock;
    face::State state;
    face::Grid grid, posted;
    Painter painter;
    maxout::HummingbirdLogo hummingbird;
    String shownName;
    Motion now;
    double last = -1, heard = -1.0e9; // ms
    int at = 0, holding = -1;          // the capture slice last read; the knob being dragged
    int64 clock = 0, events = 0;
    bool running = false, active = false, gesturing = false, sized = false;
};
} // namespace

void StarlingProcessor::recall(int index)
{
    if (!isPositiveAndBelow(index, starling::numPresets)) return;
    float v[starling::numParams];
    for (size_t k = 0; k < starling::numParams; ++k) v[k] = apvts.getParameter(face::ids[k])->convertTo0to1(starling::presets[index].v[k]);
    for (const auto& f : face::fixed) v[f.id] = apvts.getParameter(face::ids[f.id])->convertTo0to1((float) f.v);
    setAll(v), setIdentity(index, {});
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}
AudioProcessorEditor* StarlingProcessor::createEditor() { return new Editor(*this); }

#include "Liven.h"
#include "BinaryData.h"
#include "Reeds.h"

using namespace juce;
namespace
{
namespace face = liven::face;
constexpr int W = 8 * face::cols, H = 16 * face::rows; // 1056 x 752: the site panel, 8 x 16 px cells

// The master dial's hit box: nothing drawn here, the face draws the dial. Drags as the site's does: up raises,
// 200 px for the whole travel, shift for a tenth of that; the wheel and the arrow keys step by one.
struct Dial : Slider
{
    void paint(Graphics &) override {}
    Dial()
    {
        setName("bloom");
        setComponentID("bloom");
        setTitle("bloom");
        setWantsKeyboardFocus(true);
        setSliderStyle(LinearVertical);
        setTextBoxStyle(NoTextBox, false, 0, 0);
        setRange(0, 100, 1);
    }
    void mouseDown(const MouseEvent &e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        start = getValue();
        dragging = true;
        if (onDragStart)
            onDragStart();
    }
    void mouseDrag(const MouseEvent &e) override
    {
        if (dragging)
            setValue(face::round(jlimit(0., 100., start + double(e.mouseDownPosition.y - e.position.y) / 200 *
                                                              (e.mods.isShiftDown() ? 10 : 100))),
                     sendNotificationSync);
    }
    void mouseUp(const MouseEvent &) override
    {
        if (!dragging)
            return;
        dragging = false;
        if (onDragEnd)
            onDragEnd();
    }
    void mouseDoubleClick(const MouseEvent &) override {}
    void mouseWheelMove(const MouseEvent &, const MouseWheelDetails &wheel) override
    {
        if (wheel.deltaY != 0)
            setValue(getValue() + (wheel.deltaY > 0 ? 1 : -1), sendNotificationSync);
    }
    bool keyPressed(const KeyPress &k) override
    {
        int code = k.getKeyCode();
        if (code == KeyPress::homeKey || code == KeyPress::endKey)
        {
            const int endpoint = code == KeyPress::homeKey ? 0 : 100;
            // Host automation can project onto an endpoint without matching its six values.
            if (roundToInt(getValue()) == endpoint && onValueChange)
                onValueChange();
            else
                setValue(endpoint, sendNotificationSync);
        }
        else if (code == KeyPress::leftKey || code == KeyPress::downKey)
            setValue(getValue() - 1, sendNotificationSync);
        else if (code == KeyPress::rightKey || code == KeyPress::upKey)
            setValue(getValue() + 1, sendNotificationSync);
        else
            return Slider::keyPressed(k);
        return true;
    }
    double start = 0;
    bool dragging = false;
};

// Rasterises the grid as the site's Painter.drawCell does: the page, the rules, Geist Mono per cell, the dots
// as hard-edged pixel discs and the meter's braille as round dots; then the title, in Inter Medium.
class Painter
{
  public:
    const Image &render(const face::Grid &grid, int wide, int high)
    {
        if (image.getWidth() != wide || image.getHeight() != high)
            image = Image(Image::ARGB, wide, high, false, SoftwareImageType());
        const double w = double(wide) / face::cols, h = double(high) / face::rows;
        {
            const Image::BitmapData pixels(image, Image::BitmapData::writeOnly);
            const auto colour = [](face::Ink c) { return PixelARGB(255, uint8(c >> 16), uint8(c >> 8), uint8(c)); };
            const auto span = [&](int y, int x0, int x1, PixelARGB c)
            {
                if (y < 0 || y >= high)
                    return;
                auto *p = reinterpret_cast<PixelARGB *>(pixels.getPixelPointer(jmax(0, x0), y));
                for (int x = jmax(0, x0); x < jmin(wide, x1); ++x)
                    *p++ = c;
            };
            for (int y = 0; y < high; ++y)
                span(y, 0, wide, colour(face::ink::page));
            const int thin = jmax(1, roundToInt(w / 8));
            for (int j = 0; j < face::rows; ++j)
                if (grid.rules[size_t(j)])
                {
                    const int y0 = roundToInt(j * h), y1 = roundToInt((j + 1) * h), top = roundToInt(y0 + (y1 - y0) / 2.0);
                    for (int y = top; y < jmin(y1, top + thin); ++y)
                        span(y, 0, wide, colour(face::ink::rule));
                }
            for (int dy = 0; dy < 4 * face::rows; ++dy)
                for (int dx = 0; dx < 2 * face::cols; ++dx)
                {
                    const auto &dot = grid.at(dx, dy);
                    if (dot.radius == 0)
                        continue;
                    const int i = dx >> 1, j = dy >> 2;
                    const int x0 = roundToInt(i * w), y0 = roundToInt(j * h), x1 = roundToInt((i + 1) * w), y1 = roundToInt((j + 1) * h);
                    const double r = jmax(0.6, w * dot.radius / 100), x = (dx + 0.5) * w / 2, y = (dy + 0.5) * h / 4;
                    const int px0 = int(std::floor(x - r)), px1 = int(std::floor(x + r)), py0 = int(std::floor(y - r)), py1 = int(std::floor(y + r));
                    const double a = (px1 - px0 + 1) / 2.0, b = (py1 - py0 + 1) / 2.0;
                    const auto c = colour(dot.ink);
                    for (int row = py0; row <= py1; ++row)
                    {
                        const int edge = jmin(row - py0, py1 - row);
                        int inset = 0;
                        if (px1 - px0 >= 2 && py1 - py0 >= 2)
                        {
                            if (px1 - px0 <= 5)
                                inset = edge == 0 ? (px1 - px0 == 5 && py1 - py0 >= 5 ? 2 : 1) : edge == 1 && px1 - px0 == 5 && py1 - py0 >= 5 ? 1 : 0;
                            else
                            {
                                const double v = (row + 0.5 - py0 - b) / b;
                                inset = int(face::round(a * (1 - std::sqrt(jmax(0.0, 1 - v * v)))));
                            }
                        }
                        if (row >= y0 && row < y1)
                            span(row, jmax(x0, px0 + inset), jmin(x1, px1 + 1 - inset), c);
                    }
                }
        }
        Graphics g(image);
        const float size = float(w / 0.6);
        for (const auto &t : grid.text)
        {
            static const auto regular = Typeface::createSystemTypefaceFor(BinaryData::GeistMonoRegular_ttf, BinaryData::GeistMonoRegular_ttfSize);
            static const auto semiBold = Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize);
            GlyphArrangement glyphs;
            glyphs.addLineOfText(Font(FontOptions(t.bold ? semiBold : regular).withPointHeight(size)), String(t.s), float(t.x * w),
                                 float(roundToInt(t.y * h) + (h - 1.3 * size) / 2 + 1.005 * size));
            g.setColour(Colour(0xff000000u | t.ink));
            glyphs.draw(g);
        }
        // Braille as the site draws it: dots of radius 0.15 w at 0.3 and 0.7 across the cell, eighths down it.
        for (const auto &b : grid.braille)
        {
            const int x0 = roundToInt(b.x * w), y0 = roundToInt(b.y * h), x1 = roundToInt((b.x + 1) * w), y1 = roundToInt((b.y + 1) * h);
            const float r = float(.15 * w);
            g.setColour(Colour(0xff000000u | b.ink));
            for (int dx = 0; dx < 2; ++dx)
                for (int dy = 0; dy < 4; ++dy)
                    if ((b.bits >> (dy + 4 * dx)) & 1)
                        g.fillEllipse(float(x0 + (x1 - x0) * (.3 + .4 * dx)) - r, float(y0 + (y1 - y0) * (.125 + .25 * dy)) - r, 2 * r, 2 * r);
        }
        // The title, where the site lays its own over the panel: 1.8 cells of Inter Medium on the header row, the
        // line box one row high (CSS centres the face's ascent 0.96875 em + descent 0.2412 em in it).
        {
            static const auto medium = Typeface::createSystemTypefaceFor(BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize);
            const double em = face::titleSize * w;
            GlyphArrangement glyphs;
            glyphs.addLineOfText(Font(FontOptions(medium).withPointHeight(float(em))), face::title, float(face::titleX * w),
                                 float(face::headerY * h + (h - (.96875 + .2412109375) * em) / 2 + .96875 * em));
            g.setColour(Colour(0xff000000u | face::ink::white));
            glyphs.draw(g);
        }
        return image;
    }

  private:
    Image image;
};

class Editor final : public AudioProcessorEditor, public Timer
{
  public:
    explicit Editor(LivenProcessor &p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true);
        addAndMakeVisible(layer);
        layer.setInterceptsMouseClicks(false, true);
        layer.setBounds(0, 0, W, H);
        macro.setBounds(8 * face::knob.x, 16 * face::knob.y, 8 * face::knob.w, 16 * face::knob.h);
        layer.addAndMakeVisible(macro);
        auto gesture = [this](bool start)
        {
            for (size_t i = 0; i < liven::numControls; ++i)
                if (start)
                    parameter(i)->beginChangeGesture();
                else
                    parameter(i)->endChangeGesture();
        };
        macro.onDragStart = [this, gesture]
        {
            inGesture = true;
            gesture(true);
        };
        macro.onDragEnd = [this, gesture]
        {
            gesture(false);
            inGesture = false;
        };
        macro.onValueChange = [this, gesture]
        {
            const auto values = face::bloom(macro.getValue());
            if (!inGesture)
                gesture(true);
            for (size_t i = 0; i < values.size(); ++i)
                parameter(i)->setValueNotifyingHost(parameter(i)->convertTo0to1(float(values[i])));
            if (!inGesture)
                gesture(false);
            sync();
            compose();
        };
        const int saved = proc.editorWidth;
        setResizable(true, false);
        setResizeLimits(W / 2, H / 2, W * 2, H * 2);
        getConstrainer()->setFixedAspectRatio(double(W) / H);
        int width = saved > 0 ? jlimit(W / 2, W * 2, saved) : W;
        setSize(width, roundToInt(width * double(H) / W));
        proc.feed.discard();
        sync();
        compose();
        startTimerHz(25); // the site redraws every 40 ms
    }
    ~Editor() override { stopTimer(); }
    void resized() override
    {
        layer.setTransform(AffineTransform::scale(float(getWidth()) / W, float(getHeight()) / H));
        proc.editorWidth = getWidth();
    }
    void timerCallback() override
    {
        sync();
        const double now = proc.clockMs(), dt = last < 0 ? 0 : jlimit(0., .1, (now - last) / 1000);
        last = now;
        time += dt;
        const bool idle = now - proc.feed.lastBlockMs.load(std::memory_order_acquire) > 150 ||
                          proc.feed.bypassed.load(std::memory_order_acquire) || proc.getBypassParameter()->getValue() > .5f;
        if (idle)
        {
            proc.feed.discard();
            metered = false;
            level = 0;
        }
        else
        {
            double loudest = -1;
            for (unsigned i = 0; i < liven::Feed::capacity && proc.feed.pop(meter); ++i)
            {
                metered = true; // the newest frame; it holds while the transport runs
                loudest = jmax(loudest, meter.leftEnergy, meter.rightEnergy);
            }
            // The header's meter: the louder output channel's level over the frames since the last tick, on the
            // square-root scale of the site's meters.
            if (loudest >= 0)
                level = jmin(1., std::sqrt(std::sqrt(loudest)));
        }
        const bool audible = metered && meter.midEnergy + meter.leftEnergy + meter.rightEnergy > 1e-8;
        feel.update(audible ? &meter : nullptr, dt);
        compose();
    }

  private:
    RangedAudioParameter *parameter(size_t i) { return proc.apvts.getParameter(liven::ids[i]); }
    // The dial shows the bloom amount closest to the six values, until the user moves it.
    void sync()
    {
        liven::Controls values;
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = proc.apvts.getRawParameterValue(liven::ids[i])->load();
        if (values != shown)
        {
            shown = values;
            double best = std::numeric_limits<double>::max();
            int closest = 0;
            for (int n = 0; n <= 100; ++n)
            {
                auto curve = face::bloom(n);
                double error = 0;
                for (size_t i = 0; i < curve.size(); ++i)
                    error += square(curve[i] - values[i]);
                if (error < best)
                {
                    best = error;
                    closest = n;
                }
            }
            macro.setValue(closest, dontSendNotification);
        }
    }
    void compose()
    {
        face::compose(grid, reeds, macro.getValue(), time, feel, level);
        stale = true;
        repaint();
    }
    void paint(Graphics &g) override
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int wide = jmax(1, roundToInt(float(getWidth()) * scale)), high = jmax(1, roundToInt(float(getHeight()) * scale));
        if (stale || picture.getWidth() != wide || picture.getHeight() != high)
        {
            picture = painter.render(grid, wide, high);
            stale = false;
        }
        g.setImageResamplingQuality(Graphics::lowResamplingQuality);
        g.drawImageTransformed(picture, AffineTransform::scale(float(getWidth()) / float(wide), float(getHeight()) / float(high)));
    }
    LivenProcessor &proc;
    Component layer;
    Dial macro;
    liven::Controls shown{};
    const face::Reeds reeds;
    face::Grid grid;
    face::Feel feel;
    liven::Frame meter;
    Painter painter;
    Image picture;
    double time = 0, last = -1, level = 0;
    bool inGesture = false, metered = false, stale = true;
};
} // namespace
AudioProcessorEditor *LivenProcessor::createEditor()
{
    return new Editor(*this);
}

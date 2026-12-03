#include "Vibrate.h"
#include "RingsFace.h"

using namespace juce;
namespace
{
constexpr int W = 680, H = 920;
struct HitButton : Button
{
    explicit HitButton(const String &id) : Button(id) { setComponentID(id); }
    void paintButton(Graphics &, bool, bool) override {}
};
struct NameTag : Component
{
    void paint(Graphics &) override {}
};
String faceName(const VibrateProcessor &proc, const vibrate::Controls &values)
{
    for (int i = 0; i < vibrate::numPresets; ++i)
    {
        bool match = true;
        for (size_t k = 0; k < values.size(); ++k)
            match &= std::abs(values[k] - 100 * vibrate::presets[size_t(i)].values[k]) < 0.05;
        if (match)
            return String(vibrate::presets[size_t(i)].name);
    }
    return proc.presetName() + " *";
}
struct Dial : Slider
{
    void paint(Graphics &) override {} // All artwork shares the design-space transform.
    void configure(const char *id, bool macro)
    {
        setName(id);
        setComponentID(id);
        setTitle(id);
        setWantsKeyboardFocus(true);
        setSliderStyle(macro ? RotaryHorizontalDrag : RotaryVerticalDrag);
        setTextBoxStyle(NoTextBox, false, 0, 0);
        setRange(0, 100, macro ? 1 : .1);
        setMouseDragSensitivity(macro ? 400 : 154);
        setVelocityBasedMode(false);
    }
    bool keyPressed(const KeyPress &k) override
    {
        int code = k.getKeyCode();
        if (code == KeyPress::homeKey || code == KeyPress::endKey)
            setValue(code == KeyPress::homeKey ? 0 : 100, sendNotificationSync);
        else if (code == KeyPress::leftKey || code == KeyPress::downKey)
            setValue(getValue() - 1, sendNotificationSync);
        else if (code == KeyPress::rightKey || code == KeyPress::upKey)
            setValue(getValue() + 1, sendNotificationSync);
        else
            return Slider::keyPressed(k);
        return true;
    }
};
class Editor final : public AudioProcessorEditor, public Timer
{
  public:
    explicit Editor(VibrateProcessor &p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true);
        addAndMakeVisible(layer);
        layer.setBounds(0, 0, W, H);
        nameTag.setComponentID("preset");
        layer.addAndMakeVisible(nameTag);
        for (auto *button : {&prev, &next, &gear})
            layer.addAndMakeVisible(*button);
        prev.setTitle("Previous preset");
        next.setTitle("Next preset");
        gear.setTitle("Settings");
        prev.onClick = [this]
        {
            proc.stepPreset(-1);
            sync();
        };
        next.onClick = [this]
        {
            proc.stepPreset(1);
            sync();
        };
        gear.setBounds(29, 101, 42, 42);
        gear.onClick = [this]
        {
            settings = !settings;
            gear.setToggleState(settings, dontSendNotification);
            macro.setVisible(!settings);
            for (auto &knob : knobs)
                knob.setVisible(settings);
            repaint();
        };
        macro.configure("bloom", true);
        macro.setBounds(32, 746, 616, 142);
        layer.addAndMakeVisible(macro);
        auto gesture = [this](bool start)
        {
            for (size_t i = 0; i < knobs.size(); ++i)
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
            const auto values = rings::bloom(macro.getValue());
            if (!inGesture)
                gesture(true);
            for (size_t i = 0; i < values.size(); ++i)
                parameter(i)->setValueNotifyingHost(parameter(i)->convertTo0to1(float(values[i])));
            if (!inGesture)
                gesture(false);
            sync();
            repaint();
        };
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            auto &knob = knobs[i];
            knob.configure(vibrate::ids[i], false);
            knob.setBounds(50 + int(i % 3) * 216, 296 + int(i / 3) * 316, 104, 110);
            knob.setDoubleClickReturnValue(true, 100 * vibrate::defaults[i]);
            layer.addChildComponent(knob);
            attachments[i] = std::make_unique<SliderParameterAttachment>(*parameter(i), knob, nullptr);
        }
        const int saved = proc.editorWidth;
        setResizable(true, false);
        setResizeLimits(W / 2, H / 2, W * 2, H * 2);
        getConstrainer()->setFixedAspectRatio(double(W) / H);
        int width = saved > 0 ? jlimit(W / 2, W * 2, saved) : W;
        setSize(width, roundToInt(width * double(H) / W));
        proc.feed.discard();
        sync();
        startTimerHz(60);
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
        bool idle = proc.clockMs() - proc.feed.lastBlockMs.load(std::memory_order_acquire) > 150 ||
                    proc.feed.bypassed.load(std::memory_order_acquire) || proc.getBypassParameter()->getValue() > .5f;
        if (idle)
            proc.feed.discard();
        else
        {
            vibrate::Frame frame;
            for (unsigned i = 0; i < vibrate::Feed::capacity && proc.feed.pop(frame); ++i)
            {
                idle = frame.midEnergy + frame.leftEnergy + frame.rightEnergy <= 1e-8;
                if (!idle)
                {
                    motion.advance(frame, .005, macro.getValue() / 100);
                    animated = true;
                }
            }
        }
        if (animated)
        {
            if (idle)
            {
                motion = {};
                animated = false;
            }
            repaint();
        }
    }

  private:
    RangedAudioParameter *parameter(size_t i) { return proc.apvts.getParameter(vibrate::ids[i]); }
    void sync()
    {
        vibrate::Controls values;
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = proc.apvts.getRawParameterValue(vibrate::ids[i])->load();
        if (values != shown)
        {
            shown = values;
            double best = std::numeric_limits<double>::max();
            int closest = 0;
            for (int n = 0; n <= 100; ++n)
            {
                auto curve = rings::bloom(n);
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
            repaint();
        }
        auto name = faceName(proc, values);
        nameTag.setName(name);
        if (name != preset)
        {
            preset = name;
            stepX = 58 + int(std::ceil(GlyphArrangement::getStringWidth(rings::font(21), name)));
            prev.setBounds(stepX, 77, 31, 32);
            next.setBounds(stepX + 31, 77, 31, 32);
            repaint();
        }
    }
    void header(Graphics &g)
    {
        using namespace rings;
        g.setColour(white());
        g.setFont(font(31));
        g.drawSingleLineText("vibrate", 42, 66);
        g.setColour(white(.84));
        g.setFont(font(21));
        g.drawSingleLineText(preset, 42, 100);
        float x = float(stepX);
        g.setColour(white(.13));
        g.fillRoundedRectangle(x, 79, 62, 28, 14);
        g.setColour(white(.34));
        g.drawRoundedRectangle(x, 79, 62, 28, 14, 1);
        g.drawLine(x + 31, 86, x + 31, 100);
        g.setColour(white(.85));
        for (int dir : {1, -1})
        {
            float mid = x + (dir == 1 ? 15.5f : 46.5f);
            Path p;
            p.startNewSubPath(mid + 2.2f * dir, 88.4f);
            p.lineTo(mid - 2.2f * dir, 93);
            p.lineTo(mid + 2.2f * dir, 97.6f);
            g.strokePath(p, PathStrokeType(1.6f));
        }
        if (settings)
        {
            dot(g, 50, 122, 14, .2);
            g.setColour(white(.6));
            g.drawEllipse(36, 108, 28, 28, 1);
        }
        Path teeth;
        teeth.setUsingNonZeroWinding(false);
        teeth.addStar({50, 122}, 6, 6.24f, 8);
        teeth.addEllipse(46.64f, 118.64f, 6.72f, 6.72f);
        g.setColour(white(.82));
        g.fillPath(teeth);
    }
    void paint(Graphics &g) override
    {
        g.addTransform(layer.getTransform());
        static const Image background = rings::mesh();
        g.drawImage(background, Rectangle<float>(0, 0, W, H));
        if (settings)
        {
            double signals[]{motion.flutter, motion.pan, motion.depth, motion.twistLR, motion.haze, motion.pulse};
            for (size_t i = 0; i < shown.size(); ++i)
                rings::knob(g, int(i), shown[i], (shown[i] > 50 ? -.25 : .25) * signals[i]);
        }
        else
        {
            rings::orb(g, macro.getValue() / 100, motion);
            rings::arcDial(g, roundToInt(macro.getValue()));
        }
        header(g);
    }
    VibrateProcessor &proc;
    Component layer;
    HitButton prev{"prev"}, next{"next"}, gear{"gear"};
    NameTag nameTag;
    Dial macro;
    std::array<Dial, 6> knobs;
    std::array<std::unique_ptr<SliderParameterAttachment>, 6> attachments;
    vibrate::Controls shown{};
    rings::Motion motion;
    String preset;
    int stepX = 0;
    bool settings = false, inGesture = false, animated = false;
};
} // namespace
AudioProcessorEditor *VibrateProcessor::createEditor()
{
    return new Editor(*this);
}

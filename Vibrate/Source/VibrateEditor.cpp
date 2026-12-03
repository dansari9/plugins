#include "Vibrate.h"
#include "RingsFace.h"

using namespace juce;
namespace
{
constexpr int W = 680, H = 920;
struct Dial : Slider
{
    void paint(Graphics &) override {} // All artwork shares the design-space transform.
    Dial()
    {
        setName("bloom");
        setComponentID("bloom");
        setTitle("bloom");
        setWantsKeyboardFocus(true);
        setSliderStyle(RotaryHorizontalDrag);
        setTextBoxStyle(NoTextBox, false, 0, 0);
        setRange(0, 100, 1);
        setMouseDragSensitivity(400);
        setVelocityBasedMode(false);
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
};
class Editor final : public AudioProcessorEditor, public Timer
{
  public:
    explicit Editor(VibrateProcessor &p) : AudioProcessorEditor(p), proc(p)
    {
        setOpaque(true);
        addAndMakeVisible(layer);
        layer.setBounds(0, 0, W, H);
        macro.setBounds(32, 746, 616, 142);
        layer.addAndMakeVisible(macro);
        auto gesture = [this](bool start)
        {
            for (size_t i = 0; i < vibrate::numControls; ++i)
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
    }
    void paint(Graphics &g) override
    {
        g.addTransform(layer.getTransform());
        static const Image background = rings::mesh();
        g.drawImage(background, Rectangle<float>(0, 0, W, H));
        rings::orb(g, macro.getValue() / 100, motion);
        rings::arcDial(g, roundToInt(macro.getValue()));
        g.setColour(rings::white());
        g.setFont(rings::font(31));
        g.drawSingleLineText("vibrate", W / 2, 66, Justification::centred);
    }
    VibrateProcessor &proc;
    Component layer;
    Dial macro;
    vibrate::Controls shown{};
    rings::Motion motion;
    bool inGesture = false, animated = false;
};
} // namespace
AudioProcessorEditor *VibrateProcessor::createEditor()
{
    return new Editor(*this);
}

#include "Arsonist.h"
#include "BinaryData.h"

// PLACEHOLDER (step dsp): the page and the name, so the plug-in opens and validates. The real editor (the cabin on top,
// one slim row of preset stepper, A/B and the drive, tone and output dials) replaces this file.
namespace
{
class ArsonistEditor : public juce::AudioProcessorEditor
{
public:
    explicit ArsonistEditor(ArsonistProcessor& p) : AudioProcessorEditor(p)
    {
        setOpaque(true);
        setSize(1120, 842);
    }
    void paint(juce::Graphics& g) override
    {
        static const auto face = juce::Typeface::createSystemTypefaceFor(BinaryData::GeistMonoSemiBold_ttf, BinaryData::GeistMonoSemiBold_ttfSize);
        g.fillAll(juce::Colour(0xff0d0d0d));
        g.setColour(juce::Colour(0xff7a7a7a));
        g.setFont(juce::Font(juce::FontOptions(face).withHeight(14)));
        g.drawText("arsonist", getLocalBounds().reduced(16), juce::Justification::bottomLeft);
    }
};
} // namespace

juce::AudioProcessorEditor* ArsonistProcessor::createEditor() { return new ArsonistEditor(*this); }

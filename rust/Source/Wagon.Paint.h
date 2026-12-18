// JUCE paint wrapper for the rear three-quarter wagon pure-ASCII visualizer (Wagon.h).
// At 1120x512 (1x) and 2240x1024 (2x) uses the baked site Geist Mono atlas (Wagon.Data.h) for 0-pixel-diff parity;
// at any other scale dynamically rasterizes Geist Mono SemiBold into the 4-level masks once per size.
#pragma once
#include "Wagon.h"
#include <juce_graphics/juce_graphics.h>

namespace rust::wagon
{

class Painter
{
public:
    Painter() = default;
    explicit Painter(juce::Typeface::Ptr geistMonoSemiBold) : face(std::move(geistMonoSemiBold)) {}

    void setTypeface(juce::Typeface::Ptr geistMonoSemiBold)
    {
        face = std::move(geistMonoSemiBold);
        image = {};
    }
    void invalidate() { compositor.invalidate(); }

    void paint(juce::Graphics& g, juce::Rectangle<int> area, const Grid& grid)
    {
        if (area.isEmpty()) return;
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int wide = juce::jmax(1, juce::roundToInt((float) area.getWidth() * scale));
        const int high = juce::jmax(1, juce::roundToInt((float) area.getHeight() * scale));
        if (image.getWidth() != wide || image.getHeight() != high)
        {
            image = juce::Image(juce::Image::ARGB, wide, high, true, juce::SoftwareImageType());
            compositor.resize(wide, high);
            compositor.invalidate();
            if (compositor.needsMasks()) rasterise();
        }
        {
            jassert(juce::PixelARGB(255, 1, 2, 3).getNativeARGB() == 0xff010203u);
            const juce::Image::BitmapData pixels(image, juce::Image::BitmapData::readWrite);
            compositor.composite(grid, pixels.data, (std::ptrdiff_t) pixels.lineStride);
        }
        g.drawImageTransformed(
            image,
            juce::AffineTransform::scale((float) area.getWidth() / (float) wide, (float) area.getHeight() / (float) high)
                .translated((float) area.getX(), (float) area.getY()));
    }

private:
    void rasterise()
    {
        if (face == nullptr) return;
        const int tw = compositor.tileWidth(), th = compositor.tileHeight();
        const float size = (float) compositor.fontSize();
        const juce::Font font(juce::FontOptions(face).withPointHeight(size));
        juce::Image tile(juce::Image::SingleChannel, tw, th, true, juce::SoftwareImageType());
        for (int k = 1; k < data::glyphCount; ++k)
        {
            tile.clear(tile.getBounds());
            if (const auto id = face->getNominalGlyphForCodepoint((juce::juce_wchar) data::glyphs[k]))
            {
                juce::Graphics tg(tile);
                tg.setColour(juce::Colours::white);
                tg.setFont(font);
                const std::uint16_t at = (std::uint16_t) *id;
                const juce::Point<float> origin { (float) compositor.cellWidth() * 0.5f - 0.3f * size, (float) compositor.baseline() };
                tg.getInternalContext().drawGlyphs({ &at, 1 }, { &origin, 1 }, {});
            }
            const juce::Image::BitmapData alpha(tile, juce::Image::BitmapData::readOnly);
            std::uint8_t* mask = compositor.glyphMask(k);
            for (int y = 0; y < th; ++y)
                for (int x = 0; x < tw; ++x)
                    mask[y * tw + x] = *alpha.getPixelPointer(x, y);
        }
        compositor.quantise();
    }

    juce::Typeface::Ptr face;
    juce::Image image;
    Compositor compositor;
};

} // namespace rust::wagon

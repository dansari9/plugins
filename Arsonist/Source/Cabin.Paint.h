// The JUCE side of the cabin: every paint recomposites only the cells that changed (straight into the image's pixels)
// and draws the image. At 1120 x 742 device pixels and at twice that the glyph masks are Astra's atlas (Cabin.Data.h);
// at any other size Geist Mono SemiBold is rasterised into the Compositor's masks once and cut to his four levels.
// The grid itself comes from Cabin.h, which has no JUCE in it.
//
//   arsonist::cabin::Cabin cabin;                                  // members of the visualizer component
//   arsonist::cabin::Painter painter { semiBoldTypeface };
//   void paint (juce::Graphics& g) override { painter.paint (g, getLocalBounds(), cabin.frame (drive, tone, db, env, hit, seconds)); }
//
// Keep the area 160 : 106 (1120 x 742 at 1x) so the cells stay 1 : 2. Nothing is allocated in paint() unless the
// area's size in device pixels changed.
#pragma once
#include "Cabin.h"
#include <juce_graphics/juce_graphics.h>

namespace arsonist { namespace cabin {

class Painter
{
public:
    Painter() = default;
    explicit Painter (juce::Typeface::Ptr geistMonoSemiBold) : face (std::move (geistMonoSemiBold)) {}

    void setTypeface (juce::Typeface::Ptr geistMonoSemiBold)
    {
        face = std::move (geistMonoSemiBold);
        image = {};
    }
    void invalidate() { compositor.invalidate(); } // recomposite every cell on the next paint

    void paint (juce::Graphics& g, juce::Rectangle<int> area, const Grid& grid)
    {
        if (area.isEmpty()) return;
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const int wide = juce::jmax (1, juce::roundToInt ((float) area.getWidth() * scale)), high = juce::jmax (1, juce::roundToInt ((float) area.getHeight() * scale));
        if (image.getWidth() != wide || image.getHeight() != high)
        {
            image = juce::Image (juce::Image::ARGB, wide, high, true, juce::SoftwareImageType()); // software: the cells are written in place
            compositor.resize (wide, high);
            compositor.invalidate();
            if (compositor.needsMasks()) rasterise(); // not at 1x and 2x of 1120 x 742: there the masks are Astra's atlas
        }
        {
            // the compositor writes opaque 0xffRRGGBB words, which is PixelARGB on every machine JUCE's desktop targets run on
            jassert (juce::PixelARGB (255, 1, 2, 3).getNativeARGB() == 0xff010203u);
            const juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readWrite);
            compositor.composite (grid, pixels.data, (std::ptrdiff_t) pixels.lineStride);
        }
        g.drawImageTransformed (image, juce::AffineTransform::scale ((float) area.getWidth() / (float) wide, (float) area.getHeight() / (float) high)
                                           .translated ((float) area.getX(), (float) area.getY()));
    }

private:
    // One alpha mask per glyph, the cell's top left at 0,0: Geist Mono's advance is 0.6 em, so the glyph is centred by
    // starting 0.3 em left of the cell's middle, on the baseline Astra's renderer used (12/14 of the way down the cell).
    void rasterise()
    {
        if (face == nullptr) return;
        const int tw = compositor.tileWidth(), th = compositor.tileHeight();
        const float size = (float) compositor.fontSize();
        const juce::Font font (juce::FontOptions (face).withPointHeight (size));
        juce::Image tile (juce::Image::SingleChannel, tw, th, true, juce::SoftwareImageType());
        for (int k = 1; k < data::glyphCount; ++k)
        {
            tile.clear (tile.getBounds());
            if (const auto id = face->getNominalGlyphForCodepoint ((juce::juce_wchar) data::glyphs[k]))
            {
                juce::Graphics tg (tile);
                tg.setColour (juce::Colours::white);
                tg.setFont (font);
                const std::uint16_t at = (std::uint16_t) *id;
                const juce::Point<float> origin { (float) compositor.cellWidth() / 2 - 0.3f * size, (float) compositor.baseline() };
                tg.getInternalContext().drawGlyphs ({ &at, 1 }, { &origin, 1 }, {});
            }
            const juce::Image::BitmapData alpha (tile, juce::Image::BitmapData::readOnly);
            std::uint8_t* mask = compositor.mask (k);
            for (int y = 0; y < th; ++y)
                for (int x = 0; x < tw; ++x) mask[y * tw + x] = *alpha.getPixelPointer (x, y);
        }
        compositor.quantise(); // Astra's four coverage levels
    }

    juce::Typeface::Ptr face;
    juce::Image image;
    Compositor compositor;
};

}} // namespace arsonist::cabin

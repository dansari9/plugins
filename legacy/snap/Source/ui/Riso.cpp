#include "Riso.h"
#include "Braille.h"
#include "Layout.h"
#include "RisoData.h"
#include "Style.h"

using namespace juce;

namespace snap::ui::riso
{
namespace
{
bool isAccent(Colour c) { return (c.getARGB() & 0xffffff) == (colours::accent.getARGB() & 0xffffff); }

// The bright neutrals print in paper ink, as far up from the background as they were.
Colour paperFor(Colour c)
{
    const auto rgb = c.getARGB() & 0xffffff;
    if (rgb != (colours::primary.getARGB() & 0xffffff) && rgb != (colours::secondary.getARGB() & 0xffffff))
        return c;
    const float t = jmin(1.0f, (float) (c.getRed() - 13) / (236 - 13));
    return colours::bg.interpolatedWith(paper, t).withAlpha(c.getAlpha());
}

constexpr int bayer4[4][4] { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
} // namespace

const Image& field()
{
    static const Image image = ImageFileFormat::loadFrom(RisoData::field_png, (size_t) RisoData::field_pngSize);
    return image;
}

Colour ink(Colour c, Point<float> p)
{
    if (!isAccent(c))
        return paperFor(c);
    const auto& f = field();
    return f.getPixelAt(jlimit(0, f.getWidth() - 1, (int) p.x), jlimit(0, f.getHeight() - 1, (int) p.y)).withAlpha(c.getAlpha());
}

Colour inkAt(const Component& c) { return ink(colours::accent, layerOffset(c) + c.getLocalBounds().getCentre().toFloat()); }

void use(Graphics& g, Colour c)
{
    if (!isAccent(c))
        return g.setColour(paperFor(c));
    g.setFillType(FillType(field(), AffineTransform::translation(-Braille::origin.x, -Braille::origin.y)));
    g.setOpacity(c.getFloatAlpha());
}

// Kept minimal for PresetBrowser and Riso tests; the family editor uses clean #0d0d0d.
const Image& backdrop()
{
    static const Image image = [] {
        Image im(Image::RGB, layout::width, layout::height, false);
        im.clear(im.getBounds(), colours::bg);
        Image::BitmapData d(im, Image::BitmapData::readWrite);
        // Tactile grain: a sparse ordered-dither / hash pick of background pixels, lifted a few levels.
        const auto lift = (uint8) (13 + grainLift);
        const Colour lifted { lift, lift, lift };
        for (int y = 0; y < im.getHeight(); ++y)
            for (int x = 0; x < im.getWidth(); ++x)
                if (bayer4[y % 4][x % 4] == 15 && ((uint32) x * 73856093u ^ (uint32) y * 19349663u) % 100 < 45)
                    d.setPixelColour(x, y, lifted);
        return im;
    }();
    return image;
}

const Image& texture(Module m)
{
    static const std::array<Image, 6> images = [] {
        const std::pair<const char*, int> data[] { { RisoData::viz0_png, RisoData::viz0_pngSize }, { RisoData::viz1_png, RisoData::viz1_pngSize },
                                                   { RisoData::viz2_png, RisoData::viz2_pngSize }, { RisoData::viz3_png, RisoData::viz3_pngSize },
                                                   { RisoData::viz4_png, RisoData::viz4_pngSize }, { RisoData::viz5_png, RisoData::viz5_pngSize } };
        std::array<Image, 6> a;
        for (size_t i = 0; i < a.size(); ++i)
            a[i] = ImageFileFormat::loadFrom(data[i].first, (size_t) data[i].second);
        return a;
    }();
    return images[(size_t) m];
}
} // namespace snap::ui::riso

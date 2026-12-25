#pragma once

#include <cstring>
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>

namespace maxout
{
// Exact SVG from shared/hummingbird-corner.svg (viewBox="0 0 38.4 32.4", body #6a6a6a, flower #FF3326).
inline constexpr const char* kHummingbirdCornerSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="38.4" height="32.4" viewBox="0 0 38.4 32.4" role="img"><title>Max Out hummingbird</title><g transform="translate(0.7 0.7) scale(1)"><g fill="#6a6a6a"><path d="M0 0h1.8l2 3.3h-1.8Z"/><path d="M3.7 0h1.8l2 3.3h-1.8Z"/><path d="M1.7 4.3h1.8l2.1 3.45h-1.8Z"/><path d="M5.4 4.3h1.8l2.1 3.45h-1.8Z"/><path d="M9.1 4.3h1.8l2.1 3.45h-1.8Z"/><path d="M5.9 8.8h1.8l2 3.4h-1.8Z"/><path d="M9.6 8.8h1.8l2 3.4h-1.8Z"/><path d="M14.2 10.8H16.9V12.05H14.2ZM18.9 10.9Q16.7 6.2 22 6.2V7.6Q18.7 7.6 20.5 10.9Z"/><path d="M22.8 8.05A2.1 2.1 0 1 1 22.79 8.05ZM22.8 9.35A.8 .8 0 1 0 22.81 9.35Z" fill-rule="evenodd"/><rect x="25.8" y="9.5" width="5.2" height="1.35"/><g id="flower" fill="#FF3326"><g transform="rotate(0 34.35 10.1)"><rect x="33.65" y="7.65" width="1.4" height="3.3"/></g><g transform="rotate(72 34.35 10.1)"><rect x="33.65" y="7.65" width="1.4" height="3.3"/></g><g transform="rotate(144 34.35 10.1)"><rect x="33.65" y="7.65" width="1.4" height="3.3"/></g><g transform="rotate(216 34.35 10.1)"><rect x="33.65" y="7.65" width="1.4" height="3.3"/></g><g transform="rotate(288 34.35 10.1)"><rect x="33.65" y="7.65" width="1.4" height="3.3"/></g></g><path d="M20.3 12.8h1.8l-2.65 4.2h-1.8Z"/><rect x="13.5" y="13.37" width="3.65" height="1.19"/><rect x="13.5" y="15.48" width="3.65" height="1.19"/><path d="M13 13.3C11.9 14.5 11.7 16 12.1 17H10.45Q9.7 15.3 11.2 13.3Z"/><path d="M9.3 18.35h1.82l-2.2 3.55h-1.82Z"/><path d="M12.85 18.35h1.82l-2.2 3.55h-1.82Z"/><path d="M16.4 18.35h1.82l-2.2 3.55h-1.82Z"/><path d="M7.55 23.05h1.82l-2.2 3.55h-1.82Z"/><path d="M11.1 23.05h1.82l-2.2 3.55h-1.82Z"/><path d="M4.45 27.65H6.35L7.25 29.7L8.25 27.65H10.1L8.2 31H6.22Z"/></g></g></svg>)svg";

// Draws the corner hummingbird logo just left of right-aligned "maxout.cc" on the header row,
// preserving the 38.4 / 32.4 SVG viewBox aspect ratio (16.0 x 13.5 design px, 7.0 design px gap
// to the left edge of 'm', vertically centred on the "maxout.cc" Geist Mono ink box).
struct HummingbirdLogo
{
    static constexpr double viewBoxW = 38.4;
    static constexpr double viewBoxH = 32.4;
    static constexpr double designHeight = 13.5;
    static constexpr double designWidth = designHeight * (viewBoxW / viewBoxH); // 16.0 design px
    static constexpr double designGap = 7.0;
    static constexpr int brandLabelChars = 9; // "maxout.cc"

    std::unique_ptr<juce::Drawable> drawable =
        juce::Drawable::createFromImageData(kHummingbirdCornerSvg, std::strlen(kHummingbirdCornerSvg));

    static juce::Rectangle<float> boundsInDesign(int brandRightCol, int headerRow, double cellW, double cellH) noexcept
    {
        const int startCol = brandRightCol - brandLabelChars + 1;
        const double em = cellW / 0.6; // Geist Mono Regular: 600 / 1000 em advance
        const double mInkLeft = static_cast<double>(startCol) * cellW + 0.04 * em; // 'm' LSB = 40 / 1000 em
        const double birdLeft = mInkLeft - designGap - designWidth;

        const double rowTop = static_cast<double>(headerRow) * cellH;
        const double baselineY = rowTop + 0.5 * (cellH - 1.3 * em) + 1.005 * em;
        // "maxout.cc" ink spans [-0.012, +0.654] em relative to baseline; midpoint is baselineY - 0.321 * em.
        const double inkCentreY = baselineY - 0.321 * em;
        const double birdTop = inkCentreY - 0.5 * designHeight;

        return { static_cast<float>(birdLeft),
                 static_cast<float>(birdTop),
                 static_cast<float>(designWidth),
                 static_cast<float>(designHeight) };
    }

    void paint(juce::Graphics& g,
               int brandRightCol,
               int headerRow,
               double cellW,
               double cellH,
               double scaleX,
               double scaleY) const
    {
        if (drawable == nullptr)
            return;

        const auto design = boundsInDesign(brandRightCol, headerRow, cellW, cellH);
        const juce::Rectangle<float> dest(design.getX() * static_cast<float>(scaleX),
                                          design.getY() * static_cast<float>(scaleY),
                                          design.getWidth() * static_cast<float>(scaleX),
                                          design.getHeight() * static_cast<float>(scaleY));
        const auto transform = juce::AffineTransform::scale(dest.getWidth() / static_cast<float>(viewBoxW),
                                                            dest.getHeight() / static_cast<float>(viewBoxH))
                                   .translated(dest.getX(), dest.getY());
        drawable->draw(g, 1.0f, transform);
    }
};
} // namespace maxout

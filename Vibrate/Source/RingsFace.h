// Native drawing in the site's 680 x 920 design space.
#pragma once
#include "BinaryData.h"
#include "Feed.h"
#include <juce_graphics/juce_graphics.h>

namespace rings
{
using namespace juce;
constexpr double pi = MathConstants<double>::pi;
inline double unit(double v)
{
    return jlimit(0., 1., v);
}
inline double smooth(double v)
{
    v = unit(v);
    return v * v * (3 - 2 * v);
}
inline Colour white(double alpha = 1)
{
    return Colours::white.withAlpha(float(unit(alpha)));
}
inline Font font(float em)
{
    static auto face =
        Typeface::createSystemTypefaceFor(BinaryData::InterVariable_ttf, BinaryData::InterVariable_ttfSize);
    return Font(FontOptions(face).withPointHeight(em));
}
inline void dot(Graphics &g, double x, double y, double radius, double alpha)
{
    g.setColour(white(alpha));
    g.fillEllipse(float(x - radius), float(y - radius), float(2 * radius), float(2 * radius));
}
inline void label(Graphics &g, String s, float em, int x, int y, int w, bool centred = true)
{
    g.setFont(font(em));
    g.drawText(s, x, y, w, int(em * 1.5), centred ? Justification::centred : Justification::centredLeft);
}
inline vibrate::Controls bloom(double percent)
{
    const auto gate = [percent](double a, double b, double peak)
    { return std::round(10 * peak * smooth((percent - a) / (b - a))) / 10; };
    return {gate(26, 94, 70),  gate(8, 58, 60), gate(16, 84, 75),
            gate(44, 100, 60), gate(4, 66, 85), gate(0, 30, 100)};
}
inline Image mesh()
{
    struct Field
    {
        double x, y, r, a, sx, sy;
        uint32 rgb;
    };
    constexpr Field fields[]{{.14, .10, .95, .95, 1, .85, 0xf0844a}, {.38, .30, .55, .7, 1, 1, 0xf39a5f},
                             {.95, .06, .75, .9, 1, 1, 0xddd6d4},    {.70, .48, .48, .85, 1, 1, 0xc3d29a},
                             {.54, .47, .30, .75, 1, 1, 0xecdca0},   {.14, .58, .55, .8, 1, 1, 0xf2b39e},
                             {.94, .70, .55, .6, 1, 1, 0xb8bfa4},    {.50, .98, .70, .95, 1.2, .8, 0x9d8fd0},
                             {.88, .96, .45, .7, 1, 1, 0xb9b2cf},    {.08, .88, .45, .7, 1, 1, 0xc7a7c4}};
    Image image(Image::RGB, 340, 460, false, SoftwareImageType());
    Image::BitmapData data(image, Image::BitmapData::writeOnly);
    for (int y = 0; y < 460; ++y)
        for (int x = 0; x < 340; ++x)
        {
            double u = x / 340., v = y / 460.;
            double rgb[]{217, 199, 192};
            for (auto f : fields)
            {
                double dx = (u - f.x) / (1.16 * f.r * f.sx), dy = (v - f.y) * 920 / (680 * 1.16 * f.r * f.sy);
                double t = dx * dx + dy * dy, alpha = f.a * std::exp(-3.2 * t) * jmax(0., 1 - t * t);
                for (int i = 0; i < 3; ++i)
                    rgb[i] += alpha * ((int)((f.rgb >> (16 - 8 * i)) & 255) - rgb[i]);
            }
            double veil = .42 * unit((std::hypot((u - .5) / .78, (v - .46) / .72) - .58) / .42);
            data.setPixelColour(x, y,
                                Colour(uint8(rgb[0] + veil * (236 - rgb[0])), uint8(rgb[1] + veil * (233 - rgb[1])),
                                       uint8(rgb[2] + veil * (236 - rgb[2]))));
        }
    return image;
}

struct Motion
{
    double spin = 0, flutter = 0, pan = 0, depth = 0, twist = 0, twistLR = 0, haze = 0, pulse = 0;
    void advance(const vibrate::Frame &f, double dt, double amount)
    {
        auto follow = [dt](double &current, double target, double tau)
        { current += (target - current) * (1 - std::exp(-dt / tau)); };
        follow(flutter,
               unit(.6 * std::sqrt(f.energy[0]) / .03 +
                    .4 * (std::abs(f.pitchStep[0]) + std::abs(f.pitchStep[1])) * 220),
               .12);
        double l = std::sqrt(f.leftEnergy), r = std::sqrt(f.rightEnergy);
        follow(pan, jlimit(-1., 1., 9.1 * f.panGain - 1.05 * (l - r) / (l + r + .001)), .35);
        follow(depth, unit(std::sqrt(f.energy[2]) / .04 + std::abs(f.gapSeconds) * 700), .2);
        follow(twist, unit((f.phaseHz[0] + f.phaseHz[1]) / 2500), .5);
        follow(twistLR, jlimit(-1., 1., (f.phaseHz[0] - f.phaseHz[1]) / 900), .5);
        follow(haze, unit(std::sqrt(f.energy[4]) / .06), .2);
        follow(pulse, unit(std::sqrt(f.midEnergy) / .24 * (.55 + .45 * f.mixGain) + 4 * std::sqrt(f.energy[5])), .07);
        spin += dt * (.05 + .42 * std::pow(amount, 1.1)) *
                smooth((std::sqrt(f.midEnergy + .5 * (l * l + r * r)) - .004) / .06);
    }
};
inline double hash(int seed)
{
    double n = std::sin(seed * 127.1 + 311.7) * 43758.5453;
    return n - std::floor(n);
}

inline void orb(Graphics &g, double amount, const Motion &m)
{
    for (bool vertical : {false, true})
    {
        ColourGradient line(white(0), 0, 0, white(0), vertical ? 0.f : 680.f, vertical ? 700.f : 0.f, false);
        line.addColour(.25, white(.2));
        line.addColour(.75, white(.2));
        g.setGradientFill(line);
        if (vertical)
            g.fillRect(339.5f, 0.f, 1.f, 700.f);
        else
            g.fillRect(0.f, 383.5f, 680.f, 1.f);
    }
    double open = smooth(amount / .14), spread = .05 + .95 * std::pow(amount, .62);
    double radius = 168 * spread * (1 + .035 * m.pulse), cx = 340 + 10 * m.pan * amount;
    auto project = [&](double x, double y, double z, double r, double alpha)
    {
        double yy = y * std::cos(.4) - z * std::sin(.4), zz = y * std::sin(.4) + z * std::cos(.4);
        double p = 3.4 / (3.4 - zz), front = unit((zz + 1.2) / 2.4);
        double px = cx + radius * p * (x * std::cos(-.46) - yy * std::sin(-.46));
        double py = 384 - radius * p * (x * std::sin(-.46) + yy * std::cos(-.46));
        r *= p * (.75 + .75 * front) * (.7 + .3 * spread);
        alpha *= open * (.22 + .78 * std::pow(front, 1.3)) * (.85 + .15 * m.pulse);
        dot(g, px, py, r * 2.3, alpha * .07);
        dot(g, px, py, r, alpha);
    };
    double curl = smooth((amount - .1) / .55), lift = smooth((amount - .35) / .65);
    double end = (.95 - .09 * curl) * pi, twist = (1.5 + .8 * m.twist) * std::pow(amount, .8);
    double north = 0, east = 0;
    for (int i = 0; open > 0 && i < 65; ++i)
    {
        double u = i / 49., phi = end, turn = twist, fade = 1;
        if (i < 50)
        {
            phi = .08 * pi + (end - .08 * pi) * (1 - std::pow(1 - u, 1.7));
            turn *= u;
        }
        else
        {
            double tip = (i - 49) / 15., psi = (3.9 + .5 * m.twist) * curl * std::pow(tip, 1.1);
            double step = (.05 - .022 * tip) * (.4 + .6 * curl);
            north += std::cos(psi) * step;
            east += std::sin(psi) * step;
            phi = jmin(end + north, .99 * pi);
            turn += east / jmax(.12, std::sin(phi));
            fade = (1 - .3 * tip) * (.35 + .65 * curl);
        }
        for (int k = 0; k < 23; ++k)
        {
            double breeze = std::sin(k * .83 + m.spin * 1.4 + u * 4), peel = jmax(0., u - 1) * lift;
            double th = k * 2 * pi / 23 + m.spin + turn + .085 * lift * u * breeze + peel * .38 -
                        m.twistLR * .25 * std::cos(phi);
            double fl = 1 + .028 * m.flutter * std::sin(hash(k * 64 + i) * 2 * pi + m.spin * 23 + i * .7);
            auto strand = [&](double angle, double alpha)
            {
                project(std::cos(angle) * std::sin(phi) * fl, -std::cos(phi) * fl + peel * (.10 + .035 * breeze),
                        std::sin(angle) * std::sin(phi) * fl, 1 + peel * .4 + .045 * lift * breeze,
                        fade * (1 + peel * .55) * alpha);
            };
            if (m.depth > .04)
                strand(th - .11 * m.depth - .02, .32 * m.depth);
            strand(th, 1);
        }
    }
    for (int i = 0; m.haze > .02 && i < 200; ++i)
    {
        double y = 1 - 2 * hash(i + 7), a = hash(i + 91) * 2 * pi + m.spin * (.35 + .3 * hash(i));
        double sh = 1.16 + .42 * hash(i + 3), r = std::sqrt(1 - y * y) * sh;
        project(r * std::cos(a), y * sh, r * std::sin(a), .7, .5 * m.haze);
    }
    double closed = 1 - smooth(amount / .5);
    float halo = float((22 + 30 * closed) * (1 + .18 * m.pulse));
    ColourGradient glow(white(.28 + .6 * closed), float(cx), 384, white(0), float(cx) + halo, 384, true);
    glow.addColour(.5, white(.04 + .08 * closed));
    g.setGradientFill(glow);
    g.fillEllipse(float(cx) - halo, 384 - halo, 2 * halo, 2 * halo);
    dot(g, cx, 384, 1.6 + 3.6 * closed, .55 + .45 * closed);
}

inline void arcDial(Graphics &g, int value)
{
    g.setColour(white());
    label(g, String(value), 86, 0, 618, 680);
    for (double n = std::ceil((value - 40) / 2.5) * 2.5; n <= value + 40; n += 2.5)
    {
        double d = n - value, a = d * .013, fade = std::pow(jmax(0., std::cos(std::abs(d) * pi / 80)), 1.3);
        bool ghost = n < 0 || n > 100, major = !ghost && roundToInt(n * 2) % 50 == 0,
             half = !ghost && roundToInt(n * 2) % 25 == 0;
        double len = major ? 30 : half ? 21 : 14;
        auto point = [a](double r)
        { return Point<float>(float(340 + r * std::sin(a)), float(1328 - r * std::cos(a))); };
        g.setColour(white(fade * (ghost ? .13 : n <= value ? .9 : .42)));
        g.drawLine({point(520), point(520 + len)}, major ? 2.6f : half ? 2.f : 1.6f);
        if (major)
        {
            auto p = point(498);
            label(g, String(int(n)), 15, int(p.x) - 24, int(p.y) - 9, 48);
        }
    }
    g.setColour(white());
    g.fillRoundedRectangle(338.2f, 754, 3.6f, 60, 1.8f);
    dot(g, 409, 800, 24, .25);
    g.setColour(white(.52));
    g.drawEllipse(385, 776, 48, 48, 1.4f);
}
inline void scope(Graphics &g, int lane, double v)
{
    Path path;
    g.setColour(white(.9));
    switch (lane)
    {
    case 0:
        for (int x = -20; x <= 20; ++x)
        {
            float y = float(std::cos(x * pi / 40) * (1 + 8 * v) * std::sin(x * (.24 + .13 * v) - 2 * v));
            if (x == -20)
                path.startNewSubPath(-20, y);
            else
                path.lineTo(float(x), y);
        }
        break;
    case 1:
        g.drawLine(-19, 0, 19, 0, 1.5f);
        dot(g, 19 * (2 * v - 1), 0, 3.4, 1);
        break;
    case 2:
        for (int i = 0; i < 5; ++i)
            dot(g, -18 + (6 + 3 * v) * i, 0, 3.3 - .43 * i, i == 0 ? 1 : .16 + v * (1 - i / 6.));
        break;
    case 3:
        for (int sign : {-1, 1})
        {
            Path oval;
            oval.addEllipse(-12, -5, 24, 10);
            path.addPath(oval,
                         AffineTransform::rotation(float(sign * (.08 + .7 * v))).translated(float(sign * 5 * v), 0));
        }
        break;
    case 4:
        for (int sign : {-1, 1})
            for (int i = 0; i < 3; ++i)
            {
                float x = float(sign * (2 + i * (2 + 4 * v)));
                Path wave;
                wave.startNewSubPath(x, float(-6 + i));
                wave.quadraticTo(x + float(sign * (3 + 4 * v)), 0, x, float(6 - i));
                g.setColour(white(1 - .23 * i));
                g.strokePath(wave, PathStrokeType(1.5f));
            }
        break;
    case 5:
        for (int i = 0; i < 9; ++i)
        {
            double wet = unit(9 * v - i);
            dot(g, -20 + 5 * i, 0, 1 + .85 * wet, .32 + .68 * wet);
        }
        break;
    }
    g.strokePath(path, PathStrokeType(1.5f));
}
inline void knob(Graphics &g, int lane, double value, double motion)
{
    Graphics::ScopedSaveState save(g);
    g.addTransform(AffineTransform::translation(float(102 + 216 * (lane % 3)), float(350 + 316 * (lane / 3))));
    g.setColour(white(.94));
    label(g, vibrate::ids[size_t(lane)], 24, -46, -106, 140, false);
    float angle = float(1.25 * pi + 1.5 * pi * value / 100);
    auto arc = [&](float end, double alpha)
    {
        Path p;
        p.addCentredArc(0, 0, 47.5f, 47.5f, 0, float(1.25 * pi), end, true);
        g.setColour(white(alpha));
        g.strokePath(p, PathStrokeType(3.25f, PathStrokeType::curved, PathStrokeType::rounded));
    };
    arc(float(2.75 * pi), .24);
    arc(angle, 1);
    g.setGradientFill(ColourGradient(white(.38), -20, -35, white(.08), 15, 35, false));
    g.fillEllipse(-36.25f, -36.25f, 72.5f, 72.5f);
    g.setColour(white(.65));
    g.drawEllipse(-36.25f, -36.25f, 72.5f, 72.5f, 2);
    g.setColour(white());
    g.drawLine(12.5f * std::sin(angle), -12.5f * std::cos(angle), 30 * std::sin(angle), -30 * std::cos(angle), 4);
    label(g, String(roundToInt(value)), 16, -40, 51, 80);
    g.addTransform(AffineTransform::translation(80, 0));
    scope(g, lane, unit(value / 100 + motion));
}
} // namespace rings

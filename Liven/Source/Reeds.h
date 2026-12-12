// The Liven face: the site panel's 132 x 47 character grid and its reed bed, with no JUCE in it.
// A line-by-line port of the site's reed option (reeds-core2.js + o11.js), its grid (ascii.js Grid, drawDial),
// its meter "feel" (orbs.js Feel) and the bloom macro (macro.js). Dots live in a 264 x 188 space, two across
// and four down per cell, each with its own ink and radius (percent of a cell's width).
#pragma once

#include "Feed.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace liven::face
{
constexpr int cols = 132, rows = 47;
constexpr double pi = 3.141592653589793;
using Ink = std::uint32_t; // 0xRRGGBB

namespace ink
{
constexpr Ink page = 0x0d0d0d, white = 0xececec, light = 0xbcbcbc, grey = 0x7a7a7a, dark = 0x454545, rule = 0x2a2a2a,
              red = 0xff3d1f, kick = 0x5a5a5a, rust = 0xa44838, ash = 0x77746b, asleepNear = 0x575650,
              asleepFar = 0x454640, dial = 0xffc83d, faceLight = 0x2d2c30, faceDark = 0x201f23;
}

inline double round(double x) { return std::floor(x + .5); } // Math.round
inline double clamp(double x, double a = 0, double b = 1) { return std::min(b, std::max(a, x)); }
inline double smooth(double x)
{
    x = clamp(x);
    return x * x * (3 - 2 * x);
}

// One master amount (0..100) -> pitch, pan, delay, phase, side, mix along the bloom curve.
inline Controls bloom(double percent)
{
    const auto gate = [percent](double a, double b, double peak)
    { return std::round(10 * peak * smooth((percent - a) / (b - a))) / 10; };
    return { gate(26, 94, 70), gate(8, 58, 60), gate(16, 84, 75), gate(44, 100, 60), gate(4, 66, 85), gate(0, 30, 100) };
}

struct Dot
{
    Ink ink = 0;
    std::uint8_t radius = 0; // 0: no dot
};
struct Text
{
    double x; // in cells; a half cell when an odd remainder is centred
    int y;
    std::string s;
    Ink ink;
    bool bold;
};

// A braille cell (the site's Grid.braille): bit dy + 4 * dx lights the dot in column dx (0..1), row dy (0..3).
struct Braille
{
    int x, y;
    std::uint8_t bits;
    Ink ink;
};

struct Grid
{
    std::vector<Dot> dots = std::vector<Dot>(static_cast<std::size_t>(2 * cols * 4 * rows));
    std::vector<Text> text;
    std::vector<Braille> braille;
    std::array<bool, rows> rules {};

    void clear()
    {
        std::fill(dots.begin(), dots.end(), Dot {});
        text.clear();
        braille.clear();
        rules = {};
    }
    void dot(double dx, double dy, Ink c, int radius = 12)
    {
        if (dx < 0 || dx >= 2 * cols || dy < 0 || dy >= 4 * rows) return;
        dots[static_cast<std::size_t>(static_cast<int>(dy) * 2 * cols + static_cast<int>(dx))] = { c, static_cast<std::uint8_t>(radius) };
    }
    const Dot& at(int dx, int dy) const { return dots[static_cast<std::size_t>(dy * 2 * cols + dx)]; }
    void put(double x, int y, const std::string& s, Ink c, bool bold = false)
    {
        // Text owns its cells: any dots under it go, as Grid.put does.
        const int from = static_cast<int>(std::floor(x)), to = static_cast<int>(std::ceil(x + static_cast<double>(s.size())));
        for (int cx = std::max(0, from); cx < std::min(cols, to); ++cx)
            for (int k = 0; k < 8 && y >= 0 && y < rows; ++k)
                dots[static_cast<std::size_t>((4 * y + k / 2) * 2 * cols + 2 * cx + k % 2)] = {};
        text.push_back({ x, y, s, c, bold });
    }
    // Centred in w cells; an odd remainder centres on the half cell.
    void centre(int x, int w, int y, const std::string& s, Ink c, bool bold = false)
    {
        const int len = static_cast<int>(s.size());
        put(x + std::floor((w - len) / 2.0) + ((w - len) % 2 != 0 ? .5 : 0), y, s, c, bold);
    }
    void right(int x, int y, const std::string& s, Ink c, bool bold = false) { put(x - static_cast<int>(s.size()) + 1, y, s, c, bold); }
    void rule(int y) { rules[static_cast<std::size_t>(y)] = true; }
    // The site's Grid.meter: w cells of braille, two dot columns each, dot rows from..to - 1; the first
    // round(fraction * 2 w) columns in `on`, the rest in the rule's ink.
    void meter(int x, int y, int w, int from, int to, double fraction, Ink on)
    {
        const int lit = static_cast<int>(round(clamp(fraction) * 2 * w));
        for (int i = 0; i < w; ++i)
        {
            std::uint8_t offBits = 0, onBits = 0;
            for (int k = 2 * i; k < 2 * i + 2; ++k)
                for (int t = from; t < to; ++t)
                    (k < lit ? onBits : offBits) |= static_cast<std::uint8_t>(1 << (t + 4 * (k & 1)));
            // The lit dots take the cell, as the site's 'over' braille does.
            braille.push_back({ x + i, y, onBits != 0 ? onBits : offBits, onBits != 0 ? on : ink::rule });
        }
    }
};

// The master dial's cells (ascii.js knob) and its drawing (drawDial).
struct Rect
{
    int x, y, w, h;
};
constexpr Rect knob { 56, 33, 20, 12 };

inline void drawDial(Grid& g, double master, Ink colour = ink::dial, Rect rect = knob)
{
    const double cx = (rect.x + rect.w / 2.0) * 2 - .5, cy = rect.y * 4 + 20;
    const auto mark = [&](double angle, double r, Ink c, int size)
    { g.dot(round(cx + r * std::sin(angle)), round(cy - r * std::cos(angle)), c, size); };
    const auto angle = [](double t) { return (t - .5) * pi * 1.5; };
    // Sparse halftone on the dial face, leaving the needle at full contrast.
    for (int dy = -14; dy <= 14; dy++)
        for (int dx = -14; dx <= 14; dx++)
        {
            if (dx * dx + dy * dy > 192 || (dx + dy) % 3 != 0) continue;
            g.dot(round(cx + dx), round(cy + dy), dx - dy > 3 ? ink::faceLight : ink::faceDark, 8);
        }
    for (int i = 0; i <= 90; i++) mark(angle(i / 90.0), 16, i / 90.0 <= master ? colour : ink::dark, 13);
    for (int i = 0; i <= 24; i++) mark(angle(i / 24.0), 18, i % 6 == 0 ? ink::grey : ink::rule, 8);
    for (int r = 1; r <= 12; r++) mark(angle(master), r, ink::white, 12);
    g.centre(rect.x, rect.w, rect.y + 10, std::to_string(static_cast<int>(round(master * 100))) + "%", ink::white, true);
}

// The engine's meter frames as calm signals (orbs.js Feel): one-pole followers, quick up and slow down, all
// resting at 0 when nothing audible arrives.
struct Feel
{
    double flutter = 0, pan = 0, depth = 0, twist = 0, twistLR = 0, haze = 0, pulse = 0, activity = 0, env = 0;

    void update(const Frame* feed, double dt)
    {
        double tFlutter = 0, tPan = 0, tDepth = 0, tTwist = 0, tTwistLR = 0, tHaze = 0, tPulse = 0, tLevel = 0;
        if (feed != nullptr)
        {
            const auto rt = [](double x) { return std::sqrt(std::max(0.0, x)); };
            const auto& e = feed->energy;
            tFlutter = clamp(0.6 * rt(e[pitch]) / 0.03 + 0.4 * (std::abs(feed->pitchStep[0]) + std::abs(feed->pitchStep[1])) * 220);
            const double bal = (rt(feed->leftEnergy) - rt(feed->rightEnergy)) / (rt(feed->leftEnergy) + rt(feed->rightEnergy) + 1e-3);
            tPan = clamp(0.65 * feed->panGain * 14 - 0.35 * bal * 3, -1, 1);
            tDepth = clamp(rt(e[delay]) / 0.04 + std::abs(feed->gapSeconds) * 700);
            const double h0 = feed->phaseHz[0], h1 = feed->phaseHz[1];
            tTwist = clamp((h0 + h1) / 2 / 1250);
            tTwistLR = clamp((h0 - h1) / 900, -1, 1);
            tHaze = clamp(rt(e[side]) / 0.06);
            tLevel = rt(feed->midEnergy + 0.5 * (feed->leftEnergy + feed->rightEnergy));
            tPulse = clamp((rt(feed->midEnergy) / 0.24) * (0.55 + 0.45 * feed->mixGain) + 0.4 * rt(e[mix]) / 0.1);
        }
        const auto follow = [dt](double& value, double target, double up, double down)
        {
            const double tau = target > value ? up : down;
            value += (target - value) * (1 - std::exp(-dt / tau));
        };
        follow(flutter, tFlutter, 0.12, 0.5);
        follow(pan, tPan, 0.35, 0.6);
        follow(depth, tDepth, 0.2, 0.8);
        follow(twist, tTwist, 0.5, 0.9);
        follow(twistLR, tTwistLR, 0.5, 0.9);
        follow(haze, tHaze, 0.2, 0.9);
        follow(pulse, tPulse, 0.07, 0.35);
        follow(env, tLevel, 0.05, 1.6);
        activity = smooth((env - 0.004) / 0.06);
    }
};

// ---- reeds-core2.js ----
inline double noise(double i)
{
    const double a = std::sin(17.13 + i * 87.41) * 43758.54;
    return a - std::floor(a);
}

struct Perlin
{
    double value, dx, dy;
};

// Smooth 3D Perlin gradient noise and its x and y derivatives.
inline Perlin perlin3Grad(double x, double y, double z)
{
    // 12 isotropic gradients (the cube's edge directions).
    static constexpr int grads[12][3] { { 1, 1, 0 }, { -1, 1, 0 }, { 1, -1, 0 }, { -1, -1, 0 }, { 1, 0, 1 }, { -1, 0, 1 },
                                        { 1, 0, -1 }, { -1, 0, -1 }, { 0, 1, 1 }, { 0, -1, 1 }, { 0, 1, -1 }, { 0, -1, -1 } };
    const auto grad3 = [](int gx, int gy, int gz)
    {
        std::uint32_t n = static_cast<std::uint32_t>(gx) * 374761393u + static_cast<std::uint32_t>(gy) * 668265263u
                        + static_cast<std::uint32_t>(gz) * 2147483647u;
        n = n ^ (n >> 13);
        n = n * 1274126177u;
        n = n ^ (n >> 16);
        return grads[n % 12];
    };
    const double flx = std::floor(x), fly = std::floor(y), flz = std::floor(z);
    const int ix = static_cast<int>(flx), iy = static_cast<int>(fly), iz = static_cast<int>(flz);
    const double fx = x - flx, fy = y - fly, fz = z - flz;
    const double u = fx * fx * fx * (fx * (6 * fx - 15) + 10);
    const double v = fy * fy * fy * (fy * (6 * fy - 15) + 10);
    const double w = fz * fz * fz * (fz * (6 * fz - 15) + 10);
    const double du = 30 * fx * fx * (fx - 1) * (fx - 1);
    const double dv = 30 * fy * fy * (fy - 1) * (fy - 1);

    double val = 0, dpdx = 0, dpdy = 0;
    for (int dz = 0; dz <= 1; dz++)
    {
        const double wz = dz ? w : 1 - w;
        const double pz = fz - dz;
        for (int dy = 0; dy <= 1; dy++)
        {
            const double wy = dy ? v : 1 - v;
            const double dwy = dy ? dv : -dv;
            const double py = fy - dy;
            for (int dx = 0; dx <= 1; dx++)
            {
                const double wx = dx ? u : 1 - u;
                const double dwx = dx ? du : -du;
                const double px = fx - dx;
                const int* g = grad3(ix + dx, iy + dy, iz + dz);
                const double dot = g[0] * px + g[1] * py + g[2] * pz;
                val += wx * wy * wz * dot;
                dpdx += (dwx * dot + wx * g[0]) * wy * wz;
                dpdy += (dwy * dot + wy * g[1]) * wx * wz;
            }
        }
    }
    return { val, dpdx, dpdy };
}

struct Vec
{
    double x, z;
};
// 2D divergence-free curl velocity of the Perlin streamfunction.
inline Vec curlNoise(double x, double y, double z)
{
    const auto p = perlin3Grad(x, y, z);
    return { p.dy, -p.dx };
}
inline double scalarNoise(double x, double y, double z) { return perlin3Grad(x, y, z).value; }

// ---- o11.js ----
struct Plant
{
    int i;
    double x, y, h, z, sourceHeight, seed, grain;
    bool hasHead, rootTrail;
    double rest, phase, phase2, rate, amp, axisX, axisZ, col, row;
};
struct Sway
{
    double bend, depthBend, flutter;
};
struct Tip
{
    int i;
    double dx, dy; // the tip relative to the root
};

class Reeds
{
public:
    static constexpr int left = 4, right = 260, bottom = 182;
    static constexpr double wind = 1.1;
    static constexpr double cx = (knob.x + knob.w / 2.0) * 2 - .5;                             // 131.5
    static constexpr int hitLeft = knob.x * 2, hitRight = (knob.x + knob.w) * 2;                // 112..152
    static constexpr int hitTop = knob.y * 4, hitBottom = (knob.y + knob.h) * 4;                // 132..180
    static constexpr double clearY = hitTop + 23.5, clearRx = 29.5, clearRy = 27.5;             // the oval round dial and readout

    static bool inClearing(double x, double y)
    {
        if (x >= hitLeft - 1 && x <= hitRight && y >= hitTop - 1 && y <= hitBottom) return true;
        const double dx = (x - cx) / clearRx;
        const double dy = (y - clearY) / clearRy;
        return dx * dx + dy * dy <= 1;
    }

    Reeds()
    {
        // 1. Far rear bed: the full width behind the dial's clearing.
        for (int n = 0; n < 34; n++)
        {
            const double x = left + (n + .22 + .56 * noise(n + 18)) * (right - left) / 34;
            const double d = std::abs(x - cx);
            const double edge = d / 128;
            const bool behindDial = d < 38;
            const double y = behindDial ? 125 + 10 * noise(n + 83) : 112 + 16 * edge + 13 * noise(n + 83);
            const double h = behindDial ? 86 + 28 * noise(n + 500) : 82 + 24 * edge + 24 * noise(n + 500);
            const double z = behindDial ? .16 + .38 * noise(n + 715) : .06 + .30 * noise(n + 715);
            plant(x, y, h, z, (cx - x) * .0008, behindDial ? (n % 5 != 2) : (n % 4 != 1), !behindDial);
        }
        // 1b. Mid-rear arch behind the clearing's upper rim.
        for (int n = 0; n < 4; n++)
        {
            const double frac = (n + .25 + .5 * noise(n + 612)) / 4;
            const double x = cx - 28 + 56 * frac;
            const double y = 124 + 6 * noise(n + 631);
            const double h = 64 + 22 * noise(n + 649);
            const double z = .30 + .22 * noise(n + 671);
            plant(x, y, h, z, (cx - x) * .0014, n != 1, false);
        }
        // 2. Midground amphitheatre banks round both shoulders of the clearing.
        for (int n = 0; n < 16; n++)
            for (const int bank : { -1, 1 })
            {
                const int i = static_cast<int>(plants.size());
                const double u = (n + .22 + .56 * noise(i + 18)) / 16;
                const double d = 27 + 99 * u;
                const double x = cx + bank * d;
                const double y = 132 + 35 * std::pow(u, .76) + 9 * noise(i + 83);
                const double h = 74 + 38 * u + 20 * noise(i + 500);
                const double z = .36 + .32 * noise(i + 715);
                const double inward = -bank * (.05 + .14 * std::exp(-u * 2.5));
                plant(x, y, h, z, inward, i % 4 != 1, true);
            }
        // 3. Foreground flanking banks, rooted near the bottom rule.
        for (int n = 0; n < 11; n++)
            for (const int bank : { -1, 1 })
            {
                const int i = static_cast<int>(plants.size());
                const double u = (n + .22 + .56 * noise(i + 18)) / 11;
                const double d = 32.5 + 92.5 * u;
                const double x = cx + bank * d;
                const double y = 165 + 12 * noise(i + 83);
                const double h = 58 + 58 * u + 20 * noise(i + 500);
                const double z = .68 + .28 * noise(i + 715);
                const double inward = -bank * (.04 + .15 * std::exp(-u * 2.1));
                plant(x, y, h, z, inward, i % 4 != 1, true);
            }
        // 4. Low bottom-edge reeds: slender headless shoots by the readout, short headed ones further out.
        for (int n = 0; n < 7; n++)
            for (const int bank : { -1, 1 })
            {
                const int i = static_cast<int>(plants.size());
                const double d = 27 + n * 13.5 + 4 * noise(i + 18);
                const double x = cx + bank * d;
                const double y = 175 + 4 * noise(i + 83);
                const double h = n < 4 ? 29 + n * 4.5 + 8 * noise(i + 500) : 48 + (n - 4) * 5.5 + 10 * noise(i + 500);
                const double z = .79 + .20 * noise(i + 715);
                const bool hasHead = n >= 4 && (n != 5 || bank == 1);
                const double inward = -bank * (n < 4 ? .16 : .09);
                plant(x, y, h, z, inward, hasHead, true);
            }
        // Back to front, so foreground stalks overlap the rear ones.
        std::stable_sort(plants.begin(), plants.end(), [](const Plant& a, const Plant& b) { return a.z < b.z; });

        // Water marks from the far waterline down to the bottom margin, outside the clearing.
        for (int i = 0; i < 440; i++)
        {
            const double z = noise(i + 600);
            const double x = 5 + 252 * noise(i);
            const double y = 102 + 78 * std::pow(z, .74);
            if (noise(i + 1700) > .75) continue;
            for (int k = 0; k < 2 + 4 * z; k++)
                if (!inClearing(x + k, y)) water.push_back({ x + k, y });
        }
    }

    Sway motion(const Plant& p, const Controls& v, double t, const Feel& feel) const
    {
        const double delayN = v[delay] / 75;
        const double phaseN = v[phase] / 60;
        const double sideN = v[side] / 85;
        const double panNorm = v[pan] / 60;

        // Pan only shifts where gusts start, by a few dots, with a tiny directional bias.
        const double panOriginX = panNorm * feel.pan * 3.5;
        const double panOriginY = panNorm * feel.pan * 1.5;

        // Side decorrelates neighbouring stalks while keeping swirling pockets of 8 to 12.
        const double spread = sideN * 3.2;
        const double sx = p.x + panOriginX + spread * p.axisX;
        const double sy = p.y + panOriginY + spread * p.axisZ;

        // Primary swirling gusts: the 2D curl of a smooth 3D Perlin streamfunction.
        const Vec g1 = curlNoise(sx / 29 + 0.14 * t, sy / 25 - 0.11 * t, t * 0.54 + 1.7);
        const double env1 = 0.44 + 0.56 * (0.5 + 0.72 * scalarNoise(sx / 33 - 0.10 * t, sy / 28 + 0.12 * t, t * 0.50 + 9.2));
        // A finer eddy octave driven by phase, drifting the other way.
        const Vec e2 = curlNoise(sx / 19 - 0.15 * t + 13.4, sy / 17 + 0.13 * t - 7.1, t * 0.76 + 4.3);
        // A gentle cross-eddy for broadband, non-repeating wind.
        const Vec e3 = curlNoise(sx / 24 + 0.09 * t - 6.7, sy / 21 + 0.14 * t + 5.1, t * 0.92 + 11.8);

        // Delay -> gust and swirl amplitude, phase -> eddy turbulence.
        const double gustGain = (0.04 + 0.31 * delayN * (1 + 0.18 * feel.depth)) * env1;
        const double eddyGain = 0.015 + 0.21 * phaseN * (1 + 0.22 * feel.twist);
        const double crossGain = 0.012 + 0.11 * delayN + 0.08 * phaseN;
        const double fx = gustGain * g1.x + eddyGain * e2.x + crossGain * e3.x + 0.015 * panNorm * feel.pan;
        const double fz = gustGain * g1.z + eddyGain * e2.z + crossGain * e3.z;

        // Each stalk's own resonant rebound and grain swirl, scaled by side.
        const double spring = std::sin(t * 1.05 * p.rate + p.phase + p.z * 2.2);
        const double grainSwirl = std::sin(t * 0.78 * p.rate + p.phase2 + p.z * 2.0 + p.grain * 2.4);
        const double localScale = (0.015 + 0.085 * sideN) * (0.40 + 0.60 * env1);
        const double localDrive = localScale * (delayN * spring + 0.80 * phaseN * grainSwirl);

        // The shared wind blended with the stalk's preferred axis and its rebound.
        const double along = fx * p.axisX + fz * p.axisZ;
        const double axisBias = 0.10 + 0.16 * sideN;
        const double depthScale = 0.36 + 0.64 * p.z;
        const double gain = wind * depthScale * p.amp;

        const double dynBend = gain * ((1 - axisBias) * fx + axisBias * along * p.axisX + localDrive * p.axisX);
        const double dynDepth = gain * ((1 - axisBias) * fz + axisBias * along * p.axisZ + localDrive * p.axisZ);

        // Tip flutter, at each stalk's own rate and phase.
        const double flutter = wind * (0.24 + 0.76 * p.z) * (v[pitch] / 70) * (1 + 0.8 * feel.flutter)
                             * std::sin(t * 2.6 * p.rate + p.col * 1.7 + p.row * 0.8 + p.phase);

        const auto softClip = [](double val, double limit) { return limit * std::tanh(val / limit); };
        return { softClip(p.rest + dynBend, 0.66), softClip(0.48 * dynDepth, 0.32), flutter };
    }

    // The whole bed into the grid; tips (optional) receives each headed reed's tip, as the site's onHead does.
    void draw(Grid& g, const Controls& v, double t, const Feel& feel, std::vector<Tip>* tips = nullptr) const
    {
        const double wet = v[mix] / 100;
        for (const auto& w : water) g.dot(round(w.x), round(w.z), ink::rule, 10);
        for (const auto& p : plants)
        {
            const bool awake = wet > p.seed;
            const Ink stem = awake ? (p.z < .25 ? ink::dark : p.z < .65 ? ink::grey : ink::light) : (p.z > .5 ? ink::asleepNear : ink::asleepFar);
            const Ink head = awake ? (p.z < .27 ? ink::rust : ink::red) : ink::ash;
            const Ink accent = awake ? ink::rust : ink::ash;
            drawReed(g, p, motion(p, v, t, feel), stem, head, accent, tips);
        }
    }

    std::vector<Plant> plants;
    std::vector<Vec> water;

private:
    void plant(double x, double y, double height, double z, double inward, bool hasHead, bool rootTrail)
    {
        const int i = static_cast<int>(plants.size());
        const double maxH = y - 12;
        const double h = std::min(height, maxH);
        const double seed = noise(i + 287);
        const double grain = noise(i + 371);
        const double angle = pi * 2 * noise(i + 809);
        const double sourceHeight = std::max(38.0, h / 1.22);
        Plant p;
        p.i = i; p.x = x; p.y = y; p.h = h; p.z = z; p.sourceHeight = sourceHeight; p.seed = seed; p.grain = grain;
        p.hasHead = hasHead;
        p.rootTrail = rootTrail && !inClearing(x, y + 2);
        // Resting lean: a subtle inward framing plus each stalk's own asymmetry.
        p.rest = inward + .20 * (grain - .5) + .06 * std::sin(i * 2.1);
        p.phase = pi * 2 * noise(i + 823);
        p.phase2 = pi * 2 * noise(i + 911);
        // Natural frequency within 25 % of the base, own amplitude and preferred bend axis.
        p.rate = .75 + .50 * noise(i + 841);
        p.amp = .80 + .40 * noise(i + 863);
        p.axisX = std::cos(angle);
        p.axisZ = std::sin(angle);
        p.col = std::abs(x - cx) * 38 / 128;
        p.row = z * 13;
        plants.push_back(p);
    }

    static void mark(Grid& g, double x, double y, Ink c, int size)
    {
        x = round(x);
        y = round(y);
        if (x < left || x > right || y < 9 || y > bottom) return;
        if (inClearing(x, y)) return;
        g.dot(x, y, c, size);
    }

    // One cattail: 64 stem steps, opposing blades at steps 20 and 34 with grey ticks, a long head on the top
    // 21 % with evenly spaced cross-sections and speckles, a gentle nod in depth and a root trail.
    static void drawReed(Grid& g, const Plant& p, const Sway& s, Ink stem, Ink head, Ink accent, std::vector<Tip>* tips)
    {
        constexpr int headSize = 17;
        const double x = p.x, y = p.y, h = p.h, z = p.z, bend = s.bend, flutter = s.flutter;
        const double headIntervals = std::max(4.0, round(13 * h / p.sourceHeight));
        const double safeDepth = std::max(-0.34, std::min(0.34, s.depthBend));
        int headSample = 0;
        double px = x, py = y;
        for (int j = 1; j <= 64; j++)
        {
            const double f = j / 64.0;
            const double a = bend * (.15 + 1.22 * f) + flutter / 13 * std::pow(f, 5);
            const double az = safeDepth * (.15 + 1.22 * f);
            const double cosAz = std::cos(az);
            const double dx = std::sin(a) * cosAz;
            const double rise = std::cos(a) * cosAz - .28 * std::sin(az);
            px += dx * h / 64;
            py -= rise * h / 64;
            mark(g, px, py, stem, z < .5 ? 9 : 12);
            if (j == 20 || j == 34)
            {
                const int sideways = j == 20 ? -1 : 1;
                for (int k = 0; k < 22; k++)
                {
                    const double v = k / 21.0;
                    const double lx = px + h * v * (.21 * sideways + .18 * bend);
                    const double ly = py - h * (.48 * v - .20 * v * v);
                    mark(g, lx, ly, stem, 10);
                    if (k > 2 && k < 17) mark(g, lx + sideways, ly, ink::kick, 9);
                }
            }
            if (p.hasHead && f > .79)
            {
                for (; headSample <= (j - 51) * headIntervals / 13; headSample++)
                {
                    const double sample = 51 + 13 * headSample / headIntervals;
                    const double back = (j - sample) * h / 64;
                    const double hx = px - back * dx;
                    const double hy = py + back * rise;
                    const double thickScale = std::min(1.0, h / 52);
                    const double thickness = (.7 + 1.4 * z) * thickScale * std::sin(pi * (sample / 64 - .79) / .23);
                    for (double r = -thickness; r <= thickness; r += .65)
                        mark(g, hx + r * std::cos(a), hy + r * std::sin(a), head, headSize);
                    if (headSample % 3 == 0) mark(g, hx + thickness + 1, hy, accent, 10);
                }
            }
        }
        if (p.rootTrail)
            for (int j = 0; j < 12; j++) mark(g, x + j * .65 - 4, y + 2 + std::sin(j * .34), ink::dark, 9);
        if (tips != nullptr && p.hasHead) tips->push_back({ p.i, px - x, py - y });
    }
};

// The standard header, on row 1: the title (set in Inter Medium by the editor's painter, as the site sets its own
// over the panel), then the output reading, the meter and the maker's name on the right. Liven has no presets.
constexpr const char* title = "Liven";
constexpr int titleX = 3, headerY = 1;
constexpr double titleSize = 1.8; // in cell widths: 14.4 px on the 8 px cell

// One frame of the face, as the site panel composes it. level (0..1) lights the header's meter.
inline void compose(Grid& g, const Reeds& reeds, double amount, double time, const Feel& feel, double level = 0)
{
    const double master = amount / 100;
    g.clear();
    reeds.draw(g, bloom(amount), time, feel);
    drawDial(g, master);
    g.right(107, headerY, "0.0 dB", ink::light);
    g.meter(109, headerY, 7, 1, 3, level, ink::red);
    g.right(128, headerY, "daveydidit", ink::dark);
    g.rule(46);
}
} // namespace liven::face

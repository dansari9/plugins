#pragma once
// The type's window in arsonist's row: the curve the engine is using (Engine.h transferCurve: what goes into the stage
// against what comes out of it), drawn in dots, two to a cell across and four down. Three inks, as a dial has: the
// frame (the dial's track), the curve (its arc) and two riders (its needle) standing on the curve where the input is
// swinging to, one each side of rest. Direct port of the site's public/js/arsonist/curve.js.
#include "Engine.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace arsonist::curve_view
{
struct View
{
    double u0, u1, y0, y1;
};

// per type: U at drive 0 and at drive 100; the output's bottom and top
inline constexpr View views[numTypes] {
    { 1.41, 6.0, -1.2, 0.8 },   // soft: full scale at drive 0, a steep S at 100
    { 1.9, 6.5, -2.6, 0.67 },   // tube
    { 2.8, 7.0, -1.0, 1.0 },    // hard: the ramp is a third of the window at 0, a seventh at 100
    { 2.8, 14.0, -1.5, 0.9 },   // fuzz: wide enough at 100 that the floor is still in the window
    { 1.5, 7.9, -1.0, 1.0 },    // fold: a quarter turn each way at 0, two and a half turns across at 100
    { 2.9, 6.0, 0.0, 1.0 },     // rectify
    { 11.0, 4.2, -1.07, 1.07 }, // crush: its gain falls with drive; every step in view at both ends
};

inline int jsRound(double x) { return (int) std::floor(x + 0.5); }

// The window's half width, as input (1 = full scale), for `type` at `drive01`.
inline double span(int type, double drive01)
{
    const int k = typeOf(type);
    const auto& v = views[k];
    const double d = std::min(1.0, std::max(0.0, drive01));
    return v.u0 * std::pow(v.u1 / v.u0, d) / shaperAt(k, d).gain;
}

// How far out the riders stand, in dots from rest.
inline int reach(int cols, int type, double drive01, double level = 0.0)
{
    return jsRound(std::min(1.0, std::max(0.0, level) / span(type, drive01)) * (double) (2 * cols - 5) / 2.0);
}

struct WindowDots
{
    std::vector<std::pair<int, int>> frame, curve, riders;
};

// The dots of a window of `cols` x `rows` cells: frame, curve and riders, each a list of { x, y } in dots from the
// window's top left. `level` is the input's swing (0 = nothing playing: the riders stand together at rest).
inline WindowDots windowDots(int cols, int rows, int type, double drive01, double level = 0.0)
{
    const int k = typeOf(type);
    const double d = std::min(1.0, std::max(0.0, drive01));
    const int W = 2 * cols, H = 4 * rows;
    WindowDots out;
    // the frame: the outer ring of dots, its corners left out (round, as the dials are)
    for (int x = 1; x < W - 1; ++x)
        out.frame.push_back({ x, 0 }), out.frame.push_back({ x, H - 1 });
    for (int y = 1; y < H - 1; ++y)
        out.frame.push_back({ 0, y }), out.frame.push_back({ W - 1, y });
    // the plot: one dot clear of the frame all round
    const int n = W - 4, m = H - 4;
    if (n <= 0 || m <= 0)
        return out;
    const double half = (double) (n - 1) / 2.0, s = span(k, d);
    const double lo = views[k].y0, hi = views[k].y1;
    const auto rowOf = [&](double x) {
        return std::min((double) m - 0.501, std::max(-0.499, (hi - transferCurve(k, d, x)) / (hi - lo) * (double) (m - 1)));
    };
    // The line through the dots: walked finely (16 points a dot across, never more than a fifth of a dot at a time);
    // a dot is lit when the line runs through its square for 0.45 of a dot or more.
    constexpr int fine = 16;
    std::vector<double> run((size_t) (n * m), 0.0);
    double x0 = -0.5, r0 = rowOf((x0 - half) / half * s);
    for (int step = 1; step <= n * fine; ++step)
    {
        const double x1 = -0.5 + (double) step / fine;
        const double r1 = rowOf((x1 - half) / half * s);
        const int parts = std::max(1, (int) std::ceil(std::abs(r1 - r0) * 5.0));
        const double len = std::hypot(x1 - x0, r1 - r0) / parts;
        for (int q = 0; q < parts; ++q)
        {
            const double t = ((double) q + 0.5) / parts;
            const int i = std::min(n - 1, std::max(0, jsRound(x0 + (x1 - x0) * t)));
            const int r = std::min(m - 1, std::max(0, jsRound(r0 + (r1 - r0) * t)));
            run[(size_t) (r * n + i)] += len;
        }
        x0 = x1, r0 = r1;
    }
    for (int r = 0; r < m; ++r)
        for (int i = 0; i < n; ++i)
            if (run[(size_t) (r * n + i)] >= 0.45)
                out.curve.push_back({ 2 + i, 2 + r });
    const auto at = [&](int i) { return std::min(m - 1, std::max(0, jsRound(rowOf(((double) i - half) / half * s)))); };
    // the riders: where the input swings to, each side; past the window's edge they wait at the edge
    const double frac = std::min(1.0, std::max(0.0, level) / s);
    for (int side : { -1, 1 })
    {
        const int i = std::min(n - 1, std::max(0, side < 0 ? (int) std::floor(half - frac * half) : (int) std::ceil(half + frac * half)));
        out.riders.push_back({ 2 + i, 2 + at(i) });
    }
    return out;
}
} // namespace arsonist::curve_view

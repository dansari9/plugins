// arsonist's picture: Astra's "cabin", ported line by line from cabin/render.py (the same port as the site's
// public/js/arsonist/cabin.js, checked against the same golden grids in Tests/golden).
// A 160 x 53 character grid of a log cabin in snow. drive lights it (lamp -> burning windows -> roof -> engulfed),
// tone colours the flame and thickens the smoke, output is the glow, the audio envelope and hits are the flicker.
// The unlit scene (glyphs, luminance, materials) is Astra's own, baked into Cabin.Data.h; everything here is the
// per-frame part. Nothing in this file depends on JUCE (the paint helper is Cabin.Paint.h).
//
//   Cabin cabin;                                   // allocates its scratch once
//   const Grid& grid = cabin.frame(drive, tone, outputDb, env, hit, seconds);
//
// frame() is a pure function of its arguments: there is no hidden state between frames, and it does not allocate.
//
// 0.2.0 (the v3 knobs, the site's cabin.js and cabin-fx.js): frame() takes an optional last argument, an Fx
// (feedback, fuel, swell). Every addition is inside a branch marked [fx]; with it absent, or feedback and fuel zero, the
// grid is byte-identical to 0.1.0's. mix is the crossfade in FxCabin (below Cabin): the dry cabin (drive 0) against the
// burning one, cell by cell. Tests/golden/cabin-fx.json holds the site's grids for the fx states.
#pragma once
#include "Cabin.Data.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace arsonist { namespace cabin {

constexpr int cols = data::cols, rows = data::rows, cells = data::cells;
constexpr int cellW = 7, cellH = 14, width = cols * cellW, height = rows * cellH; // Astra's cell: 7 x 14 px, 1120 x 742
constexpr float fontPx = 12.0f;                                                   // Geist Mono SemiBold 12 px in that cell
constexpr double flickerGain = 1.52; // Astra's gain on `hit` while audio plays (0.75 during the silent review sweeps)

struct Grid
{
    std::uint8_t glyph[cells];   // index into data::glyphs
    std::uint8_t ink[cells * 3]; // rgb
    std::uint8_t bg[cells * 3];  // rgb backing of the cell
};

// [fx] 0.2.0 / 0.4.0 knobs & telemetry, 0..1 each. mix 1 = all fire. swell / fbFreq / dropout / crackle / sag:
// below 0 there is no live engine feed to follow, so idle previews breathe/flicker deterministically from (t, feedback, trash).
struct Fx
{
    double feedback = 0, fuel = 0, mix = 1, swell = -1;
    double trash = 0, fbFreq = -1, dropout = -1, crackle = -1, sag = -1;
};

namespace detail {
inline double clamp(double x, double low, double high) { return x < low ? low : x > high ? high : x; }
inline double smooth(double a, double b, double x)
{
    double u = (x - a) / (b - a);
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    return u * u * (3 - 2 * u);
}
inline double rint(double x) { return std::nearbyint(x); } // half to even, as numpy
inline double gauss(double X, double Y, double x, double y, double rx, double ry)
{
    const double a = (X - x) / rx, b = (Y - y) / ry;
    return std::exp(-(a * a) - b * b);
}
inline double sq(double x) { return x * x; }
inline std::uint8_t glyphOf(char32_t c)
{
    for (int i = 0; i < data::glyphCount; ++i)
        if (data::glyphs[i] == c) return (std::uint8_t) i;
    return 0;
}
struct Ramp
{
    std::uint8_t at[12] {};
    int n = 0;
    explicit Ramp(const char32_t* chars)
    {
        for (; chars[n] != 0; ++n) at[n] = glyphOf(chars[n]);
    }
    std::uint8_t pick(double value) const
    {
        const double i = value * (n - 0.01);
        return at[i < 0 ? 0 : i > n - 1 ? n - 1 : (int) i];
    }
};

// hash2 exactly as numpy evaluates it in float32. The lattice the review sweep touches is baked (numpy's float32
// sine is not correctly rounded, so only a table is bit-faithful); past it the same formula runs in float32.
inline float hash2(int ix, int iy)
{
    if (ix >= data::hashX0 && ix <= data::hashX1 && iy >= data::hashY0 && iy <= data::hashY1)
        return data::hash[(iy - data::hashY0) * (data::hashX1 - data::hashX0 + 1) + ix - data::hashX0];
    volatile float a = (float) ix * 127.1f; // volatile: no fused multiply-add, no excess precision
    volatile float b = (float) iy * 311.7f;
    volatile float sum = a + b;
    volatile float s = (float) std::sin((double) sum);
    volatile float v = s * 43758.5453f;
    return v - std::floor(v);
}

// [fx] fuel: one octave of the billows, value noise over hash2
inline double puff(double x, double y)
{
    const double fx = std::floor(x), fy = std::floor(y);
    const int ix = (int) clamp(fx, -2e9, 2e9), iy = (int) clamp(fy, -2e9, 2e9);
    double u = x - fx, v = y - fy;
    u = u * u * (3 - 2 * u), v = v * v * (3 - 2 * v);
    return ((1 - u) * hash2(ix, iy) + u * hash2(ix + 1, iy)) * (1 - v) + ((1 - u) * hash2(ix, iy + 1) + u * hash2(ix + 1, iy + 1)) * v;
}
// Math.hypot as V8 computes it (scaled by the larger, Kahan sum), so the billows sit where the site's do to the last bit
inline double hypot2(double a, double b)
{
    a = std::abs(a), b = std::abs(b);
    const double top = std::max(a, b);
    if (top == 0) return 0;
    double sum = 0, compensation = 0;
    for (const double value : { a, b })
    {
        const double n = value / top, summand = n * n - compensation, preliminary = sum + summand;
        compensation = (preliminary - sum) - summand;
        sum = preliminary;
    }
    return std::sqrt(sum) * top;
}

// The static layers: closed form over the cell centres (X runs 0.5..159.5, Y runs 1..105), built once.
struct Statics
{
    std::vector<double> edge, lip, drifts, snowfield, cast, wallcast, moon, glow84, smoke82, snowLight, spill, spillSnow, beam1, beam2;
    std::vector<double> polarA, polarR, skyfade; // [fx] fuel: polar coordinates about a point under the cabin, and the fade into the sky's edges
    double eave[cols], eavefront[cols];
    Ramp snowRamp { U"·:-~=+x*%$" }, paneRamp { U"·:-+=o*$@" }, smokeRamp { U"·:~ox*%" }, flameRamp { U"·:~x+=*%$@" };
    std::uint8_t tick = glyphOf(U'\''), dot = glyphOf(U'·'), plus = glyphOf(U'+');
    std::uint8_t star = glyphOf(U'*'), bar = glyphOf(U'|'), bang = glyphOf(U'!'), colon = glyphOf(U':'); // [fx] feedback/trash
    std::uint8_t period = glyphOf(U'.'), comma = glyphOf(U','), semi = glyphOf(U';'), tilde = glyphOf(U'~'); // [fx] trash
    Statics()
    {
        for (auto* v : { &edge, &lip, &drifts, &snowfield, &cast, &wallcast, &moon, &glow84, &smoke82, &snowLight, &spill, &spillSnow, &beam1, &beam2, &polarA, &polarR, &skyfade })
            v->assign((size_t) cells, 0.0);
        const auto footprint = [](double u, double v) { return (1 - smooth(0.62, 1.08, std::abs(u))) * smooth(-0.09, 0.12, v) * (1 - smooth(0.46, 1.1, v)); };
        for (int r = 0, i = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c, ++i)
            {
                const double X = c + 0.5, Y = 2 * r + 1, shelf = data::shelf[i], lum = data::lum[i];
                const int s = data::surface[i];
                const double e = edge[i] = 1 - smooth(75, 83, std::abs(X - 79));
                const double l = lip[i] = 1 - smooth(98, 100, Y + 1.2 * std::sin(X * 0.15));
                const double d = drifts[i] = sq(0.5 + 0.5 * std::cos(Y * 1.5 + 0.062 * X + 1.9 * std::sin(X * 0.083) + shelf * 3));
                snowfield[i] = (0.16 + 0.84 * d) * (0.24 + 0.76 * shelf) * e * l;
                cast[i] = gauss(X, Y, 58, 85, 30, 8) + 0.9 * gauss(X, Y, 100, 87, 40, 9) + 0.23 * gauss(X, Y, 43, 92, 23, 8);
                wallcast[i] = gauss(X, Y, 61, 72, 14, 11) + 0.87 * gauss(X, Y, 107, 70, 18, 12);
                moon[i] = (s == 2 || s == 6 ? std::max(lum - 30, 0.0) * 0.110 : 0) + (s == 7 ? (lum - 40) * 0.145 : 0) + (s == 3 ? (lum - 30) * 0.075 : 0);
                glow84[i] = gauss(X, Y, 84, 54, 42, 25);
                smoke82[i] = gauss(X, Y, 82, 25, 37, 14);
                const double footing = std::exp(-sq((Y - 84 - 0.07 * (X - 68)) / 8.7)) * e;
                snowLight[i] = (4.5 + 10 * shelf + 4.0 * d) * footing * l;
                const double sp = spill[i] = std::exp(-sq((X - (58 - 0.78 * (Y - 80))) / (7.4 + 0.67 * std::max(0.0, Y - 78))) - sq((Y - 85) / 9.2))
                                             + 0.83 * std::exp(-sq((X - (109 + 0.74 * (Y - 78))) / (8.4 + 0.44 * std::max(0.0, Y - 73))) - sq((Y - 84) / 9));
                spillSnow[i] = sp * (0.25 + 0.75 * shelf) * l;
                const double dist1 = (Y - 82.8) / 13.8, b1 = (X - (60 - 15 * dist1)) / (6.3 + 4.3 * clamp(dist1, 0, 1));
                const double dist2 = (Y - 79.5) / 14.2, b2 = (X - (106 + 16 * dist2)) / (5.5 + 4.8 * clamp(dist2, 0, 1));
                const double ground = s == 1 ? 0.34 + 0.66 * shelf : 0;
                beam1[i] = footprint(b1, dist1) * (0.58 + 0.42 * smooth(0.03, 0.28, std::abs(std::abs(b1) - 0.36))) * ground;
                beam2[i] = footprint(b2, dist2) * (0.65 + 0.35 * smooth(0.03, 0.27, std::abs(b2))) * ground;
                const double px = X - 44, py = 130 - Y;
                polarR[i] = hypot2(px, py), polarA[i] = std::atan2(px, py);
                skyfade[i] = smooth(1, 15, Y) * e;
            }
        for (int c = 0; c < cols; ++c)
        {
            const double X = c + 0.5, travel = (X - 80) / 64;
            eave[c] = 70.72 - (X - 82.5) * 0.219;
            eavefront[c] = smooth(-0.025, 0.035, travel) * (1 - smooth(0.94, 1.01, travel));
        }
    }
    static const Statics& get()
    {
        static const Statics statics;
        return statics;
    }
};

// origin x, origin y, base half-width, attainable height, ignition threshold, phase
static const double rearFires[] = { 23, 66, 8, 23, .74, .3, 38, 55, 12, 29, .63, 2.5, 52, 51, 10, 37, .58, 5.8, 64, 47, 14, 25, .61, 4.0, 77, 46, 13, 40, .49, 1.9,
                                    89, 43, 11, 25, .55, 7.8, 101, 40, 12, 31, .53, 6.1, 117, 43, 11, 27, .62, 3.3, 129, 51, 11, 34, .69, 1.2, 139, 60, 8, 24, .79, 3.6 };
static const double roofFires[] = { 43, 46, 5, 18, .75, .4, 61, 48, 7, 28, .68, 3.1, 75, 56, 9, 29, .57, 5.7, 84, 59, 8.5, 39, .53, 1.7, 95, 53, 7.8, 24, .61, 3.5,
                                    106, 48, 9, 30, .69, 5.3, 118, 47, 8, 31, .60, 8.7, 127, 51, 9, 20, .71, 4.2, 137, 55, 5.8, 25, .77, .65 };
static const double windowFires[] = { 56, 78, 4.7, 30, .24, 1.3, 63, 77.5, 5.3, 35, .30, 4.7, 68, 77.5, 3.1, 19, .43, .5, 101, 71, 4.8, 29, .29, 3.1, 109, 69.4, 4.5, 35, .36, 1.7 };
static const double wrappingFires[] = { 19.1, 81.2, 5.2, 31, .80, 4.3, 133.1, 75.8, 5.1, 22, .79, 2.2, 139, 74.4, 7.3, 33, .76, 5.2, 143.2, 72, 3.8, 19, .84, 1.1 };
static const double darkInks[18] = { 69, 25, 29, 129, 33, 31, 186, 47, 34, 226, 65, 31, 248, 94, 40, 255, 137, 65 };
static const double brightInks[18] = { 141, 45, 32, 218, 65, 33, 255, 122, 52, 255, 195, 94, 255, 234, 184, 255, 253, 238 };
static const double whiteHot[3] = { 255, 253, 238 }; // [fx] feedback
// [fx] fuel: the building smokes more. Astra's smoke layer (the same ramp, the same grey law, the same mask rules) with
// more sources: the roof ridge (his broad field over the roof, grown), the chimney (his column, grown into a plume) and
// the window tops (two plumes up the wall and over the roof). The billows are slow value noise in polar coordinates
// about a point under the cabin, moving away from it: they roll up and outward and grow as they go.
static const double fuelWindows[6] = { 60.5, 70, 7.5, 104.5, 64, 6.5 }; // the near and the far window: the middle of the pane tops, half-width

// Pillow's GaussianBlur(3.4) on an 8-bit image: three passes of an extended box blur along x, then three along y.
inline void blurLine(const std::uint8_t* src, std::uint8_t* dst, int start, int step, int n)
{
    constexpr int r = 2;
    constexpr std::uint32_t ww = 2467049u, fw = 2220985u;
    const int last = start + (n - 1) * step, edgeA = r + 1, edgeB = n - r - 1;
    const std::uint32_t first = src[start], end = src[last];
    std::uint32_t acc = first * (r + 1);
    for (int x = 0; x < edgeA - 1; ++x) acc += src[start + x * step];
    for (int x = 0; x < n; ++x)
    {
        const int p = start + x * step;
        const std::uint32_t subtract = x < edgeA ? first : src[p - (r + 1) * step];
        const std::uint32_t add = x < edgeB ? src[p + r * step] : end, far = x < edgeB ? src[p + (r + 1) * step] : end;
        acc += add - subtract;
        dst[p] = (std::uint8_t) ((acc * ww + (subtract + far) * fw + (1u << 23)) >> 24);
    }
}
} // namespace detail

class Cabin
{
public:
    Cabin() : statics(detail::Statics::get()), scratch(std::make_unique<Scratch>()) {}

    // drive 0..1, tone 0..1 (dark..bright), outputDb -24..+12, env 0..1 (smoothed level), hit 0..1 (decaying onset),
    // t seconds. The grid belongs to this object and is overwritten by the next call.
    // fx: the 0.2.0 knobs (feedback, fuel, swell; mix is FxCabin's), or none.
    const Grid& frame(double drive, double tone, double outputDb, double env, double hit, double t, double gain = flickerGain, const Fx* fx = nullptr)
    {
        using namespace detail;
        using std::sin;
        Scratch& w = *scratch;
        const Statics& S = statics;
        const double pi = 3.141592653589793;
        const double d = clamp(drive == drive ? drive : 0, 0, 1), e = clamp(env == env ? env : 0, 0, 1);
        tone = clamp(tone == tone ? tone : 0, 0, 1);
        const double flicker = clamp(hit == hit ? hit : 0, 0, 1) * gain, norm = (clamp(outputDb == outputDb ? outputDb : 0, -24, 12) + 24) / 36;
        const double exposure = 0.41 + 0.89 * norm, castlevel = 0.075 + 1.4 * std::pow(norm, 2.8);
        noiseField(w.flow, 0.145, 0.30, 0.092, t, 0.103, t * 1.63);
        noiseField(w.small, 0.30, 0, 0, 0, 0.25, t * 2.2);
        noiseField(w.middle, 0.11, 0.55, 0.075, t * 0.8, 0.14, t * 2.6);
        tongues(w.rear, rearFires, 10, d, t, flicker, e);
        tongues(w.upper, roofFires, 9, d, t, flicker, e);
        tongues(w.windows, windowFires, 5, std::pow(d, 0.76), t, flicker, e);
        tongues(w.corner, wrappingFires, 4, d, t, flicker, e);
        const double spread = smooth(0.55, 0.93, d), inside = smooth(0.025, 0.44, d), smokeLevel = std::pow(d, 1.8) * std::pow(1 - tone, 1.6);
        // [fx] feedback, fuel, and 0.4.0 trash + live telemetry
        const double fb = fx != nullptr && fx->feedback == fx->feedback ? clamp(fx->feedback, 0, 1) : 0, fuel = fx != nullptr && fx->fuel == fx->fuel ? clamp(fx->fuel, 0, 1) : 0;
        const double tr = fx != nullptr && fx->trash == fx->trash ? clamp(fx->trash, 0, 1) : 0;
        const bool swellLive = fx != nullptr && fx->swell == fx->swell && fx->swell >= 0;
        const bool swellNan = fx != nullptr && fx->swell != fx->swell;
        const bool idle = ! swellLive && ! swellNan;
        const double swell = swellLive ? clamp(fx->swell, 0, 1) : (swellNan ? 0.0 : 0.50 + 0.34 * sin(t * 2.3 - 1.1) + 0.16 * sin(t * 5.7 + 0.6));
        const double fbFreq = (fx != nullptr && fx->fbFreq == fx->fbFreq && fx->fbFreq >= 0) ? clamp(fx->fbFreq, 0, 1) : 0.5;
        double sag = 0.0, drop = 0.0, crack = 0.0;
        if (fx != nullptr && fx->sag == fx->sag && fx->sag >= 0) sag = clamp(fx->sag, 0, 1);
        else if (tr > 0 && idle) sag = smooth(0.08, 1.0, tr) * (0.32 + 0.38 * (0.5 + 0.5 * sin(t * 2.1 + 0.9 * sin(t * 0.77))) + 0.18 * (0.5 + 0.5 * sin(t * 6.3 + 1.4)));
        if (fx != nullptr && fx->dropout == fx->dropout && fx->dropout >= 0) drop = clamp(fx->dropout, 0, 1);
        else if (tr > 0 && idle)
        {
            const double dAmt = smooth(0.15, 1.0, tr);
            drop = smooth(0.76 - 0.34 * dAmt, 0.96, hash2((int) std::floor(t * (3.0 + 5.0 * dAmt)), 77)) * (0.45 + 0.55 * dAmt);
        }
        if (fx != nullptr && fx->crackle == fx->crackle && fx->crackle >= 0) crack = clamp(fx->crackle, 0, 1);
        else if (tr > 0 && idle)
        {
            const double cAmt = smooth(0.12, 1.0, tr);
            crack = (0.20 * cAmt + 0.80 * smooth(0.60 - 0.35 * cAmt, 0.95, hash2((int) std::floor(t * 18.0), 91))) * cAmt;
        }
        const double fuelCover = std::pow(fuel, 0.45) * (0.45 + 0.55 * smooth(0, 0.5, d)), fuelLean = 0.45 + 0.35 * fuel, roofFan = 0.20 + 0.15 * fuel;
        const double roofX = 85 + 3 * fuel, roofRx = 22 + 13 * fuel, roofReach = 8 + 62 * std::pow(fuel, 0.7), plumeLen = 16 + 44 * std::pow(fuel, 0.7);
        const double structureLum = (1 - 0.27 * d) * (0.67 + 0.56 * norm), airLum = 0.67 + 0.56 * norm, snowLum = (15 + 125 * d) * castlevel;
        const double warmth = (0.08 + std::pow(d, 1.30)) * castlevel, lightR = 53 + 152 * d, lightG = 42 + 65 * (1 - d) + 36 * tone, lightB = 32 + 69 * (1 - d);
        const double moonlight = 1 - 0.72 * d, snowGain = 0.58 + 0.5 * norm, reflect = (0.07 + std::pow(d, 1.15)) * (castlevel * 1.17);
        const double directGain = (0.11 + 0.85 * d) * (0.25 + 1.55 * std::pow(norm, 2.45)), beam2Gain = 0.13 + 0.71 * d;
        double hotTable[18], paneTable[18], hot[3];
        for (int k = 0; k < 18; ++k)
        {
            hotTable[k] = darkInks[k] + (brightInks[k] - darkInks[k]) * tone;
            paneTable[k] = darkInks[k] + (brightInks[k] - darkInks[k]) * (tone * 0.83);
        }
        const auto hotInk = [&hot](const double* table, double heat) {
            const double a = clamp(heat, 0, 1) * 5;
            const int i = (int) a, j = i < 5 ? i + 1 : 5;
            const double f = a - i;
            for (int ch = 0; ch < 3; ++ch) hot[ch] = table[i * 3 + ch] + (table[j * 3 + ch] - table[i * 3 + ch]) * f;
        };
        std::uint8_t* G = grid.glyph;
        for (int r = 0, i = 0; r < rows; ++r)
        {
            const double Y = 2 * r + 1, z = 22.5 - Y;
            // thin chimney breath and heavy low-tone smoke share the same wind
            const double bend = 102 + 0.22 * z + 1.55 * sin(z * 0.31 - t * 0.93) + 0.46 * sin(z * 0.7 + t), column = smooth(-1, 2, z) * (1 - smooth(9, 19, z));
            for (int c = 0; c < cols; ++c, ++i)
            {
                const double X = c + 0.5;
                const int s = data::surface[i], flags = data::flags[i];
                const bool structure = s >= 2, ground = s == 1, pane = (flags & 1) != 0;
                const double fl = w.flow[i], sm = w.small[i], mid = w.middle[i], shelf = data::shelf[i], drifts = S.drifts[i], cast = S.cast[i], wallcast = S.wallcast[i];
                std::uint8_t g = data::code[i];
                double lum = data::lum[i] * (structure ? structureLum : airLum);
                if (ground) lum += S.snowfield[i] * cast * snowLum;
                double ir = std::max(13.0, lum), ig = ir, ib = ir;
                const double warm = clamp(((ground && Y < 98 ? cast * 0.72 : 0) + (structure && ! pane ? wallcast * 0.56 : 0)) * warmth, 0, 1);
                ig += (lightG - ig) * warm, ib += (lightB - ib) * warm, ir += (std::max(ir, lightR) - ir) * warm;
                double br = 13 + rint(S.moon[i] * moonlight), bgn = br, bb = br, direct = 0;
                if (ground)
                {
                    const double snowLight = S.snowLight[i] * snowGain, reflected = reflect * S.spillSnow[i];
                    br += rint(snowLight + reflected * 85), bgn += rint(snowLight + reflected * 43), bb += rint(snowLight + reflected * 23);
                    if (S.spill[i] > 0.025 && g != 0)
                    {
                        const double a = clamp(reflected * (0.78 + 0.24 * drifts), 0, 0.9);
                        ir += (255 - ir) * a, ig += (162 - ig) * a, ib += (82 - ib) * a;
                    }
                    direct = (S.beam1[i] + beam2Gain * S.beam2[i]) * directGain;
                }
                const double haze = rint(clamp((S.glow84[i] * d * d + 0.33 * cast * d + 0.16 * wallcast) * castlevel, 0, 1) * 5);
                br += haze * 2, bgn += haze * 0.54, bb += haze * 0.15;
                if (direct > 0)
                {
                    // the window light on the snow: two perspective pools, split by the casement bars
                    if (direct > 0.085) g = S.snowRamp.pick(clamp(0.16 + 1.3 * direct * (0.33 + 0.64 * drifts) + 0.32 * shelf, 0, 0.85));
                    const double a = clamp(direct * 1.35, 0, 0.82);
                    ir += (255 - ir) * a, ig += (184 - ig) * a, ib += (111 - ib) * a;
                    br += rint(direct * 55), bgn += rint(direct * 27), bb += rint(direct * 13);
                }
                if (pane)
                {
                    // lamp pools in the glass, then the furnace behind it
                    const double lamplight = data::paneGlow[i] * (1 - inside) * (X < 78 ? 1 : 0.24);
                    const double furnace = clamp(0.18 + 0.48 * mid + 0.23 * fl + 0.22 * e + 0.20 * flicker, 0, 1);
                    hotInk(paneTable, (0.09 + 0.65 * lamplight) * (1 - inside) + inside * furnace);
                    const double gain2 = (0.56 + 0.64 * lamplight) * (X < 78 ? 1.13 : 0.58) * (1 - inside) + inside, back = 0.16 + 0.29 * lamplight + 0.16 * inside;
                    const double lr = 160 + lamplight * 88, lg = 111 + lamplight * 68, lb = 65 + lamplight * 42;
                    ir = (lr + (hot[0] - lr) * inside) * gain2, ig = (lg + (hot[1] - lg) * inside) * gain2, ib = (lb + (hot[2] - lb) * inside) * gain2;
                    g = S.paneRamp.pick(clamp(0.15 + lamplight * 0.68 + inside * (furnace - 0.12), 0, 1));
                    br = 13 + (ir - 13) * back, bgn = 13 + (ig - 13) * back, bb = 13 + (ib - 13) * back;
                }
                bool lit = s != 0;
                double own = 0, shadeF = 1;
                if (! structure && ! ground && r > 0)
                {
                    const double wisp = (1 - smooth(0.28, 2.1, std::abs(X - bend))) * column * (0.35 + 0.65 * fl);
                    const double thick = smokeLevel * S.smoke82[i] * (0.29 + 0.78 * fl) * smooth(0.13, 0.6, mid);
                    const double smoke = std::max(wisp * (1 - 0.62 * d), thick);
                    if (smoke > 0.13)
                    {
                        g = S.smokeRamp.pick(clamp(smoke, 0, 1));
                        ir = ig = ib = 26 + 75 * smoke;
                        lit = true;
                    }
                    own = smoke;
                }
                if (fuel > 0)
                {
                    // [fx] fuel: heavier smoke from the roof ridge, the chimney and the window tops
                    double q = 0;
                    if (! ground && ! pane && r > 0)
                    {
                        double clear = 1;
                        if (! structure)
                        {
                            // the roof's: Astra's field over the ridge, grown and leaning with his wind; the chimney's: his column, grown
                            const double h = 36 - Y, hc = 23 - Y, side = (X - fuelLean * h - roofX) / (roofRx + roofFan * std::max(h, 0.0));
                            clear *= 1 - std::exp(-std::pow(side, 4.0)) * smooth(-8, 3, h) * (1 - 0.72 * smooth(0.3 * roofReach, roofReach, h));
                            if (hc > -1) clear *= 1 - std::exp(-sq((X - (102 + 0.36 * hc + 1.3 * sin(hc * 0.21 - t * 0.45))) / (2.6 + (0.20 + 0.40 * fuel) * hc))) * smooth(-1, 2, hc) * (0.6 + 0.4 * fuel);
                        }
                        for (int k = 0; k < 6; k += 3)
                        {
                            // the windows': a stream from the top of each, up the wall and over the roof
                            const double h = fuelWindows[k + 1] - Y;
                            if (h <= -1) continue;
                            const double wide = fuelWindows[k + 2] * (0.70 + 0.30 * fuel) + (0.08 + 0.10 * fuel) * h;
                            clear *= 1 - std::exp(-sq((X - (fuelWindows[k] + 0.30 * h + 1.6 * sin(h * 0.15 - t * 0.4 + k))) / wide)) * smooth(-1, 2.5, h) * std::exp(-h / plumeLen);
                        }
                        if (clear < 0.99)
                        {
                            // billows: where the smoke is thin only the crests of the noise show, as separate puffs; where it is thick they close up
                            const double a = S.polarA[i], rho = S.polarR[i], cover = (1 - clear) * fuelCover;
                            const double n = 0.62 * puff(a * 10.5 + 40.5, (rho - 4.4 * t) * 0.075) + 0.38 * puff(a * 23.0 + 9.7, (rho - 5.6 * t) * 0.17);
                            const double below = 0.62 * puff(a * 10.5 + 40.5, (rho - 3.2 - 4.4 * t) * 0.075) + 0.38 * puff(a * 23.0 + 9.7, (rho - 3.2 - 5.6 * t) * 0.17);
                            const double level = 0.64 - 0.38 * cover, body = 0.32 * cover * cover;
                            q = (0.35 + 0.85 * cover) * (body + (1 - body) * smooth(level, level + 0.36, n)) * S.skyfade[i];
                            shadeF = 0.86 + 1.5 * clamp(n - below, -0.12, 0.12); // the undersides face the fire
                        }
                    }
                    if (q > (structure ? 0.28 : 0.13) && q > own)
                    {
                        // the same ramp and the same grey; the thickest of it goes sooty: dense marks, a little darker
                        g = S.smokeRamp.pick(clamp(q, 0, 1));
                        ir = ig = ib = 26 + 75 * std::min(q, 1.0) * shadeF * (1 - 0.22 * fuel * smooth(0.5, 1.05, q));
                        lit = true;
                    }
                    else
                        q = 0;
                    w.veil[i] = q;
                }
                // the distant sheet only shows around the architecture; the nearer flames start on the shakes, the eave and each window
                double up = w.upper[i];
                if (spread > 0 && S.eavefront[c] > 0)
                {
                    const double delta = S.eave[c] - Y;
                    if (delta > -0.3)
                    {
                        const double h = (2.4 + 7.2 * fl + 5.8 * sq(0.5 + 0.5 * sin(X * 0.34 + 1.5 * t + fl * 4))) * spread;
                        const double sheet = clamp(1 - delta / std::max(h, 0.01), 0, 1) * smooth(-0.3, 1.22, delta) * (S.eavefront[c] * spread * (0.46 + 0.48 * mid));
                        if (sheet > up) up = sheet;
                    }
                }
                const double wrap = s == 3 && X < 24 && X > 18 ? w.corner[i] * 0.22 : w.corner[i], win = w.windows[i];
                double f = std::max(structure ? 0.0 : w.rear[i], std::max(std::max(up, wrap), win));
                if ((flags & 2) != 0 || (s == 3 && Y > 66 && win > 0.1 && (flags & 4) != 0)) f *= 0.18;
                if (f > 0)
                {
                    // slender channels of cooler gas part the incandescent ribbons
                    const double ripples = sin(0.34 * X + 0.16 * Y + fl * 6.4 + t * 2.7), vein = clamp(0.51 + 0.38 * ripples + 0.20 * (sm - 0.5), 0, 1);
                    const double split = smooth(0.46, 0.78, fl) * smooth(-0.08, 0.86, ripples) * (0.38 + 0.38 * mid);
                    f = clamp(f - 0.57 * split * (1 - 0.38 * f), 0, 1);
                    if (f > 0.05)
                    {
                        const double heat = clamp(-0.12 + 0.93 * f + 0.36 * vein + 0.32 * (mid - 0.5) + 0.06 * e + 0.11 * flicker, 0, 1);
                        hotInk(hotTable, heat);
                        const double white = smooth(0.70, 0.99, heat) * 0.54 * tone, back = 0.055 + 0.26 * std::pow(f, 1.2);
                        ir = hot[0] + (255 - hot[0]) * white, ig = hot[1] + (218 - hot[1]) * white, ib = hot[2] + (154 - hot[2]) * white;
                        g = f < 0.20 && fl > 0.55 ? S.tick : S.flameRamp.pick(clamp(0.018 + 0.75 * f + 0.31 * vein + 0.14 * (fl - 0.5) + 0.055 * flicker, 0, 1));
                        br += (ir - br) * back, bgn += (ig - bgn) * back, bb += (ib - bb) * back;
                        lit = true;
                    }
                }
                w.fire[i] = f, G[i] = g, w.exposed[i] = lit ? 1 : 0;
                const int o = i * 3;
                w.ink[o] = ir, w.ink[o + 1] = ig, w.ink[o + 2] = ib, w.bg[o] = br, w.bg[o + 1] = bgn, w.bg[o + 2] = bb;
            }
        }
        // flecks on deterministic looping trajectories, many more at bright tone, hidden behind unburnt walls
        const int count = std::min((int) ((3 + 78 * std::pow(tone, 1.45)) * smooth(0.27, 0.97, d)), (int) (sizeof(data::embol) / sizeof(double) / 7));
        for (int j = 0; j < count; ++j)
        {
            const double* m = data::embol + j * 7;
            const double a = m[0], b = m[1], cc = m[2], ph = m[3], v = m[4], dc = m[5], sz = m[6];
            const double turn = ph + t * (0.29 + 0.25 * v), age = turn - std::floor(turn);
            const double x = 22 + 118 * a + age * (6 + 9 * b) + 1.7 * sin(age * 5 + dc * 7 + t * 0.45);
            const double y = 51 - 21 * sin(pi * a) + 5 * b - (18 + 25 * cc) * (0.24 + 0.76 * d) * age;
            if (! (x > -1 && x < cols && y > -2 && y < 2 * rows)) continue;
            const int ix = (int) x, iy = (int) (y / 2);
            if (! (ix >= 0 && ix < cols && iy >= 2 && iy < rows)) continue;
            const int i = iy * cols + ix;
            if (data::surface[i] >= 2 || w.fire[i] > 0.1) continue;
            G[i] = sz < 0.89 ? (sz > 0.47 ? S.tick : S.dot) : S.plus;
            hotInk(hotTable, 0.29 + 0.70 * sz);
            const double fade = 0.60 + 0.40 * sin(age * pi);
            w.ink[i * 3] = hot[0] * fade, w.ink[i * 3 + 1] = hot[1] * fade, w.ink[i * 3 + 2] = hot[2] * fade;
        }
        if (fb > 0)
        {
            // [fx] 0.4.0 feedback: billowing, turbulent, curling smoke and wild chaotic fire pouring from the chimney
            // flue (cols 97..107, Y = 22.5), drifting rightward in the wind and surging with bloom swell & fbFreq.
            const double intensity = fb * (0.48 + 0.52 * swell);
            const double whip = 2.6 + (3.8 + 2.4 * fbFreq) * fb + 1.8 * swell * fb;
            const double driftT = t * (3.2 + 4.8 * fb + 2.0 * swell * fb);
            const double maxH = (4.8 + 13.5 * std::pow(intensity, 0.82)) * (0.88 + 0.24 * sin(t * 3.7 + 0.5));
            const double fbPow = std::pow(fb, 0.65);
            static const double mouthX[3] = { 99.8, 102.5, 105.2 };
            static const double mouthPh[3] = { 0.4, 2.3, 4.7 };
            static const double mouthScale[3] = { 0.86, 1.08, 0.92 };
            for (int r = 3; r <= 14; ++r)
            {
                const double Y = 2 * r + 1, z = 22.5 - Y, zp = std::max(z, 0.0), topClear = smooth(5.0, 10.5, Y);
                const double curlGrow = smooth(0.0, 5.5, zp);
                const double spine = 102.5 + (0.65 + 1.15 * fb) * std::pow(zp, 1.15)
                                     + curlGrow * ((1.6 + 4.2 * fb) * sin(0.32 * zp - t * whip * 0.55)
                                                   + (0.7 + 2.1 * fb) * sin(0.71 * zp - t * whip * 1.15 + 1.9));
                const double rSmoke = 3.4 + (0.68 + 0.84 * fb) * zp + 1.6 * fb * swell * curlGrow;
                const double reachFade = smooth(0.0, 2.2, z) * (1.0 - smooth(7.0 + 13.0 * fbPow, 11.5 + 13.5 * fbPow, zp));
                for (int c = 40; c < cols; ++c)
                {
                    const int i = r * cols + c, o = i * 3;
                    const double X = c + 0.5, fl = w.flow[i], sm = w.small[i], mid = w.middle[i], edge = S.edge[i];
                    const bool structure = data::surface[i] >= 2;
                    // Warm flickering firelight halo over the chimney cap, brickwork, and flue mouth
                    const double halo = (0.58 * std::exp(-sq((X - (102.5 + 0.35 * zp)) / (5.5 + 5.5 * fb)))
                                         + 0.42 * std::exp(-sq((X - (102.5 + 0.65 * zp)) / (11.0 + 12.0 * fb))))
                                        * (z >= 0 ? (1.0 - smooth(3.0, 16.5, zp)) : std::exp(z * 0.45)) * intensity
                                        * (0.85 + 0.15 * sin(t * 7.3 + fl * 3.0)) * topClear * edge;
                    if (halo > 0.01)
                    {
                        const double hm = structure ? 0.55 : 1.0;
                        w.bg[o] += rint(halo * 64.0 * hm), w.bg[o + 1] += rint(halo * 28.0 * hm), w.bg[o + 2] += rint(halo * 9.0 * hm);
                        if (structure && r >= 11 && r <= 14 && c >= 95 && c <= 110)
                        {
                            const double bw = clamp(halo * 0.75, 0, 0.75);
                            hotInk(hotTable, clamp(0.35 + 0.45 * intensity, 0, 1));
                            w.ink[o] += (hot[0] - w.ink[o]) * bw, w.ink[o + 1] += (hot[1] - w.ink[o + 1]) * bw, w.ink[o + 2] += (hot[2] - w.ink[o + 2]) * bw;
                        }
                    }
                    if (structure || z <= 0.0 || c < 80) continue;
                    // Layer 1: billowing, curling, fire-lit turbulent smoke plume
                    const double dxS = X - spine;
                    const double envS = std::exp(-sq(dxS / rSmoke)) * reachFade;
                    if (envS > 0.015)
                    {
                        const double swirl = sin(zp * 0.28 - t * (1.8 + 2.4 * fb) + dxS * 0.14) * (0.55 + 0.75 * fb);
                        const double n1 = puff((X - 0.55 * driftT) * 0.13 + swirl * 0.65 + 17.3, (Y + 0.72 * driftT) * 0.11 - swirl * 0.45 + 31.7);
                        const double n2 = puff((X - 0.85 * driftT) * 0.27 - swirl * 0.90 + 5.1, (Y + 1.10 * driftT) * 0.23 + swirl * 0.60 + 12.4);
                        const double turb = 0.62 * n1 + 0.38 * n2;
                        const double coverS = envS * (0.42 + 0.68 * fbPow) * (0.75 + 0.35 * swell);
                        const double cutS = 0.54 - 0.32 * coverS;
                        const double qFb = (0.30 + 0.95 * coverS) * smooth(cutS, cutS + 0.34, turb) * topClear * edge;
                        if (qFb > 0.13)
                        {
                            const double gr = 30.0 + 82.0 * std::min(qFb, 1.0) * (0.85 + 0.30 * n2) * (1.0 - 0.18 * fb * smooth(0.55, 1.0, qFb));
                            const double heatNear = std::exp(-sq((X - (102.5 + 0.55 * zp)) / (7.5 + 7.5 * fb)) - sq(zp / (5.5 + 9.5 * intensity)));
                            const double glowLit = clamp(heatNear * (0.35 + 0.85 * intensity) * (0.65 + 0.55 * (1.0 - n1)), 0, 0.88);
                            hotInk(hotTable, clamp(0.18 + 0.55 * glowLit + 0.18 * fbFreq, 0, 0.92));
                            G[i] = S.smokeRamp.pick(clamp(qFb, 0, 1)), w.exposed[i] = 1;
                            w.ink[o] = gr + (hot[0] - gr) * glowLit, w.ink[o + 1] = gr + (hot[1] - gr) * glowLit, w.ink[o + 2] = gr + (hot[2] - gr) * glowLit;
                            if (glowLit > 0.1)
                                w.bg[o] += rint(glowLit * qFb * 22.0), w.bg[o + 1] += rint(glowLit * qFb * 9.0), w.bg[o + 2] += rint(glowLit * qFb * 3.0);
                        }
                    }
                    // Layer 2: three writhing, chaotic chimney fire tongues bursting from the flue
                    double fCh = 0;
                    for (int k = 0; k < 3; ++k)
                    {
                        const double hK = maxH * mouthScale[k] * (0.86 + 0.14 * sin(t * (4.1 + 1.7 * k) + mouthPh[k]));
                        const double v = (z + 0.9 * (fl - 0.5)) / std::max(hK, 0.5);
                        if (! (v >= -0.05 && v < 1.0)) continue;
                        const double vk = v < 0 ? 0 : v;
                        const double whipAmp = (1.2 + 3.6 * fb) * (0.65 + 0.55 * swell) * vk * smooth(0.0, 3.5, zp);
                        const double leanK = (0.55 + 0.95 * fb) * zp
                                             + whipAmp * (0.65 * sin(z * 0.48 - t * whip + mouthPh[k]) + 0.35 * sin(z * 1.05 - t * whip * 1.65 + mouthPh[k] * 1.7));
                        const double streamK = ((fl - 0.5) * (2.0 + 4.2 * fb) * (0.25 + 0.95 * vk) + (sm - 0.5) * 1.5) * smooth(0.0, 2.5, zp);
                        const double wK = (1.9 + 2.1 * fb) * (0.88 + 0.42 * sin(pi * std::pow(vk, 0.72))) * std::pow(1.0 - vk, 0.65);
                        const double coreK = 1.0 - std::abs((X - mouthX[k] - leanK - streamK) / std::max(wK, 0.2));
                        const double fK = (coreK * (1.0 - 0.32 * vk) + 0.16 * (fl - 0.5)) * smooth(-0.05, 0.14, v);
                        if (fK > fCh) fCh = fK;
                    }
                    if (fCh > 0)
                    {
                        const double ripples = sin(0.42 * X + 0.22 * Y + fl * 5.8 - t * (3.2 + 2.5 * fb));
                        const double vein = clamp(0.50 + 0.38 * ripples + 0.22 * (sm - 0.5), 0, 1);
                        const double split = smooth(0.42, 0.76, fl) * smooth(-0.05, 0.85, ripples) * (0.32 + 0.36 * mid);
                        fCh = clamp((fCh - 0.52 * split * (1.0 - 0.35 * fCh)) * topClear * edge, 0, 1);
                        if (fCh > 0.06)
                        {
                            const double heat = clamp(-0.05 + 0.95 * fCh + 0.32 * vein + 0.24 * (mid - 0.5) + 0.18 * swell + 0.12 * fbFreq, 0, 1);
                            hotInk(hotTable, heat);
                            const double white = smooth(0.62, 0.96, heat) * (0.42 + 0.48 * intensity);
                            const double ir = hot[0] + (whiteHot[0] - hot[0]) * white;
                            const double ig = hot[1] + (whiteHot[1] - hot[1]) * white;
                            const double ib = hot[2] + (whiteHot[2] - hot[2]) * white;
                            G[i] = fCh < 0.22 && fl > 0.52 ? S.tick : S.flameRamp.pick(clamp(0.04 + 0.78 * fCh + 0.28 * vein + 0.14 * (fl - 0.5), 0, 1));
                            w.exposed[i] = 1;
                            w.ink[o] = ir, w.ink[o + 1] = ig, w.ink[o + 2] = ib;
                            const double back = (0.08 + 0.30 * std::pow(fCh, 1.15)) * (0.65 + 0.45 * intensity);
                            w.bg[o] += (ir - w.bg[o]) * back, w.bg[o + 1] += (ig - w.bg[o + 1]) * back, w.bg[o + 2] += (ib - w.bg[o + 2]) * back;
                            if (fCh > w.fire[i]) w.fire[i] = fCh;
                        }
                    }
                }
            }
            // Layer 3: whipping ballistic sparks erupting from the flue across the upper-right sky
            const int nSparks = std::min((int) std::floor(8.0 + 34.0 * fb * (0.52 + 0.48 * swell)), 48);
            for (int j = 0; j < nSparks; ++j)
            {
                const double* m = data::embol + j * 7;
                const double a = m[0], b = m[1], cc = m[2], ph = m[3], v = m[4], dc = m[5], sz = m[6];
                const double speed = 0.58 + 0.95 * fb + 0.45 * v + 0.38 * swell * fb;
                const double turn = ph + t * speed, age = turn - std::floor(turn);
                const double sx = 98.5 + 8.0 * a + age * (10.0 + 36.0 * fb * (0.55 + 0.65 * b))
                                  + (1.8 + 4.2 * fb) * sin(age * (6.5 + 5.0 * cc) + dc * 9.0 + t * (2.2 + 2.5 * fb));
                const double sy = 21.5 - age * (7.0 + 13.0 * (0.5 + 0.5 * cc) * (0.55 + 0.45 * fb))
                                  + (1.4 + 2.2 * fb) * std::cos(age * 8.0 + ph * 6.0);
                if (! (sx > -1 && sx < cols && sy > -2 && sy < 2 * rows)) continue;
                const int ix = (int) sx, iy = (int) (sy / 2.0);
                if (! (ix >= 0 && ix < cols && iy >= 3 && iy <= 10)) continue;
                const int idx = iy * cols + ix;
                if (data::surface[idx] >= 2 || w.fire[idx] > 0.25) continue;
                G[idx] = age < 0.32 && sz > 0.45 ? S.star : sz > 0.72 ? S.plus : sz > 0.36 ? S.tick : S.dot;
                hotInk(hotTable, clamp(0.42 + 0.58 * sz + 0.15 * swell, 0, 1));
                const double white = clamp((1.0 - age) * (0.45 + 0.45 * swell), 0, 0.9);
                const double fade = (0.48 + 0.52 * sin(age * pi)) * (0.72 + 0.28 * intensity);
                w.exposed[idx] = 1;
                for (int ch = 0; ch < 3; ++ch)
                    w.ink[idx * 3 + ch] = (hot[ch] + (whiteHot[ch] - hot[ch]) * white) * fade + 13.0 * (1.0 - fade);
            }
        }
        // very low-frequency light scattered by the smoke around the hot forms
        const bool glow = d > 0.2 || fb > 0;
        if (glow)
        {
            const double paneEnergy = 0.04 + 0.38 * inside;
            for (int i = 0; i < cells; ++i) w.blurA[i] = (std::uint8_t) (clamp(w.fire[i] * 0.90 + ((data::flags[i] & 1) != 0 ? paneEnergy : 0), 0, 1) * 255);
            for (int pass = 0; pass < 3; ++pass)
            {
                const std::uint8_t* src = (pass & 1) ? w.blurB : w.blurA;
                std::uint8_t* dst = (pass & 1) ? w.blurA : w.blurB;
                for (int r = 0; r < rows; ++r) blurLine(src, dst, r * cols, 1, cols);
            }
            for (int pass = 0; pass < 3; ++pass)
            {
                const std::uint8_t* src = (pass & 1) ? w.blurA : w.blurB;
                std::uint8_t* dst = (pass & 1) ? w.blurB : w.blurA;
                for (int c = 0; c < cols; ++c) blurLine(src, dst, c, cols, rows);
            }
            const double air = (0.35 + 1.08 * norm) * (fb > 0 ? std::max(d, 0.45 * fb) : d);
            for (int i = 0, o = 0; i < cells; ++i, o += 3)
            {
                double atmosphere = (double) ((float) w.blurA[i] / 255.0f) * (data::surface[i] >= 2 ? 0.28 : 1) * air;
                if (fuel > 0) atmosphere *= 1 - 0.6 * fuel * clamp(w.veil[i], 0, 1); // [fx] fuel: thick smoke keeps the glow back
                w.bg[o] += rint(atmosphere * 68), w.bg[o + 1] += rint(atmosphere * 24), w.bg[o + 2] += rint(atmosphere * 9);
            }
        }
        // [fx] 0.4.0 trash: dying-battery voltage sag, physical weathering, magnetic dropout flicker & crackle sparks
        if (tr > 0 || sag > 0 || drop > 0 || crack > 0)
        {
            const auto clampInt = [](int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; };
            // A. Dying-battery voltage sag & window filament sputter
            if (sag > 0)
            {
                const double sagDim = 1.0 - 0.56 * sag, bgDim = 1.0 - 0.48 * sag;
                const double gShift = 1.0 - 0.16 * sag, bShift = 1.0 - 0.28 * sag;
                const int sagTick = (int) std::floor(t * 24.0);
                for (int r = 0, i = 0; r < rows; ++r)
                    for (int c = 0; c < cols; ++c, ++i)
                    {
                        const int o = i * 3;
                        double dimI = sagDim, dimB = bgDim;
                        if (sag > 0.22 && (data::flags[i] & 1) != 0)
                        {
                            const double sput = 0.58 + 0.42 * hash2(r * 7 + (c / 4), sagTick);
                            dimI *= sput, dimB *= sput;
                        }
                        w.ink[o] = 13.0 + (w.ink[o] - 13.0) * dimI;
                        w.ink[o + 1] = 13.0 + (w.ink[o + 1] - 13.0) * dimI * gShift;
                        w.ink[o + 2] = 13.0 + (w.ink[o + 2] - 13.0) * dimI * bShift;
                        w.bg[o] = 13.0 + (w.bg[o] - 13.0) * dimB;
                        w.bg[o + 1] = 13.0 + (w.bg[o + 1] - 13.0) * dimB * gShift;
                        w.bg[o + 2] = 13.0 + (w.bg[o + 2] - 13.0) * dimB * bShift;
                    }
            }
            // B. Progressive physical weathering: worn grainy cells, dust specks & vertical tape wear scratches
            if (tr > 0)
            {
                const int wearTick = (int) std::floor(t * 2.5);
                const double wearRate = 0.28 * std::pow(tr, 1.35);
                const double dustRate = tr > 0.15 ? 0.045 * std::pow(tr, 1.5) : 0.0;
                const std::uint8_t wornG[6] = { S.colon, S.period, S.comma, S.dot, S.semi, 0 };
                for (int r = 3; r < rows; ++r)
                    for (int c = 0; c < cols; ++c)
                    {
                        const int i = r * cols + c, o = i * 3;
                        const double hW = hash2(c * 3 + (r & 1), r * 5 + wearTick);
                        if (G[i] != 0)
                        {
                            if (hW < wearRate)
                            {
                                const double hG = hash2(c * 7 + 13, r * 11 + wearTick);
                                const int pickIdx = clampInt((int) std::floor(hG * (tr > 0.65 ? 6.0 : 5.0)), 0, 5);
                                G[i] = wornG[pickIdx];
                                const double ash = 68.0 + 36.0 * hG;
                                for (int ch = 0; ch < 3; ++ch) w.ink[o + ch] += (ash - w.ink[o + ch]) * 0.36;
                            }
                        }
                        else if (dustRate > 0 && hW < dustRate)
                        {
                            const double hD = hash2(c * 13 + 5, r * 7 + wearTick);
                            G[i] = hD > 0.66 ? S.dot : hD > 0.33 ? S.period : S.comma;
                            w.exposed[i] = 1;
                            const double dg = 58.0 + 48.0 * hD * tr;
                            w.ink[o] = dg, w.ink[o + 1] = dg * 0.96, w.ink[o + 2] = dg * 0.90;
                        }
                    }
                if (tr > 0.22)
                {
                    const int nStreaks = 1 + (int) std::floor(5.0 * smooth(0.22, 1.0, tr));
                    const int sTick = (int) std::floor(t * 7.0);
                    for (int k = 0; k < nStreaks; ++k)
                    {
                        if (hash2(k * 17 + 3, sTick) < 0.30) continue;
                        const double pos = hash2(k * 23 + 7, 41) + t * (0.04 + 0.07 * hash2(k * 11 + 1, 43));
                        const int sc = clampInt(4 + (int) std::floor((pos - std::floor(pos)) * 151.0), 4, 155);
                        const double scratchBright = (52.0 + 46.0 * tr) * (0.65 + 0.35 * hash2(k, sTick + 5));
                        for (int r = 3; r < rows - 1; ++r)
                        {
                            if (hash2(sc + r * 3, sTick) < 0.28) continue;
                            const int i = r * cols + sc, o = i * 3;
                            if (w.fire[i] > 0.35) continue;
                            G[i] = (r & 1) ? S.colon : S.bar;
                            w.exposed[i] = 1;
                            w.ink[o] = scratchBright, w.ink[o + 1] = scratchBright * 0.95, w.ink[o + 2] = scratchBright * 0.88;
                        }
                    }
                }
            }
            // C. Magnetic tape dropout scanline flicker & horizontal tracking slip
            if (drop > 0.03)
            {
                const int dropTick = (int) std::floor(t * 20.0);
                const double thresh = 0.20 + 0.62 * drop;
                for (int r = 3; r < rows; ++r)
                {
                    const double hBand = hash2(r / 3, dropTick);
                    const double hRow = hash2(r, dropTick + 13);
                    const double bandMask = (hBand < thresh ? 1.0 : 0.0) * (0.55 + 0.45 * hRow);
                    if (bandMask <= 0) continue;
                    const double fade = 1.0 - 0.86 * drop * bandMask;
                    const int shift = (drop > 0.25 && hBand < thresh * 0.72) ? ((hRow < 0.5 ? -1 : 1) * (drop > 0.62 ? 2 : 1)) : 0;
                    const int baseI = r * cols;
                    if (shift != 0)
                    {
                        std::memcpy(w.rowG, G + baseI, (size_t) cols);
                        std::memcpy(w.rowExp, w.exposed + baseI, (size_t) cols);
                        std::memcpy(w.rowInk, w.ink + baseI * 3, (size_t) (cols * 3) * sizeof(double));
                        std::memcpy(w.rowBg, w.bg + baseI * 3, (size_t) (cols * 3) * sizeof(double));
                    }
                    for (int c = 0; c < cols; ++c)
                    {
                        const int i = baseI + c, o = i * 3;
                        if (shift != 0)
                        {
                            const int sc = clampInt(c - shift, 0, cols - 1);
                            G[i] = w.rowG[sc], w.exposed[i] = w.rowExp[sc];
                            w.ink[o] = w.rowInk[sc * 3], w.ink[o + 1] = w.rowInk[sc * 3 + 1], w.ink[o + 2] = w.rowInk[sc * 3 + 2];
                            w.bg[o] = w.rowBg[sc * 3], w.bg[o + 1] = w.rowBg[sc * 3 + 1], w.bg[o + 2] = w.rowBg[sc * 3 + 2];
                        }
                        for (int ch = 0; ch < 3; ++ch)
                        {
                            w.ink[o + ch] = 13.0 + (w.ink[o + ch] - 13.0) * fade;
                            w.bg[o + ch] = 13.0 + (w.bg[o + ch] - 13.0) * fade;
                        }
                        if (drop * bandMask > 0.52)
                        {
                            const double hE = hash2(c * 5 + r, dropTick + 31);
                            if (hE < 0.55 * drop) G[i] = 0;
                            else if (G[i] != 0 && hE < 0.85) G[i] = hE > 0.70 ? S.dot : S.period;
                        }
                    }
                }
            }
            // D. Live crackle sparks & torn-speaker timber edge shudder
            if (crack > 0.04)
            {
                const int cTick = (int) std::floor(t * 24.0);
                if (crack > 0.28)
                {
                    const double shRate = 0.14 * crack;
                    const std::uint8_t shG[4] = { S.semi, S.colon, S.tick, S.tilde };
                    for (int r = 10; r < rows - 2; ++r)
                        for (int c = 1; c < cols - 1; ++c)
                        {
                            const int i = r * cols + c, s = data::surface[i];
                            if ((s == 2 || s == 3) && (data::surface[i - 1] != s || data::surface[i + 1] != s))
                            {
                                const double hSh = hash2(c * 11 + r * 3, cTick);
                                if (hSh < shRate)
                                {
                                    const int o = i * 3;
                                    G[i] = shG[clampInt((int) std::floor(hSh / shRate * 4.0), 0, 3)];
                                    w.exposed[i] = 1;
                                    w.ink[o] = std::min(255.0, w.ink[o] + 95.0 * crack);
                                    w.ink[o + 1] = std::min(255.0, w.ink[o + 1] + 55.0 * crack);
                                    w.ink[o + 2] = std::min(255.0, w.ink[o + 2] + 20.0 * crack);
                                }
                            }
                        }
                }
                const int nCrack = (int) std::floor(6.0 + 48.0 * crack * (0.45 + 0.55 * std::max(tr, crack)));
                const std::uint8_t spG[6] = { S.star, S.plus, S.tick, S.comma, S.period, S.semi };
                for (int k = 0; k < nCrack; ++k)
                {
                    const int sc = clampInt(2 + (int) std::floor(hash2(k * 7 + 3, cTick) * 156.0), 2, 157);
                    const int sr = clampInt(3 + (int) std::floor(hash2(k * 11 + 19, cTick) * (double) (rows - 5)), 3, rows - 3);
                    const int idx = sr * cols + sc, o = idx * 3;
                    const double hK = hash2(k * 13 + 7, cTick + 5);
                    G[idx] = spG[clampInt((int) std::floor(hK * 6.0), 0, 5)];
                    w.exposed[idx] = 1;
                    hotInk(hotTable, clamp(0.55 + 0.45 * hK, 0, 1));
                    const double wMix = 0.25 + 0.65 * hK * crack;
                    w.ink[o] = hot[0] + (whiteHot[0] - hot[0]) * wMix;
                    w.ink[o + 1] = hot[1] + (whiteHot[1] - hot[1]) * wMix;
                    w.ink[o + 2] = hot[2] + (whiteHot[2] - hot[2]) * wMix;
                    if (hK < 0.34)
                        w.bg[o] += rint(14.0 * crack), w.bg[o + 1] += rint(7.0 * crack), w.bg[o + 2] += rint(2.0 * crack);
                }
            }
        }
        for (int i = 0, o = 0; i < cells; ++i, o += 3)
        {
            const double k = w.exposed[i] ? exposure : 1;
            for (int ch = 0; ch < 3; ++ch)
            {
                grid.ink[o + ch] = (std::uint8_t) (rint(clamp(13 + (w.ink[o + ch] - 13) * k, 0, 255) / 5) * 5); // stable ink quantization: no shimmer in the timber
                grid.bg[o + ch] = (std::uint8_t) clamp(rint(w.bg[o + ch]), 0, 255);
            }
        }
        return grid;
    }

    const Grid& last() const { return grid; }
    const double* fire() const { return scratch->fire; } // per cell, how much flame the last frame had there (FxCabin's crossfade reads it)

private:
    struct Scratch
    {
        double flow[cells], small[cells], middle[cells], rear[cells], upper[cells], windows[cells], corner[cells], fire[cells];
        double ink[cells * 3], bg[cells * 3];
        double veil[cells]; // [fx] fuel: how much of the fire's scattered light the heavy smoke keeps back
        std::uint8_t exposed[cells], blurA[cells], blurB[cells];
        std::uint8_t rowG[cols], rowExp[cols]; // [fx] trash: row scratch for dropout horizontal shift
        double rowInk[cols * 3], rowBg[cols * 3];
        float lattice[64 * 40];
    };

    // value noise over a lattice of hash2: the lattice this frame can touch is hashed once, then every cell interpolates
    void noiseField(double* out, double xScale, double wobble, double wobbleRate, double wobblePhase, double yScale, double yShift)
    {
        float* lattice = scratch->lattice;
        const int x0 = (int) std::floor(0.5 * xScale - std::abs(wobble)), x1 = (int) std::floor(159.5 * xScale + std::abs(wobble)) + 1;
        const long long y0 = (long long) std::floor(yScale + yShift), y1 = (long long) std::floor(105 * yScale + yShift) + 1;
        const int w = x1 - x0 + 1, h = (int) (y1 - y0) + 1; // at most 51 x 29 for the three fields used
        for (int y = 0, k = 0; y < h; ++y)
            for (int x = 0; x < w; ++x, ++k) lattice[k] = detail::hash2(x0 + x, (int) (y0 + y));
        for (int r = 0, i = 0; r < rows; ++r)
        {
            const double Y = 2 * r + 1, shift = wobble != 0 ? std::sin(Y * wobbleRate + wobblePhase) * wobble : 0, y = Y * yScale + yShift, iy = std::floor(y);
            double fy = y - iy;
            fy = fy * fy * (3 - 2 * fy);
            const int row = (int) ((long long) iy - y0) * w - x0;
            for (int c = 0; c < cols; ++c, ++i)
            {
                const double x = (c + 0.5) * xScale + shift, ix = std::floor(x);
                const int k = row + (int) ix;
                double fx = x - ix;
                fx = fx * fx * (3 - 2 * fx);
                out[i] = ((1 - fx) * lattice[k] + fx * lattice[k + 1]) * (1 - fy) + ((1 - fx) * lattice[k + w] + fx * lattice[k + w + 1]) * fy;
            }
        }
    }

    // The flame tongues. Only the cells a tongue can reach are visited; the result is the same as evaluating everywhere.
    void tongues(double* out, const double* sources, int count, double drive, double t, double hit, double energy)
    {
        using namespace detail;
        const double* flow = scratch->flow;
        const double* small = scratch->small;
        const double pi = 3.141592653589793;
        std::fill(out, out + cells, 0.0);
        for (int n = 0; n < count; ++n)
        {
            const double* q = sources + n * 6;
            const double x = q[0], y = q[1], w = q[2], h = q[3], at = q[4], p = q[5];
            double g = clamp((drive - at) / (1 - at), 0, 1);
            if (g <= 0) continue;
            g = std::pow(g, 0.88);
            const double height = std::max(h * g * (0.92 + 0.067 * std::sin(2.5 * t + p) + 0.054 * energy + 0.13 * hit * (0.65 + 0.35 * std::sin(p))), 0.1);
            const double base = w * (0.26 + 0.74 * g), reach = 1.12 * std::max(base * 1.41 * 1.2, 0.02), drift = 0.97 * w;
            const int c0 = std::max(0, (int) std::floor(x - 1.9 * g - drift - reach - 0.5)), c1 = std::min(cols - 1, (int) std::ceil(x + 13.1 * g + drift + reach - 0.5));
            for (int c = c0; c <= c1; ++c)
            {
                const double X = c + 0.5, top = y + (X - x) * 0.18;
                const int r0 = std::max(0, (int) std::floor((top - 0.95 - height - 1) / 2)), r1 = std::min(rows - 1, (int) std::ceil((top + 0.95 + 0.04 * height - 1) / 2));
                for (int r = r0; r <= r1; ++r)
                {
                    const int i = r * cols + c;
                    const double fl = flow[i], v = (y - (2 * r + 1) + (X - x) * 0.18 + 1.9 * (fl - 0.5)) / height;
                    if (! (v >= -0.04 && v < 1)) continue;
                    const double k = v < 0 ? 0 : v;
                    const double stream = (fl - 0.5) * w * (0.59 + 1.04 * k) + (small[i] - 0.5) * w * 0.31, off = X - x - stream, gk = g * k;
                    if (off <= -1.9 * gk - reach || off >= 13.1 * gk + reach) continue; // the lean is within gk * [-1.9, 13.1]
                    const double lean = gk * (5.6 + 5.1 * std::sin(1.18 * t + p + k * 5.8) + 2.4 * std::sin(2.19 * t + p + k * 8.7));
                    const double side = X - x - lean, dx = side - stream;
                    if (std::abs(dx) >= reach) continue;
                    const double width = base * (0.94 + 0.47 * std::sin(pi * std::pow(k, 0.69))) * std::pow(1 - k, 0.74);
                    const double sign = side > 0 ? 1 : side < 0 ? -1 : 0;
                    const double core = 1 - std::abs(dx / std::max(width * (1 + 0.20 * std::sin(p + 2 * k) * sign), 0.02));
                    double f = core * (1 - 0.42 * k) + 0.13 * (fl - 0.5);
                    if (f <= 0) continue;
                    f *= smooth(-0.04, 0.11 + 0.16 * (1 - core), v); // jagged, scalloped fuel line at the lower edge
                    if (f > out[i]) out[i] = f;
                }
            }
        }
    }

    const detail::Statics& statics;
    std::unique_ptr<Scratch> scratch;
    Grid grid {};
};

// [fx] The picture with the three 0.2.0 knobs, the site's cabin-fx.js. feedback and fuel are layers inside Cabin::frame;
// mix is here: the dry cabin (Astra's drive 0: dark, the lamp in one window) and the burning one are two frames of the
// same renderer at the same instant, and every cell is a blend of the two. At feedback 0, fuel 0, mix 1 the frame is
// the plain cabin's.
class FxCabin
{
public:
    const Grid& frame(double drive, double tone, double outputDb, double env, double hit, double t, const Fx& fx = {})
    {
        const double m = fx.mix == fx.mix ? detail::clamp(fx.mix, 0, 1) : 1;
        if (m >= 1) return wet.frame(drive, tone, outputDb, env, hit, t, flickerGain, &fx);
        const Grid& D = dry.frame(0, tone, outputDb, env, hit, t);
        if (m <= 0) return D;
        const Grid& W = wet.frame(drive, tone, outputDb, env, hit, t, flickerGain, &fx);
        const double* fire = wet.fire();
        for (int i = 0, o = 0; i < cells; ++i, o += 3)
        {
            const std::uint8_t gd = D.glyph[i], gw = W.glyph[i];
            std::uint8_t g = gd;
            const std::uint8_t* from = D.ink;
            const std::uint8_t* to = W.ink;
            if (gd != gw)
            {
                // a cell that differs turns when the mix passes its own level: the hottest cores first, the thin edges last
                const double strength = fire[i] > 0.05 ? fire[i] : 0.45, level = 0.12 + 0.76 * (1 - strength);
                if (m > level)
                {
                    g = gw;
                    if (gd == 0) from = D.bg;
                }
                else if (gw == 0)
                    to = W.bg;
            }
            out.glyph[i] = g;
            for (int ch = 0; ch < 3; ++ch)
            {
                out.ink[o + ch] = (std::uint8_t) (detail::rint((from[o + ch] + (to[o + ch] - from[o + ch]) * m) / 5) * 5);
                const double b = D.bg[o + ch] + (W.bg[o + ch] - D.bg[o + ch]) * m, low = std::floor(b);
                out.bg[o + ch] = (std::uint8_t) (b - low >= 0.5 ? low + 1 : low); // Math.round
            }
        }
        return out;
    }

private:
    Cabin wet, dry;
    Grid out {};
};

// ---- audio: what env and hit should be ----
// Astra measured the drum loop per 50 ms frame: RMS -> env (smoothed to 31 % memory per 50 ms), spectral flux -> hit
// (instant attack, decaying to 62 % per 50 ms), both scaled between quantiles of the whole loop. Live there is no
// whole loop, so the level is read on a fixed dB scale and a hit is fast energy jumping over slow energy; the
// constants were fitted to Astra's envelopes on that loop. Feed it the RMS of each new block of the plugin's output
// (any block length, the result does not depend on it). Same code as the site's createFollower().
class Follower
{
public:
    double env = 0, hit = 0;
    // rms: linear RMS of the newest block (1 = full scale), seconds: its duration
    void push(double rms, double seconds)
    {
        const double db = rms > 1e-5 ? 20 * std::log10(rms) : -100, level = detail::clamp((db + 36) / 30, 0, 1); // -36 dBFS .. -6 dBFS
        env += (std::pow(level, 2.5) - env) * (1 - std::pow(0.31, seconds / 0.05));
        const double power = rms * rms;
        fast += (power - fast) * (1 - std::exp(-seconds / 0.008));
        const double onset = detail::clamp((10 * std::log10((fast + 1e-9) / (slow + 1e-9)) - 2) / 6, 0, 1) * std::min(1.0, level * 4); // 8 dB over the last 60 ms = a full hit
        slow += (power - slow) * (1 - std::exp(-seconds / 0.06));
        hit = std::max(onset, hit * std::pow(0.62, seconds / 0.05));
    }
    void reset() { env = hit = fast = slow = 0; }

private:
    double fast = 0, slow = 0;
};

// ---- compositing (still no JUCE) ----
// Astra's compositor: every cell is its backing colour with its glyph stamped in its ink through a mask of four coverage
// levels (0, 1/3, 2/3, 1). At Astra's own raster (1120 x 742) the masks are his atlas itself, so the pixels are his frame
// exactly; at twice that they are the same atlas made at 24 px. At any other size the host rasterises the
// glyphs once per size as coverage 0..255 (mask(g), tileWidth() x tileHeight(), the cell's top left at 0,0, the baseline
// at baseline()) and calls quantise(). A frame only recomposites the cells whose glyph or colours changed. Pixels are 32-bit 0xffRRGGBB words (JUCE's ARGB on
// little-endian machines). resize() allocates; composite() never does.
class Compositor
{
public:
    struct Rect { int x = 0, y = 0, w = 0, h = 0; };

    bool resize(int pixelsWide, int pixelsHigh) // true if the masks need rasterising again
    {
        if (pixelsWide == wide && pixelsHigh == high) return false;
        wide = pixelsWide, high = pixelsHigh;
        cw = (double) wide / cols, ch = (double) high / rows;
        const int k = wide % width == 0 && high == wide / width * height ? wide / width : 0;
        const std::uint8_t* atlas = k == 1 ? data::atlas1 : k == 2 ? data::atlas2 : nullptr;
        if (atlas != nullptr) // Astra's own raster, or twice it: his atlas
        {
            tw = cellW * k, th = cellH * k;
            masks.assign(atlas, atlas + tw * th * data::glyphCount);
        }
        else
        {
            tw = (int) std::ceil(cw) + 1, th = (int) std::ceil(ch) + 1;
            masks.assign((size_t) (tw * th * data::glyphCount), 0);
        }
        hostMasks = atlas == nullptr;
        for (int c = 0; c <= cols; ++c) x0[c] = (int) std::lround(c * cw);
        for (int r = 0; r <= rows; ++r) y0[r] = (int) std::lround(r * ch);
        invalidate();
        return hostMasks;
    }
    void invalidate() { std::memset(seenGlyph, 255, sizeof(seenGlyph)); }
    bool needsMasks() const { return hostMasks; } // false at 1120 x 742 and 2240 x 1484, where the masks are Astra's atlas
    // After the host has written every mask() as coverage 0..255: cut them to Astra's four levels.
    void quantise()
    {
        for (auto& m : masks) m = (std::uint8_t) ((3 * m + 127) / 255);
    }
    int tileWidth() const { return tw; }
    int tileHeight() const { return th; }
    double cellWidth() const { return cw; }
    double cellHeight() const { return ch; }
    double fontSize() const { return fontPx / cellW * cw; }      // em size in pixels
    double baseline() const { return ch * 12.0 / 14.0; }         // Pillow's anchor "mm" in Astra's cell
    std::uint8_t* mask(int glyph) { return masks.data() + (size_t) (glyph * tw * th); }

    // pixels: top-left of a wide x high buffer of 32-bit words, lineStride in bytes. Returns the changed rectangle.
    Rect composite(const Grid& grid, std::uint8_t* pixels, std::ptrdiff_t lineStride)
    {
        int top = rows, bottom = -1, left = cols, right = -1;
        for (int r = 0, i = 0; r < rows; ++r)
        {
            const int ya = y0[r], yb = y0[r + 1];
            for (int c = 0; c < cols; ++c, ++i)
            {
                const std::uint8_t* I = grid.ink + i * 3;
                const std::uint8_t* B = grid.bg + i * 3;
                const std::uint8_t g = grid.glyph[i];
                const std::uint32_t ink = (std::uint32_t) (I[0] << 16 | I[1] << 8 | I[2]), paper = 0xff000000u | (std::uint32_t) (B[0] << 16 | B[1] << 8 | B[2]);
                if (seenGlyph[i] == g && seenBg[i] == paper && (g == 0 || seenInk[i] == ink)) continue;
                seenGlyph[i] = g, seenInk[i] = ink, seenBg[i] = paper;
                top = std::min(top, r), bottom = std::max(bottom, r), left = std::min(left, c), right = std::max(right, c);
                const int xa = x0[c], xb = x0[c + 1];
                const int br = B[0], bg = B[1], bb = B[2], dr = I[0] - br, dg = I[1] - bg, db = I[2] - bb;
                const std::uint8_t* tile = masks.data() + (size_t) (g * tw * th);
                const std::uint32_t shades[4] = { paper, shade(br, bg, bb, dr, dg, db, 2), shade(br, bg, bb, dr, dg, db, 4), 0xff000000u | ink };
                for (int y = ya; y < yb; ++y)
                {
                    std::uint32_t* p = reinterpret_cast<std::uint32_t*>(pixels + lineStride * y) + xa;
                    if (g == 0)
                    {
                        std::fill(p, p + (xb - xa), paper);
                        continue;
                    }
                    const std::uint8_t* m = tile + (y - ya) * tw;
                    for (int x = xa; x < xb; ++x, ++m, ++p) *p = shades[*m & 3];
                }
            }
        }
        if (bottom < 0) return {};
        return { x0[left], y0[top], x0[right + 1] - x0[left], y0[bottom + 1] - y0[top] };
    }

private:
    // Astra's stamp: backing + floor((ink - backing) * weight / 6 + 1/2), weight 2 or 4 of 6
    static int floorSixth(int v) { return v >= 0 ? v / 6 : -((5 - v) / 6); }
    static std::uint32_t shade(int br, int bg, int bb, int dr, int dg, int db, int weight)
    {
        return 0xff000000u | (std::uint32_t) ((br + floorSixth(dr * weight + 3)) << 16 | (bg + floorSixth(dg * weight + 3)) << 8 | (bb + floorSixth(db * weight + 3)));
    }

    int wide = 0, high = 0, tw = 0, th = 0;
    bool hostMasks = true;
    double cw = 0, ch = 0;
    int x0[cols + 1] {}, y0[rows + 1] {};
    std::vector<std::uint8_t> masks;
    std::uint8_t seenGlyph[cells] {};
    std::uint32_t seenInk[cells] {}, seenBg[cells] {};
};

}} // namespace arsonist::cabin

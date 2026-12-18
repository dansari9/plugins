#pragma once
#include "Crumb.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <utility>
#include <vector>

// crumb's pictures with depth (0.6.0): planet, fan, strata, terrain, abacus. Each is drawn on the picture's own 252 x 64
// dots (2 x 4 a cell) through a small z-buffer of dots: faces hide what is behind them, a dot's ink fades and its size
// falls with distance, a face's shade is how many of its dots print. This file is the site's public/js/crumb-depth.js
// line for line (the same arithmetic in the same order, doubles, the same float and byte stores), so the two draw the
// same dots from the same input; tools/crumb/depth-parity.mjs in the site's repository measures it.
//
// What a picture shows comes from a second engine (crumb::Probe, the processor's own DSP) run on a held stretch of the
// input with the settings as they stand. That run happens only when a setting changes or the held stretch moves on
// (every 3.6 s of audio, and at once when sound starts or stops), at most fifteen times a second, and never on the audio
// thread; a frame only eases toward the last result and draws.
#if defined(__clang__)
 #pragma STDC FP_CONTRACT OFF // no fused multiply-adds: the page has none
#endif

namespace crumb::depth
{
inline constexpr int CAP = 1 << 17, MASK = CAP - 1, LEVELS = 16, BARS = 63, ROWS = 20, NB = 9;
inline constexpr double EVERY = 3.6, EASE = 0.112, PI = 3.141592653589793; // seconds: how long a stretch is held; a frame's ease toward a new result
enum Scene { planet, fan, strata, terrain, abacus, numScenes };
inline constexpr const char* names[numScenes] { "planet", "fan", "strata", "terrain", "abacus" };
// Heavier probes run less often during a drag. Drawing and easing continue at 60 Hz.
inline constexpr int probeSpacingMs[numScenes] { 220, 220, 150, 0, 66 };
// inks: the accent (the plates print it pink to orange to yellow across the panel), the neutrals (the picture's tint),
// the page's cream, the clip ink
enum Ink : uint8_t { ACC = 1, NEU = 2, CREAM = 3, HOT = 4 };
// the parameters by ID order (Crumb.cpp checks them against its own)
enum { pPreamp = 0, pBits = 1, pDither = 3, pRate = 4, pJitter = 5, pApproxOn = 6, pImagesOn = 8, pFType = 10, pFOrder = 11, pCutoff = 12, pReso = 13, pMix = 14,
       pOutput = 15, pBypass = 16, pLoss = 18, pDrop = 20, pGate = 24, pStereo = 25, pLowCut = 26, pHighCut = 27, pSlope = 28, pInvert = 29 };

inline bool exactlyEqual(double a, double b) { return ! (a < b || a > b); }
inline double clampd(double v, double lo, double hi) { return std::min(hi, std::max(lo, v)); }
inline double orElse(double v, double other) { return v > 0 || v < 0 ? v : other; } // v || other
inline double jsRound(double v) { return std::floor(v + 0.5); } // Math.round
inline uint8_t byteOf(double v) { return (uint8_t) ((long long) v & 255); } // a Uint8Array's store
inline double bayer(int i) { static constexpr int m[16] { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 }; return (m[i] + 0.5) / 16; }
inline double hash(int n) // 0..1, the same in the page
{
    uint32_t x = ((uint32_t) n ^ 0x9e3779b9u) * 0x85ebca6bu;
    x ^= x >> 13, x *= 0xc2b2ae35u, x ^= x >> 16;
    return (double) x / 4294967296.0;
}

struct V3 { double x = 0, y = 0, z = 0; }; // a point in space, or one on the picture with 1/depth as z

struct Raster
{
    int w = 0, h = 0;
    std::vector<float> iz;
    std::vector<uint8_t> ramp, lum;
    double f = 1, cx = 0, cy = 0, sx = 0, sy = 0;
    V3 eye, F, R, U;

    Raster(int width, int height) : w(width), h(height), iz((size_t) (width * height)), ramp((size_t) (width * height)), lum((size_t) (width * height)) {}
    void clear() { std::fill(iz.begin(), iz.end(), 0.0f), std::fill(ramp.begin(), ramp.end(), (uint8_t) 0); }
    void look(V3 from, V3 target)
    {
        auto n = [](V3 v) { const double l = std::hypot(v.x, v.y, v.z); return V3 { v.x / l, v.y / l, v.z / l }; };
        F = n({ target.x - from.x, target.y - from.y, target.z - from.z }), R = n({ F.z, 0, -F.x });
        eye = from, U = { F.y * R.z - F.z * R.y, F.z * R.x - F.x * R.z, F.x * R.y - F.y * R.x };
    }
    // the scale and centre that put these points inside the picture; returns their nearest and farthest depth
    std::pair<double, double> fit(std::initializer_list<V3> points, double mx, double my)
    {
        f = 1, cx = cy = 0;
        const double inf = std::numeric_limits<double>::infinity();
        double x0 = inf, x1 = -inf, y0 = inf, y1 = -inf, near = inf, far = 0;
        for (const auto& p : points)
        {
            const V3 q = project(p.x, p.y, p.z);
            x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y), near = std::min(near, 1 / q.z), far = std::max(far, 1 / q.z);
        }
        sx = (w - 2 * mx) / (x1 - x0), sy = (h - 2 * my) / (y1 - y0);
        f = std::min(sx, sy);
        cx = w / 2.0 - f * (x0 + x1) / 2, cy = h / 2.0 - f * (y0 + y1) / 2;
        return { near, far };
    }
    // a camera on eye(h), at the height h that makes the points fill the picture both ways (higher: the floor stands taller)
    template <class Eye>
    std::pair<double, double> frame(Eye&& at, V3 target, std::initializer_list<V3> points, double mx, double my, double lo, double hi)
    {
        std::pair<double, double> out;
        for (int k = 0; k < 16; ++k)
        {
            const double height = (lo + hi) / 2;
            look(at(height), target), out = fit(points, mx, my);
            if (sx > sy) hi = height; else lo = height;
        }
        return out;
    }
    V3 project(double x, double y, double z) const
    {
        const double dx = x - eye.x, dy = y - eye.y, dz = z - eye.z;
        const double d = 1 / std::max(0.05, dx * F.x + dy * F.y + dz * F.z);
        return { cx + f * (dx * R.x + dy * R.y + dz * R.z) * d, cy - f * (dx * U.x + dy * U.y + dz * U.z) * d, d };
    }
    static int cell(double v) { return (int) clampd(v, -1.0e9, 1.0e9); }
    // a face: it hides what is behind all of it and prints `density` of its dots
    void tri(const V3& a, const V3& b, const V3& c, uint8_t ink, double shade, double density)
    {
        const double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::abs(area) < 1e-6) return;
        const double inverseArea = 1 / area;
        // Visit only the pixel centres the barycentric test can reach, including its tolerance for shared edges.
        const double minX = std::min({ a.x, b.x, c.x }), maxX = std::max({ a.x, b.x, c.x });
        const double minY = std::min({ a.y, b.y, c.y }), maxY = std::max({ a.y, b.y, c.y });
        const double padX = 2e-4 * (maxX - minX), padY = 2e-4 * (maxY - minY);
        const int x0 = std::max(0, cell(std::ceil(minX - 0.5 - padX))), x1 = std::min(w - 1, cell(std::floor(maxX - 0.5 + padX)));
        const int y0 = std::max(0, cell(std::ceil(minY - 0.5 - padY))), y1 = std::min(h - 1, cell(std::floor(maxY - 0.5 + padY)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const double px = x + 0.5, py = y + 0.5;
                const double w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) * inverseArea;
                const double w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) * inverseArea, w2 = 1 - w0 - w1;
                if (w0 < -1e-4 || w1 < -1e-4 || w2 < -1e-4) continue;
                const double d = w0 * a.z + w1 * b.z + w2 * c.z;
                const auto i = (size_t) (y * w + x);
                if (d <= (double) iz[i]) continue;
                iz[i] = (float) d;
                if (bayer((y & 3) * 4 + (x & 3)) < density) ramp[i] = ink, lum[i] = byteOf(shade);
                else ramp[i] = 0;
            }
    }
    void quad(const V3& a, const V3& b, const V3& c, const V3& d, uint8_t ink, double shade, double density) { tri(a, b, c, ink, shade, density), tri(a, c, d, ink, shade, density); }
    // an edge: drawn unless a face stands clearly in front of it
    void line(const V3& a, const V3& b, uint8_t ink, double shade, bool stipple = false)
    {
        const double dx = b.x - a.x, dy = b.y - a.y;
        const int n = std::max(1, cell(std::ceil(std::max(std::abs(dx), std::abs(dy)))));
        for (int k = 0; k <= n; ++k)
        {
            const double t = (double) k / n, fx = std::floor(a.x + dx * t), fy = std::floor(a.y + dy * t);
            if (fx < 0 || fx >= w || fy < 0 || fy >= h) continue;
            const int x = (int) fx, y = (int) fy;
            if (stipple && (x + y) % 2 != 0) continue;
            const double d = a.z + (b.z - a.z) * t;
            const auto i = (size_t) (y * w + x);
            if (d * 1.035 < (double) iz[i]) continue;
            if (d > (double) iz[i]) iz[i] = (float) d;
            ramp[i] = ink, lum[i] = byteOf(shade);
        }
    }
    // a lit ball
    void ball(const V3& p, double rd, uint8_t ink)
    {
        const int x0 = std::max(0, cell(std::floor(p.x - rd))), x1 = std::min(w - 1, cell(std::ceil(p.x + rd))), y0 = std::max(0, cell(std::floor(p.y - rd))), y1 = std::min(h - 1, cell(std::ceil(p.y + rd)));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const double u = (x + 0.5 - p.x) / rd, v = (y + 0.5 - p.y) / rd, d2 = u * u + v * v;
                if (d2 > 1) continue;
                const double nz = std::sqrt(1 - d2), d = p.z * (1 + 0.04 * nz);
                const auto i = (size_t) (y * w + x);
                if (d <= (double) iz[i]) continue;
                iz[i] = (float) d;
                const double light = std::max(0.0, -0.42 * u - 0.5 * v + 0.76 * nz);
                if (light > 0.95 && rd > 2.5) ramp[i] = CREAM, lum[i] = 255;
                else if (d2 > 0.72 || bayer((y & 3) * 4 + (x & 3)) < 0.1 + 0.9 * light * light) ramp[i] = ink, lum[i] = byteOf(jsRound(125 + 130 * light));
                else ramp[i] = 0;
            }
    }
    // the picture as numbers, 3 bytes a dot: ink 1..4 (0: none), level 0..15, twice the radius (in % of a cell's width)
    void emit(double near, double far, uint8_t* out) const
    {
        const double span = std::max(1e-6, far - near);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto i = (size_t) (y * w + x);
                if (ramp[i] == 0) { out[3 * i] = out[3 * i + 1] = out[3 * i + 2] = 0; continue; }
                const double t = clampd((1 / (double) iz[i] - near) / span, 0, 1), l = lum[i] / 255.0 * (1 - 0.7 * t);
                out[3 * i] = ramp[i], out[3 * i + 1] = (uint8_t) clampd(jsRound(l * (LEVELS - 1)), 0, LEVELS - 1), out[3 * i + 2] = (uint8_t) jsRound(2 * (15.5 - 7 * t));
            }
    }
};

// the power under each of `bars` sevenths of an octave from 40 Hz, of the first n samples of x (no window: a click's answer)
inline std::vector<double> bandPower(const float* x, int n, double fs, int bars, bool hann)
{
    std::vector<double> re((size_t) n), im((size_t) n, 0.0);
    for (int i = 0, j = 0; i < n; ++i)
    {
        re[(size_t) j] = hann ? x[i] * (0.5 - 0.5 * std::cos(2 * PI * i / n)) : (double) x[i];
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = -2 * PI / len;
        for (int k = 0; k < len / 2; ++k)
        {
            const double c = std::cos(ang * k), s = std::sin(ang * k);
            for (int i = 0; i < n; i += len)
            {
                const auto a = (size_t) (i + k), b = a + (size_t) (len / 2);
                const double xr = re[b] * c - im[b] * s, xi = re[b] * s + im[b] * c;
                re[b] = re[a] - xr, im[b] = im[a] - xi, re[a] += xr, im[a] += xi;
            }
        }
    }
    std::vector<double> sum((size_t) (n / 2 + 1), 0.0);
    for (int a = 1; a <= n / 2; ++a) sum[(size_t) a] = sum[(size_t) (a - 1)] + re[(size_t) a] * re[(size_t) a] + im[(size_t) a] * im[(size_t) a];
    auto under = [&](double hz)
    {
        const double at = std::min(n / 2 - 1.0, std::max(0.0, hz * n / fs + 0.5));
        const auto k = (size_t) at;
        return sum[k] + (at - (double) k) * (sum[k + 1] - sum[k]);
    };
    std::vector<double> out((size_t) bars);
    for (int b = 0; b < bars; ++b) out[(size_t) b] = under(40 * std::pow(500.0, (double) (b + 1) / bars)) - under(40 * std::pow(500.0, (double) b / bars));
    return out;
}

// what a frame is drawn for
struct Settings
{
    double fs = 48000, now = 0, rate = 0; // now: ms
    std::array<float, numParams> params {};
    int bits = 0;
    long long epoch = 0;
};
// what the second engine found, the frames' targets
struct PlanetResult { bool ok = false, over = false; double v[NB] {}, rad = 0, bal[2] { 1, 1 }; };
struct BandResult { bool ok = false; double inp[BARS] {}, out[BARS] {}, gain[BARS] {}; };
struct Grab { bool ok = false, ran = false; long long epoch = -1, at = 0; int span = 0, warm = 0; std::vector<float> L, R, pre, held, cut; };
struct AbacusResult { bool ok = false, hasPrev = false; Grab prev, grab; };
struct Results { PlanetResult planet; BandResult fan, strata; AbacusResult abacus; };
struct Row
{
    std::array<float, BARS> dry {}, wet {};
    std::array<double, BARS> dryHeight {}, wetHeight {};
};

class Depth
{
public:
    // remote: the second engine runs elsewhere (the editor's analysis thread) through `ask`; without it, here and at once
    explicit Depth(int cells = 126, int rows = 16, bool isRemote = false)
        : remote(isRemote), r(2 * cells, 4 * rows), out((size_t) (3 * 2 * cells * 4 * rows)), inL((size_t) CAP), inR((size_t) CAP), dry((size_t) CAP), wet((size_t) CAP)
    {
        reset();
    }
    bool remote = false, waiting = false, moving = false;
    int gen = 0, analyses = 0;
    std::function<void(int, const Settings&)> ask;
    Raster r;
    std::vector<uint8_t> out; // 3 bytes a dot: ink, level, twice the radius
    std::vector<float> inL, inR, dry, wet;
    long long total = 0;
    Results res;
    double near = 0, far = 1;

    void reset()
    {
        for (auto& k : keys) k.set = false;
        res = Results();
        for (auto& s : still) s.epoch = -1;
        gainSet = false, ++gen, waiting = false, fresh = true;
    }
    // the feed: every sample's input, left and right, and the dry and wet the 2D pictures use
    void add(const float* l, const float* q, const float* d, const float* w, int n, double fs)
    {
        // the held stretch also moves on when sound starts after a quarter second of quiet (0.3 s on, when a stretch of it is
        // there to hold) and when it has been quiet for half a second
        const double rate = fs > 0 ? fs : 48000.0;
        const long long gap = (long long) jsRound(0.25 * rate), lead = (long long) jsRound(0.3 * rate), fall = (long long) jsRound(0.5 * rate);
        for (int k = 0; k < n; ++k)
        {
            const auto i = (size_t) (total++ & MASK);
            inL[i] = l[k], inR[i] = q[k], dry[i] = d != nullptr ? d[k] : l[k], wet[i] = w != nullptr ? w[k] : l[k];
            if (std::abs((double) l[k]) + std::abs((double) q[k]) > 1e-4)
            {
                if (quiet >= gap) turn = total + lead;
                quiet = 0;
            }
            else if (++quiet == fall) turn = total;
        }
        if (scene == terrain && n > 0) spectrum(fs > 0 ? fs : 48000.0, n);
    }
    void skip(long long n) { total += n; } // samples that were never seen still count: the count is the processor's own
    // no audio: everything flat, at once
    void clear()
    {
        for (auto* v : { &inL, &inR, &dry, &wet }) std::fill(v->begin(), v->end(), 0.0f);
        since = 0, phase = 0, quiet = 1LL << 40, turn = -1;
        for (auto& row : hist) row = Row();
        live = Row();
        reset();
    }
    // one frame of `scene` into `out`. o: fs, params (ID order), now (ms). False: nothing has changed since the last
    // frame (no new result, nothing still easing, no new audio under a picture that follows it), `out` is as it was.
    bool render(int which, Settings& o)
    {
        const bool other = which != scene;
        scene = which;
        o.bits = (int) o.params[pBits], o.rate = o.params[pRate];
        const double dt = last < 0 ? 0 : clampd((o.now - last) / 1000, 0, 0.1), k = 1 - std::exp(-dt / EASE);
        const bool was = moving;
        last = o.now, moving = false;
        if (turn >= 0 && total >= turn) origin = turn, turn = -1, ++wakes;
        o.epoch = wakes * 1000000LL + (long long) std::floor((double) std::max(0LL, total - origin) / jsRound(EVERY * o.fs));
        if (scene != terrain) // the second engine: only for a new setting or a new stretch, and not more than fifteen times a second
        {
            auto& key = keys[(size_t) scene];
            bool same = key.set && exactlyEqual(key.fs, o.fs) && key.epoch == o.epoch && key.params == o.params;
            if (!same && o.now - ranAt >= probeSpacingMs[scene] && !waiting)
            {
                key.set = same = true, key.fs = o.fs, key.epoch = o.epoch, key.params = o.params, ranAt = o.now, ++analyses;
                if (remote) { waiting = true; if (ask) ask(scene, o); }
                else analyse(scene, o);
            }
            if (!same || waiting) moving = true;
        }
        const bool follows = scene == terrain || scene == abacus; // these move with the audio itself
        if (!(other || was || fresh || moving || (follows && total != drawnTotal))) return false;
        fresh = false, drawnTotal = total;
        r.clear();
        if (scene == planet) drawPlanet(k);
        else if (scene == fan) drawFan(o, k);
        else if (scene == strata) drawStrata(o, k);
        else if (scene == abacus) drawAbacus(o);
        else drawTerrain();
        r.emit(near, far, out.data());
        return true;
    }
    // a result from elsewhere (the analysis thread's), taken on the drawing thread
    void accept(int which, const Results& from, int generation)
    {
        if (generation != gen) return;
        waiting = false, fresh = true;
        if (which == planet) res.planet = from.planet;
        else if (which == fan) res.fan = from.fan;
        else if (which == strata) res.strata = from.strata;
        else if (which == abacus) res.abacus = from.abacus;
    }

    // ================================================================ the second engine
    void analyse(int which, const Settings& o)
    {
        fresh = true;
        const double fs = o.fs;
        const int sc = rateScale(fs), bars = BARS, n = 4096;
        if (which == planet)
        {
            const int span = std::max(1, (int) jsRound(0.2 * fs)), warm = std::max(n - span, 2048 * sc + 1600);
            const auto& q = held(which, o, warm + span);
            run(o, warm + span, q.L.data(), q.R.data(), { { pBypass, 0.0f } });
            double l2 = 0, r2 = 0, peak = 0;
            for (int i = warm; i < warm + span; ++i)
            {
                const double a = bufL[(size_t) i], b = bufR[(size_t) i];
                l2 += a * a, r2 += b * b, peak = std::max({ peak, std::abs(a), std::abs(b) });
            }
            std::vector<float> mid((size_t) n), side((size_t) n);
            for (int i = 0; i < n; ++i)
            {
                const double a = bufL[(size_t) (warm + span - n + i)], b = bufR[(size_t) (warm + span - n + i)];
                mid[(size_t) i] = (float) ((a + b) / 2), side[(size_t) i] = (float) ((a - b) / 2);
            }
            const auto pm = bandPower(mid.data(), n, fs, bars, true), ps = bandPower(side.data(), n, fs, bars, true);
            PlanetResult p;
            for (int k = 0; k < NB; ++k)
            {
                double m = 0, s = 0;
                for (int b = k * 7; b < k * 7 + 7; ++b) m += pm[(size_t) b], s += ps[(size_t) b];
                const double loud = 10 * std::log10((m + s) * 4 / ((double) n * n * 0.375) + 1e-12) > -62 ? 1 : 0; // an octave with nothing in it has no width
                p.v[k] = loud * std::min(1.0, 2.3 * std::sqrt(s / (m + 1e-18)));
            }
            const double db = 10 * std::log10(std::max(l2, r2) / span + 1e-12) + 3, sum = std::sqrt(l2) + std::sqrt(r2) + 1e-9;
            p.rad = db > -80 ? 0.16 + 0.84 * std::pow(clampd((db + 30) / 30, 0, 1), 0.8) : 0;
            p.bal[0] = std::min(1.3, 2 * std::sqrt(l2) / sum), p.bal[1] = std::min(1.3, 2 * std::sqrt(r2) / sum), p.over = peak > 1, p.ok = true;
            res.planet = p;
        }
        else if (which == fan || which == strata)
        {
            const int warm = 2048 * sc + 2400;
            const auto& q = held(which, o, warm + n);
            run(o, warm + n, q.L.data(), q.R.data(), { { pBypass, 0.0f } });
            const auto a = levels(probe.report().dry, warm, n, fs), b = levels(probe.report().wet, warm, n, fs);
            if (which == strata) // each band a little into its neighbours, so the relief is calm
            {
                auto& s = res.strata;
                for (int k = 0; k < bars; ++k)
                {
                    const auto lo = (size_t) std::max(0, k - 1), at = (size_t) k, hi = (size_t) std::min(bars - 1, k + 1);
                    s.inp[k] = 0.25 * a[lo] + 0.5 * a[at] + 0.25 * a[hi], s.out[k] = 0.25 * b[lo] + 0.5 * b[at] + 0.25 * b[hi];
                }
                s.ok = true;
                return;
            }
            auto tilt = [](double v, int k) { return v > 0.5 ? std::max(0.0, v + 2.6 * (k / 7.0 - 4.5)) : 0.0; }; // 2.6 dB an octave about 900 Hz, as analysers tilt a spectrum
            const std::array<double, 9> key { o.params[pLowCut], o.params[pHighCut], o.params[pSlope], o.params[pReso], o.params[pInvert], o.params[pFType], o.params[pCutoff], o.params[pFOrder], fs };
            if (!(gainSet && key == gainKey)) // the filter alone: a click through the engine, against the same click with the filter open
            {
                gainSet = true, gainKey = key;
                const std::initializer_list<std::pair<int, float>> plain { { pPreamp, 0.0f }, { pBits, 0.0f }, { pRate, 44100.0f }, { pJitter, 0.0f }, { pDither, 0.0f }, { pApproxOn, 0.0f }, { pImagesOn, 0.0f },
                                                                         { pLoss, 0.0f }, { pDrop, 0.0f }, { pMix, 100.0f }, { pOutput, 0.0f }, { pBypass, 0.0f }, { pStereo, 0.0f }, { pGate, -96.0f } };
                std::vector<float> tick((size_t) n, 0.0f);
                tick[8] = 0.25f;
                auto click = [&](std::initializer_list<std::pair<int, float>> more)
                {
                    run(o, n, tick.data(), tick.data(), plain, more);
                    std::vector<float> w((size_t) n);
                    for (int i = 0; i < n; ++i) w[(size_t) i] = probe.report().wet[(size_t) i].load(std::memory_order_relaxed);
                    return bandPower(w.data(), n, fs, bars, false);
                };
                const auto open = click({ { pLowCut, 20.0f }, { pHighCut, 20000.0f }, { pReso, 0.0f }, { pFType, 0.0f }, { pInvert, 0.0f } }), shut = click({});
                for (int k = 0; k < bars; ++k) gain[(size_t) k] = clampd(10 * std::log10((shut[(size_t) k] + 1e-18) / (open[(size_t) k] + 1e-18)), -60, 12);
            }
            auto& f = res.fan;
            for (int k = 0; k < bars; ++k) f.inp[k] = tilt(a[(size_t) k], k), f.out[k] = tilt(b[(size_t) k], k), f.gain[k] = gain[(size_t) k];
            f.ok = true;
        }
        else if (which == abacus)
        {
            // a 6 ms stretch standing on a rising zero, taken every 3.6 s; the one before it is kept while the picture eases over
            const int span = (int) jsRound(0.006 * fs), warm = 1024, extent = warm + (int) std::ceil(1.7 * span);
            const long long epoch = o.epoch, reach = (long long) (0.04 * fs), sum = total;
            auto at = [&](long long i) { return i < 0 || i >= sum || i < sum - CAP ? 0.0 : 0.5 * ((double) inL[(size_t) (i & MASK)] + (double) inR[(size_t) (i & MASK)]); };
            auto& a = res.abacus;
            if (!a.ok || a.grab.epoch != epoch || a.grab.span != span)
            {
                long long start = sum - (long long) std::ceil(1.75 * span);
                for (long long i = start; i > std::max(1LL, start - reach); --i)
                    if (at(i - 1) <= 0 && at(i) > 0) { start = i; break; }
                Grab q;
                q.ok = true, q.epoch = epoch, q.span = span, q.warm = warm, q.at = sum, q.L.assign((size_t) extent, 0.0f), q.R.assign((size_t) extent, 0.0f);
                for (int i = 0; i < extent; ++i)
                {
                    const long long s = start - warm + i;
                    const bool known = s >= 0 && s < sum && s >= sum - CAP;
                    q.L[(size_t) i] = known ? inL[(size_t) (s & MASK)] : 0.0f, q.R[(size_t) i] = known ? inR[(size_t) (s & MASK)] : 0.0f;
                }
                a.hasPrev = a.ok && a.grab.span == span;
                if (a.hasPrev) a.prev = std::move(a.grab);
                a.grab = std::move(q), a.ok = true;
            }
            if (a.hasPrev && (double) (sum - a.grab.at) > 0.34 * fs) a.hasPrev = false;
            for (auto* q : { a.hasPrev ? &a.prev : nullptr, &a.grab })
            {
                if (q == nullptr) continue;
                run(o, extent, q->L.data(), q->R.data(), { { pLoss, 0.0f }, { pDrop, 0.0f }, { pMix, 100.0f }, { pBypass, 0.0f }, { pLowCut, 20.0f }, { pHighCut, 20000.0f }, { pReso, 0.0f }, { pFType, 0.0f }, { pInvert, 0.0f } });
                const auto& rep = probe.report();
                q->pre.resize((size_t) extent), q->held.resize((size_t) extent), q->cut.resize((size_t) extent);
                for (int i = 0; i < extent; ++i)
                {
                    const auto at2 = (size_t) i;
                    q->pre[at2] = rep.pre[at2].load(std::memory_order_relaxed), q->held[at2] = rep.held[at2].load(std::memory_order_relaxed), q->cut[at2] = rep.cut[at2].load(std::memory_order_relaxed);
                }
                q->ran = true;
            }
        }
    }

    // terrain's rows: the front one and twenty of the past
    std::array<Row, ROWS> hist;
    Row live;
    int head = 0, serial = 0;
    double since = 0, phase = 0;

private:
    struct Key { bool set = false; double fs = 0; long long epoch = 0; std::array<float, numParams> params {}; };
    struct Still { long long epoch = -1; int n = 0; std::vector<float> L, R; };
    struct Hold { int from, to; double v; bool hot; };
    std::array<Key, numScenes> keys;
    std::array<Still, numScenes> still;
    crumb::Probe probe;
    std::vector<float> bufL, bufR; // the second engine's input, then its output
    std::array<double, BARS> gain {};
    std::array<double, 9> gainKey {};
    bool gainSet = false, fresh = true; // fresh: there is something new to draw
    long long drawnTotal = -1, quiet = 1LL << 40, turn = -1, origin = 0, wakes = 0; // quiet: samples since the last sound; turn: where the held stretch moves on next
    int scene = -1, fftSize = 0;
    double last = -1, ranAt = -1e9;
    std::vector<double> re, im, window, cosine, sine, powerDry, powerWet;
    // the eased state of each picture
    struct { double rad[1] { 0 }, v[NB] {}, bal[2] { 1, 1 }; } pl;
    struct Eased { double inp[BARS] {}, out[BARS] {}; } fn, sa;
    struct Glide { std::vector<float> pre, held, cut; } gl;

    // a step toward a result; a picture still moving asks for another frame
    void ease(double* a, int i, double to, double k)
    {
        const double d = to - a[i];
        if (std::abs(d) > 1e-3) moving = true;
        a[i] += k * d;
    }
    void run(const Settings& o, int n, const float* left, const float* right, std::initializer_list<std::pair<int, float>> over, std::initializer_list<std::pair<int, float>> more = {})
    {
        probe.prepare(o.fs);
        if ((int) bufL.size() < n) bufL.resize((size_t) std::max(n, 16384)), bufR.resize((size_t) std::max(n, 16384));
        std::copy(left, left + n, bufL.begin()), std::copy(right, right + n, bufR.begin());
        auto p = o.params;
        for (const auto& [id, v] : over) p[(size_t) id] = v;
        for (const auto& [id, v] : more) p[(size_t) id] = v;
        probe.run(p.data(), bufL.data(), bufR.data(), n);
    }
    // the stretch of input a scene holds: the last n samples, taken afresh every 3.6 s of audio
    const Still& held(int which, const Settings& o, int n)
    {
        auto& q = still[(size_t) which];
        if (q.epoch == o.epoch && q.n == n) return q;
        q.epoch = o.epoch, q.n = n, q.L.assign((size_t) n, 0.0f), q.R.assign((size_t) n, 0.0f);
        const long long start = total - n - 64;
        for (int i = 0; i < n; ++i)
        {
            const long long s = start + i;
            const bool known = s >= 0 && s >= total - CAP;
            q.L[(size_t) i] = known ? inL[(size_t) (s & MASK)] : 0.0f, q.R[(size_t) i] = known ? inR[(size_t) (s & MASK)] : 0.0f;
        }
        return q;
    }
    std::vector<double> levels(const crumb::Scope::Feed& x, int from, int n, double fs)
    {
        std::vector<float> part((size_t) n);
        for (int i = 0; i < n; ++i) part[(size_t) i] = x[(size_t) (from + i)].load(std::memory_order_relaxed);
        auto v = bandPower(part.data(), n, fs, BARS, true);
        for (auto& e : v) e = clampd(10 * std::log10(e * 4 / ((double) n * n * 0.375) + 1e-12) + 72, 0, 60);
        return v;
    }
    // the abacus's 6 ms: the held stretch read a little further on as the audio runs (a slow glide), eased over to the next
    const Glide& glide(const Settings& o, int span)
    {
        const double fs = o.fs, every = jsRound(EVERY * fs);
        auto& d = gl;
        d.pre.assign((size_t) span, 0.0f), d.held.assign((size_t) span, 0.0f), d.cut.assign((size_t) span, 0.0f);
        const auto& a = res.abacus;
        if (!a.ok || a.grab.span != span || !a.grab.ran) return d;
        const double t = clampd((double) (total - a.grab.at) / (0.34 * fs), 0, 1), blend = a.hasPrev ? t * t * (3 - 2 * t) : 1;
        const std::pair<const Grab*, double> both[2] { { a.hasPrev ? &a.prev : nullptr, 1 - blend }, { &a.grab, blend } };
        for (const auto& [q, weight] : both)
        {
            if (q == nullptr || weight <= 0 || !q->ran) continue;
            const int off = q->warm + (int) std::floor(std::min(0.68 * span, (double) (total - q->at) * 0.19 * span / every * 3.6));
            for (int i = 0; i < span; ++i)
            {
                const auto at = (size_t) i, from = (size_t) (off + i);
                d.pre[at] = (float) (d.pre[at] + weight * q->pre[from]), d.held[at] = (float) (d.held[at] + weight * q->held[from]), d.cut[at] = (float) (d.cut[at] + weight * q->cut[from]);
            }
        }
        return d;
    }

    // ---- terrain's rows. Wave.h's spectrum (one transform, the input its real part, the output its imaginary one):
    // 63 bars, a seventh of an octave each, 40 Hz to 20 kHz, 0..60 dB over -72 dBFS
    void spectrum(double fs, int added)
    {
        const int n = fs > 130000 ? 16384 : fs > 65000 ? 8192 : 4096;
        if (fftSize != n)
        {
            fftSize = n, re.assign((size_t) n, 0.0), im.assign((size_t) n, 0.0), window.assign((size_t) n, 0.0);
            powerDry.assign((size_t) (n / 2 + 1), 0.0), powerWet.assign((size_t) (n / 2 + 1), 0.0), cosine.assign((size_t) (n / 2), 0.0), sine.assign((size_t) (n / 2), 0.0);
            for (int i = 0; i < n; ++i) window[(size_t) i] = 0.5 - 0.5 * std::cos(2 * PI * i / n);
            for (int i = 0; i < n / 2; ++i) cosine[(size_t) i] = std::cos(2 * PI * i / n), sine[(size_t) i] = std::sin(2 * PI * i / n);
        }
        for (int i = 0, j = 0; i < n; ++i)
        {
            const long long s = total - n + i;
            const bool known = s >= 0;
            re[(size_t) j] = known ? dry[(size_t) (s & MASK)] * window[(size_t) i] : 0.0, im[(size_t) j] = known ? wet[(size_t) (s & MASK)] * window[(size_t) i] : 0.0;
            int bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
        }
        for (int len = 2; len <= n; len <<= 1)
            for (int i = 0, step = n / len; i < n; i += len)
                for (int k = 0; k < len / 2; ++k)
                {
                    const auto a = (size_t) (i + k), b = a + (size_t) (len / 2), t = (size_t) (k * step);
                    const double x = re[b] * cosine[t] + im[b] * sine[t], y = im[b] * cosine[t] - re[b] * sine[t];
                    re[b] = re[a] - x, im[b] = im[a] - y, re[a] += x, im[a] += y;
                }
        double sumDry = 0, sumWet = 0;
        const double scale = 4 / ((double) n * n * 0.375);
        powerDry[0] = powerWet[0] = 0;
        for (int a = 1; a <= n / 2; ++a)
        {
            const auto i = (size_t) a, b = (size_t) (n - a);
            const double xr = 0.5 * (re[i] + re[b]), xi = 0.5 * (im[i] - im[b]), yr = 0.5 * (im[i] + im[b]), yi = 0.5 * (re[b] - re[i]);
            powerDry[i] = sumDry += scale * (xr * xr + xi * xi), powerWet[i] = sumWet += scale * (yr * yr + yi * yi);
        }
        auto under = [&](const std::vector<double>& p, double hz)
        {
            const double at = std::min(n / 2 - 1.0, std::max(0.0, hz * n / fs + 0.5));
            const auto k = (size_t) at;
            return p[k] + (at - (double) k) * (p[k + 1] - p[k]);
        };
        // the front row follows the spectrum, up in 0.05 s and down in 0.35 s, each bar a little into its neighbours; every
        // 0.36 s of audio it is laid down as a row of the past
        const int bars = BARS;
        const double up = 1 - std::exp(-added / (0.05 * fs)), down = 1 - std::exp(-added / (0.35 * fs)), every = 0.36 * fs;
        double raw[2][BARS];
        for (int b = 0; b < bars; ++b)
        {
            const double lo = 40 * std::pow(500.0, (double) b / bars), hi = 40 * std::pow(500.0, (double) (b + 1) / bars);
            auto level = [&](const std::vector<double>& p) { return std::min(60.0, std::max(0.0, 10 * std::log10(under(p, hi) - under(p, lo) + 1e-12) + 72)); };
            raw[0][b] = level(powerDry), raw[1][b] = level(powerWet);
        }
        for (int c = 0; c < 2; ++c)
        {
            auto& to = c == 0 ? live.dry : live.wet;
            auto& height = c == 0 ? live.dryHeight : live.wetHeight;
            for (int b = 0; b < bars; ++b)
            {
                const double v = 0.25 * raw[c][std::max(0, b - 1)] + 0.5 * raw[c][b] + 0.25 * raw[c][std::min(bars - 1, b + 1)];
                const auto at = (size_t) b;
                to[at] = (float) (to[at] + (v > to[at] ? up : down) * (v - to[at]));
                height[at] = std::pow((double) to[at] / 60, 1.6) * 1.35;
            }
        }
        for (since += added; since >= every; since -= every)
        {
            auto& row = hist[(size_t) head];
            head = (head + 1) % ROWS, ++serial;
            row = live;
        }
        phase = since / every;
    }
    // ---- terrain. x: frequency, low to high. z: time, this moment in front and 7 s of the past receding. y: level. The
    // ground is the output (the accent); where the input stood higher it hangs over it as a stippled ghost (what crumb
    // took), and where the output stands well over the input (alias images, the crush's noise floor) the ridge prints cream.
    void drawTerrain()
    {
        const int rows = ROWS, bars = BARS;
        const double width = 7.6, dz = 0.38, phi = 24 * PI / 180, ph = since > 0 ? phase : 0;
        r.look({ 0, 2, -2.2 }, { 0, 2 - 10 * std::sin(phi), -2.2 + 10 * std::cos(phi) }), r.f = 90.0 * r.w / 252, r.cx = r.w / 2.0, r.cy = r.h / 2.0;
        near = 2.2, far = 9.6;
        auto X = [&](int b) { return ((double) b / (bars - 1) - 0.5) * width; };
        struct Item { const Row* h; double z; int n; };
        std::array<Item, ROWS + 1> list;
        list[0] = { &live, 0, -1 };
        for (int k = 0; k < rows; ++k) list[(size_t) k + 1] = { &hist[(size_t) ((head - 1 - k + 2 * rows) % rows)], std::min((rows - 1) * dz, (k + ph) * dz), serial - k };
        const double edge = width / 2, back = (rows - 1) * dz;
        for (double x = edge + width / 9; x < 14; x += width / 9)
            for (const double sx : { -x, x }) r.line(r.project(sx, 0, 0), r.project(sx, 0, back + 2.5), NEU, 96);
        for (const double z : { 0.0, back / 3, 2 * back / 3, back, back + 2.5 })
            for (const double sx : { -1.0, 1.0 }) r.line(r.project(sx * (z > back ? 0 : edge), 0, z), r.project(sx * 14, 0, z), NEU, 96);
        const auto count = list.size();
        std::array<std::array<V3, BARS>, ROWS + 1> pw, pd;
        for (size_t k = 0; k < count; ++k)
            for (int i = 0; i < bars; ++i)
            {
                pw[k][(size_t) i] = r.project(X(i), list[k].h->wetHeight[(size_t) i], list[k].z);
                if (list[k].z < 1.3) pd[k][(size_t) i] = r.project(X(i), list[k].h->dryHeight[(size_t) i], list[k].z);
            }
        for (size_t k = 0; k + 1 < count; ++k)
            for (size_t i = 0; i + 1 < (size_t) bars; ++i) r.quad(pw[k][i], pw[k][i + 1], pw[k + 1][i + 1], pw[k + 1][i], ACC, 0, 0);
        for (size_t i = 0; i + 1 < (size_t) bars; ++i)
        {
            const V3 a = r.project(X((int) i), 0, 0), b = r.project(X((int) i + 1), 0, 0);
            r.quad(a, b, pw[0][i + 1], pw[0][i], ACC, 190, (double) live.wet[i] + (double) live.wet[i + 1] > 1 ? 0.32 : 0);
            if (live.dry[i] > (double) live.wet[i] + 3 || live.dry[i + 1] > (double) live.wet[i + 1] + 3) r.quad(pw[0][i], pw[0][i + 1], pd[0][i + 1], pd[0][i], NEU, 150, 0.26);
        }
        for (size_t k = 0; k < count; ++k)
        {
            const auto& h = *list[k].h;
            const double z = list[k].z, fade = k == 0 || list[k].n % 2 == 0 ? 1 : clampd((4.1 - z) / 1.1, 0, 1), ghost = clampd((1.3 - z) / 0.9, 0, 1);
            if (fade < 0.1) continue;
            for (size_t i = 0; i + 1 < (size_t) bars; ++i)
            {
                const double level = std::max((double) h.wet[i], (double) h.wet[i + 1]);
                const bool added = h.wet[i] > (double) h.dry[i] + 6 && h.wet[i + 1] > (double) h.dry[i + 1] + 6 && level > 8;
                r.line(pw[k][i], pw[k][i + 1], added ? CREAM : ACC, fade * (added ? 255 : level < 0.5 ? 80 : 150 + 1.75 * level));
                if (ghost * fade > 0.15 && (h.dry[i] > (double) h.wet[i] + 4 || h.dry[i + 1] > (double) h.wet[i + 1] + 4)) r.line(pd[k][i], pd[k][i + 1], NEU, 235 * ghost * fade, true);
            }
        }
        for (size_t i = 0; i < (size_t) bars; i += 7)
            for (size_t k = 0; k + 1 < count; ++k) r.line(pw[k][i], pw[k + 1][i], ACC, 78 + 1.5 * std::max((double) list[k].h->wet[i], (double) list[k + 1].h->wet[i]));
    }

    // the crush stage's holds in a stretch: first sample, one past the last, value, clipped. A hold ends where the value
    // changes; two holds on one level show no change, so from the last seen end the next is a sample period on.
    std::vector<Hold> holds(const Glide& d, int span, const Settings& o) const
    {
        const int bits = o.bits;
        const double tol = bits > 0 ? 0.2 * std::pow(2.0, 1 - bits) : 2e-3, period = o.fs / std::min(o.fs, std::max(44.0, orElse(o.rate, o.fs)));
        std::vector<Hold> runs;
        double edge = 0;
        for (int i = 0, from = 0; i <= span; ++i)
        {
            const bool change = i > from && i < span && std::abs((double) d.held[(size_t) i] - (double) d.held[(size_t) (i - 1)]) > tol;
            if (i == span || change || (period >= 2 && i - edge >= period - 0.5))
            {
                if (i == from) continue;
                bool hot = false;
                double v = 0;
                for (int k = from; k < i; ++k) v += d.held[(size_t) k], hot = hot || std::abs(d.cut[(size_t) k]) > 1e-4;
                runs.push_back({ from, i, v / (i - from), hot }), from = i, edge = change ? i : edge + period;
            }
        }
        return runs;
    }

    // ---- planet. The output as a ringed planet. Its size is the level: at 0 dBFS it fills the stippled shell, and over
    // that it prints in the clip ink. The rings are the stereo image: nine bands, an octave each from the lows inside to
    // the highs outside, each lit by how wide the sound is in that octave (side against mid). Mono: no rings. The left
    // half of the rings follows the left channel's level, the right half the right's.
    void drawPlanet(double k)
    {
        auto P = [&](double x, double y, double z) { return r.project(x, y, z); };
        const auto& p = res.planet;
        auto& st = pl;
        for (int i = 0; i < NB; ++i) ease(st.v, i, p.ok ? p.v[i] : 0, k);
        ease(st.rad, 0, p.ok ? p.rad : 0, k), ease(st.bal, 0, p.ok ? p.bal[0] : 1, k), ease(st.bal, 1, p.ok ? p.bal[1] : 1, k);
        const double peak = p.ok && p.over ? 2 : 0;
        const double Rmax = 1.5;
        r.look({ 0, 4.3, -20 }, { 0, 0, 0 });
        r.fit({ { -6, 0, 0 }, { 6, 0, 0 }, { 0, -Rmax, 0 }, { 0, Rmax, 0 } }, 1, 1), near = 14.6, far = 27;
        const double unit = P(1, 0, 0).x - P(0, 0, 0).x;
        const int SEG = 96;
        auto ring = [&](double q, double a) { return P(q * std::sin(a), 0, -q * std::cos(a)); }; // a = 0: nearest the eye
        // the shell: 0 dBFS
        for (int i = 0; i < 64; ++i) r.line(P(Rmax * std::cos(2 * PI * i / 64), Rmax * std::sin(2 * PI * i / 64), 0), P(Rmax * std::cos(2 * PI * (i + 1) / 64), Rmax * std::sin(2 * PI * (i + 1) / 64), 0), NEU, 170, true);
        for (int b = 0; b < NB; ++b)
        {
            const double ra = 1.72 + b * 0.475, rb = ra + 0.4, v = st.v[b];
            for (int i = 0; i < SEG; ++i)
            {
                const double a0 = 2 * PI * i / SEG, a1 = 2 * PI * (i + 1) / SEG, sideOf = std::sin((a0 + a1) / 2) < 0 ? st.bal[0] : st.bal[1], w = clampd(v * sideOf, 0, 1);
                const bool lit = w > 0.06;
                const V3 c[4] { ring(ra, a0), ring(ra, a1), ring(rb, a1), ring(rb, a0) };
                r.quad(c[0], c[1], c[2], c[3], lit ? ACC : NEU, lit ? 150 + 105 * w : 120, lit ? 0.18 + 0.8 * w : 0.07);
                r.line(c[3], c[2], lit ? (w > 0.6 ? CREAM : ACC) : NEU, lit ? 255 : 105);
                if (lit) r.line(c[0], c[1], ACC, 200);
            }
        }
        for (const double a : { -PI / 2, PI / 2 }) r.line(ring(1.72, a), ring(6, a), NEU, 110); // left and right
        if (st.rad[0] > 0.01) r.ball(P(0, 0, 0), std::max(1.5, st.rad[0] * Rmax * unit), peak > 1 ? HOT : ACC);
    }

    // ---- fan. The spectrum opened like a fan on the floor: frequency runs round it from 40 Hz at the left to 20 kHz at
    // the right, level runs outward. Accent blades: the output. Where the input reached further the lost length is left
    // in the tint; where the output reaches further the extra is cream. The pale rim is the filter's own response
    // (measured with a click): the cuts pull it in at the ends, resonance pushes a horn out. The cream spoke is half the
    // sample rate.
    void drawFan(const Settings& o, double k)
    {
        const double fs = o.fs;
        const int bars = BARS;
        auto P = [&](double x, double y, double z) { return r.project(x, y, z); };
        const auto& p = res.fan;
        auto& c = fn;
        for (int b = 0; b < bars; ++b) ease(c.inp, b, p.ok ? p.inp[b] : 0, k), ease(c.out, b, p.ok ? p.out[b] : 0, k);
        const double R0 = 0.7, R1 = 5.0;
        auto rho = [&](double db) { return R0 + R1 * clampd(db / 48, 0, 1.12); };
        auto TH = [&](double b) { return -PI / 2 + PI * b / bars; };
        auto at = [&](double q, double t, double y) { return P(1.03 * q * std::sin(t), y, 0.74 * q * std::cos(t)); };
        const auto range = r.frame([](double height) { return V3 { 0, height, -8.5 }; }, { 0, 0.2, 1.9 }, { { -6, 0, 0 }, { 6, 0, 0 }, { 0, 0, -0.1 }, { 0, 0.7, 0.74 * (R0 + R1 * 1.12) } }, 1, 1.5, 1.5, 12);
        near = range.first, far = range.second;
        far += 0.6;
        // the floor: a ring every 12 dB, a spoke an octave
        auto ring = [&](double db) { return R0 + R1 * db / 54; };
        for (int db = 6; db <= 102; db += 12)
            for (int b = 0; b < bars; ++b) r.line(at(ring(db), TH(b), 0), at(ring(db), TH(b + 1), 0), NEU, db == 54 ? 170 : 100);
        for (int b = 0; b <= bars; b += 7) r.line(at(R0, TH(b), 0), at(ring(102), TH(b), 0), NEU, 100);
        for (int b = 0; b < bars; ++b)
        {
            const double t0 = TH(b) + 0.006, t1 = TH(b + 1) - 0.006, ro = rho(c.out[b]), ri = rho(c.inp[b]), lo = std::min(ro, ri);
            const int kind = c.out[b] > c.inp[b] + 3 ? 1 : c.inp[b] > c.out[b] + 3 ? 2 : 0;
            auto h = [&](double q) { return 0.12 + 0.5 * (q - R0) / R1; };
            // the blade: it rises as it runs out
            r.quad(at(R0, t0, 0.06), at(R0, t1, 0.06), at(lo, t1, h(lo)), at(lo, t0, h(lo)), ACC, 255, 0.66);
            r.line(at(R0, t0, 0.06), at(lo, t0, h(lo)), ACC, 200), r.line(at(lo, t0, h(lo)), at(lo, t1, h(lo)), ACC, 255);
            for (const double t : { t0, t1 }) r.quad(at(R0, t, 0), at(lo, t, 0), at(lo, t, h(lo)), at(R0, t, 0.06), ACC, 140, 0.3);
            if (kind == 1) r.quad(at(lo, t0, h(lo)), at(lo, t1, h(lo)), at(ro, t1, h(ro)), at(ro, t0, h(ro)), CREAM, 255, 0.92), r.line(at(ro, t0, h(ro)), at(ro, t1, h(ro)), CREAM, 255);
            if (kind == 2) r.quad(at(lo, t0, 0.02), at(lo, t1, 0.02), at(ri, t1, 0.02), at(ri, t0, 0.02), NEU, 200, 0.3), r.line(at(ri, t0, 0.02), at(ri, t1, 0.02), NEU, 235), r.line(at(lo, t0, 0.02), at(ri, t0, 0.02), NEU, 170, true);
        }
        // the filter's rim, a low wall
        for (int b = 0; b + 1 < bars; ++b)
        {
            const double q0 = rho(48 + p.gain[b] * 0.8), q1 = rho(48 + p.gain[b + 1] * 0.8), t0 = TH(b + 0.5), t1 = TH(b + 1.5);
            r.quad(at(q0, t0, 0), at(q1, t1, 0), at(q1, t1, 0.3), at(q0, t0, 0.3), NEU, 215, 0.5), r.line(at(q0, t0, 0.3), at(q1, t1, 0.3), NEU, 255);
        }
        r.ball(P(0, 0.12, 0.05), 0.92 * R0 * (P(1, 0, 0).x - P(0, 0, 0).x), NEU); // the pivot
        const double rate = o.params[pRate], fold = std::min(fs, std::max(200.0, orElse(rate, fs))) / 2;
        if (fold < 19000)
        {
            const double t = TH(bars * std::log(fold / 40) / std::log(500.0));
            r.line(at(R0, t, 0.02), at(rho(60), t, 0.02), CREAM, 255), r.line(at(rho(60), t, 0.02), at(rho(60), t, 0.5), CREAM, 255);
        }
    }

    // ---- strata. A cut through the sound carried back as a relief: x: frequency, 40 Hz to 20 kHz, y: level. Accent: what
    // went in and is still there. Cream, lying on top: what crumb added. The tint, standing bare above the accent: what
    // crumb took away. The cream post is half the sample rate.
    void drawStrata(const Settings& o, double k)
    {
        const double fs = o.fs, half = 6, H = 3, zb = 3.2;
        const int bars = BARS;
        auto P = [&](double x, double y, double z) { return r.project(x, y, z); };
        const auto& p = res.strata;
        auto& c = sa;
        for (int b = 0; b < bars; ++b) ease(c.inp, b, p.ok ? p.inp[b] : 0, k), ease(c.out, b, p.ok ? p.out[b] : 0, k);
        // a room as wide and tall as the picture, seen from above the relief's middle
        r.look({ 0, 0.78 * H, -8 }, { 0, 0.42 * H, 2 });
        r.fit({ { -half, 0, 0 }, { half, 0, 0 }, { -half, H, 0 }, { half, H, 0 } }, 1, 0.5), near = 8, far = 8 + zb + 2.2;
        auto X = [&](int b) { return -half + 2 * half * b / bars; };
        auto Y = [&](double db) { return (0.04 + 0.93 * clampd(db / 50, 0, 1)) * H; }; // 50 dB of range, floor to the top line
        // the walls: a line every 12 dB round the far wall and both side walls, so the corners carry the scale
        for (int db = 12; db <= 50; db += 12)
        {
            r.line(P(-half, Y(db), zb), P(half, Y(db), zb), NEU, 125);
            for (const double x : { -half, half }) r.line(P(x, Y(db), 0), P(x, Y(db), zb), NEU, 140);
        }
        for (const double x : { -half, half }) r.line(P(x, 0, zb), P(x, H, zb), NEU, 150), r.line(P(x, H, 0), P(x, H, zb), NEU, 170), r.line(P(x, 0, 0), P(x, H, 0), NEU, 215);
        r.line(P(-half, H, zb), P(half, H, zb), NEU, 170);
        struct Top { double xa, xb, hi, lo; uint8_t ink; int kind; };
        std::array<Top, BARS> tops;
        for (int b = 0; b < bars; ++b)
        {
            const double xa = X(b), xb = X(b + 1), yi = Y(c.inp[b]), yo = Y(c.out[b]), lo = std::min(yi, yo), hi = std::max(yi, yo);
            const int kind = c.out[b] > c.inp[b] + 3 ? 1 : c.inp[b] > c.out[b] + 3 ? 2 : 0;
            const uint8_t ink = kind == 1 ? CREAM : kind == 2 ? NEU : ACC;
            r.quad(P(xa, 0, 0), P(xb, 0, 0), P(xb, lo, 0), P(xa, lo, 0), ACC, 215, 0.6);
            if (kind != 0) r.quad(P(xa, lo, 0), P(xb, lo, 0), P(xb, hi, 0), P(xa, hi, 0), ink, kind == 1 ? 255 : 200, kind == 1 ? 0.92 : 0.3);
            r.quad(P(xa, hi, 0), P(xb, hi, 0), P(xb, hi, zb), P(xa, hi, zb), ink, kind == 2 ? 180 : 255, kind == 1 ? 0.85 : kind == 2 ? 0.3 : 0.6);
            tops[(size_t) b] = { xa, xb, hi, lo, ink, kind };
        }
        for (int b = 0; b < bars; ++b)
        {
            const auto& t = tops[(size_t) b];
            // a step's side where the neighbour stands clearly lower; the front edge; the waterline on a bare cliff
            const std::pair<double, double> sides[2] { { t.xa, b > 0 ? tops[(size_t) (b - 1)].hi : 0 }, { t.xb, b + 1 < bars ? tops[(size_t) (b + 1)].hi : 0 } };
            for (const auto& [x, other] : sides)
                if (other < t.hi - 0.12)
                {
                    r.quad(P(x, other, 0), P(x, t.hi, 0), P(x, t.hi, zb), P(x, other, zb), t.ink, 140, t.kind == 2 ? 0.2 : 0.4);
                    r.line(P(x, t.hi, 0), P(x, t.hi, zb), t.ink, 200);
                }
            r.line(P(t.xa, t.hi, 0), P(t.xb, t.hi, 0), t.ink, 255);
            if (t.kind == 2) r.line(P(t.xa, t.lo, 0), P(t.xb, t.lo, 0), ACC, 255);
        }
        // half the sample rate
        const double rate = o.params[pRate], fold = std::min(fs, std::max(200.0, orElse(rate, fs))) / 2;
        if (fold < 19000)
        {
            const double x = -half + 2 * half * std::log(fold / 40) / std::log(500.0);
            r.line(P(x, 0, 0), P(x, H, 0), CREAM, 255), r.line(P(x - 0.04, 0, 0), P(x - 0.04, H, 0), CREAM, 255), r.line(P(x, H, 0), P(x, H, zb), CREAM, 215, true), r.line(P(x, 0, zb), P(x, H, zb), CREAM, 170);
        }
    }

    // ---- abacus. 6 ms of the crush stage's output as beads on a rack. The rack has one rod for every level of the
    // quantiser; every sample-and-hold is a bead as wide as the hold lasts, on the rod it was given; the small tint bead
    // behind each is where the input stood before it was moved to a rod. A bead prints in the clip ink where the drive's
    // clipper is working and it sits at the top or bottom.
    void drawAbacus(const Settings& o)
    {
        const double fs = o.fs, half = 6, A = 1.5, zr = 0.9;
        const int span = (int) jsRound(0.006 * fs);
        auto P = [&](double x, double y, double z) { return r.project(x, y, z); };
        const auto& d = glide(o, span);
        const auto runs = holds(d, span, o);
        r.look({ 0, 0.15, -7.5 }, { 0, 0, 1 });
        r.fit({ { -half, -A, 0 }, { half, -A, 0 }, { -half, A, 0 }, { half, A, 0 } }, 1, 1), near = 7.5, far = 7.5 + 3.4;
        auto X = [&](double i) { return -half + 2 * half * i / span; };
        auto Y = [&](double v) { return clampd(v, -1, 1) * A * 0.93; };
        const int bits = o.bits;
        const double lsb = bits > 0 ? std::pow(2.0, 1 - bits) : 0, count = bits > 0 ? std::pow(2.0, bits - 1) : 0;
        const double gap = bits > 0 ? std::abs(P(0, 0, zr).y - P(0, lsb * A * 0.93, zr).y) : 0, step = bits > 0 ? std::ceil(1.9 / gap) : 9;
        // the rack: a frame, the room behind it, a rod a level
        for (const double s : { -1.0, 1.0 })
        {
            r.line(P(s * half, -A, zr), P(s * half, A, zr), NEU, 255), r.line(P(-half, s * A, zr), P(half, s * A, zr), NEU, 235);
            for (const double t : { -1.0, 1.0 }) r.line(P(s * half, t * A, 0), P(s * half, t * A, 3), NEU, 150);
            r.line(P(s * half, -A, 3), P(s * half, A, 3), NEU, 110), r.line(P(-half, s * A, 3), P(half, s * A, 3), NEU, 110);
        }
        if (step <= 4)
            for (double level = -count; level < count; level += step)
            {
                const double y = (level + 0.5) * lsb * A * 0.93;
                r.line(P(-half, y, zr), P(half, y, zr), NEU, 205 / std::sqrt(step)), r.line(P(-half, y, 3), P(half, y, 3), NEU, 80);
            }
        const double dither = bits > 0 ? o.params[pDither] / 100.0 : 0;
        struct Bead { V3 c; double rd; bool hot; int a; };
        std::vector<Bead> beads;
        for (const auto& run : runs)
        {
            const int a = run.from, b = run.to;
            const double v = run.v, xc = (X(a) + X(b)) / 2, wide = std::abs(P(X(b), 0, zr).x - P(X(a), 0, zr).x);
            double want = 0;
            for (int i = a; i < b; ++i) want += d.pre[(size_t) i];
            want /= b - a;
            beads.push_back({ P(xc, Y(v), zr), std::min(15.0, std::max(1.2, 0.48 * wide)), run.hot && std::abs(v) > 0.8, a });
            if (wide >= 5) r.ball(P(xc, Y(want), 2.9), std::min(6.0, 0.2 * wide), NEU); // where it wanted to be, before the rods
        }
        for (size_t i = 0; i + 1 < beads.size(); ++i) r.line(beads[i].c, beads[i + 1].c, ACC, 150); // the thread
        for (int i = 0; i + 1 < span; ++i) r.line(P(X(i), Y(d.pre[(size_t) i]), zr + 0.02), P(X(i + 1), Y(d.pre[(size_t) (i + 1)]), zr + 0.02), NEU, 235); // what went in
        for (size_t n = 0; n < beads.size(); ++n)
        {
            const auto& bead = beads[n];
            r.ball(bead.c, bead.rd, bead.hot ? HOT : ACC);
            if (dither > 0.02)
                for (int j = 0; j < (int) jsRound(bead.rd * 3 * dither); ++j)
                {
                    const double u = hash(bead.a * 131 + j * 17 + (int) n), w = hash(bead.a * 71 + j * 29 + 7);
                    const V3 q { bead.c.x + (2 * u - 1) * bead.rd, bead.c.y + (2 * w - 1) * (bead.rd + dither * gap), bead.c.z * 1.06 };
                    r.line(q, q, CREAM, 255);
                }
        }
    }
};

// The editor's pictures with depth, live. Two Depths read the processor's scope, each from its own place in it: `ui`
// draws on the message thread, and one more runs the second engine on a thread of its own when `ui` asks (a setting
// changed, the held stretch moved on). The audio thread writes the scope. The other two threads exchange requests and
// results through single-producer, single-consumer mailboxes.
inline std::atomic<bool> inlineEngine { false }; // tests: an editor made while this is set runs the second engine in the frame itself (the same pictures, in step with the frames)
class Live : private juce::Thread
{
public:
    Live(crumb::Scope& s, int cells, int rows) : Thread("crumb pictures"), ui(cells, rows, !inlineEngine.load()), scope(s)
    {
        seenUi = seenWorker = scope.write.load(std::memory_order_acquire) - (uint32_t) crumb::Scope::size;
        for (auto& b : batch) b.resize((size_t) crumb::Scope::size);
        for (auto& b : batchWorker) b.resize((size_t) crumb::Scope::size);
        if (!ui.remote) return;
        ui.ask = [this](int scene, const Settings& o)
        {
            requests.publish([&](Request& to) { to = { o, scene, ui.gen }; });
            wake.signal();
        };
        startThread(juce::Thread::Priority::low);
    }
    ~Live() override
    {
        signalThreadShouldExit(), wake.signal();
        stopThread(10000);
    }
    int engineRuns() const { return ui.remote ? runs.load() : ui.analyses; }
    Depth ui;
    std::atomic<double> cost { 0 }, costSum { 0 }; // ms: the last run of the second engine, and all of them
    std::atomic<int> runs { 0 };

    // one frame (message thread): what the audio thread wrote since the last, a result if one is ready, the picture
    bool frame(int scene, Settings& o, bool drainAudio) // false: the picture is as it was
    {
        active.store(juce::Time::getMillisecondCounter(), std::memory_order_relaxed);
        if (drainAudio) feed(ui, seenUi, batch, true, o.fs);
        take();
        return ui.render(scene, o);
    }
    void clear() // no audio
    {
        ui.clear();
        if (!ui.remote) return;
        clearGeneration.store(ui.gen, std::memory_order_release);
    }
    bool idle() const { return !ui.moving && !ui.waiting; }

private:
    // Each side owns a slot and exchanges it with the middle slot. The pending bit distinguishes fresh data from the
    // slot returned by the reader. A publish during a clear can replace an unread item without racing its reader.
    template <typename T> struct Mailbox
    {
        template <typename Fill> void publish(Fill fill)
        {
            fill(slots[back]);
            back = middle.exchange(back | pending, std::memory_order_acq_rel) & slotMask;
        }
        template <typename Read> bool take(Read read)
        {
            if (!ready()) return false;
            front = middle.exchange(front, std::memory_order_acq_rel) & slotMask;
            read(slots[front]);
            return true;
        }
        bool ready() const { return (middle.load(std::memory_order_acquire) & pending) != 0; }

        static constexpr unsigned pending = 4, slotMask = 3;
        std::array<T, 3> slots {};
        std::atomic<unsigned> middle { 1 };
        unsigned front = 0, back = 2;
    };
    struct Request { Settings settings; int scene = 0, generation = 0; };
    struct Reply { Results results; int scene = 0, generation = 0; };

    crumb::Scope& scope;
    Depth worker;
    uint32_t seenUi = 0, seenWorker = 0;
    std::vector<float> batch[4], batchWorker[4];
    juce::WaitableEvent wake;
    Mailbox<Request> requests;
    Mailbox<Reply> replies;
    std::atomic<int> clearGeneration { 0 };
    std::atomic<uint32_t> active { 0 };

    void feed(Depth& d, uint32_t& seen, std::vector<float>* to, bool all, double fs)
    {
        const auto w = scope.write.load(std::memory_order_acquire);
        if (w - seen > (uint32_t) crumb::Scope::size) d.skip((long long) (w - seen) - crumb::Scope::size), seen = w - (uint32_t) crumb::Scope::size;
        int n = 0;
        for (; seen != w; ++seen, ++n)
        {
            const auto i = (size_t) (seen & (crumb::Scope::size - 1)), k = (size_t) n;
            to[0][k] = scope.inL[i].load(std::memory_order_relaxed), to[1][k] = scope.inR[i].load(std::memory_order_relaxed);
            if (all) to[2][k] = scope.dry[i].load(std::memory_order_relaxed), to[3][k] = scope.wet[i].load(std::memory_order_relaxed);
        }
        if (n > 0) d.add(to[0].data(), to[1].data(), all ? to[2].data() : nullptr, all ? to[3].data() : nullptr, n, fs);
    }
    void take()
    {
        replies.take([&](const Reply& from) { ui.accept(from.scene, from.results, from.generation); });
    }
    void run() override
    {
        int lastClear = 0;
        while (!threadShouldExit())
        {
            const bool watched = juce::Time::getMillisecondCounter() - active.load(std::memory_order_relaxed) < 1000;
            wake.wait(watched ? 15 : 250);
            if (threadShouldExit()) break;
            if (!watched && !requests.ready()) continue; // no depth picture to keep up with
            Request request;
            const bool go = requests.take([&](const Request& from) { request = from; });
            const int clear = clearGeneration.load(std::memory_order_acquire);
            if (clear != lastClear)
            {
                worker.clear();
                lastClear = clear;
            }
            feed(worker, seenWorker, batchWorker, false, 0);
            if (!go || request.generation < clear) continue;
            const double t = juce::Time::getMillisecondCounterHiRes();
            worker.analyse(request.scene, request.settings);
            const double ms = juce::Time::getMillisecondCounterHiRes() - t;
            cost.store(ms), costSum.store(costSum.load() + ms), ++runs;
            replies.publish([&](Reply& to) {
                to.results = worker.res;
                to.scene = request.scene;
                to.generation = request.generation;
            });
        }
    }
};
} // namespace crumb::depth

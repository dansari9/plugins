#include "Visualizers.h"
#include "Braille.h"
#include "Riso.h"
#include "../PluginProcessor.h"
#include "../dsp/modules/Press.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>

using namespace juce;

namespace snap::ui
{
namespace
{
using namespace colours;
constexpr float turn = MathConstants<float>::twoPi;
constexpr int fftOrder = 11, fftSize = 1 << fftOrder;
constexpr size_t columns = 34;
static_assert(fftSize == SnapProcessor::Display::scopeSize);

float unit(float value) { return jlimit(0.0f, 1.0f, value); }
float logNorm(float v, float lo, float hi) { return unit(std::log(jmax(lo, v) / lo) / std::log(hi / lo)); }
float randomUnit(std::uint32_t& seed)
{
    seed = seed * 1664525u + 1013904223u;
    return (float) (seed >> 8) / 16777216.0f;
}

struct MistPoint { float x, y, rank; };
const auto mistPoints = []
{
    std::array<MistPoint, 240> pts {};
    std::uint32_t s1 = 101, s2 = 202;
    for (auto& p : pts)
    {
        const float u = std::pow(randomUnit(s1), 1.65f);
        const float g1 = jmax(1.0e-6f, randomUnit(s1)), g2 = randomUnit(s1);
        const float spread = 0.08f + 0.32f * std::pow(u, 0.7f);
        const float y = std::sqrt(-2.0f * std::log(g1)) * std::cos(turn * g2) * spread;
        p = { u, y, randomUnit(s2) };
    }
    return pts;
}();

const auto hissPoints = []
{
    std::array<MistPoint, 110> pts {};
    std::uint32_t s1 = 303, s2 = 404;
    for (auto& p : pts)
        p = { randomUnit(s1), randomUnit(s1), randomUnit(s2) };
    return pts;
}();

struct Spectrum
{
    explicit Spectrum(const SnapProcessor::Display& display)
    {
        dsp::WindowingFunction<float>::fillWindowingTables(window.data(), window.size(), dsp::WindowingFunction<float>::hann);
        for (size_t i = 0; i < columns; ++i)
            centres[i] = 20.0f * std::pow(1000.0f, (float) i / (float) (columns - 1));

        const auto font = mono(11);
        for (size_t i = 0; i < labels.size(); ++i)
        {
            GlyphArrangement glyphs;
            glyphs.addLineOfText(font, i == 0 ? "sub" : "hiss", 0, 0);
            glyphs.justifyGlyphs(0, glyphs.getNumGlyphs(), 182, 11 + 26.0f * (float) i, 30, 14.3f, Justification::centredLeft);
            glyphs.createPath(labels[i]);
            hits[i] = display.hits[i].load(std::memory_order_relaxed);
        }
    }

    void read(const SnapProcessor::Display& display, bool active, bool hasInput, float rate, float elapsed)
    {
        const int write = display.scopeWrite.load(std::memory_order_acquire);
        bool signal = false;
        if (active && (hasInput || write != lastWrite))
        {
            for (int i = 0; i < fftSize; ++i)
            {
                const auto index = (size_t) ((write + i) & (fftSize - 1));
                const auto sample = display.scope[index].load(std::memory_order_relaxed);
                buffer[(size_t) i] = sample * window[(size_t) i];
                signal |= sample != 0;
            }
            if (signal)
                fft.performFrequencyOnlyForwardTransform(buffer.data(), true);
        }
        lastWrite = active ? write : -1;

        const float attack = std::exp(-elapsed / 0.012f), release = std::exp(-elapsed / 0.3f);
        const float binsPerHz = fftSize / rate;
        for (size_t i = 0; i < columns; ++i)
        {
            float target = 0;
            const float bin = centres[i] * binsPerHz;
            if (signal && bin <= fftSize / 2)
            {
                const float centre = jmax(1.0f, bin);
                const auto left = (size_t) centre;
                float peak = std::lerp(buffer[left], buffer[jmin(left + 1, (size_t) fftSize / 2)], centre - (float) left);
                const int low = jmax(1, (int) std::ceil(bin / halfBand));
                const int high = jmin(fftSize / 2, (int) (bin * halfBand));
                for (int k = low; k <= high; ++k)
                    peak = jmax(peak, buffer[(size_t) k]);
                const float db = Decibels::gainToDecibels(peak * (2.0f / fftSize), -72.0f);
                target = 21 * unit((db + 72) / 72);
            }
            heights[i] = std::lerp(target, heights[i], target > heights[i] ? attack : release);
        }
    }

    dsp::FFT fft { fftOrder };
    std::array<float, fftSize * 2> buffer {};
    std::array<float, fftSize> window {};
    std::array<float, columns> centres {}, heights {};
    const float halfBand = std::pow(1000.0f, 0.5f / (float) (columns - 1));
    std::array<int, 2> hits {};
    std::array<double, 2> hitUntil {};
    std::array<Path, 2> labels;
    int lastWrite = -1;
};

struct CloudDot { float x, y, rank; };
const auto cloudDots = []
{
    std::array<CloudDot, 260> points {};
    std::uint32_t seed = 21, densitySeed = 22;
    for (auto& p : points)
    {
        const float x = 10 + 201 * std::pow(randomUnit(seed), 1.9f);
        const float u = jmax(1.0e-6f, randomUnit(seed)), v = randomUnit(seed);
        p = { x, 52 + std::sqrt(-2 * std::log(u)) * std::cos(turn * v) * (5 + x * 0.17f), randomUnit(densitySeed) };
    }
    std::sort(points.begin(), points.end(), [](const CloudDot& a, const CloudDot& b) { return a.x > b.x; });
    return points;
}();

constexpr float pressProfiles[6][5] { { 118, 38, 42, 14, 1.0f / 3 }, { 108, 70, 0, 1, 0 }, { 118, 30, 60, 30, 0.8f },
                                      { 130, 55, 50, 20, 0.5f }, { 108, 90, 0, 1, 0 }, { 50, 16, 108, 16, 1 } };
float hitEnvelope(float t) { return t < 0.08f ? t / 0.08f : std::exp(-(t - 0.08f) * 4.5f); }
float axisX(float hz) { return 70 + 4.0f * (float) roundToInt(35 * logNorm(hz, 20, 20000)); }
} // namespace

// =================================================================================================
// UnifiedVisualizer — calm, full-stage Drum Resonance Field (exact match to site snap-viz.js)
// =================================================================================================
struct UnifiedVisualizer::State
{
    struct Frame
    {
        bool bypass = false;
        float mag = 1.0f;
        float sub = 0, hiss = 0, shift = 0, space = 0, press = 0, drive = 0, push = 0;
        float subPitch = 31, subDecay = 300, subColor = 0.2f, hissTone = 0, hissDecay = 180;
        float shiftBal = 0, shiftStereo = 0;
        float spaceDecay = 0.5f, spacePredelay = 0, spaceWidth = 1.0f, spacePan = 0;
        int spaceType = 0, driveMode = 0, pushMult = 0;
        float pressDownUp = -1, pressAttack = 0, driveFlavor = 0, pushTone = 0;
        float attack = 0, sustain = 0;
        // Live audio followers (0 when silent/stopped)
        float env = 0, hit = 0, subPulse = 0, hissPulse = 0, spaceWet = 0, pressGr = 0, driveAdd = 0, pushAdd = 0;
        float phase = 0;
        bool operator==(const Frame&) const = default;
    } frame;

    double lastTick = Time::getMillisecondCounterHiRes();
    std::array<int, 2> lastHits {};
    float env = 0, hit = 0, prevIn = 0, subPulse = 0, hissPulse = 0, spaceWet = 0, pressGr = 0, driveAdd = 0, pushAdd = 0;
    float phase = 0;
};

UnifiedVisualizer::UnifiedVisualizer(SnapProcessor& p) : proc(p), state(std::make_unique<State>())
{
    state->lastHits[0] = p.display.hits[0].load(std::memory_order_relaxed);
    state->lastHits[1] = p.display.hits[1].load(std::memory_order_relaxed);
    update({});
}

UnifiedVisualizer::~UnifiedVisualizer() = default;

bool UnifiedVisualizer::update(const Levels& levels)
{
    auto& s = *state;
    const double now = Time::getMillisecondCounterHiRes();
    const float dt = jlimit(0.0f, 0.1f, (float) ((now - s.lastTick) * 0.001));
    s.lastTick = now;

    const auto raw = [&](const char* id) { return proc.apvts.getRawParameterValue(id)->load(std::memory_order_relaxed); };
    const bool bypass = raw("bypass") > 0.5f;
    const float mag = bypass ? 0.0f : 0.01f * raw("magnitude");
    const auto active = [&](const char* onId) { return !bypass && raw(onId) > 0.5f ? 1.0f : 0.0f; };

    const bool live = !bypass && levels.flowing;
    const auto audible = [](float v) { return v > 1.0e-4f ? v : 0.0f; };
    const auto follow = [&](float& f, float target, float atk, float rel) {
        const float tau = target > f ? atk : rel;
        f = tau > 0 ? target + (f - target) * std::exp(-dt / tau) : target;
        if (f < 0.002f && target <= 0.0f)
            f = 0.0f;
        return f;
    };

    const float inLvl = live ? std::sqrt(unit(audible(levels.in))) : 0.0f;
    const float outLvl = live ? std::sqrt(unit(audible(levels.out))) : 0.0f;
    const float onset = live ? jmax(0.0f, inLvl - s.prevIn * 0.85f) : 0.0f;
    s.prevIn = inLvl;

    follow(s.env, outLvl, 0.015f, 0.14f);
    follow(s.hit, unit(onset * 2.4f), 0.004f, 0.09f);
    follow(s.spaceWet, live ? std::sqrt(unit(audible(levels.spaceWet))) : 0.0f, 0.02f, 0.16f);
    const float gr = live ? unit(-proc.display.pressDownDb.load(std::memory_order_relaxed) / 18.0f) : 0.0f;
    follow(s.pressGr, gr, 0.01f, 0.12f);
    follow(s.driveAdd, live ? std::sqrt(unit(audible(levels.driveAdded))) : 0.0f, 0.015f, 0.12f);
    follow(s.pushAdd, live ? std::sqrt(unit(audible(levels.pushAdded))) : 0.0f, 0.012f, 0.11f);

    for (size_t i = 0; i < 2; ++i)
    {
        const int count = proc.display.hits[i].load(std::memory_order_relaxed);
        const bool triggered = count > s.lastHits[i] && live;
        s.lastHits[i] = count;
        float& pulse = i == 0 ? s.subPulse : s.hissPulse;
        if (triggered)
            pulse = 1.0f;
        else
            follow(pulse, 0.0f, 0.005f, 0.14f);
    }
    if (s.env > 0.005f)
        s.phase = std::fmod(s.phase + dt * (1.2f + 3.5f * s.env), turn);

    auto q = [](float v) { return std::round(v * 200.0f) / 200.0f; };
    State::Frame next;
    next.bypass = bypass;
    next.mag = q(mag);
    next.sub = q(active("subhiss_on") * mag * 0.01f * raw("sub_amt"));
    next.hiss = q(active("subhiss_on") * mag * 0.01f * raw("hiss_amt"));
    next.shift = q(active("shift_on") * mag * 0.01f * raw("shift_amt"));
    next.space = q(active("space_on") * mag * 0.01f * raw("space_amt"));
    next.press = q(active("press_on") * mag * 0.01f * raw("press_amt"));
    next.drive = q(active("drive_on") * mag * 0.01f * raw("drive_amt"));
    next.push = q(active("push_on") * mag * 0.01f * raw("push_amt"));
    next.subPitch = raw("sub_pitch");
    next.subDecay = raw("sub_decay");
    next.subColor = 0.01f * raw("sub_color");
    next.hissTone = 0.01f * raw("hiss_tone");
    next.hissDecay = raw("hiss_decay");
    next.shiftBal = raw("shift_balance");
    next.shiftStereo = 0.01f * raw("shift_stereo");
    next.spaceDecay = 0.01f * raw("space_decay");
    next.spacePredelay = raw("space_predelay");
    next.spaceWidth = 0.01f * raw("space_width");
    next.spacePan = 0.01f * raw("space_pan");
    next.spaceType = roundToInt(raw("space_type"));
    next.driveMode = roundToInt(raw("drive_mode"));
    next.pushMult = roundToInt(raw("push_mult"));
    next.pressDownUp = raw("press_downup");
    next.pressAttack = raw("press_attack");
    next.driveFlavor = raw("drive_flavor");
    next.pushTone = raw("push_tone");
    next.attack = 0.01f * raw("attack");
    next.sustain = 0.01f * raw("sustain");
    next.env = q(s.env);
    next.hit = q(s.hit);
    next.subPulse = q(s.subPulse);
    next.hissPulse = q(s.hissPulse);
    next.spaceWet = q(s.spaceWet);
    next.pressGr = q(s.pressGr);
    next.driveAdd = q(s.driveAdd);
    next.pushAdd = q(s.pushAdd);
    next.phase = q(s.phase);

    if (next == s.frame)
        return false;
    s.frame = next;
    return true;
}

void UnifiedVisualizer::paint(CellGrid& g, int col0, int row0, int colsW, int rowsH) const
{
    const auto& f = state->frame;
    const int dx0 = 2 * col0 + 4;
    const int dy0 = 4 * row0 + 4;
    const int dw = jmax(16, 2 * colsW - 8);
    const int dh = jmax(16, 4 * rowsH - 8);
    const float horizonY = (float) dy0 + 0.58f * (float) dh;

    const auto put = [&](float nx, float ny, Colour col, uint8 r) {
        const int x = dx0 + jsRound(nx * (float) dw);
        const int y = dy0 + jsRound(ny * (float) dh);
        if (x >= dx0 && x < dx0 + dw && y >= dy0 && y < dy0 + dh)
            g.dot(x, y, col, r);
    };

    // Quiet dotted horizon across the field
    for (int i = 0; i <= dw; i += 4)
        g.dot(dx0 + i, jsRound(horizonY), rule2, 7);

    if (f.bypass || f.mag <= 0.001f)
        return;

    // Shared drum transient envelope shape across x in [0..1]
    const float attackBoost = 1.0f + 0.35f * f.attack * f.mag;
    const float decayRate = jlimit(2.0f, 9.0f, 4.6f - 2.2f * f.sustain * f.mag);
    const float crestX = 0.22f;
    const auto drumEnv = [&](float u) -> float {
        if (u < 0.06f)
            return 0.0f;
        if (u < crestX)
        {
            const float t = (u - 0.06f) / (crestX - 0.06f);
            return std::pow(t, 2.2f) * attackBoost;
        }
        return std::exp(-(u - crestX) * decayRate) * (1.0f + 0.15f * f.sustain * f.mag);
    };
    const float liveBoost = 1.0f + 0.55f * f.env + 0.45f * f.hit;

    // 1. SPACE (#a98bff lilac): airy atmospheric mist drifting rightward behind the hit
    if (f.space > 0.005f)
    {
        const float density = unit(0.18f * f.space + 0.55f * f.space + 0.55f * f.spaceWet);
        const float pre = 0.08f * (f.spacePredelay / 500.0f);
        const float reach = (0.35f + 0.65f * f.spaceDecay) * (0.65f + 0.35f * (float) f.spaceType / 19.0f);
        const float spreadY = 0.30f + 0.70f * (f.spaceWidth + 1.0f) * 0.5f;
        const Colour lilac = moduleInks[(size_t) Module::space];
        const Colour lilacDim = lilac.interpolatedWith(bg, 0.58f);
        for (const auto& pt : mistPoints)
        {
            if (pt.rank > density)
                continue;
            const float nx = crestX + pre + pt.x * (0.76f - pre) * reach;
            const float ny = 0.54f + 0.10f * f.spacePan + pt.y * spreadY * (0.65f + 0.45f * f.space + 0.35f * f.spaceWet);
            if (nx > 0.04f && nx < 0.98f && ny > 0.05f && ny < 0.94f)
                put(nx, ny, pt.x < 0.38f ? lilac : lilacDim, pt.x < 0.28f ? 10 : 8);
        }
    }

    // 2. SUB (#5b7cff cobalt): deep low-frequency ripples radiating beneath the horizon
    if (f.sub > 0.005f)
    {
        const Colour cobalt = moduleInks[(size_t) Module::subHiss];
        const Colour cobaltDim = cobalt.interpolatedWith(bg, 0.52f);
        const float pitchNorm = (f.subPitch - 24.0f) / 36.0f;
        const float freq = 2.6f + 3.8f * pitchNorm;
        const float decay = 1.6f + 5.0f * (1.0f - logNorm(f.subDecay, 20.0f, 2000.0f));
        const float depth = (0.14f + 0.22f * f.sub + 0.12f * f.subPulse) * f.mag;
        for (int ring = 0; ring < 3; ++ring)
        {
            const float scale = 1.0f - 0.26f * (float) ring;
            const Colour col = ring == 0 ? cobalt : cobaltDim;
            for (int i = 0; i <= dw; i += 3)
            {
                const float u = (float) i / (float) dw;
                if (u < 0.07f || u > 0.95f)
                    continue;
                const float env = u < crestX ? std::pow((u - 0.07f) / (crestX - 0.07f), 1.8f) : std::exp(-(u - crestX) * decay);
                const float wave = 0.5f + 0.5f * std::cos(turn * freq * (u - crestX) - f.phase * 0.8f);
                const float harm = f.subColor * 0.22f * std::sin(turn * freq * 2.0f * (u - crestX));
                const float ny = 0.58f + depth * scale * env * (0.45f + 0.55f * wave + harm);
                if (ny > 0.59f && ny < 0.97f)
                    put(u, ny, col, ring == 0 ? 11 : 8);
            }
        }
    }

    // 3. HISS (#8da6ff ice): delicate acoustic motes floating in the upper sky
    if (f.hiss > 0.005f)
    {
        const float density = unit(0.18f + 0.65f * f.hiss + 0.35f * f.hissPulse);
        const float reach = 0.35f + 0.65f * logNorm(f.hissDecay, 20.0f, 2000.0f);
        const float lift = 0.08f * f.hissTone;
        const Colour iceDim = hissInk.interpolatedWith(bg, 0.50f);
        for (const auto& pt : hissPoints)
        {
            if (pt.rank > density)
                continue;
            const float nx = 0.10f + pt.x * 0.84f * reach;
            const float ny = jlimit(0.05f, 0.46f, 0.08f + pt.y * 0.34f - lift);
            put(nx, ny, pt.rank < density * 0.45f ? hissInk : iceDim, pt.rank < density * 0.25f ? 10 : 8);
        }
    }

    // 4. SHIFT (#2fd3c4 aqua): crisp vertical harmonic ribs tilting with pitch/formant shift
    if (std::abs(f.shift) > 0.005f)
    {
        const Colour aqua = moduleInks[(size_t) Module::shift];
        const Colour aquaDim = aqua.interpolatedWith(bg, 0.55f);
        const float a = std::abs(f.shift);
        const float dir = f.shift >= 0 ? 1.0f : -1.0f;
        const float curve = 1.0f + 0.45f * a;
        for (int c = 0; c < 15; ++c)
        {
            const float t = (float) c / 14.0f;
            const float warped = dir < 0 ? std::pow(t, curve) : 1.0f - std::pow(1.0f - t, curve);
            const float nx = 0.12f + 0.76f * warped;
            const float ribH = (0.10f + 0.24f * a * liveBoost) * (0.35f + 0.65f * drumEnv(nx));
            const float upperShift = 0.03f * f.shiftBal * dir;
            for (int k = -5; k <= 5; ++k)
            {
                const float frac = (float) k / 5.0f;
                const float ny = 0.58f - frac * ribH + (frac > 0 ? upperShift : -upperShift);
                const float sx = nx + (k % 2 ? 0.005f : -0.005f) * f.shiftStereo;
                if (ny > 0.08f && ny < 0.92f)
                    put(sx, ny, (c == 4 || c == 9) ? aqua : aquaDim, (c == 4 || c == 9) ? 11 : 8);
            }
        }
    }

    // 5. PRESS (#ffc83d gold): taut compression envelope contours hugging the drum wave
    if (f.press > 0.005f)
    {
        const Colour gold = moduleInks[(size_t) Module::press];
        const Colour goldDim = gold.interpolatedWith(bg, 0.48f);
        const float squeeze = jmin(0.68f, 0.15f + 0.42f * f.press + 0.35f * f.pressGr);
        const float upLift = 0.5f * (1.0f + f.pressDownUp) * 0.12f * f.press;
        const float onsetX = crestX + 0.06f * (0.5f - 0.5f * f.pressAttack);
        for (int i = 0; i <= dw; i += 3)
        {
            const float u = (float) i / (float) dw;
            if (u < 0.08f || u > 0.94f)
                continue;
            const float base = drumEnv(u) * (0.28f * f.mag * liveBoost);
            const float clamped = u >= onsetX ? base * (1.0f - squeeze * std::exp(-(u - onsetX) * 5.0f)) + upLift * (1.0f - base) : base;
            const bool redHot = squeeze > 0.30f && u >= onsetX && u < onsetX + 0.25f;
            put(u, 0.58f - clamped - 0.025f, redHot ? gold : goldDim, redHot ? 11 : 9);
            put(u, 0.58f + clamped * 0.45f + 0.025f, goldDim, 8);
        }
    }

    // 6. DRIVE (#ff6a2f vermilion): warm harmonic saturation ridges along the central drum crest
    if (f.drive > 0.005f)
    {
        const Colour ember = moduleInks[(size_t) Module::drive];
        const Colour emberDim = ember.interpolatedWith(bg, 0.46f);
        const float sat = unit(f.drive + 0.55f * f.driveAdd);
        const float freq = 10.0f + 4.0f * (float) (f.driveMode % 3);
        const int strata = 1 + (sat > 0.35f ? 1 : 0) + (sat > 0.70f ? 1 : 0);
        for (int i = 0; i <= dw; i += 2)
        {
            const float u = (float) i / (float) dw;
            if (u < 0.07f || u > 0.93f)
                continue;
            const float env = drumEnv(u) * (0.30f * f.mag * liveBoost);
            float ripple = std::sin(turn * freq * u + f.phase * 1.4f + 0.7f * f.driveFlavor);
            ripple = std::tanh(ripple * (1.0f + 3.0f * sat));
            const float base = env * (0.78f + 0.22f * ripple);
            for (int k = 0; k < strata; ++k)
                put(u, 0.58f - base + 0.022f * (float) k, k == 0 ? ember : emberDim, k == 0 ? 11 : 9);
        }
    }

    // 7. PRIMARY DRUM CREST (#efe6d2 cream) + PUSH CROWN (#ececec bright peak sparks)
    {
        const float amp = (0.14f + 0.22f * f.mag) * (0.95f + 0.35f * f.env + 0.28f * f.hit);
        const float pushGain = f.push + 0.4f * f.pushAdd;
        const float lobes = (float) (3 + 2 * jlimit(0, 2, f.pushMult));
        const Colour creamDim = cream.interpolatedWith(bg, 0.52f);
        for (int i = 0; i <= dw; i += 2)
        {
            const float u = (float) i / (float) dw;
            if (u < 0.06f || u > 0.94f)
                continue;
            float e = drumEnv(u);
            if (f.push > 0.005f)
                e = std::tanh(e * (1.0f + 1.2f * pushGain)) * (1.0f + 0.06f * pushGain * std::sin(turn * lobes * u + f.phase));
            const float wave = std::sin(turn * 7.5f * (u - crestX) - f.phase) * 0.10f * (f.env + 0.25f * f.mag);
            const float rise = 0.44f * std::tanh(jmax(0.0f, amp * (e + wave * e)) / 0.44f);
            const float topY = 0.58f - rise;
            const float botY = 0.58f + 0.30f * std::tanh(jmax(0.0f, amp * 0.42f * e) / 0.30f);
            const bool isCrest = f.push > 0.005f && rise > 0.24f;
            put(u, topY, isCrest ? primary : cream, isCrest ? 13 : 11);
            if (i % 4 == 0 && e > 0.08f)
                put(u, botY, creamDim, 8);
            if (isCrest && i % 6 == 0)
                put(u, jmax(0.06f, topY - 0.028f - 0.014f * f.pushTone), primary, 9);
        }
    }
}

// =================================================================================================
// Focused per-module Visualizer (used in 1-click module detail drawer AND SnapTests)
// =================================================================================================
struct Visualizer::State
{
    struct Column
    {
        int dots = 0;
        bool active = false;
        bool operator==(const Column&) const = default;
    };
    struct Frame
    {
        float shift = 0, wobble = 0, phase = 0, extent = 0, predelay = 0, cloud = 0, squeeze = 0, drive = 0, swell = 0, push = 0;
        int mode = 0, threshold = 11, tab = 0, type = 0;
        bool dim = false, solo = false, post = false, acid = false, invert = false;
        float target = 0, lo = 20, hi = 20000;
        float amt = 0, decay = 300, duck = 0, pitch = 0, stereo = 0, color = 0, env = 0, tone = 0, res = 0;
        float balance = 0, stretch = 0, mix = 1, pan = 0, width = 1, downup = 0, bands = 0, attackMs = 10, amount = 0, flavor = 0;
        std::array<Column, columns> bands_ {};
        std::array<bool, 2> lit {};
        bool operator==(const Frame&) const = default;
    } frame;

    State(Module m, const SnapProcessor::Display& display)
        : amountSpec(spec(modules[(size_t) m].amountIds[0])),
          spectrum(m == Module::subHiss ? std::make_unique<Spectrum>(display) : nullptr)
    {
    }

    const ParamSpec& amountSpec;
    std::unique_ptr<Spectrum> spectrum;
    double lastTick = Time::getMillisecondCounterHiRes();
    float envelope = 0, second = 0;
};

Visualizer::Visualizer(SnapProcessor& p, Module m) : proc(p), module(m), state(std::make_unique<State>(m, p.display))
{
    update({});
}

Visualizer::~Visualizer() = default;

bool Visualizer::update(const Levels& levels)
{
    auto& s = *state;
    auto next = s.frame;
    next.dim = dim;
    const double now = Time::getMillisecondCounterHiRes();
    const float elapsed = (float) ((now - s.lastTick) * 0.001);
    s.lastTick = now;
    const auto raw = [&](const String& id) { return proc.apvts.getRawParameterValue(id)->load(std::memory_order_relaxed); };
    const float magnitude = 0.01f * raw("magnitude");
    const float amount = 0.01f * applyMagnitude(s.amountSpec, raw(s.amountSpec.id), magnitude);
    const bool live = !dim && levels.flowing;
    const auto audible = [](float v) { return v > 1.0e-4f ? v : 0.0f; };
    const float level = live ? std::sqrt(unit(audible(levels.out))) : 0.0f;
    const auto follow = [&](float& envelope, float target, float releaseSeconds) {
        envelope = target >= envelope ? target : target + (envelope - target) * std::exp(-elapsed / releaseSeconds);
        if (envelope < 0.002f)
            envelope = 0;
        return envelope;
    };
    const auto strip = [&](const String& pre) { next.target = raw(pre + "_target"), next.lo = raw(pre + "_focus_lo"), next.hi = raw(pre + "_focus_hi"); };
    const auto& display = proc.display;
    switch (module)
    {
        case Module::subHiss:
        {
            auto& spectrum = *s.spectrum;
            const double rate = proc.getSampleRate();
            const bool active = !dim && magnitude > 0 && (amount > 0 || raw("hiss_amt") > 0);
            spectrum.read(display, active && levels.flowing, levels.in > 0, (float) (rate > 0 ? rate : 48000), elapsed);
            const String L = tab == 0 ? "sub" : "hiss";
            const float low = raw(L + "_det_lo"), high = raw(L + "_det_hi"), lo = jmin(low, high), hi = jmax(low, high);
            next.threshold = roundToInt(0.22f * raw(L + "_sens"));
            for (size_t i = 0; i < columns; ++i)
            {
                const int dots = jmax(1, roundToInt(spectrum.heights[i]));
                next.bands_[i] = { dots, dots > 1 && lo <= spectrum.centres[i] && spectrum.centres[i] <= hi };
            }
            for (size_t i = 0; i < next.lit.size(); ++i)
            {
                const int count = display.hits[i].load(std::memory_order_relaxed);
                if (count > spectrum.hits[i] && !dim)
                    spectrum.hitUntil[i] = now + 150.0;
                spectrum.hits[i] = count;
                next.lit[i] = now < spectrum.hitUntil[i];
            }
            next.tab = tab, next.lo = lo, next.hi = hi;
            next.amt = tab == 0 ? amount : 0.01f * raw("hiss_amt") * magnitude;
            next.decay = raw(L + "_decay"), next.duck = 0.01f * raw(L + "_duck"), next.solo = raw(L + "_solo") > 0.5f, next.post = raw(L + "_post") > 0.5f;
            next.pitch = raw(L + "_pitch"), next.stereo = 0.01f * raw("sub_stereo"), next.color = 0.01f * raw("sub_color"), next.acid = raw("sub_acid") > 0.5f;
            next.env = 0.01f * raw("hiss_env"), next.tone = 0.01f * raw("hiss_tone"), next.res = 0.01f * raw("hiss_res"), next.type = roundToInt(raw("hiss_type"));
            break;
        }
        case Module::shift:
            next.shift = amount;
            next.wobble = 3 * std::abs(amount) * level;
            next.phase = next.wobble > 0 ? std::fmod(next.phase + 0.19f * level, turn) : next.phase;
            next.balance = raw("shift_balance"), next.invert = raw("shift_invert") > 0.5f, next.stereo = 0.01f * raw("shift_stereo");
            next.stretch = 0.01f * raw("shift_stretch"), next.mix = 0.01f * raw("shift_fmix"), strip("shift");
            break;
        case Module::space:
        {
            const float wet = follow(s.envelope, live ? std::sqrt(unit(audible(levels.spaceWet))) : 0.0f, 0.08f);
            next.cloud = unit(0.12f + 0.3f * amount + 1.8f * wet);
            next.extent = (0.3f + 0.7f * 0.01f * raw("space_decay")) * (0.55f + 0.45f * (float) roundToInt(raw("space_type")) / 19);
            next.predelay = 0.064f * raw("space_predelay");
            next.stretch = 0.01f * raw("space_stretch"), next.pan = 0.01f * raw("space_pan"), next.width = 0.01f * raw("space_width");
            next.duck = 0.01f * raw("space_duck"), next.lo = raw("space_focus_lo"), next.hi = raw("space_focus_hi");
            break;
        }
        case Module::press:
            next.squeeze = jmin(0.95f, 0.15f + 0.35f * amount
                                           + (live ? 0.85f * std::sqrt(amount * unit(-display.pressDownDb.load(std::memory_order_relaxed) / 24)) : 0.0f));
            next.mode = roundToInt(raw("press_mode"));
            next.downup = raw("press_downup"), next.mix = 0.01f * raw("press_mix"), next.bands = raw("press_bands");
            next.attackMs = Press::attackMs(next.mode, raw("press_attack"));
            break;
        case Module::drive:
        {
            next.mode = roundToInt(raw("drive_mode"));
            const float in = follow(s.envelope, live ? std::sqrt(unit(audible(levels.driveIn))) : 0.0f, 0.12f);
            const float added = follow(s.second, live ? std::sqrt(unit(audible(levels.driveAdded))) : 0.0f, 0.12f);
            next.swell = 0.35f + 0.65f * in;
            next.drive = unit(0.3f * amount + (in > 0 ? 2.5f * added / jmax(in, 0.05f) : 0.0f));
            next.phase = in > 0 ? std::fmod(next.phase + 0.075f * in, 1.0f) : next.phase;
            next.amount = amount, next.flavor = raw("drive_flavor"), next.mix = 0.01f * raw("drive_mix"), strip("drive");
            break;
        }
        case Module::push:
        {
            const float in = follow(s.envelope, live ? std::sqrt(unit(audible(levels.pushIn))) : 0.0f, 0.12f);
            const float added = follow(s.second, live ? std::sqrt(unit(audible(levels.pushAdded))) : 0.0f, 0.12f);
            next.push = unit(0.15f + 0.5f * amount + (in > 0 ? std::sqrt(amount) * (0.4f * in + 1.6f * added) : 0.0f));
            next.phase = in > 0 ? std::fmod(next.phase + 0.06f * in, turn) : next.phase;
            next.mode = roundToInt(raw("push_mult"));
            next.tone = raw("push_tone"), next.mix = 0.01f * raw("push_mix"), strip("push");
            break;
        }
    }
    if (next == s.frame)
        return false;
    s.frame = next;
    repaint();
    return true;
}

template <typename EmitDot>
static void emitModuleDots(Module module, const auto& f, const Spectrum* spectrum, Colour accentInk, bool dim, EmitDot&& emit)
{
    const auto shade = [&](Colour c) {
        if (!dim)
            return c;
        if (c == primary || c == cream)
            return muted;
        if (c == accentInk || c == secondary || c == muted)
            return colours::dim;
        return c == colours::dim ? rule2 : c;
    };
    const auto drawDot = [&](float x, float y, Colour c) { emit(x, y, shade(c)); };
    const auto envelope = [&](auto lit) {
        for (int k = 0; k <= 14; ++k)
        {
            const float t = (float) k / 14;
            drawDot(6 + 4.0f * (float) k, 100 - 12 * hitEnvelope(t), lit(t) ? accentInk : colours::dim);
        }
    };
    const auto targeted = [](float v) { return [v](float t) { return v <= 0 ? t <= 0.15f + 0.85f * (1 + v) : t >= 0.15f * v; }; };
    const auto axis = [&](float lo, float hi) {
        const float a = axisX(jmin(lo, hi)), z = axisX(jmax(lo, hi));
        for (float x = 70; x <= 210; x += 4)
            drawDot(x, 100, x >= a && x <= z ? accentInk : colours::dim);
        drawDot(a, 96, cream), drawDot(z, 96, cream);
    };
    switch (module)
    {
        case Module::subHiss:
        {
            const int lit = roundToInt(unit((float) (23 - f.threshold) / 23.0f) * 23.0f);
            for (int i = 0; i < 23; ++i)
                drawDot(4, 8 + 4.0f * (float) i, 22 - i < lit ? accentInk : colours::dim);
            for (float x : { 1.0f, 4.0f, 7.0f })
                drawDot(x, 8 + 4.0f * (float) f.threshold, cream);
            for (size_t i = 0; i < columns; ++i)
            {
                const auto [dots, active] = f.bands_[i];
                const Colour body = f.solo ? colours::dim : active ? accentInk : i > 18 ? secondary : muted;
                for (int k = 0; k < dots; ++k)
                    drawDot(20 + 4.0f * (float) i, 92 - 4.0f * (float) k, k + 1 == dots && !f.solo ? cream : body);
            }
            const auto& centres = spectrum->centres;
            const auto col = [](float hz) { return 20 + 4.0f * (float) roundToInt(33 * logNorm(hz, 20, 20000)); };
            for (size_t i = 0; i < columns; ++i)
                drawDot(20 + 4.0f * (float) i, 100, centres[i] >= f.lo && centres[i] <= f.hi ? accentInk : colours::dim);
            if (f.tab == 0)
            {
                const float hz = 440 * std::pow(2.0f, (f.pitch - 69) / 12);
                for (int h = 2; h <= 1 + roundToInt(4 * f.color); ++h)
                    drawDot(col(hz * (float) h), 100, secondary);
                drawDot(col(hz), 100, cream);
                if (f.acid)
                    drawDot(col(hz) + 4, 96, cream);
            }
            else
            {
                const float c = col(5000 * std::pow(2.0f, f.pitch / 12));
                const int w = roundToInt(1 + 4 * (1 - f.res)), tilt = roundToInt(2 * f.tone);
                for (int d = -w + jmin(0, tilt); d <= w + jmax(0, tilt); ++d)
                    drawDot(c + 4.0f * (float) d, (f.type * 7 + (d + 8) * 3) % 5 == 0 && d != 0 ? 96.0f : 100.0f, cream);
            }
            const float dn = logNorm(f.decay, 20, 2000), height = 0.5f + 0.5f * f.amt;
            const auto env = [&](float t) {
                const float e = std::exp(-t * (1.5f + 10 * (1 - dn)));
                return f.tab == 0 ? e : std::lerp(1.0f, e, f.env);
            };
            const float spread = f.tab == 0 ? 4.0f * (float) roundToInt(2 * f.stereo) : 0.0f;
            for (int k = 0; k <= 10; ++k)
            {
                const float t = (float) k / 10, x = 162 + 4.0f * (float) k;
                drawDot(x, 62 + 24 * f.duck * std::exp(-t * 6), muted);
                if (spread != 0)
                    drawDot(x + spread, 96 - 32 * height * env(t), secondary);
                drawDot(x, 96 - 32 * height * env(t), accentInk);
            }
            if (f.post)
                for (auto [x, y] : { std::pair { 206.0f, 86.0f }, { 210.0f, 90.0f }, { 206.0f, 94.0f } })
                    drawDot(x, y, cream);
            break;
        }
        case Module::shift:
        {
            for (int i = 0; i < 18; ++i)
                for (float y = 10; y <= 78; y += 4)
                    drawDot(8 + 12.0f * (float) i, y, colours::dim);
            const float a = f.shift, bal = f.balance, freq = a * (1 - jmax(0.0f, bal)) * (f.invert ? -1.0f : 1.0f), form = a * (1 + jmin(0.0f, bal));
            const auto weightColour = [](float w) { return w > 0.66f ? cream : w > 0.33f ? secondary : w > 0 ? muted : colours::dim; };
            const float stretch = std::pow(2.0f, -0.6f * f.stretch), reach = 34 * f.mix;
            for (int i = 0; i < 18; ++i)
            {
                const float t = std::pow((float) i / 17, stretch);
                const auto place = [t](float sh) {
                    const float curve = 1 + 0.45f * std::abs(sh);
                    return 8 + 204 * (sh < 0 ? std::pow(t, curve) : 1 - std::pow(1 - t, curve));
                };
                const bool accented = i == (f.invert ? 13 : 4);
                int j = 0;
                for (float y = 10; y <= 78; y += 4, ++j)
                {
                    if (std::abs(y - 44) > reach)
                        continue;
                    const bool upper = y < 44;
                    const float x = place(upper ? form : freq) + (j % 2 ? 1.0f : -1.0f) * 3 * f.stereo;
                    drawDot(x + f.wobble * std::sin(0.9f * (float) i + y / 14 + f.phase), y,
                            accented ? accentInk : weightColour(upper ? 1 + jmin(0.0f, bal) : 1 - jmax(0.0f, bal)));
                }
            }
            envelope(targeted(f.target)), axis(f.lo, f.hi);
            break;
        }
        case Module::space:
        {
            for (float y = 8; y <= 80; y += 4)
                drawDot(6, y, cream);
            const float scale = f.extent * (1 - f.predelay / 201), warp = std::pow(2.0f, -0.7f * f.stretch), spreadY = 0.8f * (0.25f + 0.75f * (f.width + 1) / 2);
            for (auto [x, y, rank] : cloudDots)
            {
                if (rank >= f.cloud)
                    continue;
                const float yy = 44 + 18 * f.pan + (y - 52) * spreadY;
                if (yy < 6 || yy > 84)
                    continue;
                const Colour colour = x < 30 ? accentInk : x < 85 ? cream : x < 145 ? secondary : muted;
                drawDot(10 + f.predelay + 201 * std::pow((x - 10) / 201, warp) * scale, yy, colour);
            }
            for (int k = 0; k <= 14; ++k)
            {
                const float t = (float) k / 14;
                drawDot(6 + 4.0f * (float) k, 88 + 12 * f.duck * hitEnvelope(t), secondary);
            }
            axis(f.lo, f.hi);
            break;
        }
        case Module::press:
        {
            const auto& q = pressProfiles[(size_t) jlimit(0, 5, f.mode)];
            const float down = (1 - f.downup) / 2, up = (1 + f.downup) / 2;
            for (float x = 6; x <= 211; x += 4)
            {
                const float first = (x - q[0]) / q[1], second = (x - q[2]) / q[3], third = (x - 166) / 16;
                const float band = x < 76 ? 0.5f : x < 146 ? 1.0f : 1.5f;
                const float shape = jmin(1.0f, std::exp(-first * first) + q[4] * std::exp(-second * second) + (f.mode == 5 ? std::exp(-third * third) : 0.0f))
                                  * std::lerp(1.0f, band, f.bands);
                const float squeeze = jmin(0.95f, f.squeeze * shape);
                for (int i = -4; i <= 4; ++i)
                {
                    const int distance = std::abs(i);
                    const bool hot = squeeze > 0.22f && distance >= 3;
                    const float wet = 44 + 9.0f * (float) i * (1 - squeeze * down + 0.3f * f.squeeze * (1 - shape) * up);
                    drawDot(x, std::lerp(44 + 9.0f * (float) i, wet, f.mix), hot ? accentInk : distance == 0 ? cream : distance <= 2 ? secondary : muted);
                }
            }
            const float onset = unit(f.attackMs / 120) * 0.6f;
            envelope([onset](float t) { return t >= onset; });
            break;
        }
        case Module::drive:
            for (float x = 6; x <= 211; x += 3)
            {
                const float t = x / 28 + f.phase, tri = 4 * std::abs(t - std::floor(t) - 0.5f) - 1;
                float wave = tri;
                switch (f.mode)
                {
                    case 1: wave = std::lerp(tri, std::cos(turn * t), 0.4f); break;
                    case 2: wave = jlimit(-1.0f, 1.0f, 1.25f * tri); break;
                    case 3: wave = tri * (0.65f + 0.35f * std::abs(tri)); break;
                    case 4: wave = std::round(tri * 3) / 3; break;
                    case 5: wave = std::lerp(tri, std::cos(2 * turn * t), 0.3f); break;
                }
                wave = jlimit(-1.0f, 1.0f, wave * (1 + 2 * f.amount)) + 0.09f * (f.flavor + 1) * std::sin(4 * turn * t);
                drawDot(x, 44 + 28 * f.swell * tri, colours::dim);
                const float y = 44 + 28 * f.swell * std::lerp(tri, wave, f.mix);
                const int layers = 1 + jmin(4, (int) (5 * f.drive * x / 211));
                for (int k = layers - 1; k >= 0; --k)
                    drawDot(x, y + 3.0f * (float) k - 1.5f * (float) (layers - 1), k == 0 ? cream : accentInk);
            }
            envelope(targeted(f.target)), axis(f.lo, f.hi);
            break;
        case Module::push:
        {
            const auto loopDot = [&](float angle, float r, float aspect, Colour c) { drawDot(108 + r * std::cos(angle), 44 + aspect * r * std::sin(angle), c); };
            for (int i = 0; i < 56; ++i)
                loopDot(turn * (float) i / 56, 30, 1, colours::dim);
            std::uint32_t seed = 5;
            const float lobes = (float) (3 + 2 * jlimit(0, 2, f.mode)), inner = 0.55f + 0.15f * f.tone;
            for (int i = 0; i < 80; ++i)
            {
                const float t = turn * (float) i / 80, angle = t + f.phase;
                const float r = 30 * (1 + f.mix * f.push * (0.2f * std::sin(lobes * t + 0.6f) + 0.1f * std::sin((lobes + 2) * t) + 0.04f * randomUnit(seed)));
                loopDot(angle + 0.3f + 0.5f * f.tone, r * inner, 0.95f, muted);
                loopDot(angle, r, 0.95f, r > 34.5f ? accentInk : cream);
            }
            envelope(targeted(f.target)), axis(f.lo, f.hi);
            break;
        }
    }
}

void Visualizer::paintToGrid(CellGrid& g, int col0, int row0, Colour moduleInk) const
{
    const auto& f = state->frame;
    const int dx0 = 2 * col0;
    const int dy0 = 4 * row0;
    // Calm background dots (28 cols x 7 rows = 56 x 28 dots)
    for (int y = 2; y < 27; y += 2)
        for (int x = 1; x < 55; x += 2)
            g.dot(dx0 + x, dy0 + y, rule2, 6);
    emitModuleDots(module, f, state->spectrum.get(), moduleInk, dim, [&](float x, float y, Colour c) {
        const int gx = dx0 + (int) std::floor(x / 4.0f);
        const int gy = dy0 + (int) std::floor(y / 4.0f);
        if (gx >= dx0 && gx < dx0 + 56 && gy >= dy0 && gy < dy0 + 28)
            g.dot(gx, gy, c, 12);
    });
    if (module == Module::subHiss)
    {
        for (int i = 0; i < 2; ++i)
        {
            const int r = row0 + (i == 0 ? 0 : 2);
            const bool lit = f.lit[(size_t) i];
            g.put(col0 + 21, r, lit ? u("■") : u("□"), dim ? colours::dim : (lit ? moduleInk : muted));
            g.put(col0 + 23, r, i == 0 ? "sub" : "hiss", dim ? colours::dim : (lit ? cream : muted));
        }
    }
}

void Visualizer::paint(Graphics& g)
{
    g.fillAll(bg);
    const Lattice lattice(*this);
    gridDots(g, 217, 104);
    const auto& f = state->frame;
    const Colour ink = moduleInks[(size_t) module];
    Braille b(g);
    emitModuleDots(module, f, state->spectrum.get(), ink, dim, [&](float x, float y, Colour c) { b.dot(x, y, c); });
    if (module == Module::subHiss)
        for (size_t i = 0; i < f.lit.size(); ++i)
        {
            const float y = 8 + 26.0f * (float) i;
            box(g, { 162, y, 50, 20 }, dimmed(rule, dim));
            square(g, 168, y + 6, f.lit[i], ink, dim);
            g.setColour(dimmed(f.lit[i] ? cream : muted, dim));
            g.fillPath(state->spectrum->labels[i]);
        }
}
} // namespace snap::ui

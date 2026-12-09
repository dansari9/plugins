// ArsonistTests: the engine on its own, then the real processor and editor without a host. Exit code 1 on failure.
//   ArsonistTests --write-vectors            rewrite Tests/vectors.json from this build's engine (then copy it to the
//                                             site's tools/arsonist/vectors.json: its engine is held to the same file)
//   ArsonistTests --render in.f32 out.f32 drive tone output [rate]   stereo interleaved float32, 128-sample blocks
//   ArsonistTests --shot out.png drive tone output [env hit seconds [width [menu]]]   the editor as a PNG, its picture
//                                             held at that state (the parity shots against the site)
#include "Arsonist.h"
#include "ArsonistEditor.h"
#include "PresetMenu.h"
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <vector>

static int failures = 0, checks = 0;
static void check(bool ok, const juce::String& what)
{
    ++checks;
    if (!ok)
        ++failures, std::cout << "FAIL: " << what << std::endl;
}
static constexpr double twoPi = 6.283185307179586;

// ---------------------------------------------------------------------------------------------------------------------
// The reference vectors: a fixed input (noise from a 32-bit LCG plus a sine burst) through the engine at six settings,
// every fifth output sample kept. The site's tools/arsonist/engine-test.mjs builds the same input and reads the same file.
struct Case
{
    double rate;
    int channels;
    double scale, from[3], to[3]; // the parameters jump from `from` to `to` halfway (the same twice: they hold)
};
static const Case cases[] = {
    { 48000, 2, 1, { 25, 50, 0 }, { 25, 50, 0 } },   { 44100, 2, 1, { 100, 55, 0 }, { 100, 55, 0 } }, { 48000, 1, 1, { 0, 0, -6 }, { 0, 0, -6 } },
    { 96000, 2, 1, { 60, 100, 6 }, { 60, 100, 6 } }, { 48000, 2, 1, { 10, 20, 0 }, { 90, 80, -12 } }, { 44100, 2, 0.01, { 50, 50, 0 }, { 50, 50, 0 } },
};
static constexpr int vectorLength = 8192, vectorStride = 5, vectorBlock = 256;

static std::vector<double> vectorInput(const Case& c, int channel)
{
    std::vector<double> x((size_t) vectorLength);
    uint32_t s = (uint32_t) (channel + 1);
    const double f = channel == 0 ? 220 : 330;
    for (int i = 0; i < vectorLength; ++i)
    {
        s = s * 1664525u + 1013904223u;
        const double noise = s / 4294967296.0 * 2 - 1;
        x[(size_t) i] = c.scale * (0.25 * noise + (i >= 2000 && i < 5000 ? 0.6 * std::sin(twoPi * f * i / c.rate) : 0.0));
    }
    return x;
}
struct Rendered
{
    std::vector<double> out[2];
    double feed[4];
};
static Rendered renderCase(const Case& c, int block = vectorBlock)
{
    arsonist::Engine e(c.rate);
    Rendered r;
    r.out[0] = vectorInput(c, 0), r.out[1] = vectorInput(c, 1);
    for (int at = 0; at < vectorLength; at += block)
    {
        const auto& p = at < vectorLength / 2 ? c.from : c.to;
        std::copy(p, p + 3, e.p);
        double* io[2] { r.out[0].data() + at, r.out[1].data() + at };
        e.process<double>(io, io, c.channels, std::min(block, vectorLength - at));
    }
    r.feed[0] = e.feed.env, r.feed[1] = e.feed.energy, r.feed[2] = e.feed.hit, r.feed[3] = e.feed.peak;
    return r;
}
static juce::File vectorsFile() { return juce::File(ARSONIST_TESTS_DIR).getChildFile("vectors.json"); }

static int writeVectors()
{
    std::ostringstream t;
    t.imbue(std::locale::classic()), t.precision(9);
    t << "{\"length\":" << vectorLength << ",\"stride\":" << vectorStride << ",\"block\":" << vectorBlock << ",\"cases\":[\n";
    for (const auto& c : cases)
    {
        const auto r = renderCase(c);
        t << (&c == cases ? "" : ",\n") << "{\"rate\":" << c.rate << ",\"channels\":" << c.channels << ",\"scale\":" << c.scale;
        t << ",\"from\":[" << c.from[0] << "," << c.from[1] << "," << c.from[2] << "],\"to\":[" << c.to[0] << "," << c.to[1] << "," << c.to[2] << "]";
        t << ",\"feed\":[" << r.feed[0] << "," << r.feed[1] << "," << r.feed[2] << "," << r.feed[3] << "],\"out\":[";
        for (int q = 0; q < c.channels; ++q)
        {
            t << (q == 0 ? "[" : ",[");
            for (int i = 0; i < vectorLength; i += vectorStride)
                t << (i == 0 ? "" : ",") << r.out[q][(size_t) i];
            t << "]";
        }
        t << "]}";
    }
    t << "\n]}\n";
    return vectorsFile().replaceWithText(juce::String(t.str()), false, false, "\n") ? 0 : 1;
}

static void testVectors()
{
    const auto json = juce::JSON::parse(vectorsFile());
    const auto* list = json["cases"].getArray();
    check(list != nullptr && list->size() == (int) std::size(cases) && (int) json["length"] == vectorLength && (int) json["stride"] == vectorStride, "vectors.json matches the cases in this file");
    if (list == nullptr || list->size() != (int) std::size(cases))
        return;
    double worst = 0;
    for (int k = 0; k < list->size(); ++k)
    {
        const auto& c = cases[k];
        const auto r = renderCase(c);
        const auto& stored = list->getReference(k);
        for (int q = 0; q < c.channels; ++q)
        {
            const auto* v = stored["out"][q].getArray();
            check(v != nullptr && v->size() == (vectorLength + vectorStride - 1) / vectorStride, "vector " + juce::String(k) + " has every sample");
            for (int i = 0; v != nullptr && i < v->size(); ++i)
                worst = std::max(worst, std::abs((double) v->getReference(i) - r.out[q][(size_t) (i * vectorStride)]));
        }
        for (int i = 0; i < 4; ++i)
            check(std::abs((double) stored["feed"][i] - r.feed[i]) < 1e-5, "vector " + juce::String(k) + " feed " + juce::String(i));
    }
    std::cout << "vectors: worst difference " << worst << std::endl;
    check(worst < 1e-5, "the engine reproduces vectors.json within 1e-5");
}

// ---------------------------------------------------------------------------------------------------------------------
static std::vector<double> pink(int n, double level, uint32_t seed)
{
    std::vector<double> a((size_t) n);
    double b[7] {}, sum = 0;
    uint32_t s = seed;
    for (auto& v : a)
    {
        s = s * 1664525u + 1013904223u;
        const double w = s / 4294967296.0 * 2 - 1;
        b[0] = 0.99886 * b[0] + w * 0.0555179, b[1] = 0.99332 * b[1] + w * 0.0750759, b[2] = 0.969 * b[2] + w * 0.153852;
        b[3] = 0.8665 * b[3] + w * 0.3104856, b[4] = 0.55 * b[4] + w * 0.5329522, b[5] = -0.7616 * b[5] - w * 0.016898;
        v = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362, b[6] = w * 0.115926, sum += v * v;
    }
    const double k = level / std::sqrt(sum / n);
    for (auto& v : a)
        v *= k;
    return a;
}
static double rms(const std::vector<double>& a, int from = 0)
{
    double s = 0;
    for (size_t i = (size_t) from; i < a.size(); ++i)
        s += a[i] * a[i];
    return std::sqrt(s / (double) (a.size() - (size_t) from));
}
static double dB(double v) { return 20 * std::log10(v + 1e-30); }
static std::vector<double> run(std::vector<double> x, double drive, double tone, double output, double rate = 48000, int block = 512)
{
    arsonist::Engine e(rate);
    e.p[0] = drive, e.p[1] = tone, e.p[2] = output;
    for (int at = 0; at < (int) x.size(); at += block)
    {
        double* io[1] { x.data() + at };
        e.process<double>(io, io, 1, std::min(block, (int) x.size() - at));
    }
    return x;
}

static void testBlocks()
{
    const auto a = renderCase(cases[4], 256);
    for (int block : { 1, 7, 64, 1000, 8192 })
    {
        const auto b = renderCase(cases[4], block);
        bool same = a.out[0] == b.out[0] && a.out[1] == b.out[1];
        // the parameter jump lands on a block boundary: with odd sizes it is late by less than a block, so compare up to it
        if (!same && vectorLength / 2 % block != 0)
            same = std::equal(a.out[0].begin(), a.out[0].begin() + vectorLength / 2, b.out[0].begin());
        check(same, "bit-identical output in blocks of " + juce::String(block));
    }
    // float and double buffers
    const auto in = vectorInput(cases[0], 0);
    std::vector<float> f(in.begin(), in.end());
    std::vector<double> d(f.begin(), f.end());
    arsonist::Engine e1(48000), e2(48000);
    float* fp[1] { f.data() };
    double* dp[1] { d.data() };
    e1.process<float>(fp, fp, 1, vectorLength), e2.process<double>(dp, dp, 1, vectorLength);
    double worst = 0;
    for (int i = 0; i < vectorLength; ++i)
        worst = std::max(worst, std::abs((double) f[(size_t) i] - d[(size_t) i]));
    check(worst < 1e-6, "float buffers give the double result rounded");
}

static void testLoudness()
{
    for (double level : { -12.0, -18.0, -30.0, -42.0 })
        for (double tone : { 0.0, 50.0, 100.0 })
        {
            const auto x = pink(48000 * 4, std::pow(10, level / 20), 3);
            for (double drive : { 0.0, 25.0, 50.0, 75.0, 100.0 })
            {
                const auto y = run(x, drive, tone, 0);
                const double change = dB(rms(y, 48000)) - dB(rms(x, 48000));
                check(std::abs(change) < 3, "pink " + juce::String(level) + " dBFS, tone " + juce::String(tone) + ", drive " + juce::String(drive) + ": level changes by " + juce::String(change, 2) + " dB");
                double peak = 0;
                for (double v : y)
                    peak = std::max(peak, std::abs(v));
                check(dB(peak) < level + 16, "its peak stays within 16 dB of the input's RMS (" + juce::String(dB(peak) - level, 1) + ")");
            }
        }
    // output is a plain gain
    const auto x = pink(48000 * 2, 0.1, 5);
    const auto a = run(x, 60, 50, 0), b = run(x, 60, 50, -12), c = run(x, 60, 50, 12);
    check(std::abs(dB(rms(b, 24000)) - dB(rms(a, 24000)) + 12) < 0.01 && std::abs(dB(rms(c, 24000)) - dB(rms(a, 24000)) - 12) < 0.01, "output trims by its dB");
}

static void testLatencyAndSilence()
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        std::vector<double> x(4096, 0.0);
        x[1000] = 0.05;
        const auto y = run(x, 0, 100, 0, rate);
        int at = 0;
        for (int i = 0; i < 4096; ++i)
            at = std::abs(y[(size_t) i]) > std::abs(y[(size_t) at]) ? i : at;
        check(at - 1000 >= arsonist::latency && at - 1000 <= arsonist::latency + 1, "an impulse comes out " + juce::String(at - 1000) + " samples late at " + juce::String(rate));
    }
    // silence in, silence out, at once and for good; then a burst, then silence again: the tail dies to exact zero
    arsonist::Engine e(48000);
    e.p[0] = 100;
    std::vector<double> x(48000 * 3, 0.0);
    for (int i = 4800; i < 9600; ++i)
        x[(size_t) i] = 0.5 * std::sin(twoPi * 110 * i / 48000);
    double* io[1] { x.data() };
    e.process<double>(io, io, 1, (int) x.size());
    bool quietStart = true, finite = true;
    for (int i = 0; i < 4800; ++i)
        quietStart = quietStart && x[(size_t) i] == 0;
    double tail = 0;
    for (size_t i = 0; i < x.size(); ++i)
        finite = finite && std::isfinite(x[i]), tail = i > x.size() - 4800 ? std::max(tail, std::abs(x[i])) : tail;
    check(quietStart, "silence in gives exact silence out at full drive");
    check(finite && tail < 1e-6, "the tail after a burst falls away (" + juce::String(dB(tail), 1) + " dBFS a second and a half later)");
    // rubbish in: NaN, infinities, huge values
    arsonist::Engine g(48000);
    std::vector<float> bad(2048);
    for (size_t i = 0; i < bad.size(); ++i)
        bad[i] = i % 97 == 3 ? std::numeric_limits<float>::quiet_NaN() : i % 89 == 5 ? std::numeric_limits<float>::infinity() : i % 83 == 7 ? -1e30f : (float) std::sin(0.05 * (double) i);
    float* bp[1] { bad.data() };
    g.process<float>(bp, bp, 1, (int) bad.size());
    std::vector<float> then(4096, 0.1f);
    float* tp[1] { then.data() };
    g.process<float>(tp, tp, 1, (int) then.size());
    bool ok = true;
    for (float v : bad)
        ok = ok && std::isfinite(v) && std::abs(v) < 300;
    for (float v : then)
        ok = ok && std::isfinite(v) && std::abs(v) < 300;
    check(ok, "NaN, infinity and 1e30 in the input leave a finite, bounded output");
    // every sample rate a host may ask for
    for (double rate : { 8000.0, 22050.0, 88200.0, 192000.0, 384000.0 })
    {
        const auto noise = pink((int) rate * 2, 0.1, 13);
        const auto heard = run(noise, 100, 100, 0, rate);
        bool fine = true;
        for (double v : heard)
            fine = fine && std::isfinite(v) && std::abs(v) < 2;
        const double change = dB(rms(heard, (int) rate)) - dB(rms(noise, (int) rate));
        check(fine && std::abs(change) < 3, "at " + juce::String(rate) + " Hz the output is sane (level changes by " + juce::String(change, 2) + " dB)");
    }
}

// A 5 kHz sine at full drive and 44.1 kHz: everything that is not a harmonic of 5 kHz is aliasing.
static void testAliasing()
{
    const int n = 1 << 13, lead = 44100;
    std::vector<double> x((size_t) (lead + n));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = 0.5 * std::sin(twoPi * 5000 * (double) i / 44100);
    const auto y = run(x, 100, 50, 0, 44100);
    std::vector<double> w((size_t) n);
    for (int i = 0; i < n; ++i)
        w[(size_t) i] = y[(size_t) (lead + i)] * (0.35875 - 0.48829 * std::cos(twoPi * i / n) + 0.14128 * std::cos(2 * twoPi * i / n) - 0.01168 * std::cos(3 * twoPi * i / n));
    double fundamental = 0, third = 0, alias = 0, aliasAt = 0;
    for (int k = 8; k < n / 2; ++k)
    {
        double re = 0, im = 0;
        const double step = twoPi * k / n, c = std::cos(step), s = std::sin(step);
        double cr = 1, ci = 0;
        for (int i = 0; i < n; ++i)
        {
            re += w[(size_t) i] * cr, im -= w[(size_t) i] * ci;
            const double t = cr * c - ci * s;
            ci = cr * s + ci * c, cr = t;
        }
        const double m = std::hypot(re, im), f = k * 44100.0 / n, nearest = std::round(f / 5000) * 5000;
        if (std::abs(f - nearest) < 12 * 44100.0 / n && nearest >= 5000) // a harmonic's own lobe
        {
            if (nearest == 5000)
                fundamental = std::max(fundamental, m);
            else if (nearest == 15000)
                third = std::max(third, m);
        }
        else if (m > alias)
            alias = m, aliasAt = f;
    }
    std::cout << "aliasing: third harmonic " << dB(third / fundamental) << " dBc, worst alias " << dB(alias / fundamental) << " dBc at " << aliasAt << " Hz" << std::endl;
    check(dB(alias / fundamental) < -60, "5 kHz at full drive, 44.1 kHz: aliases stay 60 dB under the fundamental");
    check(dB(third / fundamental) > -40 && dB(alias / third) < -35, "and well under the harmonics");
}

// No zipper: a slow sine while every parameter jumps end to end; the output never steps by more than the sine's own
// slope allows a clipped wave to.
static void testSmoothing()
{
    arsonist::Engine e(48000);
    std::vector<double> x(48000);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = 0.3 * std::sin(twoPi * 50 * (double) i / 48000);
    double worst = 0, last = 0;
    for (int at = 0; at < 48000; at += 480)
    {
        const bool flip = (at / 480) % 20 >= 10;
        e.p[0] = flip ? 100 : 0, e.p[1] = flip ? 100 : 0, e.p[2] = flip ? 12 : -24;
        double* io[1] { x.data() + at };
        e.process<double>(io, io, 1, 480);
        for (int i = 0; i < 480; ++i)
            worst = at > 4800 ? std::max(worst, std::abs(x[(size_t) (at + i)] - last)) : worst, last = x[(size_t) (at + i)];
    }
    std::cout << "smoothing: largest sample-to-sample step " << worst << std::endl;
    check(worst < 0.12, "parameters jumping end to end never step the output");
}

static void testFeed()
{
    arsonist::Engine e(48000);
    std::vector<double> x(48000, 0.0);
    double* io[1] { x.data() };
    e.process<double>(io, io, 1, 24000);
    check(e.feed.env < 1e-9 && e.feed.hit == 0 && e.feed.energy < 1e-9, "silence: the feed rests at zero");
    for (auto& v : x)
        v = 0;
    for (int i = 0; i < 2400; ++i)
        x[(size_t) i] = 0.5 * std::sin(twoPi * 80 * i / 48000) * std::exp(-i / 600.0);
    e.process<double>(io, io, 1, 480);
    check(e.feed.hit > 0.9 && e.feed.env > 0.05 && e.feed.energy > 0.9, "a kick: hit " + juce::String(e.feed.hit) + ", env " + juce::String(e.feed.env));
    double* later[1] { x.data() + 480 };
    e.process<double>(later, later, 1, 47520);
    check(e.feed.hit < 0.01 && e.feed.energy < 0.05, "and it falls away: hit " + juce::String(e.feed.hit) + ", energy " + juce::String(e.feed.energy));
    // steady sound: level without hits
    const auto p = pink(96000, 0.1, 9);
    auto q = p;
    arsonist::Engine s(48000);
    double* sp[1] { q.data() };
    s.process<double>(sp, sp, 1, 48000);
    double most = 0;
    for (int at = 48000; at < 96000; at += 480)
    {
        double* np[1] { q.data() + at };
        s.process<double>(np, np, 1, 480);
        most = std::max(most, s.feed.hit);
    }
    check(std::abs(dB(s.feed.env) + 20) < 2 && most < 0.5, "steady noise at -20 dBFS: env " + juce::String(dB(s.feed.env), 1) + " dB, no hits (" + juce::String(most) + ")");
}

// ---------------------------------------------------------------------------------------------------------------------
static float value(ArsonistProcessor& p, const char* id) { return p.apvts.getRawParameterValue(id)->load(); }
static void set(ArsonistProcessor& p, const char* id, float v)
{
    auto* q = p.apvts.getParameter(id);
    q->setValueNotifyingHost(q->convertTo0to1(v));
}

static void testProcessor()
{
    ArsonistProcessor p;
    check(p.getLatencySamples() == arsonist::latency, "the processor reports the engine's latency");
    check(p.getNumPrograms() == arsonist::numPresets && p.getProgramName(0) == "lamplight" && p.presetName() == "lamplight", "programs are the presets");
    for (int k = 0; k < arsonist::numParams; ++k)
        check(value(p, arsonist::ids[k]) == arsonist::presets[0].v[k], juce::String("the default ") + arsonist::ids[k] + " is the first preset's");
    check(p.apvts.getParameter("drive")->getText(0.5f, 16) == "50%" && p.apvts.getParameter("output")->getText(1.0f, 16) == "+12.0 dB", "parameter texts");
    std::set<int> seen;
    for (const auto& g : arsonist::presetGroups())
        for (int i : g.presets)
            check(seen.insert(i).second && juce::isPositiveAndBelow(i, arsonist::numPresets), "each preset is in one group");
    check((int) seen.size() == arsonist::numPresets, "every preset is in a group");
    for (const auto& q : arsonist::presets)
        check(q.v[0] >= 0 && q.v[0] <= 100 && q.v[1] >= 0 && q.v[1] <= 100 && q.v[2] >= -24 && q.v[2] <= 12 && juce::String(q.name) == juce::String(q.name).toLowerCase(), juce::String("preset ") + q.name);

    // presets, A/B, state
    p.setCurrentProgram(7);
    check(value(p, "drive") == 90 && value(p, "tone") == 38 && p.getCurrentProgram() == 7 && p.presetName() == "backdraft", "a program loads its preset");
    p.stepPreset(1), p.stepPreset(1);
    check(p.getCurrentProgram() == 0, "the arrows wrap");
    p.stepPreset(-1);
    check(p.getCurrentProgram() == arsonist::numPresets - 1 && value(p, "drive") == 100, "both ways");
    set(p, "tone", 12.3f), set(p, "output", -3.5f);
    p.selectAb(1);
    check(p.abSlot() == 1 && value(p, "tone") == 12.3f, "B starts as a copy of A");
    p.setCurrentProgram(3);
    p.selectAb(0);
    check(p.abSlot() == 0 && value(p, "drive") == 100 && value(p, "tone") == 12.3f && value(p, "output") == -3.5f && p.getCurrentProgram() == 8, "A comes back as it was left");
    p.editorWidth = 900;
    juce::MemoryBlock saved;
    p.getStateInformation(saved);
    ArsonistProcessor q;
    q.setStateInformation(saved.getData(), (int) saved.getSize());
    check(value(q, "drive") == 100 && value(q, "tone") == 12.3f && value(q, "output") == -3.5f && q.getCurrentProgram() == 8 && q.abSlot() == 0 && q.editorWidth == 900, "a saved state restores");
    q.selectAb(1);
    check(value(q, "drive") == 48 && value(q, "tone") == 52 && q.getCurrentProgram() == 3, "with its other slot");
    juce::MemoryBlock again;
    q.selectAb(0), q.getStateInformation(again);
    check(again == saved, "and saves back to the same bytes");
    // rubbish changes nothing
    const auto before = value(q, "tone");
    q.setStateInformation(nullptr, 0), q.setStateInformation("garbage!", 8), q.setStateInformation(saved.getData(), (int) saved.getSize() / 2);
    juce::MemoryBlock other;
    juce::AudioProcessor::copyXmlToBinary(juce::XmlElement("OTHER"), other);
    q.setStateInformation(other.getData(), (int) other.getSize());
    check(value(q, "tone") == before && q.getCurrentProgram() == 8, "malformed or foreign state is ignored");
    // out-of-range and missing values
    juce::XmlElement odd("ARSONIST");
    auto* e = odd.createNewChildElement("PARAM");
    e->setAttribute("id", "drive"), e->setAttribute("value", "1e9");
    odd.setAttribute("preset", 99), odd.setAttribute("ab", "x"), odd.setAttribute("slotA", "1;0.5,2"), odd.setAttribute("editorWidth", -5);
    juce::AudioProcessor::copyXmlToBinary(odd, other);
    q.setStateInformation(other.getData(), (int) other.getSize());
    check(value(q, "drive") == 100 && value(q, "tone") == 50 && value(q, "output") == 0 && q.getCurrentProgram() == arsonist::numPresets - 1 && q.abSlot() == 0 && q.editorWidth == 0, "odd values clamp, missing ones are the defaults");

    // audio: mono and stereo, odd block sizes, the same as the engine alone
    for (int channels : { 1, 2 })
    {
        ArsonistProcessor a;
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add(channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo()), l.outputBuses.add(l.inputBuses[0]);
        check(a.setBusesLayout(l), "layout with " + juce::String(channels) + " channels");
        a.setCurrentProgram(4);
        a.prepareToPlay(48000, 512);
        const auto in = pink(4800, 0.2, 11);
        arsonist::Engine ref(48000);
        std::copy(arsonist::presets[4].v, arsonist::presets[4].v + 3, ref.p);
        std::vector<float> want(in.begin(), in.end()), want2 = want;
        float* wp[2] { want.data(), want2.data() };
        ref.process<float>(wp, wp, channels, 4800);
        juce::MidiBuffer midi;
        bool same = true;
        for (int at = 0, k = 0; at < 4800; ++k)
        {
            const int n = std::min(4800 - at, 1 + (k * 37) % 300);
            juce::AudioBuffer<float> b(channels, n);
            for (int c = 0; c < channels; ++c)
                for (int i = 0; i < n; ++i)
                    b.setSample(c, i, (float) in[(size_t) (at + i)]);
            a.processBlock(b, midi);
            for (int c = 0; c < channels; ++c)
                for (int i = 0; i < n; ++i)
                    same = same && b.getSample(c, i) == want[(size_t) (at + i)];
            at += n;
        }
        check(same, "the processor is the engine, whatever the block size (" + juce::String(channels) + " ch)");
        check(a.feed.env.load() > 0.05f && a.feed.peak.exchange(0) > 0.05f && a.feed.energy.load() > 0, "and it feeds the picture");
        // a hit early in one long block still shows after it
        a.prepareToPlay(48000, 8192);
        juce::AudioBuffer<float> big(channels, 8192);
        big.clear();
        a.processBlock(big, midi);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < 2400; ++i)
                big.setSample(c, i, 0.5f * (float) (std::sin(twoPi * 80 * i / 48000) * std::exp(-i / 600.0)));
        a.processBlock(big, midi);
        check(a.feed.hit.load() > 0.9f, "a hit at the start of an 8192-sample block is still fed after it (" + juce::String(a.feed.hit.load()) + ")");
        // bypassed: the input, late by the latency
        a.prepareToPlay(48000, 512);
        juce::AudioBuffer<float> b(channels, 300);
        bool late = true;
        for (int block = 0; block < 3; ++block)
        {
            for (int c = 0; c < channels; ++c)
                for (int i = 0; i < 300; ++i)
                    b.setSample(c, i, (float) (block * 300 + i + 1));
            if (block == 1)
                a.processBlock(b, midi); // a played block in between keeps the line fed
            else
                a.processBlockBypassed(b, midi);
            for (int i = 0; i < 300 && block != 1; ++i)
                late = late && b.getSample(channels - 1, i) == (float) std::max(0, block * 300 + i + 1 - arsonist::latency);
        }
        check(late, "bypassed, the input comes out " + juce::String(arsonist::latency) + " samples late");
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The editor: the cabin on top, one row of controls under it.
static juce::Component* find(juce::Component& c, const juce::String& id) // by component ID, depth first
{
    if (c.getComponentID() == id)
        return &c;
    for (auto* child : c.getChildren())
        if (auto* found = find(*child, id))
            return found;
    return nullptr;
}
static juce::Image frames(juce::AudioProcessorEditor& e)
{
    for (int k = 0; k < 3; ++k)
        dynamic_cast<juce::Timer&>(e).timerCallback();
    return e.createComponentSnapshot(e.getLocalBounds(), true, 1.0f);
}
static double difference(const juce::Image& a, const juce::Image& b, juce::Rectangle<int> r) // mean absolute difference per channel
{
    double sum = 0;
    for (int y = r.getY(); y < r.getBottom(); ++y)
        for (int x = r.getX(); x < r.getRight(); ++x)
        {
            const auto p = a.getPixelAt(x, y), q = b.getPixelAt(x, y);
            sum += std::abs(p.getRed() - q.getRed()) + std::abs(p.getGreen() - q.getGreen()) + std::abs(p.getBlue() - q.getBlue());
        }
    return sum / (3.0 * r.getWidth() * r.getHeight());
}
static int lit(const juce::Image& a, juce::Rectangle<int> r) // pixels that are not the page
{
    int n = 0;
    for (int y = r.getY(); y < r.getBottom(); ++y)
        for (int x = r.getX(); x < r.getRight(); ++x)
            n += a.getPixelAt(x, y) != juce::Colour(0xff0d0d0d) ? 1 : 0;
    return n;
}

static void testEditor()
{
    using arsonist::cabinHeight;
    using arsonist::editorHeight;
    using arsonist::editorWidth;
    const juce::Colour page(0xff0d0d0d), primary(0xffececec);
    ArsonistProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
    check(e != nullptr && e->getWidth() == editorWidth && e->getHeight() == editorHeight, "the editor opens at 1120 x 854");
    if (e == nullptr)
        return;
    e->setVisible(true);
    auto& timer = dynamic_cast<juce::Timer&>(*e);
    arsonist::Picture still;
    arsonist::holdPicture(*e, &still);
    auto shot = frames(*e);
    check(shot.isValid() && shot.getPixelAt(4, editorHeight - 4) == page && shot.getPixelAt(editorWidth - 4, cabinHeight + 2) == page, "the row stands on the page");
    check(lit(shot, { 0, 0, editorWidth, cabinHeight }) > 100000, "the cabin fills the top");

    // ---- the layout: every control is there at once, inside the window, under the cabin, none over another
    const juce::StringArray all { "prev", "preset", "next", "A", "B", "drive", "tone", "output" };
    auto* layer = find(*e, "drive")->getParentComponent();
    for (int i = 0; i < all.size(); ++i)
    {
        auto* c = find(*e, all[i]);
        check(c != nullptr && c->isVisible() && c->getParentComponent() == layer && layer->getLocalBounds().contains(c->getBounds()) && c->getY() >= cabinHeight, all[i] + " is in the row under the cabin");
        for (int j = i + 1; j < all.size(); ++j)
            check(!c->getBounds().intersects(find(*e, all[j])->getBounds()), all[i] + " and " + all[j] + " do not overlap");
    }
    check(layer->getNumChildComponents() == all.size() + 1 && layer->getBounds() == juce::Rectangle<int>(0, 0, editorWidth, editorHeight), "and nothing else is (but the closed list)");
    auto* menu = find(*e, "presetMenu");
    check(menu != nullptr && !menu->isVisible(), "the preset list starts closed");
    // the stepper: `<` and `>` a fixed distance apart, the slot between them wider than the longest name and a cell either side
    const auto prev = find(*e, "prev")->getBounds(), name = find(*e, "preset")->getBounds(), next = find(*e, "next")->getBounds();
    int longest = 0;
    for (const auto& preset : arsonist::presets)
        longest = std::max(longest, juce::String(preset.name).length());
    check(prev.getRight() == name.getX() && name.getRight() == next.getX() && prev.getY() == name.getY() && next.getY() == name.getY() && name.getWidth() >= 8 * (longest + 2),
          "the arrows stand either side of a slot wider than the longest name (" + juce::String(longest) + " cells)");
    check(dynamic_cast<juce::Button*>(find(*e, "prev"))->getTitle() == "previous preset" && dynamic_cast<juce::Button*>(find(*e, "next"))->getTitle() == "next preset", "the arrows are named");
    // every name: the arrows are drawn exactly as before, the name stays inside its slot, the controls do not move
    const auto arrowCells = [&](const juce::Image& s) { return std::pair { s.getClippedImage(prev).createCopy(), s.getClippedImage(next).createCopy() }; };
    p.setCurrentProgram(0);
    const auto first = arrowCells(frames(*e));
    check(lit(first.first, first.first.getBounds()) > 10 && lit(first.second, first.second.getBounds()) > 10, "the arrows are drawn");
    for (int i = 0; i < arsonist::numPresets; ++i)
    {
        p.setCurrentProgram(i);
        const auto s = frames(*e);
        const auto now = arrowCells(s);
        const auto whole = [](const juce::Image& im) { return im.getBounds(); };
        check(difference(first.first, now.first, whole(now.first)) == 0 && difference(first.second, now.second, whole(now.second)) == 0, juce::String("the arrows are untouched by \"") + arsonist::presets[i].name + "\"");
        check(lit(s, name) > 20 && lit(s, name.withWidth(8)) == 0 && lit(s, name.withLeft(name.getRight() - 8)) == 0, "and the name is inside its slot");
        check(find(*e, "prev")->getBounds() == prev && find(*e, "next")->getBounds() == next && find(*e, "preset")->getBounds() == name, "and nothing moves");
    }
    // the arrows step and wrap; the wheel and the arrow keys step too
    p.setCurrentProgram(0);
    dynamic_cast<juce::Button*>(find(*e, "prev"))->onClick();
    check(p.preset == arsonist::numPresets - 1, "< wraps to the last preset");
    dynamic_cast<juce::Button*>(find(*e, "next"))->onClick(), dynamic_cast<juce::Button*>(find(*e, "next"))->onClick();
    check(p.preset == 1, "> steps on");
    check(find(*e, "next")->keyPressed(juce::KeyPress(juce::KeyPress::leftKey)) && p.preset == 0, "the arrow keys step");

    // ---- the dials: crumb's (a rotary drag, 250 design pixels a turn, double-click = default, the value typed in its row)
    for (int i = 0; i < arsonist::numParams; ++i)
    {
        const juce::String id = arsonist::ids[i];
        auto* slider = dynamic_cast<juce::Slider*>(find(*e, id));
        auto* param = p.apvts.getParameter(id);
        check(slider != nullptr && slider->getSliderStyle() == juce::Slider::RotaryVerticalDrag && slider->getTextBoxPosition() == juce::Slider::TextBoxBelow, id + " is a dial, no fader");
        juce::Label* box = nullptr;
        for (auto* child : slider->getChildren())
            box = box != nullptr ? box : dynamic_cast<juce::Label*>(child);
        check(box != nullptr && slider->getWidth() == 80 && slider->getHeight() == 96, id + " has its value row");
        param->setValueNotifyingHost(0.3f);
        timer.timerCallback();
        check(std::abs(slider->getValue() - 0.3) < 0.002, id + " follows its parameter");
        const double before = slider->getValue();
        const juce::Point<float> from { 40, 40 }, to { 40, -10 }; // 50 pixels up = 0.2 of the range
        const auto time = juce::Time::getCurrentTime();
        const auto event = [&](juce::Point<float> pos, int clicks = 1) {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, slider, slider, time, from, time, clicks, pos != from);
        };
        slider->mouseDown(event(from)), slider->mouseDrag(event(to)), slider->mouseUp(event(to));
        check(std::abs(slider->getValue() - before - 0.2) < 0.01 && std::abs(param->getValue() - 0.5f) < 0.011f, id + " turns by a fifth for 50 pixels up");
        slider->mouseDoubleClick(event(from, 2));
        check(param->getValue() == param->getDefaultValue(), id + " returns to its default on a double-click");
        const auto typed = param->getText(0.7f, 0);
        box->showEditor();
        check(box->isBeingEdited(), id + "'s value can be typed");
        if (auto* editor = box->getCurrentTextEditor())
            editor->setText(typed);
        box->hideEditor(false);
        check(param->getCurrentValueAsText() == typed, id + " takes the typed value (" + typed + ")");
        // its ring is drawn in the accent up to the value, its name over it and its value under it
        param->setValueNotifyingHost(1.0f);
        const auto full = frames(*e);
        param->setValueNotifyingHost(0.0f);
        const auto empty = frames(*e);
        const auto ring = slider->getBounds().reduced(8, 16);
        const auto reds = [&](const juce::Image& s) {
            int n = 0;
            for (int y = ring.getY(); y < ring.getBottom(); ++y)
                for (int x = ring.getX(); x < ring.getRight(); ++x)
                    n += (s.getPixelAt(x, y).getRed() > 120 && s.getPixelAt(x, y).getGreen() < 90) ? 1 : 0; // the accent, antialiased onto the page
            return n;
        };
        check(reds(full) > 4 * reds(empty) && reds(full) > 60, id + "'s ring fills with the accent");
        check(lit(full, slider->getBounds().withHeight(16)) > 20 && lit(full, slider->getBounds().withTop(slider->getBottom() - 16)) > 20, id + " shows its name and its value");
        param->setValueNotifyingHost(param->getDefaultValue());
    }

    // ---- A / B
    p.setCurrentProgram(0);
    const auto slotA = find(*e, "A")->getBounds(), slotB = find(*e, "B")->getBounds();
    check(frames(*e).getPixelAt(slotA.getX(), slotA.getY()) == primary, "A is lit");
    dynamic_cast<juce::Button*>(find(*e, "B"))->onClick();
    p.setCurrentProgram(8);
    shot = frames(*e);
    check(p.abSlot() == 1 && shot.getPixelAt(slotB.getX(), slotB.getY()) == primary && shot.getPixelAt(slotA.getX(), slotA.getY()) == page, "B takes over");
    dynamic_cast<juce::Button*>(find(*e, "A"))->onClick();
    check(p.abSlot() == 0 && p.preset == 0 && frames(*e).getPixelAt(slotA.getX(), slotA.getY()) == primary, "and A comes back with its own sound");

    // ---- the preset list: every preset once, in its groups, over the cabin
    std::set<int> listed;
    int total = 0;
    for (const auto& g : arsonist::presetGroups())
        for (int i : g.presets)
            listed.insert(i), ++total;
    check(total == arsonist::numPresets && (int) listed.size() == arsonist::numPresets, "every preset is in one group");
    const auto open = [&] { dynamic_cast<juce::Button*>(find(*e, "preset"))->onClick(); };
    const auto items = [&] {
        std::map<int, juce::Component*> m;
        for (auto* c : menu->getChildren())
            m.emplace(c->getComponentID().substring(6).getIntValue(), c);
        return m;
    };
    open();
    check(menu->isVisible() && menu->getBounds() == layer->getLocalBounds(), "the name opens the list");
    auto rows = items();
    check((int) rows.size() == arsonist::numPresets && menu->getNumChildComponents() == arsonist::numPresets, "the list has all nine presets");
    const auto box = dynamic_cast<PresetMenu*>(menu)->boxBounds();
    check(layer->getLocalBounds().contains(box) && box.getBottom() <= name.getY() && box.getX() == prev.getX() + 8 && !box.intersects(prev) && !box.intersects(next) && !box.intersects(name),
          "its box stands over the cabin, clear of the arrows and the name");
    for (auto& [id, c] : rows)
    {
        check(c->isVisible() && box.contains(c->getBounds()) && dynamic_cast<juce::Button*>(c)->getName() == p.getProgramName(id), "preset " + juce::String(id) + " is listed by name, inside the box");
        for (auto& [other, d] : rows)
            check(other == id || !c->getBounds().intersects(d->getBounds()), "rows " + juce::String(id) + " and " + juce::String(other) + " are apart");
    }
    // the groups stand side by side: a group's presets share a column, in order, under one head
    {
        int column = 0;
        for (const auto& g : arsonist::presetGroups())
        {
            for (size_t k = 0; k < g.presets.size(); ++k)
                check(rows[g.presets[k]]->getX() == rows[g.presets[0]]->getX() && rows[g.presets[k]]->getY() == rows[g.presets[0]]->getY() + 16 * (int) k, juce::String(g.name) + " lists its presets in a column");
            check(rows[g.presets[0]]->getX() > column, juce::String(g.name) + " has its own column");
            column = rows[g.presets[0]]->getX();
        }
        const auto listShot = frames(*e);
        for (const auto& g : arsonist::presetGroups())
        {
            const auto headCells = rows[g.presets[0]]->getBounds().translated(0, -16);
            check(lit(listShot, headCells) > 20, juce::String(g.name) + "'s name heads its column");
        }
    }
    for (int i = 0; i < arsonist::numPresets; ++i) // each one loads, and the list closes; open, the current one is inverted
    {
        if (!menu->isVisible())
            open();
        dynamic_cast<juce::Button*>(items()[i])->onClick();
        check(!menu->isVisible() && p.getCurrentProgram() == i && p.preset == i, juce::String("choosing \"") + arsonist::presets[i].name + "\" loads it and closes the list");
        open();
        const auto mine = menu->createComponentSnapshot(items()[i]->getBounds()), other = menu->createComponentSnapshot(items()[(i + 1) % arsonist::numPresets]->getBounds());
        check(mine.getPixelAt(1, 1) == juce::Colour(0xffefe6d2) && other.getPixelAt(1, 1) == page, "and it is the one marked");
        menu->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        check(!menu->isVisible() && p.preset == i, "esc closes the list");
    }
    open(), open();
    check(!menu->isVisible(), "the name again closes it");
    const auto mouse = [&](juce::Point<float> at) {
        const auto now = juce::Time::getCurrentTime();
        menu->mouseDown({ juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, menu, menu, now, at, now, 1, false });
    };
    open(), mouse(box.getCentre().toFloat().withY((float) box.getY() + 4));
    check(menu->isVisible(), "a click inside the box, off the rows, leaves it open");
    mouse({ 900, 300 });
    check(!menu->isVisible(), "a click outside closes it");
    p.setCurrentProgram(0), open();
    check(menu->keyPressed(juce::KeyPress(juce::KeyPress::downKey)) && menu->keyPressed(juce::KeyPress(juce::KeyPress::returnKey)) && p.preset == 1 && !menu->isVisible(), "down and return load the next one");
    open(), menu->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)), menu->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    check(p.preset == 4, "right goes to the next group");

    // ---- the picture: it answers to drive, tone, output, the input's level and its hits, and to nothing else
    const juce::Rectangle<int> cabin { 0, 0, editorWidth, cabinHeight }, row { 0, cabinHeight, editorWidth, editorHeight - cabinHeight };
    const auto picture = [&](arsonist::Picture at) {
        arsonist::holdPicture(*e, &at);
        return frames(*e);
    };
    const arsonist::Picture base { 0.5, 0.5, 0, 0.3, 0, 2.0 };
    const auto a = picture(base), again = picture(base);
    check(difference(a, again, cabin) == 0, "a held picture is still");
    const auto moved = [&](const char* what, arsonist::Picture at, double least) {
        const double d = difference(a, picture(at), cabin);
        check(d > least, juce::String("the cabin answers to ") + what + " (" + juce::String(d, 2) + ")");
    };
    moved("drive (down)", { 0.0, 0.5, 0, 0.3, 0, 2.0 }, 1.0);
    moved("drive (up)", { 1.0, 0.5, 0, 0.3, 0, 2.0 }, 1.0);
    moved("tone (dark)", { 0.5, 0.0, 0, 0.3, 0, 2.0 }, 0.1);
    moved("tone (bright)", { 0.5, 1.0, 0, 0.3, 0, 2.0 }, 0.1);
    moved("output (down)", { 0.5, 0.5, -24, 0.3, 0, 2.0 }, 1.0);
    moved("output (up)", { 0.5, 0.5, 12, 0.3, 0, 2.0 }, 1.0);
    moved("the input's level", { 0.5, 0.5, 0, 1.0, 0, 2.0 }, 0.05);
    moved("a hit", { 0.5, 0.5, 0, 0.3, 1.0, 2.0 }, 0.05);
    moved("time", { 0.5, 0.5, 0, 0.3, 0, 2.5 }, 0.05);
    check(difference(a, picture({ 1.0, 0.0, 12, 1.0, 1.0, 7.0 }), row) == 0, "and the row does not");
    // let go, it runs from the parameters and the feed: full drive reaches the roof, and audio keeps it moving
    arsonist::holdPicture(*e, nullptr);
    p.setCurrentProgram(1); // embers: drive 14
    for (int k = 0; k < 40; ++k)
        juce::Thread::sleep(12), timer.timerCallback();
    const auto low = frames(*e);
    p.setCurrentProgram(8); // engulfed
    for (int k = 0; k < 40; ++k)
        juce::Thread::sleep(12), timer.timerCallback();
    const auto high = frames(*e);
    const auto fire = [&](const juce::Image& s) { // pixels that are flame: bright and warm
        int n = 0;
        for (int y = 0; y < cabinHeight; ++y)
            for (int x = 0; x < editorWidth; ++x)
                if (const auto c = s.getPixelAt(x, y); c.getRed() > 150 && c.getRed() > 1.4f * c.getBlue())
                    ++n;
        return n;
    };
    check(fire(high) > 5 * fire(low) && fire(high) > 10000, "running free, the drive parameter sets the cabin alight (" + juce::String(fire(low)) + " -> " + juce::String(fire(high)) + " flame pixels)");
    p.prepareToPlay(48000, 512);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    uint32_t seed = 7;
    const auto blocks = p.blocks.load();
    for (int k = 0; k < 20; ++k)
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                buffer.setSample(c, i, 0.25f * ((float) ((seed = seed * 1664525u + 1013904223u) >> 8) / 8388608.0f - 1.0f));
        p.processBlock(buffer, midi);
    }
    check(p.blocks.load() == blocks + 20 && p.feed.energy.load() > 0.5f, "the processor counts its blocks and reports the input");
    check(frames(*e).isValid(), "and the editor draws from them");

    // ---- sizes: half and double, the same picture and layout; the width is remembered
    e->setSize(editorWidth / 2, editorHeight / 2);
    check(frames(*e).getWidth() == editorWidth / 2 && p.editorWidth == editorWidth / 2, "the editor halves");
    check(find(*e, "drive")->getBounds().getWidth() == 80 && std::abs(layer->getTransform().mat00 - 0.5f) < 1e-6f, "its controls scale with it");
    e->setSize(editorWidth * 2, editorHeight * 2);
    shot = frames(*e);
    check(shot.getWidth() == editorWidth * 2 && shot.getPixelAt(8, 2 * editorHeight - 8) == page && lit(shot, { 0, 0, 2 * editorWidth, 2 * cabinHeight }) > 400000, "and doubles");
    e.reset();
    std::unique_ptr<juce::AudioProcessorEditor> second(p.createEditor());
    check(second->getWidth() == editorWidth * 2 && second->getHeight() == editorHeight * 2, "a new editor opens at the remembered size");
}

// The editor as a PNG with its picture held at one state: ArsonistTests --shot out.png drive tone output [env hit seconds [width [menu]]]
static int shotFile(const juce::StringArray& a)
{
    ArsonistProcessor p;
    const float values[3] { a[2].getFloatValue(), a[3].getFloatValue(), a[4].getFloatValue() };
    for (int i = 0; i < arsonist::numParams; ++i)
    {
        auto* param = p.apvts.getParameter(arsonist::ids[i]);
        param->setValueNotifyingHost(param->convertTo0to1(values[i]));
    }
    if (a.size() > 8)
        p.editorWidth = a[8].getIntValue();
    std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
    e->setVisible(true);
    arsonist::Picture at { values[0] / 100.0, values[1] / 100.0, values[2], a.size() > 5 ? a[5].getDoubleValue() : 0.0, a.size() > 6 ? a[6].getDoubleValue() : 0.0, a.size() > 7 ? a[7].getDoubleValue() : 0.0 };
    arsonist::holdPicture(*e, &at);
    if (a.size() > 9 && a[9] == "menu")
        dynamic_cast<juce::Button*>(find(*e, "preset"))->onClick();
    const auto shot = frames(*e);
    juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(a[1]);
    out.deleteFile();
    juce::FileOutputStream stream(out);
    return stream.openedOk() && juce::PNGImageFormat().writeImageToStream(shot, stream) ? 0 : 1;
}

static int renderFile(const juce::StringArray& a)
{
    juce::MemoryBlock in;
    if (!juce::File::getCurrentWorkingDirectory().getChildFile(a[1]).loadFileAsData(in))
        return 1;
    const int n = (int) (in.getSize() / 8);
    std::vector<float> l((size_t) n), r((size_t) n);
    const auto* f = static_cast<const float*>(in.getData());
    for (int i = 0; i < n; ++i)
        l[(size_t) i] = f[2 * i], r[(size_t) i] = f[2 * i + 1];
    arsonist::Engine e(a.size() > 6 ? a[6].getDoubleValue() : 48000.0);
    e.p[0] = a[3].getDoubleValue(), e.p[1] = a[4].getDoubleValue(), e.p[2] = a[5].getDoubleValue();
    for (int at = 0; at < n; at += 128)
    {
        float* io[2] { l.data() + at, r.data() + at };
        e.process<float>(io, io, 2, std::min(128, n - at));
    }
    std::vector<float> out((size_t) n * 2);
    for (int i = 0; i < n; ++i)
        out[(size_t) (2 * i)] = l[(size_t) i], out[(size_t) (2 * i + 1)] = r[(size_t) i];
    return juce::File::getCurrentWorkingDirectory().getChildFile(a[2]).replaceWithData(out.data(), out.size() * 4) ? 0 : 1;
}

int main(int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const juce::StringArray args(argv + 1, argc - 1);
    if (args.size() == 1 && args[0] == "--write-vectors")
        return writeVectors();
    if (args.size() >= 6 && args[0] == "--render")
        return renderFile(args);
    if (args.size() >= 5 && args[0] == "--shot")
        return shotFile(args);
    testVectors();
    testBlocks();
    testLoudness();
    testLatencyAndSilence();
    testAliasing();
    testSmoothing();
    testFeed();
    testProcessor();
    testEditor();
    std::cout << (failures == 0 ? "All " : "FAILED: ") << (failures == 0 ? checks : failures) << (failures == 0 ? " checks passed" : " checks failed") << std::endl;
    return failures == 0 ? 0 : 1;
}

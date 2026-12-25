// ArsonistTests: the engine on its own, then the real processor and editor without a host. Exit code 1 on failure.
//   ArsonistTests --write-vectors            rewrite Tests/vectors.json from this build's engine (then copy it to the
//                                             site's tools/arsonist/vectors.json: its engine is held to the same file)
//   ArsonistTests --render in.f32 out.f32 drive tone output [rate]   stereo interleaved float32, 128-sample blocks
//   ArsonistTests --shot out.png drive tone output [env hit seconds [width [menu|- [feedback fuel mix [swell]]]]]
//                                             the editor as a PNG, its picture held at that state (the parity shots
//                                             against the site); swell absent or negative: the column's own swell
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
    t.imbue(std::locale::classic()), t.precision(12);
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
            check(std::abs((double) stored["feed"][i] - r.feed[i]) <= 1e-8, "vector " + juce::String(k) + " feed " + juce::String(i));
    }
    std::cout << "vectors: worst difference " << worst << std::endl;
    check(worst <= 1e-8, "the engine reproduces vectors.json within 1e-8");
}

// ---------------------------------------------------------------------------------------------------------------------
// 0.2.0: feedback, fuel, mix. Tests/vectors-v3/vectors-v3.json is written by the site's engine
// (site/tools/arsonist/vectors-v3.mjs, which also documents the input); this engine must give the same samples.
static std::vector<double> v3Input(double rate, double scale, int channel, int length)
{
    std::vector<double> x((size_t) length);
    uint32_t s = (uint32_t) (channel + 1);
    const double f = channel == 0 ? 220 : 330;
    for (int i = 0; i < length; ++i)
    {
        s = s * 1664525u + 1013904223u;
        const double noise = s / 4294967296.0 * 2 - 1;
        x[(size_t) i] = scale * (0.1 * noise + (i >= 2000 && i < 20000 ? 0.5 * std::sin(6.283185307179586 * f * i / rate) : 0.0));
    }
    return x;
}
struct RenderedV3
{
    std::vector<double> out[2];
    double feed[5];
};
static RenderedV3 renderV3(double rate, int channels, double scale, const double* from, const double* to, int length, int block)
{
    arsonist::Engine e(rate);
    RenderedV3 r;
    r.out[0] = v3Input(rate, scale, 0, length), r.out[1] = v3Input(rate, scale, 1, length);
    for (int at = 0; at < length; at += block)
    {
        const double* p = at < length / 2 ? from : to;
        std::copy(p, p + 6, e.p);
        double* io[2] { r.out[0].data() + at, r.out[1].data() + at };
        e.process<double>(io, io, channels, std::min(block, length - at));
    }
    r.feed[0] = e.feed.env, r.feed[1] = e.feed.energy, r.feed[2] = e.feed.hit, r.feed[3] = e.feed.peak, r.feed[4] = e.feed.swell;
    return r;
}
static void testVectorsV3()
{
    const auto json = juce::JSON::parse(juce::File(ARSONIST_TESTS_DIR).getChildFile("vectors-v3/vectors-v3.json"));
    const auto* list = json["cases"].getArray();
    const int length = (int) json["length"], stride = (int) json["stride"], block = (int) json["block"];
    const auto* names = json["ids"].getArray();
    check(list != nullptr && list->size() == 10 && length == 24000 && stride == 11 && block == 256, "vectors-v3.json is the site's (ten cases)");
    bool sameIds = names != nullptr && names->size() == 6;
    for (int k = 0; sameIds && k < 6; ++k)
        sameIds = names->getReference(k).toString() == arsonist::ids[k];
    check(sameIds, "the site's 0.2.0 parameter ids, in its order, are the plug-in's first six");
    if (list == nullptr || length <= 0 || stride <= 0 || block <= 0)
        return;
    double worst = 0, worstFeed = 0;
    bool swelled = false;
    for (int k = 0; k < list->size(); ++k)
    {
        const auto& c = list->getReference(k);
        double from[6], to[6];
        for (int i = 0; i < 6; ++i)
            from[i] = (double) c["from"][i], to[i] = (double) c["to"][i];
        const int channels = (int) c["channels"];
        const auto r = renderV3((double) c["rate"], channels, (double) c["scale"], from, to, length, block);
        bool finite = true;
        double caseWorst = 0;
        for (int q = 0; q < channels; ++q)
        {
            const auto* v = c["out"][q].getArray();
            check(v != nullptr && v->size() == (length + stride - 1) / stride, "v3 vector " + juce::String(k) + " has every sample");
            for (int i = 0; v != nullptr && i < v->size(); ++i)
                caseWorst = std::max(caseWorst, std::abs((double) v->getReference(i) - r.out[q][(size_t) (i * stride)]));
            for (double y : r.out[q])
                finite = finite && std::isfinite(y);
        }
        for (int i = 0; i < 5; ++i)
            worstFeed = std::max(worstFeed, std::abs((double) c["feed"][i] - r.feed[i]));
        swelled = swelled || r.feed[4] > 0.05;
        check(finite && caseWorst <= 1e-8, "v3 vector " + juce::String(k) + " within 1e-8 of the site's engine (" + juce::String(caseWorst, 12) + ")");
        worst = std::max(worst, caseWorst);
        // whatever the block size (the parameters hold in these cases, so nothing lands on a block's edge)
        bool holds = true;
        for (int i = 0; i < 6; ++i)
            holds = holds && from[i] == to[i];
        if (holds)
            for (int other : { 1, 100, 24000 })
            {
                if (other == 1 && k != 4)
                    continue; // sample by sample once (the mono case, everything on) is enough
                const auto b = renderV3((double) c["rate"], channels, (double) c["scale"], from, to, length, other);
                check(b.out[0] == r.out[0] && (channels == 1 || b.out[1] == r.out[1]), "v3 vector " + juce::String(k) + " is bit-identical in blocks of " + juce::String(other));
            }
    }
    std::cout << "vectors-v3: worst difference " << worst << ", feed " << worstFeed << std::endl;
    check(worst <= 1e-8 && worstFeed <= 1e-8, "the engine reproduces the site's 0.2.0 vectors and feed within 1e-8");
    check(swelled, "and a feedback case reports its swell");
}

// 0.4.0: Mulberry32 PRNG bit-exact vector + neutral bypass guarantees (trash 0 exact skip, feedback 0 + fat 0 + trash 0 clean)
static void testNeutralV4()
{
    // Mulberry32 deterministic PRNG test vector from DESIGN.md
    uint32_t s = arsonist::rngSeed;
    const uint32_t expect[8] { 0xec23842cu, 0x4bd025f0u, 0xfde4f03du, 0x99a78666u, 0xfbac6f8bu, 0x5df1a26bu, 0x02602939u, 0x454d3d6cu };
    bool prngOk = true;
    for (int i = 0; i < 8; ++i)
        prngOk = prngOk && arsonist::nextU32(s) == expect[i];
    check(prngOk, "Mulberry32 PRNG matches DESIGN.md 8-value hex test vector exactly");

    // Neutral feedback 0 + fat 0 + trash 0: clean drive + tone, zero fx telemetry, silence in -> exact silence out
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (int channels : { 1, 2 })
        {
            arsonist::Engine e(rate);
            e.p[0] = 55, e.p[1] = 60, e.p[2] = 0, e.p[3] = 0, e.p[4] = 0, e.p[5] = 100, e.p[6] = 0, e.p[7] = 0;
            std::vector<double> x[2] { v3Input(rate, 1.0, 0, 12000), v3Input(rate, 1.0, 1, 12000) };
            double* io[2] { x[0].data(), x[1].data() };
            e.process<double>(io, io, channels, 12000);
            check(e.feed.swell == 0 && e.feed.fbFreq == 0 && e.feed.dropout == 0 && e.feed.crackle == 0 && e.feed.sag == 0,
                  "neutral feedback/fat/trash leaves all fx feed telemetry at zero (" + juce::String(rate) + ", " + juce::String(channels) + " ch)");
            bool finite = true;
            for (int q = 0; q < channels; ++q)
                for (double v : x[q])
                    finite = finite && std::isfinite(v) && std::abs(v) < 2.0;
            check(finite, "neutral drive+tone is finite and bounded");
        }

    // Silence in -> exact silence out even with trash=100, feedback=100, fat=100
    {
        arsonist::Engine e(48000);
        e.p[0] = 100, e.p[3] = 100, e.p[4] = 100, e.p[7] = 100;
        std::vector<double> z0(24000, 0.0), z1(24000, 0.0);
        double* io[2] { z0.data(), z1.data() };
        e.process<double>(io, io, 2, 24000);
        bool silent = true;
        for (size_t i = 0; i < z0.size(); ++i)
            silent = silent && z0[i] == 0.0 && z1[i] == 0.0;
        check(silent, "silence in -> exact silence out even at drive/feedback/fat/trash 100");
    }
}

struct RenderedV4
{
    std::vector<double> out[2];
    double feed[9];
};
static RenderedV4 renderV4(double rate, int channels, double scale, bool sweep, const double* from, const double* to, int length, int block)
{
    arsonist::Engine e(rate);
    RenderedV4 r;
    r.out[0] = v3Input(rate, scale, 0, length), r.out[1] = v3Input(rate, scale, 1, length);
    for (int at = 0; at < length; at += block)
    {
        if (sweep)
        {
            const double a = (double) at / (double) length;
            for (int k = 0; k < 8; ++k)
                e.p[k] = k == 6 ? from[k] : from[k] + a * (to[k] - from[k]);
        }
        else
        {
            const double* p = at < length / 2 ? from : to;
            std::copy(p, p + 8, e.p);
        }
        double* io[2] { r.out[0].data() + at, r.out[1].data() + at };
        e.process<double>(io, io, channels, std::min(block, length - at));
    }
    r.feed[0] = e.feed.env, r.feed[1] = e.feed.energy, r.feed[2] = e.feed.hit, r.feed[3] = e.feed.peak, r.feed[4] = e.feed.swell;
    r.feed[5] = e.feed.fbFreq, r.feed[6] = e.feed.dropout, r.feed[7] = e.feed.crackle, r.feed[8] = e.feed.sag;
    return r;
}
static void testVectorsV4()
{
    const auto json = juce::JSON::parse(juce::File(ARSONIST_TESTS_DIR).getChildFile("vectors-v4/vectors-v4.json"));
    const auto* list = json["cases"].getArray();
    const int length = (int) json["length"], stride = (int) json["stride"], block = (int) json["block"];
    const auto* names = json["ids"].getArray();
    check(list != nullptr && list->size() >= 15 && length == 24000 && stride == 11 && block == 256, "vectors-v4.json loaded");
    bool sameIds = names != nullptr && names->size() == arsonist::numParams;
    for (int k = 0; sameIds && k < arsonist::numParams; ++k)
        sameIds = names->getReference(k).toString() == arsonist::ids[k];
    check(sameIds, "vectors-v4 ids match all 8 engine parameters");
    if (list == nullptr || length <= 0 || stride <= 0 || block <= 0)
        return;
    double worst = 0, worstFeed = 0;
    bool sawSwell = false, sawFbFreq = false, sawSag = false, sawCrackle = false, sawDrop = false;
    for (int k = 0; k < list->size(); ++k)
    {
        const auto& c = list->getReference(k);
        double from[8], to[8];
        bool holds = true;
        const bool sweep = (bool) c["sweep"];
        for (int i = 0; i < 8; ++i)
            from[i] = (double) c["from"][i], to[i] = (double) c["to"][i], holds = holds && from[i] == to[i];
        const int channels = (int) c["channels"];
        const auto r = renderV4((double) c["rate"], channels, (double) c["scale"], sweep, from, to, length, block);
        bool allFinite = true;
        double caseWorst = 0;
        for (int q = 0; q < channels; ++q)
        {
            const auto* v = c["out"][q].getArray();
            check(v != nullptr && v->size() == (length + stride - 1) / stride, "v4 vector " + juce::String(k) + " has every sample");
            for (int i = 0; v != nullptr && i < v->size(); ++i)
                caseWorst = std::max(caseWorst, std::abs((double) v->getReference(i) - r.out[q][(size_t) (i * stride)]));
            for (double y : r.out[q])
                allFinite = allFinite && std::isfinite(y);
        }
        for (int i = 0; i < 9; ++i)
            worstFeed = std::max(worstFeed, std::abs((double) c["feed"][i] - r.feed[i]));
        sawSwell = sawSwell || r.feed[4] > 0.05;
        sawFbFreq = sawFbFreq || r.feed[5] > 0.05;
        sawDrop = sawDrop || r.feed[6] > 0.0;
        sawCrackle = sawCrackle || r.feed[7] > 0.01;
        sawSag = sawSag || r.feed[8] > 0.05;
        check(allFinite && caseWorst <= 1e-8, "v4 vector " + juce::String(k) + " within 1e-8 of site (" + juce::String(caseWorst, 12) + ")");
        worst = std::max(worst, caseWorst);
        if (! sweep)
        {
            const auto odd = renderV4((double) c["rate"], channels, (double) c["scale"], false, from, to, length, 128);
            const auto other = renderV4((double) c["rate"], channels, (double) c["scale"], false, from, to, length, holds ? length : 64);
            check(odd.out[0] == r.out[0] && other.out[0] == r.out[0] && (channels == 1 || (odd.out[1] == r.out[1] && other.out[1] == r.out[1])),
                  "v4 vector " + juce::String(k) + " is bit-identical across block sizes");
            if (holds && k == 10)
            {
                const auto single = renderV4((double) c["rate"], channels, (double) c["scale"], false, from, to, length, 1);
                check(single.out[0] == r.out[0] && single.out[1] == r.out[1], "v4 trash=100 case is bit-identical sample-by-sample (block=1)");
            }
        }
    }
    std::cout << "vectors-v4: worst difference " << worst << ", feed " << worstFeed << std::endl;
    check(worst <= 1e-8 && worstFeed <= 1e-8, "native and site agree <= 1e-8 on vectors-v4 and all 9 feed fields");
    check(sawSwell && sawFbFreq && sawSag && sawCrackle, "v4 vectors exercise feedback swell/fbFreq and trash sag/crackle telemetry");
}

// ---------------------------------------------------------------------------------------------------------------------
// 0.3.0: the type. Tests/vectors-type/vectors-type.json is written by the site's engine (site/tools/arsonist/
// vectors-type.mjs: vectors-v3's input, seven parameters, `from` for the first half and `to` for the second, set before
// each block); this engine must give the same samples.
static RenderedV3 renderType(double rate, int channels, double scale, const double* from, const double* to, int length, int block)
{
    arsonist::Engine e(rate);
    RenderedV3 r;
    r.out[0] = v3Input(rate, scale, 0, length), r.out[1] = v3Input(rate, scale, 1, length);
    for (int at = 0; at < length; at += block)
    {
        const double* p = at < length / 2 ? from : to;
        std::copy(p, p + 7, e.p);
        double* io[2] { r.out[0].data() + at, r.out[1].data() + at };
        e.process<double>(io, io, channels, std::min(block, length - at));
    }
    r.feed[0] = e.feed.env, r.feed[1] = e.feed.energy, r.feed[2] = e.feed.hit, r.feed[3] = e.feed.peak, r.feed[4] = e.feed.swell;
    return r;
}
static void testType()
{
    using namespace arsonist;
    // its data
    const int n = numTypes;
    check(typeIndex == 6 && juce::String(ids[typeIndex]) == "type" && n == 7, "type is parameter 6, seven of them");
    std::set<juce::String> idSet, nameSet;
    for (int k = 0; k < n; ++k)
        idSet.insert(typeIds[k]), nameSet.insert(typeNames[k]);
    check((int) idSet.size() == n && (int) nameSet.size() == n && juce::String(typeIds[0]) == "soft"
              && juce::StringArray(typeNames, n).joinIntoString(",") == "soft,tube,hard,fuzz,fold,rectify,crush" && juce::StringArray(typeIds, n).joinIntoString(",") == "soft,tube,hard,fuzz,fold,rect,crush",
          "the site's types, in its order: soft, tube, hard, fuzz, fold, rectify, crush");
    {
        juce::StringArray order, names;
        for (const auto& g : typeGroups())
        {
            names.add(g.name);
            for (int i : g.types)
                order.add(juce::String(i));
        }
        check(order.joinIntoString(",") == "0,1,2,3,4,5,6" && names.joinIntoString(",") == "smooth,sharp,strange", "every type is in one group, in order: smooth, sharp, strange");
    }
    check(typeOf(0) == 0 && typeOf(0.4) == 0 && typeOf(0.5) == 1 && typeOf(-3) == 0 && typeOf(std::nan("")) == 0 && typeOf(6.4) == 6 && typeOf(99) == 6 && typeOf(2.5) == 3, "the parameter rounds to a type as the site's (halves up; NaN and negatives are 0)");
    // the curve the page draws
    bool finite = true, zero = true, differ = true, pts = true;
    for (int k = 0; k < n; ++k)
        for (double d : { 0.0, 0.25, 0.5, 1.0 })
        {
            for (int i = -200; i <= 200; ++i)
                finite = finite && std::isfinite(transferCurve(k, d, i / 100.0)) && std::abs(transferCurve(k, d, i / 100.0)) < 4;
            zero = zero && transferCurve(k, d, 0) == 0;
            double c[65];
            curvePoints(k, d, c, 65, 1);
            pts = pts && std::abs(c[0] - transferCurve(k, d, -1)) < 1e-15 && std::abs(c[64] - transferCurve(k, d, 1)) < 1e-15 && c[32] == 0;
            for (int j = 0; j < k; ++j)
            {
                double b[65], far = 0;
                curvePoints(j, d, b, 65, 1);
                for (int i = 0; i < 65; ++i)
                    far = std::max(far, std::abs(c[i] - b[i]));
                differ = differ && far > 0.1;
            }
        }
    check(finite, "the curve is finite and within 4 over -2..2 for every type and drive");
    check(zero, "the curve is 0 at 0");
    check(pts, "curvePoints samples transferCurve from -span to span");
    check(differ, "no two types draw the same curve");
    check(std::abs(transferCurve(0, 0.6, 0.3) - ((1 - 0.18) * std::tanh(shaperAt(0, 0.6).gain * 0.3 + 0.2) + 0.18 * 1 - ((1 - 0.18) * std::tanh(0.2) + 0.18 * 0.2))) < 1e-15,
          "type 0's curve is the tanh / hard-clip blend at the drive's gain, bias 0.2");
    // the engine, settled, uses the curve's numbers
    for (int k = 1; k < n; ++k)
        for (double d : { 20.0, 100.0 })
        {
            Engine e(48000);
            std::vector<double> x(4800, 0.0);
            double* io[1] { x.data() };
            e.p[0] = d, e.p[typeIndex] = k;
            e.process<double>(io, io, 1, (int) x.size());
            const auto s = shaperAt(k, d / 100), has = e.shaper();
            check(has.type == k && std::abs(has.gain / s.gain - 1) < 1e-12 && std::abs(has.bias - s.bias) < 1e-12 * (1 + s.bias) && std::abs(has.out - s.out) < 1e-12 && has.aux == s.aux && std::abs(has.dc - s.dc) < 1e-12,
                  juce::String("the engine's ") + typeIds[k] + " at drive " + juce::String(d) + " is the curve the page draws");
            check(std::all_of(x.begin(), x.end(), [](double v) { return v == 0; }), juce::String(typeIds[k]) + " at drive " + juce::String(d) + ": silence in, silence out");
        }
    // the site's vectors
    const auto json = juce::JSON::parse(juce::File(ARSONIST_TESTS_DIR).getChildFile("vectors-type/vectors-type.json"));
    const auto* list = json["cases"].getArray();
    const int length = (int) json["length"], stride = (int) json["stride"], block = (int) json["block"];
    const auto* names = json["ids"].getArray();
    check(list != nullptr && list->size() == 19 && length == 24000 && stride == 11 && block == 256, "vectors-type.json is the site's (nineteen cases)");
    bool sameIds = names != nullptr && names->size() == 7;
    for (int k = 0; sameIds && k < 7; ++k)
        sameIds = names->getReference(k).toString() == ids[k];
    check(sameIds, "the site's 0.3.0 parameter ids, in its order, are the plug-in's first seven");
    if (list == nullptr || length <= 0 || stride <= 0 || block <= 0)
        return;
    double worst = 0, worstFeed = 0;
    std::set<int> covered;
    for (int k = 0; k < list->size(); ++k)
    {
        const auto& c = list->getReference(k);
        double from[7], to[7];
        bool holds = true;
        for (int i = 0; i < 7; ++i)
            from[i] = (double) c["from"][i], to[i] = (double) c["to"][i], holds = holds && from[i] == to[i];
        covered.insert((int) from[6]), covered.insert((int) to[6]);
        const int channels = (int) c["channels"];
        const auto r = renderType((double) c["rate"], channels, (double) c["scale"], from, to, length, block);
        bool allFinite = true;
        double caseWorst = 0;
        for (int q = 0; q < channels; ++q)
        {
            const auto* v = c["out"][q].getArray();
            check(v != nullptr && v->size() == (length + stride - 1) / stride, "type vector " + juce::String(k) + " has every sample");
            for (int i = 0; v != nullptr && i < v->size(); ++i)
                caseWorst = std::max(caseWorst, std::abs((double) v->getReference(i) - r.out[q][(size_t) (i * stride)]));
            for (double y : r.out[q])
                allFinite = allFinite && std::isfinite(y);
        }
        for (int i = 0; i < 5; ++i)
            worstFeed = std::max(worstFeed, std::abs((double) c["feed"][i] - r.feed[i]));
        check(allFinite && caseWorst <= 1e-8, "type vector " + juce::String(k) + " within 1e-8 of the site's engine (" + juce::String(caseWorst, 12) + ")");
        worst = std::max(worst, caseWorst);
        // the engine runs on its own clock: the same whatever the host's blocks, as long as the parameters change on the same
        // sample (blocks of 64, 128 and 256 all put the second half's settings on sample 12032; a constant case also runs as one block)
        const auto odd = renderType((double) c["rate"], channels, (double) c["scale"], from, to, length, 128);
        const auto other = renderType((double) c["rate"], channels, (double) c["scale"], from, to, length, holds ? length : 64);
        check(odd.out[0] == r.out[0] && other.out[0] == r.out[0] && (channels == 1 || (odd.out[1] == r.out[1] && other.out[1] == r.out[1])),
              "type vector " + juce::String(k) + " is bit-identical in blocks of 128, 256 and " + (holds ? "one block" : "64"));
    }
    std::cout << "vectors-type: worst difference " << worst << ", feed " << worstFeed << std::endl;
    check(worst <= 1e-8 && worstFeed <= 1e-8, "the engine reproduces the site's 0.3.0 vectors and feed within 1e-8");
    check((int) covered.size() == n, "the vectors cover every type");
    // after a change of type and back, type 0 runs 0.2.1's own lines again (the level match is home)
    {
        Engine e(48000);
        auto x = v3Input(48000, 1, 0, 48000);
        double* a[1] { x.data() };
        double* b[1] { x.data() + 16000 };
        e.p[typeIndex] = 4, e.process<double>(a, a, 1, 16000);
        check(! e.plain() && e.shaper().type == 4, "fold is not the plain path");
        e.p[typeIndex] = 0, e.process<double>(b, b, 1, 32000);
        check(e.plain() && std::all_of(x.begin(), x.end(), [](double v) { return std::isfinite(v); }), "back at type 0 the engine is on its plain path");
    }
    // every type, driven hard and soft: finite, bounded, and at the input's loudness (the match holds for all of them)
    for (int k = 0; k < n; ++k)
        for (double d : { 10.0, 60.0, 100.0 })
        {
            Engine e(48000);
            auto x = v3Input(48000, 1, 0, 48000);
            double* io[1] { x.data() };
            e.p[0] = d, e.p[typeIndex] = k;
            e.process<double>(io, io, 1, (int) x.size());
            double top = 0;
            for (double v : x)
                top = std::max(top, std::abs(v));
            check(std::isfinite(top) && top < 4, juce::String(typeIds[k]) + " at drive " + juce::String(d) + ": finite and under 4 (" + juce::String(top, 3) + ")");
        }
}

// 0.4.0 acoustic & safety regressions for rebuilt Feedback, Fat, Tone, and new Trash
static void testV4Effects()
{
    const int fs = 48000;
    const auto binDb = [&](const std::vector<double>& y, int from, int len, double hz) {
        double re = 0, im = 0;
        for (int i = 0; i < len; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos(twoPi * i / len);
            const double ph = twoPi * hz * i / fs;
            re += y[(size_t) (from + i)] * w * std::cos(ph);
            im += y[(size_t) (from + i)] * w * std::sin(ph);
        }
        return 20.0 * std::log10(std::hypot(re, im) / (len * 0.25) + 1e-30);
    };
    const auto run8 = [&](std::vector<double> x, const double* eight, double rate = 48000, int block = 256) {
        arsonist::Engine e(rate);
        std::copy(eight, eight + 8, e.p);
        for (int at = 0; at < (int) x.size(); at += block)
        {
            double* io[1] { x.data() + at };
            e.process<double>(io, io, 1, std::min(block, (int) x.size() - at));
        }
        return x;
    };

    // 1. Fat: +8 dB minimum H2 boost on 100 Hz sine at drive=50, fat=100 vs fat=0, and DC < 0.0005
    {
        const int n = fs * 3;
        std::vector<double> x((size_t) n);
        for (int i = 0; i < n; ++i)
            x[(size_t) i] = 0.35 * std::sin(twoPi * 100.0 * i / fs);
        const double p0[8] { 50, 50, 0, 0, 0, 100, 0, 0 };
        const double p1[8] { 50, 50, 0, 0, 100, 100, 0, 0 };
        const auto y0 = run8(x, p0), y1 = run8(x, p1);
        const double h1_0 = binDb(y0, fs, fs, 100), h2_0 = binDb(y0, fs, fs, 200);
        const double h1_1 = binDb(y1, fs, fs, 100), h2_1 = binDb(y1, fs, fs, 200);
        const double h2Rel0 = h2_0 - h1_0, h2Rel1 = h2_1 - h1_1;
        double dc = 0;
        for (int i = fs; i < n; ++i)
            dc += y1[(size_t) i];
        dc = std::abs(dc / (n - fs));
        std::cout << "v4 fat H2 (100 Hz, drive 50): " << h2Rel0 << " -> " << h2Rel1 << " dBc (delta " << (h2Rel1 - h2Rel0) << " dB), dc " << dc << std::endl;
        check(h2Rel1 - h2Rel0 >= 8.0, "fat 100 boosts 2nd harmonic by >= +8 dB vs fat 0");
        check(dc < 0.0005, "fat 100 DC offset stays < 0.0005 (" + juce::String(dc, 6) + ")");
    }

    // 2. Tone: upper-midrange (1.2-3.5 kHz) rises >= +3 dB from tone=50 -> 100 on pink noise
    {
        const int n = fs * 3;
        std::vector<double> x((size_t) n);
        double bp[7] {};
        uint32_t s = 17;
        for (int i = 0; i < n; ++i)
        {
            s = s * 1664525u + 1013904223u;
            const double w = s / 4294967296.0 * 2.0 - 1.0;
            bp[0] = 0.99886 * bp[0] + w * 0.0555179, bp[1] = 0.99332 * bp[1] + w * 0.0750759, bp[2] = 0.969 * bp[2] + w * 0.153852;
            bp[3] = 0.8665 * bp[3] + w * 0.3104856, bp[4] = 0.55 * bp[4] + w * 0.5329522, bp[5] = -0.7616 * bp[5] - w * 0.016898;
            x[(size_t) i] = 0.06 * (bp[0] + bp[1] + bp[2] + bp[3] + bp[4] + bp[5] + bp[6] + w * 0.5362), bp[6] = w * 0.115926;
        }
        const double p50[8] { 50, 50, 0, 0, 0, 100, 0, 0 };
        const double p100[8] { 50, 100, 0, 0, 0, 100, 0, 0 };
        const auto y50 = run8(x, p50), y100 = run8(x, p100);
        // 1.2-3.5 kHz bandpass energy via 2-pole SVF at 2200 Hz Q=1.0
        const auto band = [&](const std::vector<double>& y) {
            const double g = std::tan(arsonist::pi * 2200.0 / fs), k = 1.0;
            const double ca1 = 1.0 / (1.0 + g * (g + k)), ca2 = g * ca1, ca3 = g * ca2;
            double ic1 = 0, ic2 = 0, sum = 0;
            for (int i = fs; i < n; ++i)
            {
                const double v3 = y[(size_t) i] - ic2, v1 = ca1 * ic1 + ca2 * v3, v2 = ic2 + ca2 * ic1 + ca3 * v3;
                ic1 = 2 * v1 - ic1, ic2 = 2 * v2 - ic2;
                sum += v1 * v1;
            }
            return 10.0 * std::log10(sum / (n - fs) + 1e-30);
        };
        const double upDiff = band(y100) - band(y50);
        std::cout << "v4 tone upmid (2.2 kHz) 50 -> 100: +" << upDiff << " dB" << std::endl;
        check(upDiff >= 3.0, "tone 50 -> 100 boosts upper-mid articulation by >= +3 dB (" + juce::String(upDiff, 2) + " dB)");
    }

    // 3. Trash: silence decay < -60 dBFS within 1.5 s after burst, audible impact at 30 & 100, telemetry active, smooth jumping
    {
        const int n = fs * 5;
        std::vector<double> x((size_t) n, 0.0);
        for (int i = 0; i < fs * 2; ++i)
            x[(size_t) i] = 0.35 * std::sin(twoPi * 165.0 * i / fs) + 0.15 * std::sin(twoPi * 60.0 * i / fs);
        const double p0[8] { 50, 50, 0, 0, 0, 100, 0, 0 };
        const double p30[8] { 50, 50, 0, 0, 0, 100, 0, 30 };
        const double p100[8] { 50, 50, 0, 0, 0, 100, 0, 100 };
        const auto y0 = run8(x, p0), y30 = run8(x, p30), y100 = run8(x, p100);
        double d30 = 0, d100 = 0, ref = 0;
        for (int i = fs / 2; i < fs * 2; ++i)
        {
            const double a = y0[(size_t) i], b = y30[(size_t) i], c = y100[(size_t) i];
            ref += a * a, d30 += (b - a) * (b - a), d100 += (c - a) * (c - a);
        }
        const double diff30Db = 10.0 * std::log10(d30 / (ref + 1e-30) + 1e-30);
        const double diff100Db = 10.0 * std::log10(d100 / (ref + 1e-30) + 1e-30);
        double tail15 = 0, tail25 = 0, peak100 = 0;
        for (int i = 0; i < n; ++i)
            peak100 = std::max(peak100, std::abs(y100[(size_t) i]));
        for (int i = fs * 3 + fs / 2; i < fs * 4; ++i)
            tail15 += y100[(size_t) i] * y100[(size_t) i];
        for (int i = fs * 4 + fs / 2; i < n; ++i)
            tail25 = std::max(tail25, std::abs(y100[(size_t) i]));
        const double tail15Db = 10.0 * std::log10(tail15 / (fs / 2) + 1e-30);
        std::cout << "v4 trash: diff30 " << diff30Db << " dB, diff100 " << diff100Db << " dB, tail@1.5s " << tail15Db << " dBFS, tail@2.5s " << tail25 << ", peak " << peak100 << std::endl;
        check(diff30Db > -18.0 && diff100Db > -6.0, "trash 30 and 100 produce clear audible analog degradation");
        check(peak100 < 1.25 && tail15Db < -60.0 && tail25 < 1e-5, "trash 100 is bounded and decays cleanly to silence");
    }

    // 4. Trash end-to-end jump smoothing
    {
        arsonist::Engine e(fs);
        std::vector<double> x((size_t) fs);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.3 * std::sin(twoPi * 50.0 * (double) i / fs);
        double worst = 0, last = 0;
        for (int at = 0; at < fs; at += 480)
        {
            const bool flip = (at / 480) % 20 >= 10;
            e.p[0] = 50, e.p[7] = flip ? 100 : 0;
            double* io[1] { x.data() + at };
            e.process<double>(io, io, 1, 480);
            for (int i = 0; i < 480; ++i)
                worst = at > 4800 ? std::max(worst, std::abs(x[(size_t) (at + i)] - last)) : worst, last = x[(size_t) (at + i)];
        }
        std::cout << "smoothing (trash): largest sample-to-sample step " << worst << std::endl;
        check(worst < 0.18, "trash jumping 0 <-> 100 never creates a hard click");
    }

    // 5. Fat 5 kHz sine @ 48 kHz aliasing regression gate: fat=100 at drive=50 and drive=100 must keep worst non-harmonic alias < -70 dBc
    for (double drv : { 50.0, 100.0 })
    {
        const int n = 1 << 13, lead = fs;
        std::vector<double> x((size_t) (lead + n));
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.5 * std::sin(twoPi * 5000.0 * (double) i / fs);
        const double params[8] { drv, 50, 0, 0, 100, 100, 0, 0 };
        const auto y = run8(x, params, fs, 256);
        std::vector<double> w((size_t) n);
        for (int i = 0; i < n; ++i)
            w[(size_t) i] = y[(size_t) (lead + i)] * (0.35875 - 0.48829 * std::cos(twoPi * i / n) + 0.14128 * std::cos(2 * twoPi * i / n) - 0.01168 * std::cos(3 * twoPi * i / n));
        double fundamental = 0, worstAlias = 0, aliasHz = 0;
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
            const double m = std::hypot(re, im), f = k * (double) fs / n, nearest = std::round(f / 5000.0) * 5000.0;
            if (std::abs(f - nearest) < 12.0 * fs / n && nearest >= 5000.0)
            {
                if (nearest == 5000.0)
                    fundamental = std::max(fundamental, m);
            }
            else if (m > worstAlias)
                worstAlias = m, aliasHz = f;
        }
        const double aliasDb = 20.0 * std::log10((worstAlias + 1e-30) / (fundamental + 1e-30));
        std::cout << "v4 fat aliasing (5 kHz @ 48 kHz, fat 100, drive " << drv << "): worst alias " << aliasDb << " dBc at " << aliasHz << " Hz" << std::endl;
        check(aliasDb < -70.0, "fat 100 at drive " + juce::String(drv) + " keeps 5 kHz non-harmonic alias < -70 dBc (" + juce::String(aliasDb, 1) + " dBc)");
    }

    // 6. Feedback vocal-formant safety: stays < 950 Hz (no 2 kHz alarm beep), <150 Hz stereo r_LR > 0.98, 1 s silence gap tapers >= 12 dB
    {
        const int n = fs * 3;
        std::vector<double> l((size_t) n, 0.0), r((size_t) n, 0.0);
        for (int i = 0; i < fs + fs / 2; ++i)
        {
            const double t = (double) i / fs;
            const double v = 0.22 * std::sin(twoPi * 220.0 * t) + 0.16 * std::sin(twoPi * 990.0 * t) + 0.08 * std::sin(twoPi * 60.0 * t);
            l[(size_t) i] = v;
            r[(size_t) i] = v;
        }
        arsonist::Engine e(fs);
        e.p[0] = 50, e.p[1] = 50, e.p[3] = 100;
        for (int at = 0; at < n; at += 256)
        {
            double* io[2] { l.data() + at, r.data() + at };
            e.process<double>(io, io, 2, std::min(256, n - at));
        }
        // Check <150 Hz L/R correlation over active window via 1-pole 150 Hz LP
        const double g = std::tan(arsonist::pi * 150.0 / fs), p = g / (1.0 + g);
        double sL = 0, sR = 0, eL = 0, eR = 0, eLR = 0;
        for (int i = fs / 4; i < fs + fs / 2; ++i)
        {
            double v = (l[(size_t) i] - sL) * p, lpL = v + sL; sL = lpL + v;
            v = (r[(size_t) i] - sR) * p; double lpR = v + sR; sR = lpR + v;
            eL += lpL * lpL, eR += lpR * lpR, eLR += lpL * lpR;
        }
        const double corr = eLR / std::sqrt(eL * eR + 1e-30);
        // Check 1 s silence gap decay (t+0.1..0.2 s vs t+0.85..0.95 s) and absence of 1.5-2.2 kHz alarm peak
        auto rmsWin = [&](int a, int b) {
            double s = 0;
            for (int i = a; i < b; ++i)
                s += l[(size_t) i] * l[(size_t) i];
            return 10.0 * std::log10(s / (b - a) + 1e-30);
        };
        const double earlyGap = rmsWin(fs + fs / 2 + fs / 10, fs + fs / 2 + fs / 5);
        const double lateGap = rmsWin(fs + fs / 2 + (int) (0.85 * fs), fs + fs / 2 + (int) (0.95 * fs));
        const double highBeep = binDb(l, fs + fs / 2 + fs / 10, fs / 2, 1980.0);
        const double lowTone = binDb(l, fs + fs / 2 + fs / 10, fs / 2, 440.0);
        std::cout << "v4 feedback safety: <150Hz r_LR=" << corr << ", gap decay " << (lateGap - earlyGap) << " dB, 440Hz=" << lowTone << " vs 1980Hz=" << highBeep << " dB" << std::endl;
        check(corr > 0.98, "feedback <150 Hz stereo correlation > 0.98 (" + juce::String(corr, 4) + ")");
        check(lateGap - earlyGap < -12.0, "feedback 1 s silence gap tapers smoothly by > 12 dB (" + juce::String(lateGap - earlyGap, 1) + " dB)");
        check(highBeep < lowTone - 12.0 && highBeep < -40.0, "feedback suppresses 1980 Hz vocal-formant alarm beep");
    }

    // 7. Subtle analog low/high saturation (0.4.2): exact zero at 0, zero small-signal linear gain (no EQ boost),
    //    and subtle drive-scaled even-order warmth on both low end (100 Hz) and high end (4 kHz) even on symmetric type=hard
    {
        check(arsonist::anaLoSat(0.0, arsonist::anaLoK, arsonist::anaLoOdd, arsonist::anaLoEven) == 0.0
                  && arsonist::anaHiSat(0.0, arsonist::anaHiK, arsonist::anaHiOdd, arsonist::anaHiEven) == 0.0,
              "analog band-edge saturation helpers return exact 0 at 0");
        const double tinyU = 1e-5;
        check(std::abs(arsonist::anaLoSat(tinyU, arsonist::anaLoK, arsonist::anaLoOdd, arsonist::anaLoEven)) < 1e-9
                  && std::abs(arsonist::anaHiSat(tinyU, arsonist::anaHiK, arsonist::anaHiOdd, arsonist::anaHiEven)) < 1e-9,
              "analog band-edge saturation has zero linear gain (no EQ boost)");
        const int n = fs * 2;
        auto measureH2 = [&](double hz, double drive) {
            std::vector<double> x((size_t) n);
            for (int i = 0; i < n; ++i)
                x[(size_t) i] = 0.25 * std::sin(twoPi * hz * i / fs);
            const double p[8] { drive, 50, 0, 0, 0, 100, 2, 0 }; // type=2 (hard, pure odd symmetric clipper)
            const auto y = run8(x, p);
            return binDb(y, fs, fs, 2.0 * hz) - binDb(y, fs, fs, hz);
        };
        const double lo0 = measureH2(100.0, 0.0), lo100 = measureH2(100.0, 100.0);
        const double hi0 = measureH2(4000.0, 0.0), hi100 = measureH2(4000.0, 100.0);
        std::cout << "v4.2 analog band-edge H2 (type=hard): 100Hz " << lo0 << " -> " << lo100 << " dBc, 4kHz " << hi0 << " -> " << hi100 << " dBc" << std::endl;
        check(lo0 < -80.0 && lo100 > -36.0 && lo100 < -20.0, "low-end analog saturation adds subtle drive-scaled H2 (" + juce::String(lo100, 1) + " dBc)");
        check(hi0 < -80.0 && hi100 > -42.0 && hi100 < -24.0, "high-end analog saturation adds subtle drive-scaled H2 (" + juce::String(hi100, 1) + " dBc)");
    }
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

static std::vector<double> runSix(std::vector<double> x, const double* six, double rate = 48000, int block = 512)
{
    arsonist::Engine e(rate);
    std::copy(six, six + 6, e.p);
    for (int at = 0; at < (int) x.size(); at += block)
    {
        double* io[1] { x.data() + at };
        e.process<double>(io, io, 1, std::min(block, (int) x.size() - at));
    }
    return x;
}

// 0.2.0's three: mix 0 is the input; nothing they do moves the level far; nothing runs away, rings on or misbehaves.
static void testFeedbackFuelMix()
{
    // mix 0: the input, late by the latency, times output (exactly), whatever the others are
    {
        const auto x = pink(24000, 0.2, 21);
        const double six[6] { 80, 30, -6, 100, 100, 0 };
        const auto y = runSix(x, six);
        const double gain = std::pow(10.0, -6 / 20.0);
        double worst = 0;
        for (int i = 4800; i < 24000; ++i)
            worst = std::max(worst, std::abs(y[(size_t) i] - gain * x[(size_t) (i - arsonist::latency)]));
        check(worst < 1e-12, "mix 0 is the input, " + juce::String(arsonist::latency) + " samples late, times output (" + juce::String(worst, 15) + ")");
        const double dry[6] { 80, 30, 0, 0, 0, 0 };
        const auto z = runSix(x, dry);
        bool exact = true;
        for (int i = arsonist::latency; i < 24000; ++i)
            exact = exact && z[(size_t) i] == x[(size_t) (i - arsonist::latency)];
        check(exact, "and at 0 dB it is the input exactly");
    }
    // level: against the same drive at the neutral values, pink noise at two levels
    for (double level : { -12.0, -24.0 })
    {
        const auto x = pink(48000 * 4, std::pow(10, level / 20), 3);
        for (double drive : { 0.0, 50.0, 100.0 })
        {
            const double neutral[6] { drive, 50, 0, 0, 0, 100 };
            const double base = dB(rms(runSix(x, neutral), 48000));
            const double sets[][6] { { drive, 50, 0, 100, 0, 100 }, { drive, 50, 0, 0, 100, 100 }, { drive, 50, 0, 0, 0, 50 }, { drive, 50, 0, 0, 0, 0 }, { drive, 50, 0, 100, 100, 100 }, { drive, 50, 0, 100, 100, 50 } };
            const char* what[] { "feedback 100", "fuel 100", "mix 50", "mix 0", "feedback and fuel 100", "all, mix 50" };
            for (int k = 0; k < 6; ++k)
            {
                const auto y = runSix(x, sets[k]);
                const double change = dB(rms(y, 48000)) - base;
                double peak = 0;
                for (double v : y)
                    peak = std::max(peak, std::abs(v));
                check(std::abs(change) < 5.5 && dB(peak) < level + 16, juce::String(what[k]) + " at drive " + juce::String(drive) + ", pink " + juce::String(level) + " dBFS: level moves by " + juce::String(change, 2) + " dB against the neutral setting");
            }
        }
    }
    // no runaway: a held note at everything 100 for 20 s keeps its level; cut to silence, it is gone (exact zeros)
    {
        const int fs = 48000, n = fs * 24;
        std::vector<double> x((size_t) n, 0.0);
        for (int i = 0; i < fs * 20; ++i)
            x[(size_t) i] = 0.25 * std::sin(twoPi * 220 * i / fs);
        const double six[6] { 100, 50, 0, 100, 100, 100 };
        const auto y = runSix(x, six);
        const auto level = [&](int from, int to) {
            double sum = 0;
            for (int i = from; i < to; ++i)
                sum += y[(size_t) i] * y[(size_t) i];
            return dB(std::sqrt(sum / (to - from)));
        };
        const double early = level(fs * 2, fs * 3), late = level(fs * 19, fs * 20);
        double peak = 0;
        bool finite = true;
        for (double v : y)
            finite = finite && std::isfinite(v), peak = std::max(peak, std::abs(v));
        check(finite && std::abs(late - early) < 1.5 && dB(peak) < 2.0, "a note held 20 s at everything 100 holds its level (" + juce::String(early, 1) + " -> " + juce::String(late, 1) + " dBFS, peak " + juce::String(dB(peak), 1) + ")");
        const double after25 = level(fs * 22 + fs / 2, fs * 23 + fs / 2);
        double lateTail = 0;
        for (int i = fs * 23 + fs / 2; i < n; ++i)
            lateTail = std::max(lateTail, std::abs(y[(size_t) i]));
        check(after25 < -60.0 && lateTail < 1e-6, "and after it stops the tone dies cleanly (< -60 dBFS by 2.5 s: " + juce::String(after25, 1) + " dBFS, late tail " + juce::String(lateTail, 9) + ")");
    }
    // the tone: an octave over the note, and it swells in (the feed says so)
    {
        const int fs = 48000, n = fs * 4;
        std::vector<double> x((size_t) n);
        for (int i = 0; i < n; ++i)
            x[(size_t) i] = 0.3 * std::sin(twoPi * 110 * i / fs) * std::exp(-i / (1.5 * fs));
        arsonist::Engine with(fs), without(fs);
        with.p[0] = without.p[0] = 30, with.p[3] = 100;
        auto a = x, b = x;
        double* pa[1] { a.data() };
        double* pb[1] { b.data() };
        with.process<double>(pa, pa, 1, n), without.process<double>(pb, pb, 1, n);
        const auto tone = [&](const std::vector<double>& y, double hz) { // one bin over the last second
            double re = 0, im = 0;
            for (int i = n - fs; i < n; ++i)
                re += y[(size_t) i] * std::cos(twoPi * hz * i / fs), im += y[(size_t) i] * std::sin(twoPi * hz * i / fs);
            return dB(std::hypot(re, im) / (fs / 2));
        };
        check(tone(a, 220) > tone(b, 220) + 10 && with.feed.swell > 0.3 && without.feed.swell == 0, "feedback adds the octave over a dying note (220 Hz: " + juce::String(tone(b, 220), 1) + " -> " + juce::String(tone(a, 220), 1) + " dB), swell " + juce::String(with.feed.swell, 2));
    }
    // fuel: more low end, less top, a flatter loop
    {
        const auto x = pink(48000 * 3, 0.1, 17);
        const double lean[6] { 40, 50, 0, 0, 0, 100 }, fat[6] { 40, 50, 0, 0, 100, 100 };
        const auto a = runSix(x, lean), b = runSix(x, fat);
        const auto band = [](const std::vector<double>& y, double hz) { // one-pole low-pass, then RMS
            double s = 0, sum = 0;
            const double k = 1 - std::exp(-twoPi * hz / 48000);
            for (size_t i = 48000; i < y.size(); ++i)
                s += k * (y[i] - s), sum += s * s;
            return dB(std::sqrt(sum / (double) (y.size() - 48000)));
        };
        check(band(b, 100) > band(a, 100) + 3 && std::abs(dB(rms(b, 48000)) - dB(rms(a, 48000))) < 4.5, "fuel puts overt weight under 100 Hz (" + juce::String(band(b, 100) - band(a, 100), 1) + " dB)");
    }
    // rubbish in with everything on; every rate; parameters jumping end to end
    {
        arsonist::Engine g(48000);
        g.p[0] = 100, g.p[3] = 100, g.p[4] = 100, g.p[5] = 50;
        std::vector<float> bad(4096);
        for (size_t i = 0; i < bad.size(); ++i)
            bad[i] = i % 97 == 3 ? std::numeric_limits<float>::quiet_NaN() : i % 89 == 5 ? std::numeric_limits<float>::infinity() : i % 83 == 7 ? -1e30f : (float) std::sin(0.05 * (double) i);
        float* bp[1] { bad.data() };
        g.process<float>(bp, bp, 1, (int) bad.size());
        std::vector<float> then(8192, 0.1f);
        float* tp[1] { then.data() };
        g.process<float>(tp, tp, 1, (int) then.size());
        bool ok = std::isfinite(g.feed.swell);
        for (float v : bad)
            ok = ok && std::isfinite(v) && std::abs(v) < 300;
        for (float v : then)
            ok = ok && std::isfinite(v) && std::abs(v) < 300;
        check(ok, "NaN, infinity and 1e30 in with feedback, fuel and mix on: finite, bounded");
    }
    for (double rate : { 8000.0, 22050.0, 44100.0, 88200.0, 192000.0, 384000.0 })
    {
        const auto noise = pink((int) rate * 2, 0.1, 13);
        const double six[6] { 100, 100, 0, 100, 100, 70 };
        const auto heard = runSix(noise, six, rate);
        bool fine = true;
        for (double v : heard)
            fine = fine && std::isfinite(v) && std::abs(v) < 2;
        const double change = dB(rms(heard, (int) rate)) - dB(rms(noise, (int) rate));
        check(fine && std::abs(change) < 5.5, "everything on at " + juce::String(rate) + " Hz is sane (level changes by " + juce::String(change, 2) + " dB)");
    }
    {
        arsonist::Engine e(48000);
        std::vector<double> x(48000);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.3 * std::sin(twoPi * 50 * (double) i / 48000);
        double worst = 0, last = 0;
        for (int at = 0; at < 48000; at += 480)
        {
            const bool flip = (at / 480) % 20 >= 10;
            e.p[0] = 60, e.p[3] = flip ? 100 : 0, e.p[4] = flip ? 100 : 0, e.p[5] = flip ? 0 : 100;
            double* io[1] { x.data() + at };
            e.process<double>(io, io, 1, 480);
            for (int i = 0; i < 480; ++i)
                worst = at > 4800 ? std::max(worst, std::abs(x[(size_t) (at + i)] - last)) : worst, last = x[(size_t) (at + i)];
        }
        std::cout << "smoothing (feedback, fuel, mix): largest sample-to-sample step " << worst << std::endl;
        check(worst < 0.12, "feedback, fuel and mix jumping end to end never step the output");
    }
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
    check(p.getNumPrograms() == arsonist::numPresets && p.getProgramName(0) == "lit match" && p.presetName() == "lit match", "programs are the presets");
    for (int k = 0; k < arsonist::numParams; ++k)
        check(value(p, arsonist::ids[k]) == arsonist::presets[0].v[k], juce::String("the default ") + arsonist::ids[k] + " is the first preset's");
    check(p.apvts.getParameter("drive")->getText(0.5f, 16) == "50%" && p.apvts.getParameter("output")->getText(1.0f, 16) == "+12.0 dB", "parameter texts");
    std::set<int> seen;
    for (const auto& g : arsonist::presetGroups())
        for (int i : g.presets)
            check(seen.insert(i).second && juce::isPositiveAndBelow(i, arsonist::numPresets), "each preset is in one group");
    check((int) seen.size() == arsonist::numPresets, "every preset is in a group");
    for (const auto& q : arsonist::presets)
        check(q.v[0] >= 0 && q.v[0] <= 100 && q.v[1] >= 0 && q.v[1] <= 100 && q.v[2] >= -24 && q.v[2] <= 12 && q.v[3] >= 0 && q.v[3] <= 100 && q.v[4] >= 0 && q.v[4] <= 100 && q.v[5] >= 0 && q.v[5] <= 100 && q.v[7] >= 0 && q.v[7] <= 100
                  && juce::String(q.name) == juce::String(q.name).toLowerCase(),
              juce::String("preset ") + q.name);
    // FROZEN: ids, their order, the first nine presets at their indexes with the new values neutral
    const char* frozen[] { "drive", "tone", "output", "feedback", "fuel", "mix", "type", "trash" };
    const int versions[] { 1, 1, 1, 2, 2, 2, 3, 4 }; // an AU host orders the parameters by these: each release's after the last one's
    bool order = arsonist::numParams == 8 && p.getParameters().size() == 8;
    for (int k = 0; order && k < 8; ++k)
        order = juce::String(arsonist::ids[k]) == frozen[k] && dynamic_cast<juce::AudioProcessorParameterWithID*>(p.getParameters()[k])->paramID == frozen[k]
                && dynamic_cast<juce::AudioProcessorParameterWithID*>(p.getParameters()[k])->getVersionHint() == versions[k];
    check(order, "the parameters are drive, tone, output, feedback, fuel, mix, type, trash, in that order (version hints 1, 1, 1, 2, 2, 2, 3, 4)");
    check(value(p, "trash") == 0 && p.apvts.getParameter("trash")->getName(16) == "Trash" && p.apvts.getParameter("trash")->getText(0.5f, 16) == "50%", "trash defaults to 0% with label Trash");
    {
        // 0.3.0: the type, a choice of seven after the six; every factory preset is soft
        auto* type = dynamic_cast<juce::AudioParameterChoice*>(p.apvts.getParameter("type"));
        check(type != nullptr && type->choices.size() == arsonist::numTypes && type->getIndex() == 0 && type->getCurrentChoiceName() == "soft" && type->getName(16) == "Type", "type is a choice of seven, soft by default");
        check(type != nullptr && type->choices.joinIntoString(",") == "soft,tube,hard,fuzz,fold,rectify,crush" && p.apvts.getParameter("type")->getText(type->convertTo0to1(5), 16) == "rectify", "its texts are the types' names");
        bool soft = true;
        for (int k = 0; k < 12; ++k)
            soft = soft && arsonist::presets[k].v[6] == 0 && arsonist::presets[k].v[7] == 0;
        check(soft, "first twelve factory presets stay type 0, trash 0");
        check(p.type() == 0, "the processor reads it");
        p.setType(4);
        check(p.type() == 4 && value(p, "type") == 4, "setType sets it");
        p.stepType(1), p.stepType(1), p.stepType(1);
        check(p.type() == 0, "stepping wraps past crush to soft");
        p.stepType(-1);
        check(p.type() == 6 && value(p, "type") == 6, "and back from soft to crush");
        p.setType(99);
        check(p.type() == 6, "out of range clamps");
        p.setCurrentProgram(2);
        check(p.type() == 0 && value(p, "drive") == 34, "a preset puts the type back to soft");
        p.setCurrentProgram(0);
    }
    check(value(p, "feedback") == 0 && value(p, "fuel") == 0 && value(p, "mix") == 100, "feedback 0, fuel 0, mix 100 by default");
    check(p.apvts.getParameter("feedback")->getText(0.7f, 16) == "70%" && p.apvts.getParameter("mix")->getText(1.0f, 16) == "100%" && p.apvts.getParameter("fuel")->getText(0.0f, 16) == "0%", "their texts");
    const float old[9][3] { { 25, 50, 0 }, { 14, 36, 0 }, { 34, 62, 0 }, { 48, 52, 0 }, { 58, 72, 0 }, { 62, 28, 0 }, { 78, 58, 0 }, { 90, 38, 0 }, { 100, 55, 0 } };
    bool kept = arsonist::numPresets == 15;
    for (int k = 0; k < 9; ++k)
        kept = kept && std::equal(old[k], old[k] + 3, arsonist::presets[k].v) && arsonist::presets[k].v[3] == 0 && arsonist::presets[k].v[4] == 0 && arsonist::presets[k].v[5] == 100 && arsonist::presets[k].v[7] == 0;
    check(kept && p.getProgramName(9) == "kerosene" && p.getProgramName(10) == "blowtorch" && p.getProgramName(11) == "firebomb" && p.getProgramName(14) == "ash & wire",
          "0.1.0-0.3.x presets keep their indexes and sound; three wreck presets follow (15 total)");

    // presets, A/B, state
    p.setCurrentProgram(7);
    check(value(p, "drive") == 90 && value(p, "tone") == 38 && p.getCurrentProgram() == 7 && p.presetName() == "backdraft", "a program loads its preset");
    p.setCurrentProgram(arsonist::numPresets - 2);
    p.stepPreset(1), p.stepPreset(1);
    check(p.getCurrentProgram() == 0, "the arrows wrap");
    p.stepPreset(-1);
    check(p.getCurrentProgram() == arsonist::numPresets - 1 && value(p, "drive") == 82 && value(p, "feedback") == 80 && value(p, "fuel") == 90 && value(p, "mix") == 95 && p.type() == 3 && value(p, "trash") == 100,
          "both ways; a preset sets all seven dials and type");
    p.setCurrentProgram(8);
    check(value(p, "drive") == 100 && value(p, "feedback") == 0 && value(p, "fuel") == 0 && value(p, "mix") == 100 && p.type() == 0 && value(p, "trash") == 0,
          "and an old one puts the new controls back to neutral");
    set(p, "tone", 12.3f), set(p, "output", -3.5f), set(p, "feedback", 40.0f), set(p, "fuel", 30.5f), set(p, "mix", 60.0f);
    p.setType(3);
    p.selectAb(1);
    check(p.abSlot() == 1 && value(p, "tone") == 12.3f && value(p, "feedback") == 40 && value(p, "mix") == 60, "B starts as a copy of A");
    p.setCurrentProgram(3);
    check(value(p, "feedback") == 0 && value(p, "mix") == 100 && p.type() == 0, "B takes a preset");
    p.selectAb(0);
    check(p.abSlot() == 0 && value(p, "drive") == 100 && value(p, "tone") == 12.3f && value(p, "output") == -3.5f && p.getCurrentProgram() == 8, "A comes back as it was left");
    check(value(p, "feedback") == 40 && value(p, "fuel") == 30.5f && value(p, "mix") == 60 && p.type() == 3, "with all seven values");
    p.editorWidth = 900;
    juce::MemoryBlock saved;
    p.getStateInformation(saved);
    ArsonistProcessor q;
    q.setStateInformation(saved.getData(), (int) saved.getSize());
    check(value(q, "drive") == 100 && value(q, "tone") == 12.3f && value(q, "output") == -3.5f && q.getCurrentProgram() == 8 && q.abSlot() == 0 && q.editorWidth == 900, "a saved state restores");
    check(value(q, "feedback") == 40 && value(q, "fuel") == 30.5f && value(q, "mix") == 60 && q.type() == 3, "feedback, fuel, mix and the type with it");
    q.selectAb(1);
    check(value(q, "drive") == 48 && value(q, "tone") == 52 && q.getCurrentProgram() == 3 && value(q, "feedback") == 0 && value(q, "mix") == 100 && q.type() == 0, "with its other slot");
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
    check(value(q, "feedback") == 0 && value(q, "fuel") == 0 && value(q, "mix") == 100 && q.type() == 0, "the new three and the type too");

    // a session saved by 0.1.0 (three parameters, three values a slot, stateVersion 1): it opens with the sound it had
    {
        ArsonistProcessor now;
        now.setCurrentProgram(11); // firebomb: feedback, fuel and mix all away from neutral before the old session loads
        const char* saved010 = "<ARSONIST stateVersion=\"1\" preset=\"3\" ab=\"1\" slotA=\"7;0.899999976,0.379999995,0.666666687\" slotB=\"3;0.479999989,0.519999981,0.666666687\" editorWidth=\"1120\">"
                               "<PARAM id=\"drive\" value=\"61.5\"/><PARAM id=\"tone\" value=\"52.0\"/><PARAM id=\"output\" value=\"-2.5\"/></ARSONIST>";
        juce::MemoryBlock old010;
        juce::AudioProcessor::copyXmlToBinary(*juce::parseXML(saved010), old010);
        now.setStateInformation(old010.getData(), (int) old010.getSize());
        check(value(now, "drive") == 61.5f && value(now, "tone") == 52 && value(now, "output") == -2.5f && now.getCurrentProgram() == 3 && now.abSlot() == 1 && now.editorWidth == 1120, "a 0.1.0 session restores its three parameters, preset, slot and size");
        check(value(now, "feedback") == 0 && value(now, "fuel") == 0 && value(now, "mix") == 100, "with feedback 0, fuel 0, mix 100: the sound it was saved with");
        set(now, "feedback", 80.0f);
        now.selectAb(0);
        check(value(now, "drive") == 90 && value(now, "tone") == 38 && value(now, "output") == 0 && now.getCurrentProgram() == 7, "its other slot comes back");
        check(value(now, "feedback") == 0 && value(now, "fuel") == 0 && value(now, "mix") == 100, "neutral as well");
        now.selectAb(1);
        check(value(now, "drive") == 61.5f && value(now, "feedback") == 80, "and the slot left keeps what was changed since");
        juce::MemoryBlock resaved;
        now.getStateInformation(resaved);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(resaved.getData(), (int) resaved.getSize());
        check(now.type() == 0 && value(now, "trash") == 0, "and the type soft, trash 0");
        check(xml != nullptr && xml->getIntAttribute("stateVersion") == 4 && juce::StringArray::fromTokens(xml->getStringAttribute("slotA"), ";,", "").size() == 9, "saved again, it is a 0.4.0 state (eight values a slot)");
        // what 0.1.0 itself would read from a 0.2.0 state: its three PARAMs are there under the same ids
        int found = 0;
        for (auto* c : xml->getChildWithTagNameIterator("PARAM"))
            found += c->getStringAttribute("id") == "drive" || c->getStringAttribute("id") == "tone" || c->getStringAttribute("id") == "output";
        check(found == 3 && xml->hasTagName("ARSONIST"), "and still carries drive, tone and output where 0.1.0 looks for them");
    }

    // a session saved by 0.2.1 (six parameters, six values a slot, stateVersion 2, no type): it opens with the sound it had
    {
        ArsonistProcessor now;
        now.setType(5); // away from soft before the old session loads
        const char* saved021 = "<ARSONIST stateVersion=\"2\" preset=\"10\" ab=\"0\" slotA=\"10;0.550000012,0.550000012,0.666666687,0.699999988,0.200000003,1\" slotB=\"11;0.850000024,0.5,0.666666687,0.5,0.600000024,0.850000024\" editorWidth=\"840\">"
                               "<PARAM id=\"drive\" value=\"55.0\"/><PARAM id=\"feedback\" value=\"70.0\"/><PARAM id=\"fuel\" value=\"20.0\"/><PARAM id=\"mix\" value=\"95.5\"/><PARAM id=\"output\" value=\"0.0\"/><PARAM id=\"tone\" value=\"55.0\"/></ARSONIST>";
        juce::MemoryBlock old021;
        juce::AudioProcessor::copyXmlToBinary(*juce::parseXML(saved021), old021);
        now.setStateInformation(old021.getData(), (int) old021.getSize());
        check(value(now, "drive") == 55 && value(now, "tone") == 55 && value(now, "feedback") == 70 && value(now, "fuel") == 20 && value(now, "mix") == 95.5f && now.getCurrentProgram() == 10 && now.abSlot() == 0 && now.editorWidth == 840,
              "a 0.2.1 session restores its six parameters, preset, slot and size");
        check(now.type() == 0, "with the type soft: the sound it was saved with");
        now.setType(2);
        now.selectAb(1);
        check(value(now, "drive") == 85 && value(now, "mix") == 85 && now.getCurrentProgram() == 11 && now.type() == 0, "its other slot (six values) comes back, soft as well");
        now.selectAb(0);
        check(value(now, "drive") == 55 && now.type() == 2, "and the slot left keeps the type chosen since");
        juce::MemoryBlock resaved;
        now.getStateInformation(resaved);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(resaved.getData(), (int) resaved.getSize());
        int found = 0;
        juce::String typeValue;
        for (auto* c : xml->getChildWithTagNameIterator("PARAM"))
        {
            found += juce::StringArray { "drive", "tone", "output", "feedback", "fuel", "mix" }.contains(c->getStringAttribute("id"));
            if (c->getStringAttribute("id") == "type")
                typeValue = c->getStringAttribute("value");
        }
        check(xml != nullptr && xml->getIntAttribute("stateVersion") == 4 && found == 6 && typeValue.getDoubleValue() == 2.0, "saved again, it is a 0.4.0 state: the six where 0.2.1 looks for them, the type (its index) beside them");
        ArsonistProcessor back;
        back.setStateInformation(resaved.getData(), (int) resaved.getSize());
        check(back.type() == 2 && value(back, "mix") == 95.5f && value(back, "trash") == 0, "which restores the type and trash 0");
    }

    // a session saved by 0.3.2 (seven parameters, seven values a slot, stateVersion 3, no trash): opens with trash 0
    {
        ArsonistProcessor now;
        set(now, "trash", 85.0f); // away from 0 before loading v3 session
        const char* saved032 = "<ARSONIST stateVersion=\"3\" preset=\"10\" ab=\"0\" slotA=\"10;0.550000012,0.550000012,0.666666687,0.699999988,0.200000003,1,0.5\" slotB=\"11;0.850000024,0.5,0.666666687,0.5,0.600000024,0.850000024,0.333333343\" editorWidth=\"960\">"
                               "<PARAM id=\"drive\" value=\"55.0\"/><PARAM id=\"feedback\" value=\"70.0\"/><PARAM id=\"fuel\" value=\"20.0\"/><PARAM id=\"mix\" value=\"95.5\"/><PARAM id=\"output\" value=\"0.0\"/><PARAM id=\"tone\" value=\"55.0\"/><PARAM id=\"type\" value=\"3\"/></ARSONIST>";
        juce::MemoryBlock old032;
        juce::AudioProcessor::copyXmlToBinary(*juce::parseXML(saved032), old032);
        now.setStateInformation(old032.getData(), (int) old032.getSize());
        check(value(now, "drive") == 55 && value(now, "feedback") == 70 && now.type() == 3 && value(now, "trash") == 0 && now.editorWidth == 960,
              "a 0.3.2 (v3) session restores its seven params and defaults trash to 0");
        set(now, "trash", 64.5f);
        now.selectAb(1);
        check(value(now, "drive") == 85 && now.type() == 2 && value(now, "trash") == 0, "v3 other slot (7 values) defaults trash to 0");
        now.selectAb(0);
        check(value(now, "trash") == 64.5f, "slot A remembers trash set since");
        juce::MemoryBlock resaved;
        now.getStateInformation(resaved);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(resaved.getData(), (int) resaved.getSize());
        check(xml != nullptr && xml->getIntAttribute("stateVersion") == 4 && juce::StringArray::fromTokens(xml->getStringAttribute("slotA"), ";,", "").size() == 9, "v3 resaved as v4 with 8 values per slot");
    }

    // audio: mono and stereo, odd block sizes, the same as the engine alone
    for (int channels : { 1, 2 })
    {
        ArsonistProcessor a;
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add(channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo()), l.outputBuses.add(l.inputBuses[0]);
        check(a.setBusesLayout(l), "layout with " + juce::String(channels) + " channels");
        const int program = channels == 1 ? 4 : 11; // an old preset, and firebomb (feedback, fuel and mix all in play)
        a.setCurrentProgram(program);
        a.prepareToPlay(48000, 512);
        const auto in = pink(4800, 0.2, 11);
        arsonist::Engine ref(48000);
        std::copy(arsonist::presets[program].v, arsonist::presets[program].v + arsonist::numParams, ref.p);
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
                    same = same && b.getSample(c, i) == (c == 0 ? want : want2)[(size_t) (at + i)];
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
        check(a.bypassed.load() && a.feed.swell.load() == 0, "and the processor says so, with no swell");
        // the feedback tone's swell reaches the feed
        a.setCurrentProgram(10); // blowtorch
        a.prepareToPlay(48000, 512);
        juce::AudioBuffer<float> note(channels, 512);
        float most = 0;
        for (int block = 0; block < 150; ++block)
        {
            for (int c = 0; c < channels; ++c)
                for (int i = 0; i < 512; ++i)
                    note.setSample(c, i, 0.3f * (float) std::sin(twoPi * 196 * (block * 512 + i) / 48000));
            a.processBlock(note, midi);
            most = std::max(most, a.feed.swell.load());
        }
        check(!a.bypassed.load() && most > 0.3f && most <= 1.0f, "a held note at blowtorch: the feed's swell rises (" + juce::String(most, 2) + ")");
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
    const juce::Colour page(0xff0d0d0d);
    ArsonistProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
    check(e != nullptr && e->getWidth() == editorWidth && e->getHeight() == editorHeight, "the editor opens at 1120 x 886");
    if (e == nullptr)
        return;
    e->setVisible(true);
    auto& timer = dynamic_cast<juce::Timer&>(*e);
    arsonist::Picture still;
    arsonist::holdPicture(*e, &still);
    auto shot = frames(*e);
    check(shot.isValid() && shot.getPixelAt(4, editorHeight - 4) == page && shot.getPixelAt(editorWidth - 4, cabinHeight + 2) == page, "the row stands on the page");
    check(lit(shot, { 0, 0, editorWidth, cabinHeight }) > 100000, "the cabin fills the top");

    // ---- the layout: standard header on the cabin's top line (no A/B), type window + seven big dials in the 9-row strip
    const juce::StringArray headerIds { "prev", "preset", "next" };
    const juce::StringArray stripIds { "typeWindow", "typePrev", "type", "typeNext", "drive", "feedback", "fuel", "tone", "trash", "mix", "output" };
    juce::StringArray all;
    all.addArray(headerIds), all.addArray(stripIds);
    auto* layer = find(*e, "drive")->getParentComponent();
    check(find(*e, "A") == nullptr && find(*e, "B") == nullptr, "no A/B buttons on the page");
    for (int i = 0; i < all.size(); ++i)
    {
        auto* c = find(*e, all[i]);
        const bool inHeader = headerIds.contains(all[i]);
        check(c != nullptr && c->isVisible() && c->getParentComponent() == layer && layer->getLocalBounds().contains(c->getBounds())
                  && (inHeader ? c->getY() == 16 && c->getHeight() == 16 : c->getY() >= cabinHeight),
              all[i] + (inHeader ? " is on the header row" : " is in the row under the cabin"));
        for (int j = i + 1; j < all.size(); ++j)
            check(!c->getBounds().intersects(find(*e, all[j])->getBounds()), all[i] + " and " + all[j] + " do not overlap");
    }
    check(layer->getNumChildComponents() == all.size() + 2 && layer->getBounds() == juce::Rectangle<int>(0, 0, editorWidth, editorHeight), "and nothing else is (but the two closed lists)");
    // header: title "Arsonist" at x=24, blank cols 84..124 (no output dB readout or meter), hummingbird + maxout.cc ending col 136
    check(lit(shot, { 24, 16, 80, 16 }) > 60, "the title Arsonist is drawn in Inter Medium on the header");
    check(lit(shot, { 108 * 8, 16, 8 * 8, 16 }) == 0, "the header has no output dB readout");
    check(lit(shot, { 117 * 8, 16, 7 * 8, 16 }) == 0, "the header has no meter");
    check(lit(shot, { 84 * 8, 16, 41 * 8, 16 }) == 0, "the header span between preset stepper and corner mark is blank");
    check(lit(shot, { 125 * 8, 16, 3 * 8, 16 }) > 40 && lit(shot, { 128 * 8, 16, 9 * 8, 16 }) > 60, "hummingbird and maxout.cc sit at the right edge of the header");
    set(p, "output", 6.5f);
    check(lit(frames(*e), { 84 * 8, 16, 41 * 8, 16 }) == 0, "changing output keeps the header dB cells blank");
    set(p, "output", 0.0f);
    // the seven big dials, left to right as on the site: columns 26, 42, 58, 74, 90, 106, 122 (symmetric pitch 16 cells), hit 14 x 8 cells
    {
        const char* order[] { "drive", "feedback", "fuel", "tone", "trash", "mix", "output" };
        const int col[] { 26, 42, 58, 74, 90, 106, 122 };
        for (int k = 0; k < 7; ++k)
            check(find(*e, order[k])->getBounds() == juce::Rectangle<int>((col[k] - 3) * 8, cabinHeight + 8, 112, 128), juce::String(order[k]) + "'s big dial stands at column " + juce::String(col[k]));
        check(find(*e, "typeWindow")->getBounds() == juce::Rectangle<int>(8 * 8, cabinHeight + 8, 12 * 8, 7 * 16), "the type curve window stands at col 8 (96 x 112)");
        check(find(*e, "typePrev")->getBounds() == juce::Rectangle<int>(7 * 8, cabinHeight + 8 + 7 * 16, 24, 16)
                  && find(*e, "type")->getBounds() == juce::Rectangle<int>(10 * 8, cabinHeight + 8 + 7 * 16, 64, 16)
                  && find(*e, "typeNext")->getBounds() == juce::Rectangle<int>(18 * 8, cabinHeight + 8 + 7 * 16, 24, 16),
              "the type stepper sits under its curve window");
    }
    auto* menu = find(*e, "presetMenu");
    auto* typeMenu = find(*e, "typeMenu");
    check(menu != nullptr && !menu->isVisible() && typeMenu != nullptr && !typeMenu->isVisible(), "both lists start closed");

    // the header preset stepper: `<` at 56, name centred in 58..81 (24 cells), `>` at 83
    const auto prev = find(*e, "prev")->getBounds(), name = find(*e, "preset")->getBounds(), next = find(*e, "next")->getBounds();
    check(prev == juce::Rectangle<int>(55 * 8, 16, 24, 16) && name == juce::Rectangle<int>(58 * 8, 16, 24 * 8, 16) && next == juce::Rectangle<int>(82 * 8, 16, 24, 16),
          "the preset stepper is centred on the header row");
    check(dynamic_cast<juce::Button*>(find(*e, "prev"))->getTitle() == "previous preset" && dynamic_cast<juce::Button*>(find(*e, "next"))->getTitle() == "next preset", "the arrows are named");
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
    p.setCurrentProgram(0);
    dynamic_cast<juce::Button*>(find(*e, "prev"))->onClick();
    check(p.preset == arsonist::numPresets - 1, "< wraps to the last preset");
    dynamic_cast<juce::Button*>(find(*e, "next"))->onClick(), dynamic_cast<juce::Button*>(find(*e, "next"))->onClick();
    check(p.preset == 1, "> steps on");
    check(find(*e, "next")->keyPressed(juce::KeyPress(juce::KeyPress::leftKey)) && p.preset == 0, "the arrow keys step");

    // ---- the type window and stepper: seven curves, stepping wraps, riders respond to input swing
    {
        p.setType(0);
        const auto tw = find(*e, "typeWindow")->getBounds();
        std::vector<juce::Image> curves;
        for (int k = 0; k < arsonist::numTypes; ++k)
        {
            p.setType(k);
            curves.push_back(frames(*e).getClippedImage(tw).createCopy());
            check(lit(curves.back(), curves.back().getBounds()) > 150, juce::String("curve window draws ") + arsonist::typeNames[k]);
        }
        for (int a = 0; a < arsonist::numTypes; ++a)
            for (int b = a + 1; b < arsonist::numTypes; ++b)
                check(difference(curves[(size_t) a], curves[(size_t) b], curves[(size_t) a].getBounds()) > 0.2,
                      juce::String(arsonist::typeNames[a]) + " and " + arsonist::typeNames[b] + " draw distinct curves");
        p.setType(0);
        auto rest = frames(*e).getClippedImage(tw).createCopy();
        arsonist::Picture riding = still;
        riding.level = 0.8;
        arsonist::holdPicture(*e, &riding);
        auto swung = frames(*e).getClippedImage(tw).createCopy();
        check(difference(rest, swung, rest.getBounds()) > 0.1, "the curve window's riders move with input level");
        arsonist::holdPicture(*e, &still);

        dynamic_cast<juce::Button*>(find(*e, "typePrev"))->onClick();
        check(p.type() == arsonist::numTypes - 1, "type < wraps to crush");
        dynamic_cast<juce::Button*>(find(*e, "typeWindow"))->onClick();
        check(p.type() == 0, "clicking the curve window steps forward");
        dynamic_cast<juce::Button*>(find(*e, "typeNext"))->onClick();
        check(p.type() == 1, "type > steps forward");
        check(find(*e, "typeWindow")->keyPressed(juce::KeyPress(juce::KeyPress::leftKey)) && p.type() == 0, "arrow keys step the type");
    }

    // ---- the seven big dials: rotary drag, double-click = default, typed value, ring fills with accent
    for (int pIdx : { arsonist::Drive, arsonist::Tone, arsonist::Output, arsonist::Feedback, arsonist::Fuel, arsonist::Mix, arsonist::Trash })
    {
        const juce::String id = arsonist::ids[pIdx];
        auto* slider = dynamic_cast<juce::Slider*>(find(*e, id));
        auto* param = p.apvts.getParameter(id);
        check(slider != nullptr && slider->getSliderStyle() == juce::Slider::RotaryVerticalDrag && slider->getTextBoxPosition() == juce::Slider::TextBoxBelow, id + " is a dial, no fader");
        juce::Label* box = nullptr;
        for (auto* child : slider->getChildren())
            box = box != nullptr ? box : dynamic_cast<juce::Label*>(child);
        check(box != nullptr && slider->getWidth() == 112 && slider->getHeight() == 128, id + " has its value row");
        param->setValueNotifyingHost(0.3f);
        timer.timerCallback();
        check(std::abs(slider->getValue() - 0.3) < 0.002, id + " follows its parameter");
        const double before = slider->getValue();
        const juce::Point<float> from { 56, 64 }, to { 56, 14 }; // 50 pixels up = 0.2 of the range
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
        param->setValueNotifyingHost(1.0f);
        const auto full = frames(*e);
        param->setValueNotifyingHost(0.0f);
        const auto empty = frames(*e);
        const auto ring = slider->getBounds().reduced(8, 16);
        const auto reds = [&](const juce::Image& s) {
            int n = 0;
            for (int y = ring.getY(); y < ring.getBottom(); ++y)
                for (int x = ring.getX(); x < ring.getRight(); ++x)
                    n += (s.getPixelAt(x, y).getRed() > 120 && s.getPixelAt(x, y).getGreen() < 90) ? 1 : 0;
            return n;
        };
        check(reds(full) > 4 * reds(empty) && reds(full) > 60, id + "'s big ring fills with the accent");
        check(lit(full, slider->getBounds().withHeight(16)) > 20 && lit(full, slider->getBounds().withTop(slider->getBottom() - 16)) > 20, id + " shows its name and its value");
        param->setValueNotifyingHost(param->getDefaultValue());
    }

    // ---- the preset list: opens downward under the header (x=24, y=40, 696 x 96), all fifteen presets in five groups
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
    check(menu->isVisible() && menu->getBounds() == layer->getLocalBounds(), "the preset name opens the list");
    auto rows = items();
    check((int) rows.size() == arsonist::numPresets && menu->getNumChildComponents() == arsonist::numPresets, "the list has all fifteen presets");
    const auto box = dynamic_cast<PresetMenu*>(menu)->boxBounds();
    check(box == juce::Rectangle<int>(24, 40, 696, 96), "preset list box is the site's: 696 x 96 at 24, 40 (" + box.toString() + ")");
    check(layer->getLocalBounds().contains(box) && box.getY() == 40 && !box.intersects(prev) && !box.intersects(next) && !box.intersects(name),
          "preset list opens downward under the header, clear of its controls");
    for (auto& [id, c] : rows)
    {
        check(c->isVisible() && box.contains(c->getBounds()) && dynamic_cast<juce::Button*>(c)->getName() == p.getProgramName(id), "preset " + juce::String(id) + " is listed by name, inside the box");
        for (auto& [other, d] : rows)
            check(other == id || !c->getBounds().intersects(d->getBounds()), "rows " + juce::String(id) + " and " + juce::String(other) + " are apart");
    }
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
    for (int i = 0; i < arsonist::numPresets; ++i)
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
    const auto mouse = [&](juce::Component* target, juce::Point<float> at) {
        const auto now = juce::Time::getCurrentTime();
        target->mouseDown({ juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, target, target, now, at, now, 1, false });
    };
    open(), mouse(menu, box.getCentre().toFloat().withY((float) box.getY() + 4));
    check(menu->isVisible(), "a click inside the box, off the rows, leaves it open");
    mouse(menu, { 900, 300 });
    check(!menu->isVisible(), "a click outside closes it");
    p.setCurrentProgram(0), open();
    check(menu->keyPressed(juce::KeyPress(juce::KeyPress::downKey)) && menu->keyPressed(juce::KeyPress(juce::KeyPress::returnKey)) && p.preset == 1 && !menu->isVisible(), "down and return load the next one");
    open(), menu->keyPressed(juce::KeyPress(juce::KeyPress::rightKey)), menu->keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
    check(p.preset == 4, "right goes to the next group");

    // ---- the types list: opens upward on the cabin's foot over the curve window (56, 646, 304 x 96)
    {
        const auto openTypes = [&] { dynamic_cast<juce::Button*>(find(*e, "type"))->onClick(); };
        const auto typeItems = [&] {
            std::map<int, juce::Component*> m;
            for (auto* c : typeMenu->getChildren())
                m.emplace(c->getComponentID().substring(4).getIntValue(), c);
            return m;
        };
        open();
        check(menu->isVisible(), "preset list open before opening types list");
        openTypes();
        check(!menu->isVisible() && typeMenu->isVisible(), "opening the types list closes the preset list");
        const auto tbox = dynamic_cast<PresetMenu*>(typeMenu)->boxBounds();
        check(tbox == juce::Rectangle<int>(64, 646, 304, 96), "types list box is the site's: 304 x 96 at 64, 646 (" + tbox.toString() + ")");
        check(tbox.getBottom() == cabinHeight && !tbox.intersects(find(*e, "typeWindow")->getBounds()), "wholly on the cabin's foot, clear of the curve window");
        auto trows = typeItems();
        check((int) trows.size() == arsonist::numTypes, "the types list has all seven types");
        for (int k = 0; k < arsonist::numTypes; ++k)
        {
            if (!typeMenu->isVisible())
                openTypes();
            dynamic_cast<juce::Button*>(typeItems()[k])->onClick();
            check(!typeMenu->isVisible() && p.type() == k, juce::String("choosing type \"") + arsonist::typeNames[k] + "\" selects it and closes the list");
        }
        p.setType(0);
        openTypes(), mouse(typeMenu, { 900, 300 });
        check(!typeMenu->isVisible(), "a click outside closes the types list");
    }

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
    moved("feedback", { 0.5, 0.5, 0, 0.3, 0, 2.0, 1.0, 0, 1, -1 }, 0.05);
    moved("fuel", { 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 1.0, 1, -1 }, 0.3);
    moved("mix", { 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 0, 0.0, -1 }, 1.0);
    moved("trash (idle)", { 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 0, 1, -1, 0, 0.8 }, 0.5);
    check(difference(picture({ 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 0, 1, 0, 0, 0.6, 0.5, 0.85, 0.0, 0.0 }),
                     picture({ 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 0, 1, 0, 0, 0.6, 0.5, 0.0, 0.0, 0.0 }), cabin) == 0,
          "0.4.1: dropout telemetry no longer moves the cabin (trash has no magnetic dropouts)");
    moved("trash crackle", { 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 0, 1, 0, 0, 0.6, 0.5, 0.0, 0.9, 0.0 }, 0.3);
    moved("trash sag", { 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 0, 1, 0, 0, 0.6, 0.5, 0.0, 0.0, 0.8 }, 0.5);
    check(difference(picture({ 0.5, 0.5, 0, 0.3, 0, 2.0, 1.0, 0, 1, 0.0 }), picture({ 0.5, 0.5, 0, 0.3, 0, 2.0, 1.0, 0, 1, 1.0 }), cabin) > 0.05, "and the chimney plume answers to the engine's swell");
    check(difference(a, picture({ 0.5, 0.5, 0, 0.3, 0, 2.0, 0, 0, 1, 0.6 }), cabin) == 0, "which shows nothing at feedback 0 and trash 0");
    check(difference(picture({ 0.0, 0.5, 0, 0.3, 0, 2.0 }), picture({ 0.9, 0.5, 0, 0.3, 0, 2.0, 0.8, 0.7, 0.0, -1, 0, 1.0 }), cabin) == 0, "mix 0 is the cabin at drive 0, whatever the rest");
    check(difference(a, picture({ 1.0, 0.0, 12, 1.0, 1.0, 7.0, 1.0, 1.0, 0.5, 0.5, 0, 1.0 }), row) == 0, "and the row does not");

    // let go, it runs from the parameters and the feed: full drive reaches the roof, and live audio leaves the freed header cells blank
    arsonist::holdPicture(*e, nullptr);
    p.setCurrentProgram(1); // embers: drive 14
    for (int k = 0; k < 40; ++k)
        juce::Thread::sleep(12), timer.timerCallback();
    const auto low = frames(*e);
    p.setCurrentProgram(8); // engulfed
    for (int k = 0; k < 40; ++k)
        juce::Thread::sleep(12), timer.timerCallback();
    const auto high = frames(*e);
    const auto fire = [&](const juce::Image& s) {
        int n = 0;
        for (int y = 0; y < cabinHeight; ++y)
            for (int x = 0; x < editorWidth; ++x)
                if (const auto c = s.getPixelAt(x, y); c.getRed() > 150 && c.getRed() > 1.4f * c.getBlue())
                    ++n;
        return n;
    };
    check(fire(high) > 5 * fire(low) && fire(high) > 10000, "running free, the drive parameter sets the cabin alight (" + juce::String(fire(low)) + " -> " + juce::String(fire(high)) + " flame pixels)");
    check(lit(high, { 108 * 8, 16, 16 * 8, 16 }) == 0, "with no audio playing the freed header cells stay blank");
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
    for (int k = 0; k < 10; ++k)
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                buffer.setSample(c, i, 0.25f * ((float) ((seed = seed * 1664525u + 1013904223u) >> 8) / 8388608.0f - 1.0f));
        p.processBlock(buffer, midi);
        juce::Thread::sleep(12), timer.timerCallback();
    }
    const auto liveShot = frames(*e);
    check(liveShot.isValid() && lit(liveShot, { 108 * 8, 16, 16 * 8, 16 }) == 0, "and live audio leaves the freed header cells blank");
    // free running, feedback billows fire & smoke from the flue and drifts rightward across the sky; trash decays the cabin
    {
        const juce::Rectangle<int> flue { 95 * 7, 2 * 14, 58 * 7, 9 * 14 };
        p.setCurrentProgram(3);
        for (int k = 0; k < 30; ++k)
            juce::Thread::sleep(12), timer.timerCallback();
        const auto dark = frames(*e);
        set(p, "feedback", 100.0f);
        for (int k = 0; k < 30; ++k)
            juce::Thread::sleep(12), timer.timerCallback();
        const auto lit2 = frames(*e);
        const auto warm = [&](const juce::Image& s) {
            int n = 0;
            for (int y = flue.getY(); y < flue.getBottom(); ++y)
                for (int x = flue.getX(); x < flue.getRight(); ++x)
                    if (const auto c = s.getPixelAt(x, y); c.getRed() > 120 && c.getRed() > 1.3f * c.getBlue())
                        ++n;
            return n;
        };
        check(warm(lit2) > warm(dark) + 150, "running free, feedback billows chaotic smoke & fire from the flue (" + juce::String(warm(dark)) + " -> " + juce::String(warm(lit2)) + " hot pixels)");
        set(p, "feedback", 0.0f);
        for (int k = 0; k < 30; ++k)
            juce::Thread::sleep(12), timer.timerCallback();
        const auto cleanCabin = frames(*e);
        set(p, "trash", 100.0f);
        for (int k = 0; k < 30; ++k)
            juce::Thread::sleep(12), timer.timerCallback();
        const auto trashed = frames(*e);
        check(difference(cleanCabin, trashed, cabin) > 1.0, "running free, trash visibly degrades & sags the cabin");
        set(p, "trash", 0.0f);
    }

    // ---- sizes: half and double, the same picture and layout; the width is remembered
    e->setSize(editorWidth / 2, editorHeight / 2);
    check(frames(*e).getWidth() == editorWidth / 2 && p.editorWidth == editorWidth / 2, "the editor halves");
    check(find(*e, "drive")->getBounds().getWidth() == 112 && std::abs(layer->getTransform().mat00 - 0.5f) < 1e-6f, "its controls scale with it");
    e->setSize(editorWidth * 2, editorHeight * 2);
    shot = frames(*e);
    check(shot.getWidth() == editorWidth * 2 && shot.getPixelAt(8, 2 * editorHeight - 8) == page && lit(shot, { 0, 0, 2 * editorWidth, 2 * cabinHeight }) > 400000, "and doubles");
    e.reset();
    std::unique_ptr<juce::AudioProcessorEditor> second(p.createEditor());
    check(second->getWidth() == editorWidth * 2 && second->getHeight() == editorHeight * 2, "a new editor opens at the remembered size");
}

// The editor as a PNG with its picture held at one state:
//   ArsonistTests --shot out.png drive tone output [env hit seconds [width [menu|types|- [feedback fuel mix [swell [type [level [trash [dropout crackle sag fbFreq]]]]]]]]]
static int shotFile(const juce::StringArray& a)
{
    ArsonistProcessor p;
    const bool six = a.size() > 12;
    const float values[6] { a[2].getFloatValue(), a[3].getFloatValue(), a[4].getFloatValue(), six ? a[10].getFloatValue() : 0.0f, six ? a[11].getFloatValue() : 0.0f, six ? a[12].getFloatValue() : 100.0f };
    for (int i = 0; i < 6; ++i)
    {
        auto* param = p.apvts.getParameter(arsonist::ids[i]);
        param->setValueNotifyingHost(param->convertTo0to1(values[i]));
    }
    if (a.size() > 14)
        p.setType(a[14].getIntValue());
    const float trashVal = a.size() > 16 ? a[16].getFloatValue() : 0.0f;
    {
        auto* param = p.apvts.getParameter(arsonist::ids[arsonist::Trash]);
        param->setValueNotifyingHost(param->convertTo0to1(trashVal));
    }
    if (a.size() > 8 && a[8].getIntValue() > 0)
        p.editorWidth = a[8].getIntValue();
    std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
    e->setVisible(true);
    arsonist::Picture at { values[0] / 100.0, values[1] / 100.0, values[2], a.size() > 5 ? a[5].getDoubleValue() : 0.0, a.size() > 6 ? a[6].getDoubleValue() : 0.0, a.size() > 7 ? a[7].getDoubleValue() : 0.0,
                           values[3] / 100.0, values[4] / 100.0, values[5] / 100.0, a.size() > 13 ? a[13].getDoubleValue() : -1.0, a.size() > 15 ? a[15].getDoubleValue() : 0.0,
                           trashVal / 100.0,
                           a.size() > 20 ? a[20].getDoubleValue() : -1.0,
                           a.size() > 17 ? a[17].getDoubleValue() : -1.0,
                           a.size() > 18 ? a[18].getDoubleValue() : -1.0,
                           a.size() > 19 ? a[19].getDoubleValue() : -1.0 };
    arsonist::holdPicture(*e, &at);
    if (a.size() > 9 && a[9] == "menu")
        dynamic_cast<juce::Button*>(find(*e, "preset"))->onClick();
    else if (a.size() > 9 && a[9] == "types")
        dynamic_cast<juce::Button*>(find(*e, "type"))->onClick();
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
    testVectorsV3();
    testNeutralV4();
    testType();
    testVectorsV4();
    testV4Effects();
    testBlocks();
    testLoudness();
    testLatencyAndSilence();
    testAliasing();
    testSmoothing();
    testFeed();
    testFeedbackFuelMix();
    testProcessor();
    testEditor();
    std::cout << (failures == 0 ? "All " : "FAILED: ") << (failures == 0 ? checks : failures) << (failures == 0 ? " checks passed" : " checks failed") << std::endl;
    return failures == 0 ? 0 : 1;
}

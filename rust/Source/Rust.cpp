#include "Rust.h"
#include <optional>
#include <sstream>

using namespace juce;

namespace
{
// ============================ FROZEN — never rename/reorder semantics ============================
// Indices 0..30: frozen Crumb 0.7.0 / Rust 0.1.x parameter IDs (preserved for state compatibility;
// inert for sound in 0.2.0 except preamp, mix, output, bypass, stereo — macros win without write-back).
// Indices 31..34: Rust 0.2.0 macro parameters appended at end (ParameterID version hint 4).
const char* const ids[] = { "preamp", "bits",     "dcShift", "dither", "rate",   "jitter", "approxOn", "approxDev", "imagesOn",
                            "imagesShift", "fType", "fOrder", "cutoff", "reso", "mix",    "output", "bypass", "autoGain",
                            "loss",   "speed",    "drop",    "fill",   "keep",   "ear",    "gate",     "stereo",    "lowCut",
                            "highCut", "slope",   "invert",  "auto",
                            "crushAmt", "lossAmt", "djFilter", "lossStyle" };
// =================================================================================================
enum { Preamp, Bits, DcShift, Dither, Rate, Jitter, ApproxOn, ApproxDev, ImagesOn, ImagesShift, FType, FOrder, Cutoff, Reso, Mix, Output, Bypass, AutoGain,
       Loss, Speed, Drop, Fill, Keep, Ear, Gate, Stereo, LowCut, HighCut, Slope, Invert, Auto,
       CrushAmt, LossAmt, DjFilter, LossStyle, numParams };
static_assert(numParams == rust::numParams);
constexpr int numSound = numParams - 1; // presets and A/B slots: every parameter but bypass, k -> ids[k < Bypass ? k : k + 1]
int sound(int k) { return k < Bypass ? k : k + 1; }
// Smoothed per-sample controls. Rate and cutoff are smoothed as log2(Hz); the filter gains mix the outputs; SDriveComp/SDriveTrimW use 40 ms ramps.
enum { SPre, SRate, SDither, SJitter, SApprox, SDev, SImages, SShift, SCut, SReso, SOrder, SMix, SOut, SBypass, SDry, SLP, SBP, SHP, SClip, SAuto, SLoss, SDrop, SMono, SLow, SHigh, SDriveComp, SDriveTrimW, numSmoothed };
constexpr double pi = MathConstants<double>::pi;
constexpr int taps = 64, over = 64, ringMask = taps - 1; // minBLEP length (host samples) and table oversampling

AudioProcessorValueTreeState::ParameterLayout layout()
{
    // Every float snaps to 0.1 of its unit: save -> reload is then bit-exact on every platform.
    const auto snap = [](float s, float e, float v) { return jlimit(s, e, std::round(v * 10) / 10 + 0.0f); };
    // Display text as on the panel ("26.0 kHz", "+12.0 dB", "35%"); typed text may use k for kHz.
    auto trim = [](float v) { return String(v, std::abs(v - std::round(v)) < 0.05f ? 0 : 1); };
    auto text = [trim](const char* kind) {
        return [unit = String(kind), trim](float v, int) {
            if (unit == "Hz")
                return v >= 999.5f ? String(v / 1000, 1) + " kHz" : String(roundToInt(v)) + " Hz";
            if (unit == "gate")
                return v <= -96 ? String("off") : String(v, 1) + " dB";
            if (unit.endsWith("dB")) // preamp "+12.0 dB", output "-3.5 dB"
                return (v > 0 ? "+" : "") + String(v + 0.0f, 1) + " dB";
            return (unit == "+%" && v > 0 ? "+" : "") + trim(v) + "%";
        };
    };
    auto parse = [](const String& t) { return (float) (t.replace(CharPointer_UTF8("\xe2\x88\x92"), "-").retainCharacters("+-.0123456789").getDoubleValue() * (t.containsIgnoreCase("k") ? 1000 : 1)); };
    auto parseGate = [parse](const String& t) { return t.containsIgnoreCase("off") ? -96.0f : parse(t); };
    auto parseDjFilter = [parse](const String& t) -> float {
        const auto s = t.trim().toLowerCase();
        if (s.isEmpty() || s == "off") return 0.0f;
        using C = rust::macros::Curve;
        if (s.startsWith("lp") || s.startsWith("hp"))
        {
            const bool lp = s.startsWith("lp");
            const double hz = (double) parse(s.substring(2));
            if (!(hz > 0.0)) return 0.0f;
            if (lp)
            {
                const double clamped = jlimit(C::LP_MIN, C::LP_MAX, hz);
                const double u = std::log(C::LP_MAX / clamped) / std::log(C::LP_MAX / C::LP_MIN);
                return (float) -(C::FILTER_DEAD + (100.0 - C::FILTER_DEAD) * u);
            }
            const double clamped = jlimit(C::HP_MIN, C::HP_MAX, hz);
            const double u = std::log(clamped / C::HP_MIN) / std::log(C::HP_MAX / C::HP_MIN);
            return (float) (C::FILTER_DEAD + (100.0 - C::FILTER_DEAD) * u);
        }
        return jlimit(-100.0f, 100.0f, parse(t));
    };
    auto versionHint = [](int i) { return i <= Bypass ? 1 : i == AutoGain ? 2 : i < CrushAmt ? 3 : 4; };
    auto num = [&](int i, const char* name, float lo, float hi, float def, const char* unit, bool log = false) {
        NormalisableRange<float> r(lo, hi, nullptr, nullptr, snap);
        if (log)
            r = NormalisableRange<float>(lo, hi, [](float s, float e, float v) { return s * std::pow(e / s, v); },
                                         [](float s, float e, float v) { return std::log(v / s) / std::log(e / s); }, snap);
        r.interval = log ? 0.0f : 0.1f;
        const bool gate = String(unit) == "gate";
        return std::make_unique<AudioParameterFloat>(ParameterID { ids[i], versionHint(i) }, name, r, def, AudioParameterFloatAttributes()
                                                                          .withLabel(gate ? String("dB") : String(unit).removeCharacters("+"))
                                                                          .withStringFromValueFunction(text(unit))
                                                                          .withValueFromStringFunction([gate, parse, parseGate](const String& t) { return gate ? parseGate(t) : parse(t); }));
    };
    auto onOff = [versionHint](int i, const char* name, bool def) { return std::make_unique<AudioParameterBool>(ParameterID { ids[i], versionHint(i) }, name, def); };
    auto choice = [versionHint](int i, const char* name, StringArray items, int def) {
        return std::make_unique<AudioParameterChoice>(ParameterID { ids[i], versionHint(i) }, name, items, def);
    };
    auto bitsText = AudioParameterIntAttributes().withStringFromValueFunction([](int v, int) { return v == 0 ? String("OFF") : String(v) + " bit"; });
    NormalisableRange<float> filterRange(-100.0f, 100.0f, nullptr, nullptr, snap);
    filterRange.interval = 0.1f;
    return { num(Preamp, "Drive", 0, 48, 0, "+dB"),
             std::make_unique<AudioParameterInt>(ParameterID { ids[Bits], 1 }, "Bits", 0, 24, 12, bitsText),
             onOff(DcShift, "DC Shift", false),
             num(Dither, "Dither", 0, 100, 0, "%"),
             num(Rate, "Rate", 44, 44100, 26040, "Hz", true),
             num(Jitter, "Jitter", 0, 100, 0, "%"),
             onOff(ApproxOn, "Anti-Alias On", true),
             num(ApproxDev, "Anti-Alias", -100, 100, 0, "+%"),
             onOff(ImagesOn, "Anti-Image On", false),
             num(ImagesShift, "Anti-Image", 0, 100, 0, "%"),
             choice(FType, "Filter Type", { "OFF", "LP", "BP", "HP", "BR" }, 0),
             choice(FOrder, "Filter Position", { "Pre", "Post" }, 1),
             num(Cutoff, "Cutoff", 20, 20000, 20000, "Hz", true),
             num(Reso, "Resonance", 0, 100, 0, "%"),
             num(Mix, "Mix", 0, 100, 100, "%"),
             num(Output, "Output", -24, 12, 0, "dB"),
             onOff(Bypass, "Bypass", false),
             std::make_unique<AudioParameterBool>(ParameterID { ids[AutoGain], 2 }, "Auto Gain", false),
             num(Loss, "Loss", 0, 100, 0, "%"),
             num(Speed, "Speed", 0, 100, 100, "%"),
             num(Drop, "Packet Loss", 0, 100, 0, "%"),
             choice(Fill, "Packets", { "drop", "repeat" }, 0),
             choice(Keep, "Delta", { "off", "on" }, 0),
             choice(Ear, "Weighting", { "perceptual", "flat" }, 0),
             num(Gate, "Gate", -96, 0, -96, "gate"),
             choice(Stereo, "Stereo Mode", { "stereo", "joint", "mono" }, 0),
             num(LowCut, "Low Cut", 20, 20000, 20, "Hz", true),
             num(HighCut, "High Cut", 20, 20000, 20000, "Hz", true),
             choice(Slope, "Filter Slope", { "6 dB", "12 dB", "18 dB", "24 dB", "36 dB", "48 dB", "72 dB", "96 dB" }, 3),
             onOff(Invert, "Filter Invert", false),
             num(Auto, "Auto Gain Amount", 0, 100, 100, "%"),
             num(CrushAmt, "Crush", 0, 100, 0, "%"),
             num(LossAmt, "Loss", 0, 100, 0, "%"),
             std::make_unique<AudioParameterFloat>(ParameterID { ids[DjFilter], 4 }, "Filter", filterRange, 0.0f, AudioParameterFloatAttributes()
                                                       .withStringFromValueFunction([](float v, int) { return String(rust::macros::formatDjFilter((double) v)); })
                                                       .withValueFromStringFunction(parseDjFilter)),
             choice(LossStyle, "Loss Style", { "repeat", "silence", "smear" }, 2) };
}

// Minimum-phase lowpass sampled `over` times per host sample over `taps` samples: its impulse (unit DC gain per host
// sample) and its integral, the minBLEP step (0 -> 1). Blackman-Harris windowed sinc whose stopband starts at the host
// Nyquist, made minimum phase through the real cepstrum (Oppenheim & Schafer).
struct Kernel
{
    std::vector<double> impulse, step;
    double delay = 0; // host samples, the impulse's first moment
};
const Kernel& kernel()
{
    static const Kernel table = [] {
        constexpr int n = taps * over;
        constexpr double cutoff = 0.5 - 4.0 / taps;
        std::vector<std::complex<double>> x(16 * n);
        for (int i = 0; i <= n; ++i)
        {
            const double t = (double) i / over - taps / 2.0, w = 2 * pi * i / n;
            x[(size_t) i] = (0.35875 - 0.48829 * std::cos(w) + 0.14128 * std::cos(2 * w) - 0.01168 * std::cos(3 * w))
                            * (std::abs(t) < 1e-12 ? 2 * cutoff : std::sin(2 * pi * cutoff * t) / (pi * t));
        }
        rust::fft(x, false);
        for (auto& c : x)
            c = std::log(std::max(std::abs(c), 1e-12));
        rust::fft(x, true);
        for (size_t i = 1; i < x.size() / 2; ++i)
            x[i] *= 2, x[x.size() - i] = 0;
        rust::fft(x, false);
        for (auto& c : x)
            c = std::exp(c);
        rust::fft(x, true);
        Kernel k { std::vector<double>(n + 2, 0.0), std::vector<double>(n + 2, 1.0) };
        double sum = 0, acc = 0;
        for (int i = 0; i <= n; ++i)
            sum += x[(size_t) i].real();
        for (int i = 0; i <= n; ++i)
        {
            k.impulse[(size_t) i] = x[(size_t) i].real() * over / sum;
            k.step[(size_t) i] = (acc + 0.5 * x[(size_t) i].real()) / sum, acc += x[(size_t) i].real();
        }
        for (int i = 0; i <= n; ++i)
            k.delay += k.impulse[(size_t) i] / over * i / over;
        return k;
    }();
    return table;
}

using rust::Coef, rust::svf, rust::Svf, rust::Band, rust::approxK, rust::imagesK, rust::knee, rust::soft, rust::clip;
double clipIntegral(double x)
{
    const double a = std::abs(x), u = (a - knee) / soft;
    return a <= knee ? 0.5 * a * a : knee * a - 0.5 * knee * knee
        + soft * soft * (u + std::log1p(std::exp(-2 * u)) - std::log(2.0));
}

double lerp(const double* table, double p)
{
    const int i = (int) p;
    return table[i] + (p - i) * (table[i + 1] - table[i]);
}

struct Frame
{
    double v[numSmoothed] {}, inc = 1, dcCoef = 0, jitCoef = 0, jitNorm = 0, lsb = 0, half = 0, gLow = 0, gHigh = 0, lag = 0;
    Coef approx[4], images[2], filter;
    int bits = 0, ladderBits = 0;
    bool tread = false, identity = false;
};

struct BlepWeights { double h[taps], b[taps]; int h0 = 0; bool tick = false; };

struct Channel
{
    Svf pre, post, approx[4], images[2];
    double adcPrev = 0, adcPrevD = 0, hist[taps] {}, ring[taps] {}, phase = 0, held = 0, dc = 0, jw = 0, into = 0;
    const double *impulse = kernel().impulse.data(), *blep = kernel().step.data();
    int pos = 0;
    uint32 seed = 1;

    double random() { return (double) ((seed = seed * 1664525u + 1013904223u) >> 8) * 0x1p-24; }
    double filter(Svf& s, double x, const Frame& f)
    {
        const auto o = s.run(x, f.filter);
        return f.v[SDry] * x + f.v[SLP] * o[0] + f.v[SBP] * f.filter.k * o[1] + f.v[SHP] * o[2];
    }
    double convert(double v, const Frame& f)
    {
        double q = v;
        if (f.bits > 0)
        {
            static constexpr double ladder[] = { 0.6, -0.4, 0.3, -0.2 };
            const double lsb = f.lsb, half = f.half;
            const double u = (v + f.v[SDither] * lsb * (random() - 0.5)) / lsb;
            const double k = jlimit(-half, half - 1, f.tread ? std::round(u) : std::floor(u));
            q = (k + (f.tread ? 0 : 0.5)) * lsb;
            for (int j = 0; j < f.ladderBits; ++j)
                q += (((uint32) (int) k >> (f.bits - 1 - j)) & 1) * ladder[j] * lsb;
        }
        dc += f.dcCoef * (q - v - dc);
        return q;
    }
    void buildBlep(BlepWeights& w, double d) const
    {
        w.tick = true, w.h0 = d > 0 ? 1 : 0;
        for (int j = w.h0; j < taps; ++j)
            w.h[j] = lerp(impulse, (j - d) * over);
        for (int j = 0; j < taps; ++j)
            w.b[j] = lerp(blep, (j + d) * over) - 1;
    }
    double process(double x, const Frame& f, Band& band, int channel, const BlepWeights* reuse, BlepWeights* store)
    {
        const double a = jlimit(-64.0, 64.0, x * f.v[SPre]), aD = clipIntegral(a), plain = clip(a);
        const double adaa = std::abs(a - adcPrev) < 1e-6 ? clip(0.5 * (a + adcPrev)) : (aD - adcPrevD) / (a - adcPrev);
        adcPrev = a, adcPrevD = aD;
        double y = plain + f.v[SClip] * (adaa - plain);
        y += (1 - f.v[SOrder]) * (filter(pre, y, f) - y);
        if (!band.idle()) y = band.run(channel, y);
        into = y;
        y = convert(y, f);
        double lp = y;
        for (int k = 0; k < 4; ++k)
            lp = approx[k].run(lp, f.approx[k])[0];
        y += f.v[SApprox] * (lp - y);

        hist[pos] = y;
        jw += f.jitCoef * (2 * random() - 1 - jw);
        const double inc = jmin(1.0, f.inc * (1 + 0.03 * f.v[SJitter] * jlimit(-1.0, 1.0, jw * f.jitNorm)));
        if (f.identity)
            phase = 0, held = y;
        else if ((phase += inc) >= 1)
        {
            phase -= 1;
            const double d = phase / inc, old = held;
            BlepWeights local;
            if (store != nullptr)
                buildBlep(*store, d);
            else if (reuse == nullptr || !reuse->tick)
                buildBlep(local, d);
            const auto& w = store != nullptr ? *store : reuse != nullptr && reuse->tick ? *reuse : local;
            double v = 0;
            for (int j = w.h0; j < taps; ++j)
                v += hist[(pos - j + taps) & ringMask] * w.h[j];
            held = v;
            for (int j = 0; j < taps; ++j)
                ring[(pos + j) & ringMask] += (held - old) * w.b[j];
        }
        y = held + ring[pos];
        ring[pos] = 0, pos = (pos + 1) & ringMask;

        lp = y;
        for (int k = 0; k < 2; ++k)
            lp = images[k].run(lp, f.images[k])[0];
        y += f.v[SImages] * (lp - y);
        y -= dc;
        return y + f.v[SOrder] * (filter(post, y, f) - y);
    }
};

std::unique_ptr<XmlElement> decode(std::string_view x) { return rust::isFlatRustXml(x) ? XmlDocument::parse(String::fromUTF8(x.data(), (int) x.size())) : nullptr; }
std::optional<double> number(const String& t)
{
    std::istringstream in(t.toStdString());
    in.imbue(std::locale::classic());
    double v = 0;
    return in >> v && std::isfinite(v) && (in >> std::ws).eof() ? std::optional(jlimit(-1.0e6, 1.0e6, v)) : std::nullopt;
}
} // namespace

void rust::fft(std::vector<std::complex<double>>& x, bool inverse)
{
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        if (i < (j ^= bit))
            std::swap(x[i], x[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto a = x[i + k], b = x[i + k + len / 2] * std::polar(1.0, (inverse ? 2 : -2) * pi * (double) k / (double) len);
                x[i + k] = a + b, x[i + k + len / 2] = a - b;
            }
    if (inverse)
        for (auto& c : x)
            c /= (double) n;
}

struct RustProcessor::Dsp
{
    std::array<std::atomic<float>*, numParams> raw {};
    std::array<SmoothedValue<double>, numSmoothed> smooth;
    std::array<Channel, 2> ch;
    Band bandPre, bandPost;
    rust::Codec codec;
    std::vector<float> dryRing[2], cutRing, preRing, heldRing;
    int ringMask2 = 0, warm = 0;
    uint32 ringAt = 0;
    double engaged = 0, engageStep = 0;
    double gateEnv = 0, gateGain = 1, gateCoef = 0, gateAttack = 0, gateRelease = 0;
    double driveEnv1 = 0, driveEnv2 = 0, driveEnvCoef = 0, driveEnvRef = 0, driveEnvGate = 0, driveTrimMinRatio = 0, driveTrimMaxRatio = 0;
    double fs = 48000, clipOn = 0;
    double dcCoef = 0, jitCoef = 0, jitNorm = 0;
    std::array<double, 7> coefKeys {};
    Frame cached;
    bool coefValid = false;
    int clipHold = 0;
    int hot = 0;

    void bindSampleRate(double sr)
    {
        fs = sr > 0 && sr < 1.0e7 ? sr : 48000.0;
        dcCoef = jmin(1.0, 2 * pi * 5 / fs);
        jitCoef = 1 - std::exp(-2 * pi * 30 / fs), jitNorm = 0.5 / std::sqrt(jitCoef / (3 * (2 - jitCoef)));
        clipHold = (int) (0.25 * fs), coefValid = false;
        codec.prepare(jmin(fs, 400000.0));
        ringMask2 = 2 * codec.latency - 1;
        for (auto& r : dryRing) r.assign((size_t) (2 * codec.latency), 0.0f);
        for (auto* r : { &cutRing, &heldRing }) r->assign((size_t) (2 * codec.latency), 0.0f);
        preRing.assign((size_t) (4 * codec.latency), 0.0f);
        engageStep = 1 / (0.02 * fs);
        gateCoef = 1 - std::exp(-1 / (0.005 * fs)), gateAttack = 1 - std::exp(-1 / (0.001 * fs)), gateRelease = 1 - std::exp(-1 / (0.08 * fs));
        driveEnvCoef = 1.0 - std::exp(-1.0 / (rust::macros::Curve::DRIVE_ENV_TAU * fs));
        driveEnvRef = std::pow(10.0, rust::macros::Curve::DRIVE_ENV_REF_DB / 10.0);
        driveEnvGate = std::pow(10.0, rust::macros::Curve::DRIVE_ENV_GATE_DB / 10.0);
        driveTrimMinRatio = std::pow(10.0, -rust::macros::Curve::DRIVE_TRIM_MAX / 10.0);
        driveTrimMaxRatio = std::pow(10.0, rust::macros::Curve::DRIVE_TRIM_MAX / 10.0);
        driveEnv1 = driveEnvRef, driveEnv2 = driveEnvRef;
    }
    double param(int i) const noexcept { return (double) raw[(size_t) i]->load(); }
    rust::macros::Derived derived() const noexcept
    {
        rust::macros::MacroInput in;
        in.preamp = param(Preamp);
        in.stereo = param(Stereo);
        in.crushAmt = param(CrushAmt);
        in.lossAmt = param(LossAmt);
        in.lossStyle = param(LossStyle);
        in.djFilter = param(DjFilter);
        in.mix = param(Mix);
        in.output = param(Output);
        return rust::macros::deriveParams(in);
    }
    bool codecWanted() const noexcept
    {
        const auto m = derived();
        return m.loss > 0.0 || m.drop > 0.0;
    }
    int bandConfig(bool pre, const rust::macros::Derived& m) const noexcept
    {
        return (m.fOrder == 0) == pre ? rust::bandConfig(m.lowCut, m.highCut, m.slope, m.invert != 0) : 0;
    }
    void reset()
    {
        coefValid = false;
        const auto m = derived();
        for (uint32 c = 0; c < 2; ++c)
            ch[c] = Channel(), ch[c].seed = 0x9e3779b9u * (c + 1);
        bandPre.reset(fs, bandConfig(true, m)), bandPost.reset(fs, bandConfig(false, m));
        codec.reset();
        for (auto& r : dryRing) std::fill(r.begin(), r.end(), 0.0f);
        for (auto* r : { &cutRing, &preRing, &heldRing }) std::fill(r->begin(), r->end(), 0.0f);
        ringAt = 0, warm = 0, engaged = (m.loss > 0.0 || m.drop > 0.0) ? 1 : 0;
        gateEnv = 0, gateGain = 1;
        driveEnv1 = driveEnvRef, driveEnv2 = driveEnvRef;
        targets(true, m);
    }
    void targets(bool jump, const rust::macros::Derived& m)
    {
        const int type = m.fType;
        const double t[numSmoothed] = { Decibels::decibelsToGain(m.preamp), std::log2(m.rate), m.dither / 100.0, m.jitter / 100.0, (double) m.approxOn,
                                        m.approxDev / 100.0, (double) m.imagesOn, m.imagesShift / 100.0, std::log2(m.cutoff), m.reso / 100.0, (double) m.fOrder,
                                        m.mix / 100.0, Decibels::decibelsToGain(m.output), param(Bypass), type == 0 ? 1.0 : 0.0,
                                        type == 1 || type == 4 ? 1.0 : 0.0, type == 2 ? 1.0 : 0.0, type == 3 || type == 4 ? 1.0 : 0.0, clipOn, (double) m.autoGain * (m.autoAmt / 100.0),
                                        m.loss / 100.0, m.drop / 100.0, m.stereo > 1 ? 1.0 : 0.0, std::log2(m.lowCut), std::log2(m.highCut),
                                        Decibels::decibelsToGain(rust::macros::driveCompDb(m.preamp)),
                                        rust::macros::driveTrimWeight(m.preamp) };
        for (int k = 0; k < numSmoothed; ++k)
            jump ? smooth[(size_t) k].setCurrentAndTargetValue(t[k]) : smooth[(size_t) k].setTargetValue(t[k]);
    }
    void next(Frame& f)
    {
        for (int k = 0; k < numSmoothed; ++k)
            f.v[k] = smooth[(size_t) k].getNextValue();
        const std::array<double, 7> keys { f.v[SRate], f.v[SDev], f.v[SShift], f.v[SCut], f.v[SReso], f.v[SLow], f.v[SHigh] };
        if (!(coefValid && keys == coefKeys))
        {
            const double fr = jmin(fs, std::exp2(f.v[SRate])), nyquist = 0.49 * fs;
            auto g = [&](double hz) { return std::tan(pi * jmin(nyquist, hz) / fs); };
            cached.inc = fr / fs;
            const double ga = g(0.5 * fr * std::exp2(f.v[SDev])), gi = g(0.5 * fr * std::exp2(2 * f.v[SShift]));
            for (int k = 0; k < 4; ++k)
                cached.approx[k] = svf(ga, approxK[k]);
            for (int k = 0; k < 2; ++k)
                cached.images[k] = svf(gi, imagesK[k]);
            cached.filter = svf(g(std::exp2(f.v[SCut])), 2 * std::pow(40.0, -f.v[SReso]));
            cached.lag = (approxK[0] + approxK[1] + approxK[2] + approxK[3]) / (pi * fr * std::exp2(f.v[SDev]));
            cached.gLow = g(std::exp2(f.v[SLow])), cached.gHigh = g(std::exp2(f.v[SHigh]));
            coefKeys = keys, coefValid = true;
        }
        f.inc = cached.inc, f.identity = f.inc >= 1 - 1e-9 && f.v[SJitter] <= 0, f.dcCoef = dcCoef;
        std::copy(std::begin(cached.approx), std::end(cached.approx), f.approx);
        std::copy(std::begin(cached.images), std::end(cached.images), f.images);
        f.filter = cached.filter, f.gLow = cached.gLow, f.gHigh = cached.gHigh, f.lag = f.v[SApprox] * cached.lag;
    }

    float run(float* const x[2], int channels, int n, bool driven, rust::Scope& scopeFeed, uint32_t w)
    {
        auto& d = *this;
        const auto m = d.derived();
        d.targets(false, m);
        Frame f;
        f.bits = m.bits, f.tread = m.dcShift != 0;
        if (f.bits > 0)
            f.lsb = std::ldexp(1.0, 1 - f.bits), f.half = std::ldexp(1.0, f.bits - 1), f.ladderBits = jmin(4, f.bits);
        f.jitCoef = d.jitCoef, f.jitNorm = d.jitNorm;
        const bool codecWanted = m.loss > 0.0 || m.drop > 0.0;
        const int configPre = d.bandConfig(true, m), configPost = d.bandConfig(false, m), latency = d.codec.latency;
        const double gateDb = m.gate, gateOpen = gateDb <= -96 ? -1 : std::pow(10.0, gateDb / 10);
        rust::CodecSettings cs;
        cs.speed = m.speed / 100.0, cs.hold = m.fill != 0, cs.kept = m.keep != 0, cs.flat = m.ear != 0, cs.stereo = m.stereo;
        float peak = 0;
        for (int i = 0; i < n && channels > 0; ++i)
        {
            bool loud = false;
            for (int c = 0; c < channels; ++c) loud = loud || !(std::abs(x[c][i]) <= knee);
            d.hot = loud ? d.clipHold : jmax(0, d.hot - 1);
            d.clipOn = driven || d.hot > 0 ? 1 : 0;
            d.smooth[SClip].setTargetValue(d.clipOn);
            d.next(f);
            d.bandPre.next(configPre, f.gLow, f.gHigh, f.v[SReso]), d.bandPost.next(configPost, f.gLow, f.gHigh, f.v[SReso]);
            const double on = 1 - f.v[SBypass], mix = f.v[SMix] * on, gain = 1 + on * (f.v[SOut] - 1);
            BlepWeights shared;
            const bool locked = channels == 2 && exactlyEqual(f.v[SJitter], 0.0) && exactlyEqual(d.ch[0].phase, d.ch[1].phase);
            double dry[2] {}, y[2] {}, loudest = 0, instE = 0;
            for (int c = 0; c < channels; ++c)
            {
                dry[c] = std::isfinite(x[c][i]) ? jlimit(-1000.0f, 1000.0f, x[c][i]) : 0.0f;
                const double s2 = dry[c] * dry[c];
                loudest = jmax(loudest, s2);
                instE += s2;
            }
            instE = jmin(4.0, instE / (double) channels);
            if (instE >= d.driveEnvGate)
                d.driveEnv1 += d.driveEnvCoef * (instE - d.driveEnv1);
            d.driveEnv2 += d.driveEnvCoef * (d.driveEnv1 - d.driveEnv2);
            const double trimW = f.v[SDriveTrimW];
            const double driveTrim = trimW > 0.0
                ? 1.0 + trimW * (std::sqrt(jlimit(d.driveTrimMinRatio, d.driveTrimMaxRatio, d.driveEnv2 / d.driveEnvRef)) - 1.0)
                : 1.0;
            const double wet = (1.0 + f.v[SAuto] * (1.0 / f.v[SPre] - 1.0)) * f.v[SDriveComp] * driveTrim;
            const float rawL = (float) dry[0], rawR = (float) dry[channels > 1 ? 1 : 0];
            const double mono = channels == 2 ? f.v[SMono] : 0, middle = 0.5 * (dry[0] + dry[1]);
            float cut = 0, pre = 0, held = 0;
            for (int c = 0; c < channels; ++c)
            {
                const double x0 = mono > 0 ? dry[c] + mono * (middle - dry[c]) : dry[c];
                if (const float t = rust::clipped(x0 * f.v[SPre]); std::abs(t) > std::abs(cut)) cut = t;
                y[c] = d.ch[(size_t) c].process(x0, f, d.bandPre, c, locked && c == 1 ? &shared : nullptr, locked && c == 0 ? &shared : nullptr);
                pre += (float) d.ch[(size_t) c].into / (float) channels, held += (float) (d.ch[(size_t) c].held - d.ch[(size_t) c].dc) / (float) channels;
            }
            d.gateEnv += d.gateCoef * (loudest - d.gateEnv);
            const double open = d.gateEnv >= gateOpen ? 1 : 0;
            d.gateGain += (open > d.gateGain ? d.gateAttack : d.gateRelease) * (open - d.gateGain);
            if (d.gateGain > 0.99999) d.gateGain = 1;
            if (d.gateGain < 1)
                for (int c = 0; c < channels; ++c) y[c] *= d.gateGain;
            const auto at = (size_t) (d.ringAt & (uint32) d.ringMask2), late = (size_t) ((d.ringAt - (uint32) latency) & (uint32) d.ringMask2);
            ++d.ringAt;
            double coded[2] {}, gone[2] {};
            auto mark = rust::Codec::clean;
            if (codecWanted || d.engaged > 0)
            {
                cs.loss = f.v[SLoss], cs.drop = f.v[SDrop], cs.jitter = f.v[SJitter], cs.autoGain = f.v[SAuto];
                mark = d.codec.process(y, coded, gone, channels, cs);
                d.warm = jmin(d.warm + 1, latency);
                d.engaged = jlimit(0.0, 1.0, d.engaged + (codecWanted && d.warm >= latency ? d.engageStep : codecWanted ? 0.0 : -d.engageStep));
            }
            else
                d.codec.idle(y, channels), d.warm = 0;
            const double e = d.engaged;
            if (d.gateGain < 0.5 || mix <= 0) cut = 0;
            d.cutRing[at] = cut;
            d.preRing[(size_t) ((d.ringAt - 1) & (uint32) (4 * latency - 1))] = pre * (float) d.gateGain, d.heldRing[at] = held * (float) d.gateGain;
            if (e > 0.5) cut = d.cutRing[late];
            const double lag = f.lag * d.fs + (f.identity ? 0 : kernel().delay);
            const auto crush = e > 0.5 ? late : at, into = (size_t) ((d.ringAt - 1 - (e > 0.5 ? (uint32) latency : 0u) - (uint32) jmin(2.0 * latency - 1, lag + 0.5)) & (uint32) (4 * latency - 1));
            for (int c = 0; c < channels; ++c)
            {
                auto& ring = d.dryRing[c];
                const double delayed = ring[late];
                ring[at] = (float) dry[c];
                if (e > 0)
                    dry[c] += e * (delayed - dry[c]), y[c] += e * (coded[c] - y[c]);
            }
            float in = 0, out = 0, lost = 0, outputClip = 0;
            for (int c = 0; c < channels; ++c)
            {
                if (!d.bandPost.idle()) y[c] = d.bandPost.run(c, y[c]);
                x[c][i] = (float) ((dry[c] + mix * (y[c] * wet - dry[c])) * gain);
                in += (float) dry[c] / (float) channels, out += x[c][i] / (float) channels, peak = jmax(peak, std::abs(x[c][i]));
                if (const float t = std::abs(x[c][i]); t > 1 && 20 * std::log10(t) > std::abs(outputClip)) outputClip = std::copysign(20 * std::log10(t), x[c][i]);
                lost += (float) (e * gone[c] * wet) / (float) channels;
            }
            scopeFeed.push(w + (uint32_t) i, in, out, lost, e > 0.5 ? (uint8_t) mark : (uint8_t) 0, cut, outputClip,
                           mix > 0 ? d.preRing[into] : in, mix > 0 ? d.heldRing[crush] : in, rawL, rawR);
        }
        return peak;
    }
};

RustProcessor::RustProcessor(File directory)
    : AudioProcessor(BusesProperties().withInput("Input", AudioChannelSet::stereo()).withOutput("Output", AudioChannelSet::stereo())),
      apvts(*this, nullptr, "RUST", layout()), presetDirectory(std::move(directory)), dsp(std::make_unique<Dsp>())
{
    for (int i = 0; i < numParams; ++i)
        dsp->raw[(size_t) i] = apvts.getRawParameterValue(ids[i]);
    for (int i : { LossAmt }) apvts.addParameterListener(ids[i], this);
    // Start on the site's init preset while preserving the host's parameter reset values.
    setCurrentProgram(0);
}

RustProcessor::~RustProcessor()
{
    for (int i : { LossAmt }) apvts.removeParameterListener(ids[i], this);
    cancelPendingUpdate();
}

bool RustProcessor::codecOn() const { return dsp->codecWanted(); }
rust::macros::Derived RustProcessor::derivedParams() const { return dsp->derived(); }
RustProcessor::DriveEnvState RustProcessor::driveEnvState() const { return { dsp->driveEnv1, dsp->driveEnv2, dsp->driveEnvRef }; }
void RustProcessor::values(float* to) const
{
    for (int i = 0; i < numParams; ++i) to[i] = dsp->raw[(size_t) i]->load();
}
void RustProcessor::updateLatency()
{
    if (const int n = codecOn() ? dsp->codec.latency : 0; n != getLatencySamples()) setLatencySamples(n);
}
void RustProcessor::handleAsyncUpdate() { updateLatency(); }
void RustProcessor::parameterChanged(const String&, float)
{
    if ((codecOn() ? dsp->codec.latency : 0) == getLatencySamples()) return;
    if (auto* mm = MessageManager::getInstanceWithoutCreating(); mm != nullptr && mm->isThisTheMessageThread()) updateLatency();
    else triggerAsyncUpdate();
}

AudioProcessorParameter* RustProcessor::getBypassParameter() const { return apvts.getParameter(ids[Bypass]); }

bool RustProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet();
    return in == l.getMainOutputChannelSet() && (in == AudioChannelSet::mono() || in == AudioChannelSet::stereo());
}

void RustProcessor::prepareToPlay(double fs, int)
{
    auto& d = *dsp;
    d.bindSampleRate(fs);
    sampleRate = d.fs;
    for (int k = 0; k < numSmoothed; ++k)
        d.smooth[(size_t) k].reset(d.fs, (k == SDriveComp || k == SDriveTrimW) ? 0.04 : 0.02);
    updateLatency();
    resetPending = true;
}

void RustProcessor::processBlock(AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples(), channels = jmin(2, getTotalNumInputChannels(), buffer.getNumChannels());
    for (int c = channels; c < buffer.getNumChannels(); ++c)
        buffer.clear(c, 0, n);
    auto& d = *dsp;
    const bool driven = d.raw[Preamp]->load() > 0;
    if (resetPending.exchange(false, std::memory_order_acquire))
        d.hot = 0, d.clipOn = driven ? 1 : 0, d.reset(), scope.origin.store(scope.write.load(std::memory_order_relaxed), std::memory_order_relaxed);
    float* x[2] = { channels > 0 ? buffer.getWritePointer(0) : nullptr, channels > 1 ? buffer.getWritePointer(1) : nullptr };
    const auto w = scope.write.load(std::memory_order_relaxed);
    const float peak = d.run(x, channels, n, driven, scope, w);
    scope.write.store(w + (uint32_t) n, std::memory_order_release);
    scope.loudest(peak);
}

struct RustProcessor::Transaction
{
    RustProcessor& p;
    const ScopedLock writer;
    const bool outer;
    explicit Transaction(RustProcessor& owner) : p(owner), writer(p.txLock), outer(!p.busy)
    {
        if (const ScopedLock sl(p.stateLock); outer)
            p.serialize(p.committed), p.busy = true;
    }
    ~Transaction() { const ScopedLock sl(p.stateLock); p.busy = p.busy && !outer; }
};

void RustProcessor::getStateInformation(MemoryBlock& dest) { const ScopedLock sl(stateLock); busy ? (void) (dest = committed) : serialize(dest); }

void RustProcessor::serialize(MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty("stateVersion", stateVersion, nullptr);
    state.setProperty("preset", preset.load(), nullptr);
    if (preset < 0 && userName.isNotEmpty())
        state.setProperty("presetName", userName, nullptr);
    state.setProperty("ab", ab.load(), nullptr);
    for (int k = 0; k < 2; ++k)
        if (!slots[k].empty())
        {
            std::ostringstream t;
            t.imbue(std::locale::classic()), t.precision(9), t << slotPreset[k] << ';';
            for (const float& v : slots[k])
                t << v << (&v == &slots[k].back() ? "" : ",");
            state.setProperty(k == 0 ? "slotA" : "slotB", String(t.str()), nullptr);
            state.setProperty(k == 0 ? "slotNameA" : "slotNameB", slotName[k], nullptr);
        }
    if (editorWidth > 0)
        state.setProperty("editorWidth", editorWidth.load(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, dest);
}

bool rust::isFlatRustXml(std::string_view xml)
{
    if (xml.size() > 1 << 20 || !CharPointer_UTF8::isValidString(xml.data(), (int) xml.size()))
        return false;
    size_t pos = 0;
    auto skip = [&] { while (pos < xml.size() && std::string_view(" \t\r\n").find(xml[pos]) != std::string_view::npos) ++pos; };
    auto name = [&] {
        const size_t start = pos;
        auto first = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':'; };
        if (pos < xml.size() && first(xml[pos]))
            while (++pos < xml.size() && (first(xml[pos]) || (xml[pos] >= '0' && xml[pos] <= '9') || xml[pos] == '-' || xml[pos] == '.')) {}
        return xml.substr(start, pos - start);
    };
    std::string_view stack[2];
    int depth = 0;
    bool complete = false, declaration = false;
    skip();
    while (pos < xml.size() && !complete)
    {
        if (xml[pos++] != '<' || pos == xml.size()) return false;
        const bool decl = xml[pos] == '?', closing = xml[pos] == '/';
        pos += decl || closing ? 1 : 0;
        const auto tag = name();
        if (tag.empty() || (decl && (declaration || depth != 0 || tag != "xml"))) return false;
        if (closing)
        {
            skip();
            if (depth == 0 || stack[depth - 1] != tag || pos == xml.size() || xml[pos++] != '>') return false;
            complete = --depth == 0;
        }
        else
        {
            std::vector<std::string_view> keys;
            for (;;)
            {
                const auto before = pos;
                skip();
                if (pos == xml.size()) return false;
                if (xml[pos] == '/' || xml[pos] == '>' || (decl && xml[pos] == '?')) break;
                if (pos == before) return false;
                const auto key = name();
                if (key.empty() || std::find(keys.begin(), keys.end(), key) != keys.end()) return false;
                keys.push_back(key);
                skip();
                if (pos == xml.size() || xml[pos++] != '=') return false;
                skip();
                if (pos == xml.size() || (xml[pos] != '\'' && xml[pos] != '"')) return false;
                const char quote = xml[pos++];
                while (pos < xml.size() && xml[pos] != quote)
                {
                    const auto c = (unsigned char) xml[pos++];
                    if (c == '<' || (c < 32 && c != 9 && c != 10 && c != 13)) return false;
                    if (c != '&') continue;
                    const auto end = xml.find(';', pos);
                    if (end == std::string_view::npos) return false;
                    const auto ref = xml.substr(pos, end - pos);
                    if (ref != "amp" && ref != "lt" && ref != "gt" && ref != "quot" && ref != "apos")
                    {
                        if (ref.empty() || ref[0] != '#') return false;
                        const bool hex = ref.size() > 1 && ref[1] == 'x';
                        const auto digits = ref.substr(hex ? 2 : 1);
                        if (digits.empty() || digits.size() > 7
                            || digits.find_first_not_of(hex ? "0123456789abcdefABCDEF" : "0123456789") != std::string_view::npos)
                            return false;
                        const auto code = std::stoul(std::string(digits), nullptr, hex ? 16 : 10);
                        if (!(code == 9 || code == 10 || code == 13 || (code >= 32 && code <= 0xd7ff) || (code >= 0xe000 && code <= 0xfffd) || (code >= 0x10000 && code <= 0x10ffff))) return false;
                    }
                    pos = end + 1;
                }
                if (pos++ == xml.size()) return false;
            }
            const bool empty = xml[pos] == '/';
            if ((decl || empty) && xml[pos++] != (decl ? '?' : '/')) return false;
            if (pos == xml.size() || xml[pos++] != '>') return false;
            if (decl) declaration = true;
            else
            {
                if (depth == 2 || (depth == 0 && tag != "RUST")) return false;
                stack[depth] = tag;
                depth += empty ? 0 : 1;
                complete = depth == 0;
            }
        }
        skip();
    }
    return complete && pos == xml.size();
}

void RustProcessor::applyParams(const XmlElement& state, bool bypass)
{
    const auto findParam = [&](const char* id) -> const XmlElement* {
        for (auto* e : state.getChildWithTagNameIterator("PARAM"))
            if (e->getStringAttribute("id") == id)
                return e;
        return nullptr;
    };

    bool hasMacros = false;
    for (int i : { CrushAmt, LossAmt, DjFilter, LossStyle })
        if (findParam(ids[i]) != nullptr)
            hasMacros = true;

    const int limit = hasMacros ? numParams : CrushAmt;
    for (int i = 0; i < limit; ++i)
    {
        if (i == Bypass && !bypass)
            continue;
        auto* p = apvts.getParameter(ids[i]);
        const XmlElement* c = findParam(ids[i]);
        const auto v = number(c != nullptr ? c->getStringAttribute("value") : String());
        p->setValueNotifyingHost(v ? p->convertTo0to1(p->getNormalisableRange().snapToLegalValue((float) *v))
                                   : c == nullptr && i == AutoGain ? 0.0f : p->getDefaultValue());
    }

    // Legacy 0.1.x session migration: infer macro values from loaded legacy parameters.
    if (!hasMacros)
    {
        auto read = [&](int i) { return (double) apvts.getRawParameterValue(ids[i])->load(); };
        rust::macros::LegacyInput old;
        old.bits = read(Bits);
        old.rate = read(Rate);
        old.loss = read(Loss);
        old.speed = read(Speed);
        old.drop = read(Drop);
        old.fill = read(Fill);
        old.fType = read(FType);
        old.cutoff = read(Cutoff);
        old.lowCut = read(LowCut);
        old.highCut = read(HighCut);
        const auto migrated = rust::macros::migrateLegacyParams(old);
        const std::pair<int, float> targets[] {
            { CrushAmt,  (float) migrated.crushAmt },
            { LossAmt,   (float) migrated.lossAmt },
            { DjFilter,  (float) migrated.djFilter },
            { LossStyle, (float) migrated.lossStyle },
        };
        for (auto [i, val] : targets)
        {
            auto* p = apvts.getParameter(ids[i]);
            p->setValueNotifyingHost(p->convertTo0to1(p->getNormalisableRange().snapToLegalValue(val)));
        }
    }
}

void RustProcessor::setIdentity(int index, const String& name)
{
    const ScopedLock sl(stateLock);
    preset = index, userName = name;
}

void RustProcessor::setStateInformation(const void* data, int size)
{
    const auto* bytes = static_cast<const char*>(data);
    if (bytes == nullptr || size < 8 || ByteOrder::littleEndianInt(bytes) != 0x21324356 || ByteOrder::littleEndianInt(bytes + 4) > (uint32) size - 8)
        return;
    const auto tree = decode({ bytes + 8, ByteOrder::littleEndianInt(bytes + 4) });
    if (tree == nullptr)
        return;
    const Transaction transaction(*this);
    applyParams(*tree, true);
    for (int k = 0; k < 2; ++k)
    {
        const auto t = StringArray::fromTokens(tree->getStringAttribute(k == 0 ? "slotA" : "slotB"), ";,", "");
        slots[k].clear(), slotName[k] = tree->getStringAttribute(k == 0 ? "slotNameA" : "slotNameB");
        slotPreset[k] = (int) jlimit(-1.0, rust::numPresets - 1.0, number(t[0]).value_or(-1));
        for (int i = 1; i < t.size() && (t.size() == 17 || t.size() == 18 || t.size() == 31 || t.size() == numSound + 1); ++i)
            if (const auto v = number(t[i]); v && *v >= 0 && *v <= 1)
                slots[k].push_back((float) *v);
        if (t.size() == 17 && slots[k].size() == 16)
            slots[k].push_back(0);
        if ((t.size() == 17 || t.size() == 18 || t.size() == 31) && (slots[k].size() == 17 || slots[k].size() == 30))
            for (int i = (int) slots[k].size(); i < numSound; ++i)
                slots[k].push_back(apvts.getParameter(ids[sound(i)])->getDefaultValue());
        if (slots[k].size() != (size_t) numSound)
            slots[k].clear();
    }
    ab = number(tree->getStringAttribute("ab")).value_or(0) > 0.5 ? 1 : 0;
    editorWidth = (int) jlimit(0.0, 4096.0, number(tree->getStringAttribute("editorWidth")).value_or(0));
    setIdentity((int) jlimit(-1.0, rust::numPresets - 1.0, number(tree->getStringAttribute("preset")).value_or(-1)), tree->getStringAttribute("presetName"));
}

// ================================ Factory presets (Rust 0.2.0 fitted macros, exact names/order/groups) ================================
// Columns: { name, preamp, stereo, crushAmt, lossAmt, lossStyle, djFilter, mix, output }
// Identical to site/public/js/rust-macros.js RUST_PRESETS and presets-fit.json.
constexpr rust::Preset rust::presets[numPresets] = {
    { "init", 0.0f, 0.0f, 17.0f, 0.0f, 2.0f, 0.0f, 100.0f, 0.0f },
    { "12\xc2\xb7" "26k dusty", 4.0f, 0.0f, 24.0f, 0.0f, 0.0f, -14.1f, 100.0f, -5.0f },
    { "12\xc2\xb7" "40k warm", 6.0f, 0.0f, 17.0f, 0.0f, 0.0f, -4.4f, 100.0f, -8.0f },
    { "8\xc2\xb7" "22k grit", 9.0f, 0.0f, 17.0f, 0.0f, 0.0f, 0.0f, 100.0f, -13.0f },
    { "16\xc2\xb7" "40k clean", 0.0f, 0.0f, 5.2f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f },
    { "10\xc2\xb7" "dark", 3.0f, 0.0f, 28.0f, 0.0f, 0.0f, -31.0f, 100.0f, -3.0f },
    { "12\xc2\xb7" "32k punch", 12.0f, 0.0f, 17.0f, 0.0f, 0.0f, 0.0f, 100.0f, -18.0f },
    { "8\xc2\xb7" "11k crunch", 6.0f, 0.0f, 55.0f, 0.0f, 0.0f, 0.0f, 100.0f, -10.0f },
    { "12\xc2\xb7" "26k tread", 2.0f, 0.0f, 24.0f, 0.0f, 0.0f, -15.0f, 100.0f, -3.0f },
    { "8\xc2\xb7" "16k fold", 4.0f, 0.0f, 42.0f, 0.0f, 0.0f, 0.0f, 100.0f, -7.0f },
    { "6\xc2\xb7" "8k toy", 6.0f, 0.0f, 76.9f, 0.0f, 0.0f, 0.0f, 100.0f, -12.0f },
    { "14\xc2\xb7" "44k glue", 5.0f, 0.0f, 18.0f, 0.0f, 0.0f, 0.0f, 100.0f, -7.0f },
    { "12\xc2\xb7" "20k thick", 8.0f, 0.0f, 27.0f, 0.0f, 0.0f, -20.0f, 100.0f, -11.0f },
    { "drums \xc2\xb7" " crunch bus", 10.0f, 0.0f, 17.0f, 0.0f, 0.0f, 0.0f, 42.5f, -8.7f },
    { "drums \xc2\xb7" " break dust", 6.0f, 0.0f, 25.0f, 0.0f, 0.0f, -16.3f, 100.0f, -8.0f },
    { "bass \xc2\xb7" " warm 12", 8.0f, 0.0f, 8.0f, 0.0f, 0.0f, -28.0f, 100.0f, -11.0f },
    { "bass \xc2\xb7" " sub grit", 14.0f, 0.0f, 39.0f, 0.0f, 0.0f, -39.1f, 23.0f, -9.7f },
    { "keys \xc2\xb7" " lo-fi", 4.0f, 0.0f, 34.0f, 0.0f, 0.0f, -27.5f, 100.0f, -4.0f },
    { "vocal \xc2\xb7" " radio", 10.0f, 0.0f, 38.0f, 0.0f, 0.0f, 63.0f, 100.0f, -12.0f },
    { "vocal \xc2\xb7" " phone", 6.0f, 0.0f, 38.0f, 0.0f, 0.0f, 64.0f, 100.0f, -7.0f },
    { "hats \xc2\xb7" " sizzle", 0.0f, 0.0f, 54.4f, 0.0f, 0.0f, 83.0f, 50.0f, -2.0f },
    { "pad \xc2\xb7" " drift", 2.0f, 0.0f, 29.0f, 0.0f, 0.0f, -22.0f, 100.0f, -2.0f },
    { "fx \xc2\xb7" " alias sweep", 0.0f, 0.0f, 77.0f, 0.0f, 0.0f, 0.0f, 100.0f, -3.0f },
    { "fx \xc2\xb7" " 700 hz wreck", 12.0f, 0.0f, 99.0f, 0.0f, 0.0f, -33.0f, 100.0f, -20.0f },
    { "mix \xc2\xb7" " parallel crush", 12.0f, 0.0f, 39.0f, 0.0f, 0.0f, 0.0f, 11.9f, -2.6f },
    { "256k stream", 0.0f, 0.0f, 0.0f, 3.2f, 1.0f, 0.0f, 100.0f, 0.0f },
    { "128k stream", 0.0f, 1.0f, 0.0f, 9.3f, 1.0f, 0.0f, 100.0f, 0.0f },
    { "64k stream", 0.0f, 1.0f, 17.0f, 14.4f, 2.0f, -9.3f, 100.0f, 0.0f },
    { "56k stream", 3.0f, 0.0f, 32.0f, 58.0f, 0.0f, -24.0f, 100.0f, 2.6f },
    { "32k swirl", 0.0f, 1.0f, 45.0f, 57.5f, 2.0f, -17.4f, 100.0f, 0.3f },
    { "slow smear", 0.0f, 0.0f, 0.0f, 66.2f, 2.0f, -10.0f, 100.0f, 0.5f },
    { "fast garble", 4.0f, 0.0f, 25.0f, 96.0f, 0.0f, 22.5f, 100.0f, 9.4f },
    { "bad line", 2.0f, 2.0f, 14.0f, 68.0f, 1.0f, 44.0f, 100.0f, -1.8f },
    { "stuck buffer", 0.0f, 1.0f, 0.0f, 62.0f, 0.0f, 0.0f, 100.0f, 0.0f },
    { "phone call", 6.0f, 2.0f, 45.5f, 56.8f, 0.0f, 55.0f, 100.0f, -1.0f },
    { "only the lost", 0.0f, 0.0f, 46.0f, 66.9f, 1.0f, 0.0f, 100.0f, 9.9f },
    { "flat codec", 3.0f, 0.0f, 41.0f, 44.0f, 2.0f, 0.0f, 100.0f, -3.8f },
    { "8 bit cast", 8.0f, 1.0f, 29.0f, 52.7f, 2.0f, -21.0f, 100.0f, -9.3f },
    { "torn tape", 6.0f, 0.0f, 55.0f, 43.0f, 2.0f, -22.9f, 100.0f, -7.9f },
    { "dial tone", 18.0f, 2.0f, 25.0f, 68.0f, 2.0f, 46.7f, 100.0f, -24.0f },
    { "hard crush", 24.0f, 0.0f, 100.0f, 72.9f, 2.0f, -24.0f, 100.0f, -24.0f },
};
constexpr int rust::presetOrder[numPresets] = { 0, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24 };
const std::vector<rust::PresetGroup>& rust::presetGroups()
{
    static const std::vector<PresetGroup> groups {
        { "clean", { 0, 4, 11, 25, 26 } },
        { "sampler", { 1, 2, 5, 6, 8, 12 } },
        { "crunch", { 3, 7, 9, 10, 37, 40 } },
        { "stream", { 27, 28, 29, 30, 31, 36, 35 } },
        { "phone", { 34, 32, 39, 18, 19 } },
        { "glitch", { 33, 38, 22, 23 } },
        { "instrument", { 13, 14, 20, 15, 16, 17, 21, 24 } },
    };
    return groups;
}

void RustProcessor::setAll(const float* normalised)
{
    for (int k = 0; k < numSound; ++k)
        if (auto* p = apvts.getParameter(ids[sound(k)]); std::abs(p->getValue() - normalised[k]) > 1e-7f)
            p->beginChangeGesture(), p->setValueNotifyingHost(normalised[k]), p->endChangeGesture();
}

void RustProcessor::setCurrentProgram(int index)
{
    if (!isPositiveAndBelow(index, rust::numPresets))
        return;
    const auto& pr = rust::presets[index];
    // Update only the 8 active controls (macros win; no write-back to inert legacy parameters).
    const std::pair<int, float> active[] {
        { Preamp,    pr.preamp },
        { Stereo,    pr.stereo },
        { CrushAmt,  pr.crushAmt },
        { LossAmt,   pr.lossAmt },
        { LossStyle, pr.lossStyle },
        { DjFilter,  pr.djFilter },
        { Mix,       pr.mix },
        { Output,    pr.output },
    };
    {
        const Transaction transaction(*this);
        for (auto [i, val] : active)
        {
            auto* p = apvts.getParameter(ids[i]);
            const float norm = p->convertTo0to1(p->getNormalisableRange().snapToLegalValue(val));
            if (std::abs(p->getValue() - norm) > 1e-7f)
                p->beginChangeGesture(), p->setValueNotifyingHost(norm), p->endChangeGesture();
        }
        setIdentity(index, {});
    }
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

const String RustProcessor::getProgramName(int index) { return isPositiveAndBelow(index, rust::numPresets) ? String::fromUTF8(rust::presets[index].name) : String(); }

File RustProcessor::presetFolder() const { return presetDirectory != File() ? presetDirectory : File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("daveydidit/rust/Presets"); }

String RustProcessor::presetName() const
{
    const ScopedLock sl(stateLock);
    return preset >= 0 ? String::fromUTF8(rust::presets[preset].name) : userName.isEmpty() ? String("custom") : userName;
}

StringArray RustProcessor::userPresets() const
{
    auto files = presetFolder().findChildFiles(File::findFiles, false, "*.xml");
    files.sort();
    StringArray names;
    for (const auto& f : files) names.add(f.getFileNameWithoutExtension());
    return names;
}

void RustProcessor::loadUserPreset(const String& name)
{
    if (const auto xml = decode(presetFolder().getChildFile(name + ".xml").loadFileAsString().toStdString()))
    {
        const Transaction transaction(*this);
        applyParams(*xml, false);
        setIdentity(-1, name);
    }
}

void RustProcessor::stepPreset(int delta)
{
    const auto files = userPresets();
    const int n = rust::numPresets + files.size();
    int at = 0;
    if (preset >= 0)
        at = (int) (std::find(rust::presetOrder, rust::presetOrder + rust::numPresets, preset.load()) - rust::presetOrder);
    else if (const int k = files.indexOf(presetName()); k >= 0)
        at = rust::numPresets + k;
    at = (at + delta + n) % n;
    if (at < rust::numPresets) setCurrentProgram(rust::presetOrder[at]);
    else loadUserPreset(files[at - rust::numPresets]);
}

void RustProcessor::randomize(int64_t seed)
{
    Random r(seed);
    r.nextInt();
    const std::pair<int, float> active[] {
        { Preamp,    r.nextFloat() < 0.5f ? 0.0f : r.nextFloat() * 12.0f },
        { Stereo,    (float) r.nextInt(3) },
        { CrushAmt,  r.nextFloat() < 0.2f ? 0.0f : r.nextFloat() * 90.0f },
        { LossAmt,   r.nextFloat() < 0.2f ? 0.0f : r.nextFloat() * 90.0f },
        { LossStyle, (float) r.nextInt(3) },
        { DjFilter,  r.nextFloat() < 0.35f ? 0.0f : (r.nextFloat() * 2.0f - 1.0f) * 75.0f },
    };
    const Transaction transaction(*this);
    for (auto [i, val] : active)
    {
        auto* p = apvts.getParameter(ids[i]);
        const float norm = p->convertTo0to1(p->getNormalisableRange().snapToLegalValue(val));
        if (std::abs(p->getValue() - norm) > 1e-7f)
            p->beginChangeGesture(), p->setValueNotifyingHost(norm), p->endChangeGesture();
    }
    setIdentity(-1, "random");
}

RustProcessor::BandView RustProcessor::band() const
{
    const auto m = derivedParams();
    return { (float) m.lowCut, (float) m.highCut, false, false };
}
void RustProcessor::adoptBand() {}
File RustProcessor::saveUserPreset()
{
    const ScopedLock writer(txLock);
    const auto folder = presetFolder();
    folder.createDirectory();
    File file;
    for (int k = 1; k < 1000 && (file == File() || file.exists()); ++k)
        file = folder.getChildFile("user " + String(k).paddedLeft('0', 2) + ".xml");
    if (file.exists())
        return {};
    auto xml = apvts.copyState().createXml();
    if (xml == nullptr || !xml->writeTo(file))
        return {};
    setIdentity(-1, file.getFileNameWithoutExtension());
    return file;
}

void RustProcessor::selectAb(int slot)
{
    const Transaction transaction(*this);
    const int from = ab;
    if (slot == from || !isPositiveAndBelow(slot, 2))
        return;
    slots[from].resize(numSound);
    for (int k = 0; k < numSound; ++k)
        slots[from][(size_t) k] = apvts.getParameter(ids[sound(k)])->getValue();
    slotPreset[from] = preset, slotName[from] = userName;
    if (!slots[slot].empty())
        setAll(slots[slot].data()), setIdentity(slotPreset[slot], slotName[slot]);
    ab = slot;
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new RustProcessor(); }

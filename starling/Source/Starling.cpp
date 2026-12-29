#include "Starling.h"
#include "StarlingReverb.h"
#include "Face.h"
#include <juce_dsp/juce_dsp.h>
#include <sstream>

using namespace juce;

namespace
{
// FROZEN: the 0.1.0 contract (state v1, version hint 1), then 0.2's appended IDs (version hint 2). Only append.
// STARLING_REVERB: reverbOn/reverb remain inert if the removable reverb is deleted.
const char* const ids[] { "mix", "output", "size", "sizeSync", "density", "position", "scatter", "pitch",
    "pitchMode", "trigger", "reverbOn", "reverb", "oversample", "freeze", "motion", "texture", "bloom", "chaos",
    "scan", "lock", "heads", "harmony", "shape", "tilt", "reverse", "detune", "scale", "drop", "repeat", "band",
    "centre", "spectra", "space", "width", "feedback", "filter", "sprayDir", "onset", "pitchSnap", "backwards", "detuneSpread",
    "voicing", "shimmer" };
enum { Mix, Output, Size, SizeSync, Density, Position, Scatter, Pitch, PitchMode, Trigger, ReverbOn, ReverbAmount,
       Oversample, Freeze, Motion, Texture, Bloom, Chaos,
       Scan, Lock, Heads, Harmony, Shape, Tilt, Reverse, Detune, Scale, Drop, Repeat, Band, Centre, Spectra, Space,
       Width, Feedback, Filter, SprayDir, OnsetMode, PitchSnap, Backwards, DetuneSpread, Voicing, Shimmer };
static_assert(std::size(ids) == starling::numParams);
constexpr double pi = MathConstants<double>::pi;
struct Travel
{
    double lo, hi, p;
    bool log;
    double from(double n) const { const double t = std::pow(jlimit(0.0, 1.0, n), p); return log ? lo * std::pow(hi / lo, t) : lo + (hi - lo) * t; }
    double to(double v) const { v = jlimit(lo, hi, v); return std::pow(log ? std::log(v / lo) / std::log(hi / lo) : (v - lo) / (hi - lo), 1 / p); }
};
constexpr Travel sizeTravel { 0.5, 4000, 0.762, true };
int pick(double travel, int count) { return jlimit(0, count - 1, roundToInt(travel * (count - 1))); }
int hint(int i) { return i < starling::numParamsV1 ? 1 : i < starling::numParamsV2 ? 2 : i < starling::numParamsV3 ? 3 : i < starling::numParamsV4 ? 4 : i < starling::numParamsV5 ? 5 : 6; } // the ParameterID version: 0.1.0's, 0.2's, 0.4.2's, 0.5.0's, 0.5.4's, 0.6.0's
bool whole(double st) { return std::abs(st - std::round(st)) < .005; } // a pitch on a semitone
int syncIndex(double n) { return pick(std::pow(n, 1.6), starling::numNotes); }
float overlapOf(float density) { return 1 + 15 * (density - 1) / 63; }
double densityFromOverlap(double overlap) { return 1 + (overlap - 1) * 63 / 15; }
// 0.6.0 Bloom: the same knobs in musical ranges (the site's starling-core.js has the same). Size: 1/16 .. 2 bars in notes
// (1/4 in the middle), 40 ms .. 4 s in time (400 ms in the middle); position: 1/16, 1/8, 1/4, 1/2, 1 or 2 bars behind in
// notes; density: x4 .. x16 overlap; scatter ("smear"): a cubic share of a beat in notes, of 500 ms in time.
int bloomSizeNote(double n) { return 4 + roundToInt(jlimit(0.0, 1.0, n) * 12); }
double bloomFreeMs(double n) { return 40 * std::pow(100.0, jlimit(0.0, 1.0, n)); }
int bloomPositionNote(double position) { static constexpr int notes[] { 4, 7, 10, 13, 15, 16 }; return notes[roundToInt(jlimit(0.0, 1.0, position / 4000) * 5)]; }
double bloomOverlap(double density) { return 4 + 12 * (density - 1) / 63; }
double bloomSmear(double scatter) { return std::pow(jlimit(0.0, 1.0, scatter / 100), 3.0); }
String msText(double ms) { return ms >= 1000 ? String(ms / 1000, 1) + " s" : String(ms, ms < 10 ? 2 : ms < 100 ? 1 : 0) + " ms"; }
AudioProcessorValueTreeState::ParameterLayout layout(const StarlingProcessor& self)
{
    using Text = std::function<String(float)>;
    // Every text carries its own unit, so no host label: VST3 hosts append it ("1/16 ms", "12/beat /s").
    // Typed text goes through parse(); text it can't read keeps the current value.
    auto num = [&](int i, const char* name, float lo, float hi, float def, float step, std::optional<Travel> travel, Text text) {
        const auto snap = [per = std::round(1 / step)](float l, float h, float v) { return jlimit(l, h, std::round(v * per) / per + 0.0f); };
        NormalisableRange<float> r(lo, hi, [=](float l, float h, float v) { return snap(l, h, i == Pitch ? 48 * std::copysign(std::pow(std::abs(2*v-1),1.56f),2*v-1) : travel ? (float) travel->from(v) : l + (h - l) * v); },
            [=](float l, float h, float v) { return i == Pitch ? .5f + .5f * std::copysign(std::pow(std::abs(v/48),1/1.56f),v) : travel ? (float) travel->to(v) : (v - l) / (h - l); }, snap);
        r.interval = travel ? 0.0f : step;
        return std::make_unique<AudioParameterFloat>(ParameterID { ids[i], hint(i) }, name, r, def,
            AudioParameterFloatAttributes().withStringFromValueFunction([text](float v, int) { return text(v); }).withValueFromStringFunction([&self, i](const String& t) { return self.parse(ids[i], t).value_or(self.apvts.getRawParameterValue(ids[i])->load()); }));
    };
    auto choice = [](int i, const char* name, StringArray items, int def) { return std::make_unique<AudioParameterChoice>(ParameterID { ids[i], hint(i) }, name, items, def); };
    auto toggle = [](int i, const char* name, bool def) { return std::make_unique<AudioParameterBool>(ParameterID { ids[i], hint(i) }, name, def); };
    const auto percent = [](float v) { return String(v, std::abs(v - std::round(v)) < .05f ? 0 : 1) + "%"; };
    const auto bipolar = [](float v) { return (v > 0 ? "+" : "") + String(v, std::abs(v - std::round(v)) < .05f ? 0 : 1); };
    const auto bloom = [&self] { return self.apvts.getRawParameterValue("voicing")->load() > .5f; };
    const auto sizeText = [&self, bloom](float v) {
        const bool notes = self.apvts.getRawParameterValue("sizeSync")->load() < .5f;
        if (bloom()) return notes ? String(starling::noteNames[bloomSizeNote(sizeTravel.to(v))]) : msText(bloomFreeMs(sizeTravel.to(v)));
        return notes ? String(starling::noteNames[syncIndex(sizeTravel.to(v))]) : msText(v); };
    const auto sync = [&self] { return self.apvts.getRawParameterValue("sizeSync")->load() < .5f; };
    const auto perQuarter = [&self] { return jmax(1, roundToInt(self.apvts.getRawParameterValue("density")->load() / 2)); };
    // 0.6.0: the defaults are preset 20 (bloom); sessions saved before 0.6.0 load as Dust with 0.5.4's defaults (applyParams).
    return { num(Mix,"Mix",0,100,50,.1f,{},percent),
        num(Output,"Output",-24,12,3.6f,.1f,{},[](float v) { return String(v,1) + " dB"; }),
        num(Size,"Size",.5f,4000,681.93f,.01f,sizeTravel,sizeText),
        choice(SizeSync,"Size Mode",{"sync","free"},0),
        // In sync the engine plays whole grains per quarter and a position quantised to them: say so.
        // Overlap lock reads density as x1-x16 grains per size: say so.
        num(Density,"Density",1,64,22,.1f,Travel {1,64,1.26,false},[sync,bloom,&self](float v) {
            if (bloom()) // 0.6.0 Bloom: x4 .. x16 grains per size, always
            {
                const double overlap = bloomOverlap(v);
                return String::fromUTF8("×") + String(overlap, std::abs(overlap - std::round(overlap)) < .05 ? 0 : 1);
            }
            if (roundToInt(self.apvts.getRawParameterValue("lock")->load()) == 1)
            {
                const float overlap = overlapOf(v);
                return String::fromUTF8("×") + String(overlap, std::abs(overlap - std::round(overlap)) < .05f ? 0 : 1);
            }
            return sync() ? String(jmax(1,roundToInt(v/2)))+"/beat" : String(v,std::abs(v-std::round(v))<.05f?0:1)+"/s"; }),
        num(Position,"Position",0,4000,800,.1f,{},[sync,perQuarter,bloom](float v) {
            if (bloom() && sync()) return String(starling::noteNames[bloomPositionNote(v)]);
            const int q=perQuarter(); return sync() ? String(std::round(v*q/125)*.25/q,2)+" beats" : msText(v); }),
        num(Scatter,"Scatter",0,100,45,.1f,{},[percent,bloom,sync,&self](float v) { // Bloom: the smear, in ms at the host's tempo
            return bloom() ? msText(bloomSmear(v) * (sync() ? 60000.0 / self.feed.tempo.load() : 500.0)) : percent(v); }),
        // Pitch snap semi: the pitch plays and reads as its nearest semitone.
        num(Pitch,"Pitch",-48,48,0,.01f,{},[&self](float v) { if (self.apvts.getRawParameterValue("pitchSnap")->load() < .5f) v = std::round(v);
                                                                return (v>0?"+":"")+String(v,std::abs(v-std::round(v))<.005f?0:2)+" st"; }),
        choice(PitchMode,"Pitch Mode",{"shift","tape"},0),
        choice(Trigger,"Trigger",{"clock","transient","sidechain"},0),
        toggle(ReverbOn,"Reverb On",true),
        num(ReverbAmount,"Reverb",0,100,25,.1f,{},percent),
        choice(Oversample,"Oversample",{"off","2x","4x","8x"},1),
        toggle(Freeze,"Freeze",false),
        num(Motion,"Motion",0,100,0,.1f,{},percent),num(Texture,"Texture",0,100,0,.1f,{},percent),
        num(Bloom,"Bloom",0,100,0,.1f,{},percent),num(Chaos,"Chaos",0,100,0,.1f,{},percent),
        // 0.2: every default is 0.1.0's sound.
        num(Scan,"Scan",-200,200,100,.1f,{},percent),
        choice(Lock,"Lock",{"free","overlap","tone"},0),
        choice(Heads,"Heads",{"1","2","3","4"},0),
        choice(Harmony,"Harmony",{"unison","fifth","octave","major","minor","held"},0),
        num(Shape,"Shape",0,100,0,.1f,{},percent),
        num(Tilt,"Tilt",-100,100,0,.1f,{},bipolar),
        num(Reverse,"Reverse",0,100,0,.1f,{},percent),
        num(Detune,"Detune (legacy)",0,24,0,.01f,{},[](float v) { return String(v,std::abs(v-std::round(v))<.005f?0:2)+" st"; }),
        choice(Scale,"Scale",{"free","chromatic","major","minor","pentatonic"},0),
        num(Drop,"Drop",0,100,0,.1f,{},percent),num(Repeat,"Repeat",0,100,0,.1f,{},percent),
        num(Band,"Band",0,100,0,.1f,{},percent),
        num(Centre,"Centre",100,12000,1200,.1f,Travel {100,12000,1,true},[](float v) { return v>=1000 ? String(v/1000,2)+" kHz" : String(v,0)+" Hz"; }),
        num(Spectra,"Spectra",0,100,0,.1f,{},percent),
        choice(Space,"Space",{"pan","binaural"},0),
        num(Width,"Width",0,200,100,.1f,{},percent),num(Feedback,"Feedback",0,95,0,.1f,{},percent),
        num(Filter,"Filter",-100,100,0,.1f,{},[bipolar](float v) { return std::abs(v)<.05f ? String("off") : bipolar(v); }),
        choice(SprayDir,"Spray",{"both","back","ahead"},0),
        choice(OnsetMode,"Onset",{"ramp","full"},0),
        choice(PitchSnap,"Pitch Snap",{"semi","free"},0),
        toggle(Backwards,"Reverse all",false),
        num(DetuneSpread,"Detune",0,10,0,.01f,{},[](float v) { return String::fromUTF8("±") + String(v, 1) + "c"; }),
        // 0.6.0: Bloom (musical ranges, overlap clock, octave shimmer, low cut) or Dust (0.5.4's engine, which every older session keeps).
        choice(Voicing,"Voicing",{"dust","bloom"},1),
        num(Shimmer,"Shimmer",0,100,25,.1f,{},percent) };
}

std::optional<double> number(const String& t) // the whole text is one finite number (C locale); else nothing
{
    std::istringstream in(t.toStdString());
    in.imbue(std::locale::classic());
    double v = 0;
    return in >> v && std::isfinite(v) && (in >> std::ws).eof() ? std::optional(jlimit(-1.0e6, 1.0e6, v)) : std::nullopt;
}

// Typed values (PLAN 4.1): a number with an optional unit, a note value, a note name or a word; anything else is
// nothing, so it never sets a value. Case and spaces are free, "−" and a decimal comma (with no point) are read, and a
// bare number is the shown unit. Results clamp to the range.
} // namespace
std::optional<float> StarlingProcessor::parse(const String& id, const String& typed) const
{
    auto* q = dynamic_cast<AudioParameterFloat*>(apvts.getParameter(id)); // continuous parameters only
    if (q == nullptr) return std::nullopt;
    const int i = (int) (std::find_if(std::begin(ids), std::end(ids), [&](const char* s) { return id == s; }) - std::begin(ids));
    auto t = typed.toLowerCase().replace(String::fromUTF8("−"), "-").replace(String::fromUTF8("×"), "x").removeCharacters(" \t");
    if (!t.containsChar('.')) t = t.replaceCharacter(',', '.');
    const auto word = t.initialSectionContainingOnly("abcdefghijklmnopqrstuvwxyz#"), rest = t.substring(word.length());
    const auto digits = rest.initialSectionContainingOnly("+-.0123456789"), unit = rest.substring(digits.length());
    const auto v = number(digits);
    const bool sync = apvts.getRawParameterValue("sizeSync")->load() < .5f, bloomed = apvts.getRawParameterValue("voicing")->load() > .5f;
    const double beat = 60000.0 / feed.tempo.load(), beats = sync ? 500 : beat; // ms; sync shows 500 ms beats
    const auto in = [&](std::initializer_list<std::pair<const char*, double>> units) -> std::optional<double> {
        if (v && word.isEmpty()) for (auto [u, k] : units) if (unit == u) return *v * k;
        return std::nullopt;
    };
    // A note name (c3, f#2, bb4) as semitones above c0. An empty word is not a name: indexOf("") is 0.
    const int letter = word.isNotEmpty() && word.length() <= 2 ? String("c d ef g a b").indexOf(word.substring(0, 1)) : -1;
    const int accidental = word.length() < 2 ? 0 : word[1] == '#' ? 1 : word[1] == 'b' ? -1 : 9;
    const auto name = letter >= 0 && accidental != 9 && v && unit.isEmpty() && !digits.containsChar('.') ? std::optional(12 * *v + letter + accidental) : std::nullopt;
    const auto prefixed = [&](const char* minus, const char* plus) -> std::optional<double> {
        return (word == minus || word == plus) && v && unit.isEmpty() ? std::optional((word == minus ? -1 : 1) * std::abs(*v)) : in({ { "", 1 } });
    };
    std::optional<double> out;
    switch (i)
    {
        case Output: out = t == "-inf" || t == "-infdb" || t == "min" ? -24.0 : in({ { "", 1 }, { "db", 1 } }); break;
        case Pitch: case Detune:
            out = i == Pitch && name ? *name - 36 : in({ { "", 1 }, { "st", 1 }, { "semi", 1 }, { "semis", 1 }, { "c", .01 }, { "cent", .01 }, { "cents", .01 }, { "oct", 12 } }); // c3 = 0
            if (out && i == Pitch && apvts.getRawParameterValue("pitchSnap")->load() < .5f) out = std::round(*out);
            break;
        case DetuneSpread:
        {
            auto s = t.replace(String::fromUTF8("±"), "");
            if (s.startsWith("+-") || s.startsWith("-+")) s = s.substring(2);
            const auto w2 = s.initialSectionContainingOnly("abcdefghijklmnopqrstuvwxyz#"), r2 = s.substring(w2.length());
            const auto d2 = r2.initialSectionContainingOnly("+-.0123456789"), u2 = r2.substring(d2.length());
            const auto v2 = number(d2);
            if (v2 && w2.isEmpty() && (u2.isEmpty() || u2 == "c" || u2 == "cent" || u2 == "cents"))
                out = *v2;
            break;
        }
        case Centre: out = name ? 440 * std::pow(2.0, (*name - 57) / 12) : in({ { "", 1 }, { "hz", 1 }, { "k", 1000 }, { "khz", 1000 } }); break; // a4 = 440 Hz
        case Scan: out = t == "stop" ? 0.0 : t == "normal" ? 100.0 : t == "rev" ? -100.0 : in({ { "", 1 }, { "%", 1 }, { "x", 100 } }); break;
        case Filter: out = t == "off" ? 0.0 : prefixed("lp", "hp"); break;
        case Tilt: out = prefixed("pluck", "swell"); break;
        case Density:
            if (bloomed && v && ((word == "x" && unit.isEmpty()) || (word.isEmpty() && (unit == "x" || unit.isEmpty()))))
                out = 1 + (*v - 4) * 63 / 12; // Bloom: x4 .. x16
            else if (v && ((word == "x" && unit.isEmpty()) || (word.isEmpty() && (unit == "x"
                  || (unit.isEmpty() && roundToInt(apvts.getRawParameterValue("lock")->load()) == 1)))))
                out = densityFromOverlap(*v);
            else out = in({ { "", sync ? 2 : 1 }, { "/s", 1 }, { "hz", 1 }, { "/beat", 2 }, { "/b", 2 } });
            break; // grains/s; a beat holds two
        case Position:
        {
            if (bloomed && sync) // Bloom in notes: the nearest of 1/16, 1/8, 1/4, 1/2, 1 bar, 2 bars (whole notes, or a time at the tempo)
            {
                const auto den = unit.substring(1).initialSectionContainingOnly("0123456789");
                const auto bars = in({ { "bar", 1 }, { "bars", 1 } }), ms = in({ { "ms", 1 }, { "s", 1000 } });
                const double w = bars ? *bars : v && word.isEmpty() && unit.startsWithChar('/') && den.getIntValue() > 0 ? *v / den.getIntValue() : ms ? *ms / 4 / beat : 0;
                if (w > 0)
                {
                    static constexpr double wholes[] { 1 / 16.0, 1 / 8.0, 1 / 4.0, 1 / 2.0, 1, 2 };
                    int k = 0;
                    for (int j = 1; j < 6; ++j) if (std::abs(std::log(w / wholes[j])) < std::abs(std::log(w / wholes[k]))) k = j;
                    out = 800.0 * k;
                }
                break;
            }
            out = in({ { "", sync ? 500 : 1 }, { "ms", 1 }, { "s", 1000 }, { "b", beats }, { "beat", beats }, { "beats", beats }, { "bar", 4 * beats }, { "bars", 4 * beats } });
            break;
        }
        case Size:
        {
            // A note value in whole notes (1/8, 1/8t, 1/4d, 1/4., 1 bar, 2 bars); sync takes the nearest one, also to a time.
            const auto den = unit.substring(1).initialSectionContainingOnly("0123456789"), dot = unit.substring(1 + den.length());
            const auto bars = in({ { "bar", 1 }, { "bars", 1 } });
            const auto whole = bars ? bars
                : v && word.isEmpty() && unit.startsWithChar('/') && den.getIntValue() > 0 && (dot.isEmpty() || dot == "t" || dot == "d" || dot == ".")
                    ? std::optional(*v / den.getIntValue() * (dot == "t" ? 2 / 3.0 : dot.isEmpty() ? 1 : 1.5)) : std::nullopt;
            const auto ms = in({ { "", 1 }, { "ms", 1 }, { "s", 1000 } });
            if (bloomed) // Bloom: 1/16 .. 2 bars in notes, 40 ms .. 4 s in time, back to the knob's travel
            {
                if (!sync) { if (const double span = whole ? *whole * 4 * beat : ms ? *ms : 0; span > 0) out = sizeTravel.from(jlimit(0.0, 1.0, std::log(span / 40) / std::log(100.0))); }
                else if (const double w = whole ? *whole : ms ? *ms / 4 / beat : 0; w > 0)
                {
                    int k = 4;
                    for (int j = 5; j < starling::numNotes; ++j)
                        if (std::abs(std::log(w * starling::noteDen[j] / starling::noteNum[j])) < std::abs(std::log(w * starling::noteDen[k] / starling::noteNum[k]))) k = j;
                    out = sizeTravel.from((k - 4) / 12.0);
                }
                break;
            }
            if (!sync) out = whole ? std::optional(*whole * 4 * beat) : ms;
            else if (const double w = whole ? *whole : ms ? *ms / 4 / beat : 0; w > 0)
            {
                int k = 0;
                for (int j = 1; j < starling::numNotes; ++j)
                    if (std::abs(std::log(w * starling::noteDen[j] / starling::noteNum[j])) < std::abs(std::log(w * starling::noteDen[k] / starling::noteNum[k]))) k = j;
                out = sizeTravel.from(std::pow((double) k / (starling::numNotes - 1), 1 / 1.6));
            }
            break;
        }
        default: out = in({ { "", 1 }, { "%", 1 } }); // percentages: 0.45 is 0.45%
    }
    return out && std::isfinite(*out) ? std::optional((float) jlimit((double) q->range.start, (double) q->range.end, *out)) : std::nullopt;
}
namespace
{
double release(double p, double hold, double k) { return p < hold ? 1 : std::pow(std::max(0.0, 1 - (p - hold) / (1 - hold)), k); } // gulp's, normalised

// ================================ The capture buffer ================================
// The input ring plus four halfband-filtered mipmaps. Each grain selects a band-limited level with
// three semitones of headroom before stepping down, preserving small pitch-ups' bandwidth.
// Level k's sample j sits at 2^k j - delay[k].
// Octave-shifted grains (+-12, +-24, +-36, +-48 st) read through an 8-tap Kaiser-windowed sinc, flat through 18 kHz
// where Hermite rolls off on octave-up and images on octave-down; pitch=0 and non-octave ratios keep Hermite.
// Stereo shares the coordinates and coefficients.
constexpr int levels = 5;
constexpr double scale[levels] { 1, .5, .25, .125, .0625 };
constexpr int delay[levels] { 0, 63, 189, 441, 945 };
// 127-tap Kaiser halfband: steep enough to reject the first fold above Nyquist, not just distant tones.
constexpr float halfband[32] { 0.3179876426f, -0.1051353898f, 0.06205975135f, -0.0432535297f, 0.03255484816f, -0.0255600393f, 0.02057837779f, -0.0168229528f, 0.01387852327f, -0.011505438f, 0.009555592982f, -0.007932243802f, 0.006569126778f, -0.005418887495f, 0.004446332002f, -0.003624329037f, 0.002931242885f, -0.002349286908f, 0.001863449945f, -0.001460788898f, 0.001129960166f, -0.0008609088363f, 0.0006446625028f, -0.0004731940527f, 0.0003393290235f, -0.0002366806736f, 0.0001596010718f, -0.0001031401866f, 6.300762406e-05f, -3.553363926e-05f, 1.7627528e-05f, -6.732614478e-06f };
constexpr int margin = 192; // minimum read distance; higher mips add their FIR delay and the lookahead span

// The one cubic both the scalar and the batched readers use. Block-size equivalence needs bit-identical arithmetic,
// so CMakeLists.txt also builds with -ffp-contract=off: compilers must not fuse the two copies into FMAs differently.
inline __attribute__((always_inline)) float cubic(float a, float b, float c, float e, float f)
{
    return b + f * (0.5f * (c - a) + f * (a - 2.5f * b + 2 * c - 0.5f * e + f * (0.5f * (e - a) + 1.5f * (b - c))));
}
inline float hermite(const std::vector<float>& d, size_t mask, int64 i, float f)
{
    return cubic(d[(size_t) (i - 1) & mask], d[(size_t) i & mask], d[(size_t) (i + 1) & mask], d[(size_t) (i + 2) & mask], f);
}

// Octave-shifted reads: 8 taps (i-3 .. i+4) of a Kaiser (beta 4.5, cutoff 0.96) windowed sinc, 128 phases, linear
// between phases. Cutoff 0.96 keeps 0..18 kHz clean with minimal phase ripple while trimming near-Nyquist foldback and
// rejecting octave-down imaging by >57 dB at 16k->8k. Each phase sums to 1; scalar and batched paths share exact order.
constexpr int sincTaps = 8, sincPhases = 128;
struct SincTable
{
    float coef[sincPhases + 1][sincTaps] {}, slope[sincPhases][sincTaps] {};
    SincTable()
    {
        const auto bessel = [](double x) { double sum = 1, term = 1; for (int k = 1; k < 40; ++k) term *= (x / (2 * k)) * (x / (2 * k)), sum += term; return sum; };
        constexpr double beta = 4.5, cutoff = 0.96;
        for (int p = 0; p <= sincPhases; ++p)
        {
            double h[sincTaps], sum = 0;
            for (int n = 0; n < sincTaps; ++n)
            {
                const double x = n - (sincTaps / 2 - 1) - (double) p / sincPhases, u = x / (sincTaps / 2);
                const double sinc = std::abs(x) < 1e-12 ? 1.0 : std::sin(pi * cutoff * x) / (pi * cutoff * x);
                h[n] = cutoff * sinc * bessel(beta * std::sqrt(std::max(0.0, 1 - u * u))) / bessel(beta), sum += h[n];
            }
            for (int n = 0; n < sincTaps; ++n) coef[p][n] = (float) (h[n] / sum);
        }
        for (int p = 0; p < sincPhases; ++p)
            for (int n = 0; n < sincTaps; ++n) slope[p][n] = coef[p + 1][n] - coef[p][n];
    }
};
const SincTable sincTable;
// Coefficients for one fractional position; then both channels.
inline __attribute__((always_inline)) void sincCoefficients(float fraction, float* c)
{
    const float x = fraction * sincPhases;
    const int p = jmin(sincPhases - 1, (int) x);
    const float t = x - (float) p;
    const float* a = sincTable.coef[p]; const float* b = sincTable.slope[p];
    for (int n = 0; n < sincTaps; ++n) c[n] = a[n] + t * b[n];
}
// The dot product in one fixed pairwise order (fits in 8 XMM regs and vectorises; every reader stays bit-identical).
inline __attribute__((always_inline)) float dot8(const float* c, const float* x)
{
    float p[sincTaps];
    for (int n = 0; n < sincTaps; ++n) p[n] = c[n] * x[n];
    return ((p[0] + p[1]) + (p[2] + p[3])) + ((p[4] + p[5]) + (p[6] + p[7]));
}
inline __attribute__((always_inline)) void fir8(const float* c, const float* x, float* y, int n, int64 dir)
{
    const float c0 = c[0], c1 = c[1], c2 = c[2], c3 = c[3], c4 = c[4], c5 = c[5], c6 = c[6], c7 = c[7];
    if (dir == 1)
        for (int i = 0; i < n; ++i)
            y[i] = ((c0 * x[i] + c1 * x[i + 1]) + (c2 * x[i + 2] + c3 * x[i + 3]))
                 + ((c4 * x[i + 4] + c5 * x[i + 5]) + (c6 * x[i + 6] + c7 * x[i + 7]));
    else
        for (int i = 0; i < n; ++i)
            y[i] = ((c0 * x[-i] + c1 * x[1 - i]) + (c2 * x[2 - i] + c3 * x[3 - i]))
                 + ((c4 * x[4 - i] + c5 * x[5 - i]) + (c6 * x[6 - i] + c7 * x[7 - i]));
}
inline __attribute__((always_inline)) float sincSum(const std::vector<float>& d, size_t mask, int64 i, const float* c)
{
    const size_t first = (size_t) (i - (sincTaps / 2 - 1)) & mask;
    if (first + sincTaps - 1 <= mask) return dot8(c, d.data() + first); // the ring does not wrap inside the taps
    float x[sincTaps];
    for (int n = 0; n < sincTaps; ++n) x[n] = d[(first + (size_t) n) & mask];
    return dot8(c, x);
}

struct Capture
{
    std::vector<float> data[levels][2];
    size_t mask[levels] {};
    int64 head = 0;        // frames written
    float gain = 1;        // the write crossfade: 1 live, 0 frozen (writing stops)
    float peak = 0;        // the editor's waveform: the peak of the slice being written
    int count = 0, slice = 1, startup = 240;
    double history = 384000;
    std::array<std::atomic<float>, starling::Feed::bins>* wave = nullptr;
    bool quiet = false; // no audio flowing: the telemetry holds still
    std::atomic<int>* at = nullptr;

    void prepare(size_t size, int sliceLength, double frames)
    {
        for (int k = 0; k < levels; ++k)
            for (auto& c : data[k]) c.assign(size >> k, 0.0f);
        for (int k = 0; k < levels; ++k) mask[k] = (size >> k) - 1;
        slice = jmax(1, sliceLength), history = frames;
        startup = jmax(1, roundToInt(frames / starling::maxBackSeconds * .005));
    }
    void reset()
    {
        head = 0, gain = 1, peak = 0, count = 0;
    }
    // One frame, mixed into what is there by the write gain, then each mipmap sample it completes.
    void write(float l, float r)
    {
        // History before prepare is silence: join an already-playing input to it without a recorded step.
        const float start = head < startup ? (float) head / (float) startup : 1.0f;
        l *= start, r *= start;
        auto& d = data[0];
        const size_t i = (size_t) head & mask[0];
        d[0][i] += gain * (l - d[0][i]), d[1][i] += gain * (r - d[1][i]);
        for (int k = 1, j = (int) (head & 0x7fffffff); k < levels && j % 2 == 0; ++k, j /= 2)
            for (int c = 0; c < 2; ++c)
            {
                const auto& x = data[k - 1][c];
                const auto at_ = [&](int o) { return x[(size_t) (j - o) & mask[k - 1]]; };
                float sample = .5f * at_(63);
                for (int tap = 0; tap < 32; ++tap)
                {
                    const int offset = 2 * tap + 1;
                    sample += halfband[tap] * (at_(63 - offset) + at_(63 + offset));
                }
                data[k][c][(size_t) (j / 2) & mask[k]] = sample;
            }
        ++head;
        peak = jmax(peak, std::abs(d[0][i]), std::abs(d[1][i]));
        if (++count >= slice)
        {
            if (!quiet) // silence pauses the editor's waveform, as it pauses the cloud
            {
                const int k = at->load(std::memory_order_relaxed);
                (*wave)[(size_t) k].store(peak, std::memory_order_relaxed), at->store((k + 1) % starling::Feed::bins, std::memory_order_relaxed);
            }
            peak = 0, count = 0;
        }
    }
    // Both channels at fractional capture time t from the grain's band-limited level (kernel -1: Hermite).
    void readAt(double t, int k, int kernel, float& l, float& r) const
    {
        const double j = (t + delay[k]) * scale[k];
        const double whole = std::floor(j);
        const auto i = (int64) whole; const float fraction = (float) (j - whole);
        if (kernel < 0) { l = hermite(data[k][0], mask[k], i, fraction), r = hermite(data[k][1], mask[k], i, fraction); return; }
        float c[sincTaps];
        sincCoefficients(fraction, c);
        l = sincSum(data[k][0], mask[k], i, c), r = sincSum(data[k][1], mask[k], i, c);
    }
    static constexpr int batch = 128;
    static int readMargin(int k) { return jmax(margin, delay[k] + 6 * (1 << k) + batch); }
    void read(double t, int k, int kernel, float& l, float& r, double atHead) const
    {
        // Very long synced / reverse / frozen grains loop within recent history. A short splice avoids a step
        // when a reader crosses either edge; ordinary reads away from the edges are unchanged.
        constexpr double fade = 128;
        const double lo = atHead - history + readMargin(k), hi = atHead - readMargin(k), period = hi - lo - fade;
        if (t < lo + fade || t >= hi) t -= period * std::floor((t - lo - fade) / period);
        readAt(t, k, kernel, l, r);
        if (t > hi - fade)
        {
            float l2, r2;
            readAt(t - period, k, kernel, l2, r2);
            const float mix = (float) ((t - hi + fade) / fade);
            l += mix * (l2 - l), r += mix * (r2 - r);
        }
    }
    // The batched sinc read. Octave-up grains step +-1 sample of their level with 1 fraction (period 1); octave-down
    // (-12 / -24 st) step +-0.5 / +-0.25 with 2 or 4 repeating fractions. Contiguous runs compute coefficients once per
    // phase and stream straight through memory with contiguous vectorised fir8; ring/tap wraps fall back sample by sample.
    void readSinc(const double* positions, int k, float* l, float* r, int length) const
    {
        alignas(16) float fraction[batch];
        int64 index[batch];
        for (int i = 0; i < length; ++i)
        {
            const double t = (positions[i] + delay[k]) * scale[k];
            auto whole = (int64) t;
            if ((double) whole > t) --whole; // exact floor, including negative capture times
            index[i] = whole, fraction[i] = (float) (t - (double) whole);
        }
        const auto m = mask[k];
        const std::vector<float>* d[] { &data[k][0], &data[k][1] };
        float* out[] { l, r };
        const int64 lo = jmin(index[0], index[length - 1]) - (sincTaps / 2 - 1), hi = jmax(index[0], index[length - 1]) + sincTaps / 2;
        const bool noWrap = (int64) ((size_t) lo & m) + (hi - lo) <= (int64) m;
        if (noWrap)
        {
            const int64 dir1 = length > 1 ? index[1] - index[0] : 1;
            bool run1 = dir1 == 1 || dir1 == -1;
            for (int i = 1; run1 && i < length; ++i) run1 = index[i] == index[0] + dir1 * i && exactlyEqual(fraction[i], fraction[0]);
            if (run1)
            {
                float c[sincTaps];
                sincCoefficients(fraction[0], c);
                for (int ch = 0; ch < 2; ++ch)
                    fir8(c, d[ch]->data() + ((size_t) (index[0] - (sincTaps / 2 - 1)) & m), out[ch], length, dir1);
                return;
            }
            for (int P : { 2, 4 })
            {
                if (length <= P) continue;
                const int64 dir = index[P] - index[0];
                bool runP = dir == 1 || dir == -1;
                for (int q = 1; runP && q < P; ++q)
                    runP = dir == 1 ? (index[q] >= index[0] && index[q] <= index[0] + 1)
                                    : (index[q] <= index[0] && index[q] >= index[0] - 1);
                for (int i = P; runP && i < length; ++i)
                    runP = index[i] == index[i - P] + dir && exactlyEqual(fraction[i], fraction[i - P]);
                if (runP)
                {
                    float cp[4][sincTaps];
                    alignas(16) float tmp[batch / 2];
                    for (int q = 0; q < P; ++q) sincCoefficients(fraction[q], cp[q]);
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        const float* base = d[ch]->data();
                        float* y = out[ch];
                        for (int q = 0; q < P; ++q)
                        {
                            const int nq = (length - 1 - q) / P + 1;
                            fir8(cp[q], base + ((size_t) (index[q] - (sincTaps / 2 - 1)) & m), tmp, nq, dir);
                            for (int j = 0; j < nq; ++j) y[q + P * j] = tmp[j];
                        }
                    }
                    return;
                }
            }
        }
        float c[sincTaps]; float last = -1;
        for (int i = 0; i < length; ++i)
        {
            if (!exactlyEqual(fraction[i], last)) sincCoefficients(fraction[i], c), last = fraction[i];
            l[i] = sincSum(*d[0], m, index[i], c), r[i] = sincSum(*d[1], m, index[i], c);
        }
    }
    void readBatch(const double* positions, int k, int kernel, float* l, float* r, int length,
                   bool frozen, float freezeStep) const
    {
        alignas(16) float a[2][batch], b[2][batch], c[2][batch], e[2][batch], fraction[batch];
        bool safe = true;
        for (int i = 0; i < length; ++i)
            safe = safe && positions[i] >= head - history + readMargin(k) + 128 + batch && positions[i] <= head - readMargin(k) - 128;
        if (!safe)
        {
            float futureGain = gain;
            double futureHead = (double) head;
            for (int i = 0; i < length; ++i)
            {
                read(positions[i], k, kernel, l[i], r[i], futureHead);
                if (frozen) futureGain = jmax(0.0f, futureGain - freezeStep);
                if (!frozen || futureGain > 0) ++futureHead;
            }
            return;
        }
        float* out[] { l, r };
        if (kernel >= 0)
        {
            readSinc(positions, k, l, r, length);
            return;
        }
        for (int i = 0; i < length; ++i)
        {
            const double t = (positions[i] + delay[k]) * scale[k];
            auto index = (int64) t;
            if ((double) index > t) --index; // exact floor, including negative capture times
            fraction[i] = (float) (t - (double) index);
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto& d = data[k][ch]; const auto m = mask[k];
                a[ch][i] = d[(size_t) (index - 1) & m], b[ch][i] = d[(size_t) index & m];
                c[ch][i] = d[(size_t) (index + 1) & m], e[ch][i] = d[(size_t) (index + 2) & m];
            }
        }
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < length; ++i) out[ch][i] = cubic(a[ch][i], b[ch][i], c[ch][i], e[ch][i], fraction[i]);
    }
};

// ================================ Grains ================================
struct Grain
{
    int wait = 0, left = 0, length = 0;    // samples until it sounds, samples it still sounds (0 = a free voice)
    double phase = 0, inc = 0;  // through the window
    double pos = 0, step = 1;  // speed: the read position and its step (+-r); pitch: the anchor, moving +-1
    float tap = 0, tapStep = 0, span = 0; // pitch: the first tap's distance behind the anchor, its step, the tap window
    float gl = 0, gr = 0, binP = 0, pitch = 0;
    float peak = 0.5f, attack = 1, decay = 1;
    float invDuty = 1, expRise = 0, expDecay = 0; // shape & tilt: active window fraction and exponential attack/decay rates
    float envGain = 1, wRef = 0.5f; // energy-based envelope loudness compensation and overlap weight
    float wScale = 1;               // 0.6.0: the share of the overlap weight it counts for (Bloom's shimmer grains: their level)
    bool shaped = false;
    unsigned tag = 0;
    int shape = 0, fade = 0;   // fade: a stolen grain's linear release length (samples), 0 = not stolen
    int level = 0, kernel = -1; // the capture level and its sinc kernel (-1: unpitched, Hermite)
    bool shifted = false;      // pitch mode: two crossfaded taps keep the timeline while the pitch moves
    int bus = -1;              // binaural: the left of its two azimuth buses (gl, gr: their gains); -1 pans
    float a1 = 0, a2 = 0, a3 = 0, k = 0, sv[4] {}; // colour: a TPT band-pass (k = 0: none), L and R states
    float bandPass(float x, float& s0, float& s1) const // unity peak (times the band's makeup in k)
    {
        const float v3 = x - s1, v1 = a1 * s0 + a2 * v3, v2 = s1 + a2 * s0 + a3 * v3;
        s0 = 2 * v1 - s0, s1 = 2 * v2 - s1;
        return k * v1;
    }
};

// Transients: a peak follower that jumps 6 dB over its own slow (30 ms) copy above a -50 dB gate; re-armed once the
// fast one falls back near the slow one, 50 ms apart at least. A steady tone never fires; each note's attack does.
struct Onset
{
    float fast = 0, slow = 0;
    int hold = 0;
    bool armed = true;
    bool step(float x, float threshold, float fastRelease, float slowAttack, float slowRelease, int holdoff)
    {
        fast = jmax(std::abs(x), fast * fastRelease);
        slow += (fast > slow ? slowAttack : slowRelease) * (fast - slow);
        hold = jmax(0, hold - 1);
        if (armed && hold == 0 && fast > threshold && fast > 2 * slow)
            return armed = false, hold = holdoff, true;
        armed = armed || fast < 1.25f * slow;
        return false;
    }
};

struct OnePole // TPT one-pole: lowpass and highpass of the same state
{
    float s = 0;
    float low(float x, float g) { const float v = (x - s) * g, y = v + s; s = y + v; return y; }
};
float coefficient(double hz, double fs) { const double g = std::tan(pi * jmin(hz, 0.45 * fs) / fs); return (float) (g / (1 + g)); }

// Binaural: one azimuth of seven (-90..+90 degrees). The far ear hears it quieter, up to 0.65 ms later and darker.
struct Azimuth
{
    float ring[256] {}, near = 1, far = 1, delay = 0, coef = 1;
    int at = 0;
    bool left = false;
    OnePole shade;
    void prepare(int b, double fs)
    {
        const double a = std::abs(std::sin((b - 3) / 3.0 * pi / 2));
        *this = {}, near = (float) std::sqrt(1 + a), far = (float) std::sqrt(1 - 0.8 * a), left = b < 3;
        delay = (float) jmin(254.0, 0.00065 * fs * a), coef = coefficient(12000 - 9500 * a, fs);
    }
    void step(float x, float* y)
    {
        if (delay <= 0) { y[0] += x, y[1] += x; return; } // straight ahead
        ring[at] = x;
        const int i = (int) delay;
        const float f = delay - (float) i, d0 = ring[(at - i) & 255], d1 = ring[(at - i - 1) & 255];
        at = (at + 1) & 255;
        y[left ? 0 : 1] += near * x, y[left ? 1 : 0] += far * shade.low(d0 + f * (d1 - d0), coef);
    }
};

// 0.5.4: symmetric +-d cents wet detune (two Doppler delay-line pitch shifters per channel, loudness-matched).
struct DetuneSpreadUnit
{
    std::vector<float> buf[2];
    size_t mask = 0, w = 0;
    double wn = 1920.0, invWn = 1.0 / 1920.0;
    double c50 = 0.0, c300 = 0.0, eStep = 0.0;
    double d = 0.0, e = 0.0;
    double ph[2][2] {}; // [channel][0=up, 1=down]
    double eIn = 0.0, eOut = 0.0, g = 1.0;

    void prepare(double fs)
    {
        const int win = jmax(16, roundToInt(0.040 * fs));
        wn = (double) win;
        invWn = 1.0 / wn;
        const auto size = (size_t) nextPowerOfTwo(win + 16);
        mask = size - 1;
        for (int c = 0; c < 2; ++c) buf[c].assign(size, 0.0f);
        c50 = 1.0 - std::exp(-1.0 / (0.050 * fs));
        c300 = 1.0 - std::exp(-1.0 / (0.300 * fs));
        eStep = 1.0 / (0.030 * fs);
        reset();
    }
    void reset()
    {
        for (int c = 0; c < 2; ++c) std::fill(buf[c].begin(), buf[c].end(), 0.0f);
        w = 0;
        d = 0.0, e = 0.0;
        resetPhaseAndGain();
    }
    void resetPhaseAndGain()
    {
        ph[0][0] = 0.0, ph[0][1] = 0.25; // L: UP 0.0, DOWN 0.25
        ph[1][0] = 0.25, ph[1][1] = 0.0; // R: UP 0.25, DOWN 0.0
        eIn = 0.0, eOut = 0.0, g = 1.0;
    }
    inline float readTap(int c, double tapDelay) const
    {
        const int dInt = (int) std::floor(tapDelay);
        const float frac = (float) (tapDelay - (double) dInt);
        const auto& b = buf[c];
        return cubic(b[(w - (size_t) dInt + 1) & mask], b[(w - (size_t) dInt) & mask],
                     b[(w - (size_t) dInt - 1) & mask], b[(w - (size_t) dInt - 2) & mask], frac);
    }
    inline void processSample(float& wl, float& wr, float paramCents)
    {
        const size_t wi = w;
        buf[0][wi] = wl;
        buf[1][wi] = wr;
        const double target = (double) paramCents;
        const bool engaged = target > 0.0005;
        if (!engaged && e <= 0.0)
        {
            if (d > 0.0)
            {
                d += c50 * (target - d);
                if (d < 1e-12) d = 0.0;
            }
            w = (wi + 1) & mask;
            return;
        }
        d += c50 * (target - d);
        if (d < 1e-12) d = 0.0;
        if (engaged) e = jmin(1.0, e + eStep);
        else e = jmax(0.0, e - eStep);
        if (e <= 0.0)
        {
            resetPhaseAndGain();
            w = (wi + 1) & mask;
            return;
        }
        const double rUp = std::exp2(d / 1200.0);
        const double rDown = 1.0 / rUp;
        const double inc[2] { (1.0 - rUp) * invWn, (1.0 - rDown) * invWn };
        double y[2];
        for (int c = 0; c < 2; ++c)
        {
            double sum = 0.0;
            for (int s = 0; s < 2; ++s)
            {
                double p = ph[c][s];
                double p2 = p + 0.5;
                if (p2 >= 1.0) p2 -= 1.0;
                const double sp = std::sin(pi * p);
                const double g1 = sp * sp;
                const double g2 = 1.0 - g1;
                sum += g1 * (double) readTap(c, 1.0 + p * wn) + g2 * (double) readTap(c, 1.0 + p2 * wn);
                p += inc[s];
                p -= std::floor(p);
                if (p >= 1.0) p = 0.0;
                ph[c][s] = p;
            }
            y[c] = 0.5 * sum;
        }
        const double inE = (double) wl * (double) wl + (double) wr * (double) wr;
        const double outE = y[0] * y[0] + y[1] * y[1];
        eIn += c300 * (inE - eIn);
        eOut += c300 * (outE - eOut);
        if (eIn < 1e-24) eIn = 0.0;
        if (eOut < 1e-24) eOut = 0.0;
        const double gTarget = jlimit(1.0, 1.6, std::sqrt((eIn + 1e-12) / (eOut + 1e-12)));
        g += c50 * (gTarget - g);
        const double det0 = y[0] * g, det1 = y[1] * g;
        const float out0 = (float) ((double) wl * (1.0 - e) + det0 * e);
        const float out1 = (float) ((double) wr * (1.0 - e) + det1 * e);
        wl = std::abs(out0) < 1e-30f ? 0.0f : out0;
        wr = std::abs(out1) < 1e-30f ? 0.0f : out1;
        w = (wi + 1) & mask;
    }
};
} // namespace

const char* const starling::noteNames[] = { "1/64", "1/32T", "1/32", "1/16T", "1/16", "1/16D", "1/8T", "1/8", "1/8D", "1/4T", "1/4", "1/4D", "1/2T", "1/2", "1/2D", "1 bar", "2 bars" };

double starling::window(int shape, double x, double skew)
{
    const double k = 0.02 + 0.96 * skew, p = x < k ? 1 - x / k : (x - k) / (1 - k);
    switch (shape)
    {
        case 0: return 0.5 + 0.5 * std::cos(pi * p); // hann
        case 1: return release(p, 0.16, 0.8);       // dome
        default: return release(p, 0, 1.2);        // lean
    }
}

// ================================ The engine ================================
// Read parameters once per host block. Events, capture, active voices and feedback advance sample by sample;
// the fixed 32-sample feedback delay is independent of host block size. All storage is prepared ahead of time.
struct StarlingProcessor::Engine
{
    static constexpr int K = 32;
    std::array<std::atomic<float>*, starling::numParams> raw {};
    float v[starling::numParams] {}; // this block's parameters
    double fs = 48000;
    Capture capture;            // main input history; sidechain only triggers
    // Locked clocks steal: the oldest grain moves to one of 16 tail voices and releases over 2 ms, so the new one is on time.
    static constexpr int tail = 16;
    std::array<Grain, starling::maxGrains + tail> grains {};
    int voiceCount = 0, stolen = 0;
    std::array<float, 1025> env[starling::numWindows] {}, taps {}, expTab {}; // immutable windows; sin^2 pitch taps; exp(-8x) decay table
    std::array<float, 65> envEnergy[starling::numWindows] {}, envMean[starling::numWindows] {}; // quadrature tables for envelope RMS & mean vs exp rate (0..8)
    Onset onsets[2];
    float fastRelease = 0, slowAttack = 0, slowRelease = 0, freezeStep = 0, ccGlide = 0;
    int holdoff = 0;
    // The clock: grains (stream phase) since the last tick; sync while playing: the last whole grain on the host's grid.
    double phase = 0, lastTick = -1;
    bool wasPlaying = false;
    int stream = 0;              // the lane (head) of the last grain; one head alternates two lanes, 0.1.0's L/R streams
    double gap = 1;              // samples between clock grains
    bool wasFrozen = false;
    double scanned = 0;          // the scan's extra distance back (samples)
    double lastStart = 0;        // the previous grain's capture position, for repeat
    uint32 seed = 1, nextGrain = 0;
    // MIDI: held notes (last-note priority) and the fixed controller map's smoothed values, -1 until received.
    std::array<int, 128> held {};
    std::array<float, 128> velocities {};
    int heldCount = 0;
    float velocity = 1;
    float cc[4] {}, ccTarget[4] {};
    int lastNote = 60;
    // Held-chord heads: each held note keeps its head until released, so a middle note-off renumbers nothing.
    std::array<int, 4> slotNote {}, slotOrder {};
    int noteOrder = 0;
    // All quality paths are prepared once; changing quality never allocates on the audio thread.
    std::array<std::unique_ptr<dsp::Oversampling<float>>, 4> oversamplers;
    int quality = -1, previousQuality = 0, qualityFade = 0;
    float meters[3] {};
    float fbRing[2][K] {};
    int64 now = 0;               // samples since reset
    double overlap = 0;          // smoothed sum of the windows sounding
    float overlapAttack = 0, overlapRelease = 0;
    OnePole lows[2], highs[2], dc[2], outputDc[2];
    std::vector<float> diffusion[4];
    size_t diffusionAt[4] {};
    float level = 0, inputLevel = 0, levelGlide = 0, inputAttack = 0, inputRelease = 0, meterDecay = 0;
    bool quietTelemetry = false; // no audio in or out this block: the editor's telemetry holds still
    float lastOutputPeak = 0;
    float lowpass = 0, highpass = 0, dcCoef = 0, outputDcCoef = 0; // the fixed feedback band and DC blockers
    float limEnv = 0, limPrev[2] {}, limRel = 0; // stereo-linked zero-latency true-peak safety guard on wet output
    SmoothedValue<float> mix, gain, verb, width, feedback, power;
    std::array<Azimuth, 7> buses;    // binaural; they run while any grain is routed to them (`spatial` grains)
    int spatial = 0;
    OnePole tone[2][2];          // the one-knob filter: two one-poles per channel, low-pass (< 0) or high-pass (> 0)
    OnePole lowCut[2][2];        // 0.6.0 Bloom: the wet signal's low cut (two 80 Hz poles: -3 dB near 125 Hz, 12 dB/oct)
    float lowCutCoef = 0, lowCutMix = 0;
    bool octaveGrain = false;    // 0.6.0 Bloom: the grain being spawned is the shimmer's, an octave above the voice
    int shimmerTick = 0;
    double tempo = 120;          // the host's, for Bloom's smear in beats
    float toneCoef = 0, toneMix = 0;
    int toneMode = 0;
    StarlingReverb reverb; // STARLING_REVERB
    DetuneSpreadUnit detuneSpread;
    // 0.5.2 phase coherence: the last grain of each pitch (ratio, direction, mode) is a chain the next one continues in phase.
    struct Chain { double st = 0, p0 = 0, t0 = 0; int dir = 0; bool shifted = false, live = false; double span = 0; int64 spanAt = -1; };
    std::array<Chain, 8> chains {};
    int chainNext = 0;
    int coarse = 1;              // the mip level the similarity search scans (~24 kHz)
    double tonePeriod = 0;       // tone lock: the source's period near the anchor (samples), 0 = no pitch found
    int64 toneAt = -1;           // when it was measured
    double spectraPeriod = 0;    // cached source period for spectra phase alignment
    int64 spectraAt = -1;
    float cohE = 0, incohE = 0;  // smoothed summed vs per-grain energy for amplitude-invariant coherent overlap norm

    void prepare(double sr, starling::Feed& feed)
    {
        fs = sr > 0 && sr < 1.0e7 ? sr : 48000.0;
        coarse = fs <= 64000 ? 1 : fs <= 128000 ? 2 : 3;
        const auto size = (size_t) nextPowerOfTwo((int) ((starling::maxBackSeconds + 2.5) * fs));
        capture.wave = &feed.wave, capture.at = &feed.at;
        capture.prepare(size, (int) (starling::maxBackSeconds * fs / starling::Feed::bins), starling::maxBackSeconds * fs);
        for (int k = 0; k < 4; ++k) diffusion[k].assign((size_t) (fs * (k < 2 ? 0.0047 : 0.0071)) + 1, 0.0f);
        for (size_t q = 0; q < oversamplers.size(); ++q)
        {
            oversamplers[q] = std::make_unique<dsp::Oversampling<float>>(2, q, dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
            oversamplers[q]->initProcessing(K);
        }
        reverb.prepare(fs); // STARLING_REVERB
        detuneSpread.prepare(fs);
        fastRelease = (float) std::exp(-1 / (0.015 * fs)), slowAttack = (float) (1 - std::exp(-1 / (0.03 * fs)));
        slowRelease = (float) (1 - std::exp(-1 / (0.3 * fs))), holdoff = (int) (0.05 * fs);
        freezeStep = (float) (1 / (0.02 * fs)), ccGlide = (float) (1 - std::exp(-1 / (0.03 * fs)));
        overlapAttack = (float) (1 - std::exp(-1 / (0.002 * fs))), overlapRelease = (float) (1 - std::exp(-1 / (0.08 * fs)));
        levelGlide = (float) (1 - std::exp(-1 / (0.1 * fs)));
        inputAttack = (float) (1 - std::exp(-1 / (0.01 * fs))), inputRelease = (float) (1 - std::exp(-1 / (2.0 * fs)));
        meterDecay = std::pow(0.9995f, (float) (48000 / fs)); // the same 42 ms fall at every rate
        lowpass = coefficient(4000, fs), highpass = coefficient(30, fs), dcCoef = coefficient(20, fs), outputDcCoef = coefficient(8, fs), lowCutCoef = coefficient(80, fs);
        limRel = (float) std::exp(-1.0 / (0.005 * fs));
        for (auto* s : { &mix, &gain, &verb, &width, &feedback, &power }) s->reset(fs, 0.02);
        for (size_t j = 0; j < taps.size(); ++j)
        {
            taps[j] = (float) std::pow(std::sin(pi * (double) j / 1024), 2);
            expTab[j] = (float) std::exp(-8.0 * (double) j / 1024);
            for (int shape = 0; shape < starling::numWindows; ++shape) env[shape][j] = (float) starling::window(shape, (double) j / 1024, 0.5);
        }
        for (int shape = 0; shape < starling::numWindows; ++shape)
            for (int ki = 0; ki <= 64; ++ki)
            {
                const double k = ki * 8.0 / 64.0;
                double sum2 = 0.0, sum1 = 0.0;
                for (int m = 0; m < 256; ++m)
                {
                    const double u = (m + 0.5) / 256.0;
                    const double w = starling::window(shape, 0.5 + 0.5 * u, 0.5) * std::exp(-k * u);
                    sum2 += w * w;
                    sum1 += w;
                }
                envEnergy[shape][(size_t) ki] = (float) (sum2 / 256.0);
                envMean[shape][(size_t) ki] = (float) (sum1 / 256.0);
            }
    }
    void reset(starling::Feed& feed)
    {
        capture.reset();
        voiceCount = 0, grains = {}, onsets[0] = onsets[1] = {}, phase = 0, lastTick = -1, wasPlaying = false, stream = 1, scanned = 0, lastStart = 0, seed = 0x5117u;
        nextGrain = 0, stolen = 0, wasFrozen = false, gap = 1;
        chains = {}, chainNext = 0, tonePeriod = 0, toneAt = -1, spectraPeriod = 0, spectraAt = -1, cohE = 0, incohE = 0;
        slotNote.fill(-1);
        heldCount = 0, velocity = 1, now = 0, overlap = 0, level = inputLevel = 0, lastNote = 60;
        quality = -1, qualityFade = 0;
        std::fill(std::begin(meters), std::end(meters), 0.0f);
        limEnv = 0.0f, limPrev[0] = limPrev[1] = 0.0f;
        feed.note.store(60), feed.time.store(0), feed.events.store(0);
        std::fill(std::begin(cc), std::end(cc), -1.0f), std::fill(std::begin(ccTarget), std::end(ccTarget), -1.0f);
        for (auto& r : fbRing) std::fill(std::begin(r), std::end(r), 0.0f);
        std::fill(std::begin(diffusionAt), std::end(diffusionAt), (size_t) 0);
        lows[0] = lows[1] = highs[0] = highs[1] = dc[0] = dc[1] = outputDc[0] = outputDc[1] = {};
        for (int b = 0; b < 7; ++b) buses[(size_t) b].prepare(b, fs);
        detuneSpread.reset();
        spatial = 0, toneMode = 0, toneMix = 0, tone[0][0] = tone[0][1] = tone[1][0] = tone[1][1] = {};
        lowCut[0][0] = lowCut[0][1] = lowCut[1][0] = lowCut[1][1] = {}, lowCutMix = 0, octaveGrain = false, shimmerTick = 0, tempo = 120;
        for (auto& w : feed.wave) w.store(0, std::memory_order_relaxed);
        feed.at.store(0, std::memory_order_relaxed);
        feed.fired.store(0, std::memory_order_relaxed);
        feed.lastFire.store(-1, std::memory_order_relaxed), feed.lastPitch.store(0, std::memory_order_relaxed), feed.lastLength.store(0, std::memory_order_relaxed);
        read();
        width.setCurrentAndTargetValue(0.8f * (v[Width] / 100));
        feedback.setCurrentAndTargetValue(loop());
        power.setCurrentAndTargetValue((float) (1 - 0.5 * jlimit(0.0, 1.0, separation() + (pitched() ? 1 : 0))));
        mix.setCurrentAndTargetValue(v[Mix] / 100), gain.setCurrentAndTargetValue(Decibels::decibelsToGain(v[Output])), verb.setCurrentAndTargetValue(0);
    }
    void read()
    {
        for (size_t i = 0; i < raw.size(); ++i) v[i] = raw[i]->load(std::memory_order_relaxed);
        if (v[PitchSnap] < .5f) v[Pitch] = std::round(v[Pitch]); // semi: whole semitones, whatever automation sends
        voiced();
    }
    bool bloom() const { return v[Voicing] > .5f; }
    // 0.6.0 Bloom: always the overlap clock (tone lock stays), with density read as x4 .. x16 grains per size.
    void voiced()
    {
        if (v[Voicing] > .5f)
            v[Lock] = v[Lock] > 1.5f ? 2.0f : 1.0f, v[Density] = (float) densityFromOverlap(4 + 12 * (double) (v[Density] - 1) / 63);
    }
    // Bloom's smear in ms: a cubic share of a beat (notes) or of 500 ms (time).
    double smearMs() const { return bloomSmear(v[Scatter]) * (v[SizeSync] < .5f ? 60000 / tempo : 500.0); }
    bool shimmering() const { return v[Voicing] > .5f && v[Shimmer] > 0 && roundToInt(v[Heads]) == 0 && roundToInt(v[Harmony]) != 5; }
    float envelope(const Grain& g) const
    {
        // 0.5.0: shape morphs smoothly from a full-length Hann cloud (0%) to a sharp percussive expodec stutter
        // (100%: fast raised-cosine attack >= 1.5 ms, short exponential decay, silent gaps between grains).
        const float at = (float) g.phase * g.invDuty;
        if (at >= 1.0f)
            return 0.0f;
        const bool rising = at < g.peak;
        const float x = rising ? at * g.attack : 0.5f + (at - g.peak) * g.decay;
        float w = lookup(env[g.shape], x);
        if (rising)
        {
            if (g.expRise > 0.0f)
                w *= lookup(expTab, g.expRise * (1.0f - 2.0f * x) * 0.125f);
        }
        else if (g.expDecay > 0.0f)
            w *= lookup(expTab, g.expDecay * (2.0f * x - 1.0f) * 0.125f);
        return w;
    }

    float random() { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return (float) (seed >> 8) * 0x1p-24f; } // 0..1
    float macro(int i) const { return jmin(1.0f, v[i] / 100 + control(i - Motion)); }
    float control(int k) const { return jmax(0.0f, cc[k]); } // a controller's value, 0 until received
    static float lookup(const std::array<float, 1025>& t, float x)
    {
        const float at = jlimit(0.0f, 1024.0f, x * 1024);
        const int j = jmin(1023, (int) at);
        return t[(size_t) j] + (at - (float) j) * (t[(size_t) j + 1] - t[(size_t) j]);
    }
    static float lookup65(const std::array<float, 65>& t, float k)
    {
        const float at = jlimit(0.0f, 64.0f, k * 8.0f);
        const int j = jmin(63, (int) at);
        return t[(size_t) j] + (at - (float) j) * (t[(size_t) j + 1] - t[(size_t) j]);
    }

    // Captured audio is not saved: after a reset (a reopened project, a new buffer size) freeze refills 4 s first.
    float loop() const // the feedback amount; Bloom has no floor (0 is none)
    {
        if (bloom()) return jmin(0.95f, 0.48f * macro(Bloom) + v[Feedback] / 100);
        return jmin(0.95f, 0.12f + 0.48f * macro(Bloom) + v[Feedback] / 100);
    }
    bool holding() const { return v[Freeze] > 0.5f && capture.head >= (int64) (4 * fs); }
    // Bloom: 10 ms of smear already decorrelates grains, so from there the overlap law is the measured, power-like one.
    double separation() const { return bloom() ? smearMs() / 10 + 4 * macro(Chaos) + macro(Motion) : v[Scatter] / 25 + 4 * macro(Chaos) + macro(Motion); }
    bool pitched() const { return std::abs(v[Pitch]) > .005f || heldCount > 0 || v[Freeze] > .5f || (v[Heads] > .5f && v[Harmony] > .5f && v[Harmony] < 4.5f); }
    double note(int k, double bpm) const { return 240.0 * starling::noteNum[k] / starling::noteDen[k] / bpm * fs; }
    double grainSize(double bpm) const
    {
        if (bloom()) { const double n = sizeTravel.to(v[Size]); return v[SizeSync] < .5f ? note(bloomSizeNote(n), bpm) : bloomFreeMs(n) * fs / 1000; }
        return v[SizeSync] < .5f ? note(syncIndex(sizeTravel.to(v[Size])), bpm) : v[Size] * fs / 1000;
    }
    // Tone lock: one grain per head per period of the tone the grains play - the source's own period (measured near the
    // anchor) over the pitch ratio (knob and held note), folded by octaves into [max(20 Hz, 1/(0.75*size)), 2 kHz] -
    // so the grain rate always sits on an octave of the played pitch while keeping short grains continuously overlapped.
    // Unpitched input keeps 0.2's clock: c3 (or the held note) transposed by pitch.
    double toneGap(double size) const
    {
        const double st = v[Pitch] + (heldCount > 0 ? held[(size_t) heldCount - 1] - 60 : 0);
        if (tonePeriod <= 0)
            return fs / jlimit(20.0, 2000.0, 261.6255653 * std::exp2((heldCount > 0 ? held[(size_t) heldCount - 1] - 60 : v[Pitch]) / 12.0));
        const int heads = roundToInt(v[Heads]) + 1;
        const double maxGap = jlimit(fs / 1000.0, fs / 20.0, 0.75 * size);
        double g = tonePeriod / (heads * std::exp2(jlimit(-48.0, 48.0, st) / 12));
        while (g < fs / 2000) g *= 2;
        while (g > maxGap) g *= .5;
        return g;
    }
    // 0.5.2 phase coherence. Fill `refBuf` with `count` level-k mono samples from `a`, `stride` apart, and return energy.
    double fillRef(int k, int64 a, int count, int stride, double* refBuf) const
    {
        const auto m = capture.mask[k];
        const auto& dl = capture.data[k][0], &dr = capture.data[k][1];
        double xx = 0;
        for (int j = 0; j < count; ++j)
        {
            const auto i = (size_t) (a + (int64) j * stride) & m;
            const double x = (double) dl[i] + (double) dr[i];
            refBuf[j] = x, xx += x * x;
        }
        return xx;
    }
    // Energy of `count` level-k mono samples from `a`, `stride` apart.
    double monoEnergy(int k, int64 a, int count, int stride) const
    {
        const auto m = capture.mask[k];
        const auto& dl = capture.data[k][0], &dr = capture.data[k][1];
        double xx = 0;
        for (int j = 0; j < count; ++j)
        {
            const auto i = (size_t) (a + (int64) j * stride) & m;
            const double x = (double) dl[i] + (double) dr[i];
            xx += x * x;
        }
        return xx;
    }
    // Normalised cross-correlation against pre-extracted `refBuf` with energy `xx`. Returns 0 when non-positive or silent.
    double corrRef(int k, int64 b, int count, int stride, const double* refBuf, double xx) const
    {
        const auto m = capture.mask[k];
        const auto& dl = capture.data[k][0], &dr = capture.data[k][1];
        double xy = 0, yy = 0;
        for (int j = 0; j < count; ++j)
        {
            const auto ib = (size_t) (b + (int64) j * stride) & m;
            const double y = (double) dl[ib] + (double) dr[ib];
            xy += refBuf[j] * y, yy += y * y;
        }
        return xy > 0 && yy > 1e-9 ? xy / std::sqrt(xx * yy) : 0.0;
    }
    // The written span of the capture a level-k reader may use.
    double newest(int k) const { return (double) capture.head - Capture::readMargin(k); }
    double oldest(int k) const { return (double) capture.head - capture.history + Capture::readMargin(k) + 128; }
    // Waveform similarity (WSOLA): the offset D, nearest d0 within `reach` and inside [lo, hi], at which the source around
    // ref + D best matches the source around ref, so a grain starting at ref + D continues one reading ref in phase.
    // Spirals outward from d0 at ~12 kHz with step-2 decimation (falling back to ~24 kHz for high-only signals), exits
    // early on the nearest strong peak, checks +-1 coarse neighbours, then refines at full rate with a parabola.
    double match(double ref, double uLo, double uHi, double d0, double reach, double lo, double hi) const
    {
        constexpr double none = std::numeric_limits<double>::quiet_NaN();
        const double dLo = jmax(d0 - reach, lo), dHi = jmin(d0 + reach, hi);
        if (!(dLo <= dHi)) return none;
        int L = jmin(levels - 1, coarse + 1);
        int s = 1 << L;
        constexpr int points = 32, stride = 2;
        double refBuf[64] {};
        double half = 0.5 * points * stride * s + 2 * s;
        double o = jmin(uHi, newest(L) - (ref + jmax(0.0, dHi) + half + s));
        if (o < uLo - 0.02 * fs || ref + jmin(0.0, dLo) + o - half - s < oldest(L)) return none;
        double centre = ref + o;
        int64 a = (int64) std::floor((centre + delay[L]) / s) - points * stride / 2;
        double xx = fillRef(L, a, points, stride, refBuf);
        if (xx <= 1e-9 && L > coarse) // high-frequency content filtered out at 12 kHz: retry at 24 kHz
        {
            L = coarse, s = 1 << L, half = 0.5 * points * stride * s + 2 * s;
            o = jmin(uHi, newest(L) - (ref + jmax(0.0, dHi) + half + s));
            if (o < uLo - 0.02 * fs || ref + jmin(0.0, dLo) + o - half - s < oldest(L)) return none;
            centre = ref + o;
            a = (int64) std::floor((centre + delay[L]) / s) - points * stride / 2;
            xx = fillRef(L, a, points, stride, refBuf);
        }
        if (xx <= 1e-9) return none;
        const int64 cLo = (int64) std::floor(dLo / s), cHi = (int64) std::ceil(dHi / s);
        const int64 c0 = jlimit(cLo, cHi, (int64) std::floor(d0 / s + 0.5));
        const int64 maxStep = jmax(c0 - cLo, cHi - c0);
        const double invReach = 0.1 / jmax(1.0, reach);
        int64 best = c0, bestStep = 0;
        double bestScore = -1.0e9, bestRaw = 0;
        const auto check = [&](int64 d, int64 step) {
            const double ncc = corrRef(L, a + d, points, stride, refBuf, xx);
            const double score = ncc - invReach * std::abs((double) (d * s) - d0);
            if (score > bestScore) bestScore = score, bestRaw = ncc, best = d, bestStep = step;
        };
        for (int64 step = 0; step <= maxStep; step += 2)
        {
            if (c0 + step <= cHi) check(c0 + step, step);
            if (step > 0 && c0 - step >= cLo) check(c0 - step, step);
            if (bestRaw >= 0.92 && step >= bestStep + 4) break; // nearest strong phase lock found
        }
        if (bestRaw >= 0.40)
        {
            const int64 b0 = best;
            for (int64 d : { b0 - 1, b0 + 1 })
            {
                if (d < cLo || d > cHi) continue;
                const double ncc = corrRef(L, a + d, points, stride, refBuf, xx);
                const double score = ncc - invReach * std::abs((double) (d * s) - d0);
                if (score > bestScore) bestScore = score, bestRaw = ncc, best = d;
            }
        }
        if (bestRaw < 0.65) return none;
        constexpr int fine = 48, fStride = 2;
        const int64 b = (int64) std::floor(centre) - fine * fStride / 2;
        const double xx0 = fillRef(0, b, fine, fStride, refBuf);
        if (xx0 <= 1e-9) return none;
        const int64 fLo = jmax((int64) std::ceil(dLo), best * s - s), fHi = jmin((int64) std::floor(dHi), best * s + s);
        if (fLo > fHi || fHi - fLo >= 38) return none;
        double sc[40] {};
        int64 top = fLo;
        for (int64 D = fLo; D <= fHi; ++D)
            if ((sc[D - fLo] = corrRef(0, b + D, fine, fStride, refBuf, xx0)) > sc[top - fLo]) top = D;
        if (sc[top - fLo] < 0.65) return none;
        double D = (double) top;
        if (top > fLo && top < fHi)
        {
            const double l = sc[top - 1 - fLo], c = sc[top - fLo], r = sc[top + 1 - fLo], den = l - 2 * c + r;
            if (den < 0) D += jlimit(-0.5, 0.5, 0.5 * (l - r) / den);
        }
        return jlimit(dLo, dHi, D);
    }
    // Source fundamental period (samples) starting near base time `centre`; 0 when no clear pitch (30 Hz - 2 kHz).
    // Tracks `hint` in O(1) when steady; otherwise scans at ~6 kHz (step 1 for >= 250 Hz, step 2 below) and refines at full rate.
    double sourcePeriod(double centre, double hint = 0) const
    {
        const int L = jmin(levels - 1, coarse + 2), s = 1 << L;
        const double fc = fs / s;
        const int stride = fc > 9000 ? 2 : 1, points = 32;
        const int lMin = jmax(2, (int) std::floor(fc / 2000)), lMax = jmin(420, (int) std::ceil(fc / 30));
        const double span = (double) (points * stride + lMax + 2) * s;
        const double from = jmin(centre, newest(L) - span - 2 * s);
        if (from < oldest(L)) return 0;
        const int64 a = (int64) std::floor((from + delay[L]) / s);
        double refBuf[64] {};
        const double xx = fillRef(L, a, points, stride, refBuf);
        if (xx <= 1e-9) return 0;
        int lag = 0;
        if (hint > 0)
        {
            const int hLag = (int) std::floor(hint / s + 0.5);
            if (hLag >= lMin && hLag <= lMax)
            {
                int bLag = hLag;
                double bVal = corrRef(L, a + hLag, points, stride, refBuf, xx);
                if (hLag - 1 >= lMin) { const double vv = corrRef(L, a + hLag - 1, points, stride, refBuf, xx); if (vv > bVal) bVal = vv, bLag = hLag - 1; }
                if (hLag + 1 <= lMax) { const double vv = corrRef(L, a + hLag + 1, points, stride, refBuf, xx); if (vv > bVal) bVal = vv, bLag = hLag + 1; }
                if (bVal >= 0.88)
                {
                    const int halfLag = (int) std::floor(bLag * 0.5 + 0.5);
                    if (halfLag < lMin || corrRef(L, a + halfLag, points, stride, refBuf, xx) < 0.88) lag = bLag;
                }
            }
        }
        if (lag == 0)
        {
            double c[424] {};
            const int denseEnd = jmin(lMax, 24);
            double top = 0;
            bool dipped = false;
            c[lMin - 1] = corrRef(L, a + lMin - 1, points, stride, refBuf, xx);
            if (c[lMin - 1] < 0.5) dipped = true;
            c[lMin] = corrRef(L, a + lMin, points, stride, refBuf, xx);
            if (c[lMin] < 0.5) dipped = true;
            top = c[lMin];
            int lastL = lMin;
            for (int l = lMin + 1; l <= denseEnd + 1 && l <= lMax + 1; ++l)
            {
                c[l] = corrRef(L, a + l, points, stride, refBuf, xx);
                lastL = l;
                if (l <= lMax) top = jmax(top, c[l]);
                const double prev = c[l - 1];
                if (prev < 0.5) dipped = true;
                if (dipped && prev >= 0.93 && prev >= c[l - 2] && prev >= c[l]) { lag = l - 1; break; }
            }
            if (lag == 0 && lastL <= lMax)
            {
                double p2 = c[lastL - 1], p1 = c[lastL];
                int p1L = lastL;
                for (int l = lastL + 2; l <= lMax + 2; l += 2)
                {
                    const double cur = corrRef(L, a + l, points, stride, refBuf, xx);
                    c[l] = cur;
                    if (l <= lMax) top = jmax(top, cur);
                    if (p1 < 0.5) dipped = true;
                    if (dipped && p1 >= 0.92 && p1 >= p2 && p1 >= cur) { lag = p1L; break; }
                    p2 = p1, p1 = cur, p1L = l;
                }
            }
            if (lag == 0)
            {
                if (top < 0.8) return 0;
                bool dip2 = c[lMin - 1] < 0.5;
                for (int l = lMin; l <= denseEnd && lag == 0; ++l)
                {
                    if (c[l] < 0.5) dip2 = true;
                    if (dip2 && c[l] >= 0.9 * top && c[l] >= c[l - 1] && c[l] >= c[l + 1]) lag = l;
                }
                if (lag == 0)
                {
                    double prevV = c[denseEnd];
                    for (int l = lastL + 2; l <= lMax && lag == 0; l += 2)
                    {
                        const double cur = c[l];
                        if (cur < 0.5) dip2 = true;
                        const double nxt = l + 2 <= lMax + 2 ? c[l + 2] : 0.0;
                        if (dip2 && cur >= 0.9 * top && cur >= prevV && cur >= nxt) lag = l;
                        prevV = cur;
                    }
                }
            }
            if (lag > denseEnd)
            {
                int bLag = lag;
                double bVal = c[lag];
                if (lag - 1 >= lMin) { const double vv = corrRef(L, a + lag - 1, points, stride, refBuf, xx); if (vv > bVal) bVal = vv, bLag = lag - 1; }
                if (lag + 1 <= lMax) { const double vv = corrRef(L, a + lag + 1, points, stride, refBuf, xx); if (vv > bVal) bVal = vv, bLag = lag + 1; }
                lag = bLag;
            }
        }
        if (lag == 0) return 0;
        constexpr int fine = 64, fStride = 2;
        const int64 b = (int64) std::floor(from);
        const double xx0 = fillRef(0, b, fine, fStride, refBuf);
        if (xx0 <= 1e-9) return 0;
        const int64 fLo = (int64) lag * s - s, fHi = (int64) lag * s + s;
        if (fHi - fLo >= 38) return 0;
        double sc[40] {};
        int64 best = fLo;
        for (int64 T = fLo; T <= fHi; ++T)
            if ((sc[T - fLo] = corrRef(0, b + T, fine, fStride, refBuf, xx0)) > sc[best - fLo]) best = T;
        double T = (double) best;
        if (best > fLo && best < fHi)
        {
            const double l = sc[best - 1 - fLo], m = sc[best - fLo], r = sc[best + 1 - fLo], den = l - 2 * m + r;
            if (den < 0) T += jlimit(-0.5, 0.5, 0.5 * (l - r) / den);
        }
        return T;
    }
    double period(double bpm) const
    {
        return v[SizeSync] < .5f ? fs * 60 / bpm / jmax(1, roundToInt(v[Density] / 2)) : fs / v[Density];
    }
    double position(double bpm) const
    {
        const double back = v[Position] * fs / 1000;
        if (bloom()) return v[SizeSync] < .5f ? note(bloomPositionNote(v[Position]), bpm) : back; // Bloom: on the grid
        // The position travel is referenced to 120 BPM, then expressed as a ratio of the grain clock.
        const double reference = period(120) * .25;
        return v[SizeSync] < .5f ? std::round(back / reference) * (period(bpm) * .25) : back;
    }

    // Starts one grain after `wait` samples, `early` samples into its life (back-dated). Grains are dealt round-robin to
    // the heads' lanes: each lane has its own pan, a small size difference, a harmony interval and a position stagger.
    void spawn(int wait, double bpm, bool frozen, double early = 0)
    {
        const int heads = roundToInt(v[Heads]) + 1, lanes = jmax(2, heads), harmony = roundToInt(v[Harmony]);
        int side = stream = (stream + 1) % lanes;
        for (int k = 0; harmony == 5 && k < lanes && slotNote[(size_t) (side % heads)] < 0; ++k) side = stream = (stream + 1) % lanes;
        const int head = side % heads, heldNote = harmony == 5 ? slotNote[(size_t) head] : -1;
        if (v[Drop] > 0 && random() < v[Drop] / 100) return; // a silent beat: the clock keeps its time
        if (voiceCount - stolen == starling::maxGrains) // all voices busy: free lock skips (0.1.0); locked clocks steal the oldest
        {
            if (v[Lock] < .5f || voiceCount == starling::maxGrains + tail) return;
            Grain* oldest = nullptr;
            for (int k = 0; k < voiceCount; ++k)
                if (auto& o = grains[(size_t) k]; o.fade == 0 && (oldest == nullptr || nextGrain - o.tag > nextGrain - oldest->tag)) oldest = &o;
            oldest->fade = oldest->left = jmin(oldest->left, jmax(1, roundToInt(0.002 * fs))), ++stolen;
            if (oldest->wait > 0) oldest->length = oldest->left; // not started: trace() still sees its first sample
        }
        auto* g = &grains[(size_t) voiceCount++];
        g->tag = ++nextGrain, g->fade = 0;
        const double stereo = 0.8 + 0.2 * macro(Bloom);
        double size = grainSize(bpm);
        size *= (1 + (2 * random() - 1) * 0.65 * macro(Texture)) * (side == 1 && !(v[Lock] > 1.5f && heads == 1) ? 1 + 0.04 * stereo : 1.0);
        if (v[Lock] > 1.5f) size = jmin(size, 120 * gap); // tone: the window shrinks to fit the voices
        size = jlimit(0.0005 * fs, v[SizeSync] > .5f ? 4 * fs : jmax(4 * fs, note(starling::numNotes - 1, bpm)), size);
        // 0.5.0: strictly in-tune pitch. Only the pitch knob, user-held MIDI notes, and unison/octave head lanes
        // change pitch (no chaos pitch randomisation, no detune spread, no fifth/third harmony intervals).
        double st = v[Pitch];
        constexpr int intervals[5][4] { { 0, 0, 0, 0 }, { 0, 12, -12, 24 }, { 0, 12, -12, 24 }, { 0, 12, -12, 24 }, { 0, 12, -12, 24 } };
        if (harmony == 5)
            st += heldNote >= 0 ? heldNote - 60 : 0;
        else
        {
            st += heldCount > 0 ? held[(size_t) heldCount - 1] - 60 : 0;
            int oct = intervals[harmony][head];
            while (st + oct > 48.0 && oct > 0) oct -= 12;
            while (st + oct < -48.0 && oct < 0) oct += 12;
            st += oct;
        }
        if (octaveGrain) st += 12; // Bloom's shimmer: an octave above the voice
        st = jlimit(-48.0, 48.0, st);
        const double r = std::exp2(st / 12);
        const int mip = r <= 1.19 ? 0 : jmin(levels - 1, (int) std::ceil(std::log2(r / 1.19)));
        // Exact octave shifts (+-12, +-24, +-36, +-48 st) read through the 8-tap Kaiser sinc, keeping 0..18 kHz clean on
        // octave-up and eliminating Hermite's imaging on octave-down. Pitch = 0 (bit-identical) and non-octaves keep Hermite.
        const bool octave = (mip > 0 && exactlyEqual(r, std::exp2(mip)))
                         || (r < 1.0 && (exactlyEqual(r, 0.5) || exactlyEqual(r, 0.25) || exactlyEqual(r, 0.125) || exactlyEqual(r, 0.0625)));
        const int kernel = octave ? 0 : -1;
        const int readMargin = Capture::readMargin(mip);
        const bool reverse = (random() < 0.65f * macro(Chaos) || (v[Reverse] > 0 && random() < v[Reverse] / 100)) || v[Backwards] > 0.5f, shifted = v[PitchMode] < 0.5f;
        const double dir = reverse ? -1 : 1;
        // Keep the tap modulation below 25 Hz even at +48 st. Grain length stays independent of pitch;
        // a tiny grain can still read through a longer, smooth pitch crossfade.
        // The read: how long it sounds and how much source it covers.
        const double dur = jmin(2.0e9, shifted ? size : size / r), span = shifted ? .04 * fs * jmax(1.0, r - 1) : 0;
        early = jmin(early, dur - 1); // a burst spaced over the plain size never back-dates past a shorter grain's end
        // How far back it starts: position (+ the scan) + spray, kept inside what the buffer holds for the whole grain
        // (live, the head moves on while it plays; frozen, it stands still). a: room needed ahead, b: behind.
        const double maxBack = starling::maxBackSeconds * fs;
        double back = position(bpm);
        const double spray = bloom() ? (smearMs() + 600 * macro(Chaos)) * fs / 1000 : (v[Scatter] * 20 + 600 * macro(Chaos)) * fs / 1000;
        double u = random();
        u = std::pow(u, 1 + 3 * (1 - macro(Texture))); // slope: small distances more likely
        const int sprayDir = roundToInt(v[SprayDir]); // both, back (older only), ahead (newer only)
        back += spray * (sprayDir == 1 || (sprayDir == 0 && (macro(Motion) > .5f || random() < .5f)) ? u : -u) + scanned;
        back += head * 0.25 * spray; // heads stagger behind the shared anchor
        // Repeat re-reads the previous grain's audio; the clamps below still keep it inside the buffer.
        if (v[Repeat] > 0 && g->tag > 1 && random() < v[Repeat] / 100) back = (double) capture.head + (frozen ? 0 : wait) - lastStart;
        const double extent = shifted ? size : dur * r;
        double a = 0, b = 0;
        if (frozen) a = extent + (shifted && reverse ? span : 0), b = shifted && !reverse ? span : 0;
        else if (shifted) a = reverse ? size + span : 0, b = reverse ? size : span;
        else if (reverse) a = extent, b = dur;
        else a = jmax(0.0, dur * (r - 1)), b = jmax(0.0, dur * (1 - r));
        // Fit the whole segment when possible; longer notes keep their start behind the write head and use the capture's splice.
        const double anchorBack = position(bpm) + scanned;
        const bool fits = a + b < maxBack - 2 * readMargin;
        const double backLo = fits ? readMargin + a : jmin(maxBack - readMargin, readMargin + a), backHi = fits ? maxBack - readMargin - b : maxBack - readMargin;
        back = jlimit(backLo, backHi, back);
        double alignLo = backLo, alignHi = backHi;
        if (sprayDir == 1 && back >= anchorBack) alignLo = jmax(alignLo, anchorBack);
        else if (sprayDir == 2 && back <= anchorBack) alignHi = jmin(alignHi, anchorBack);
        double start = (double) capture.head + (frozen ? 0 : wait) - back - (frozen ? 0 : early); // frozen, the head stood still
        // 0.5.2 phase coherence. Every grain reads at exactly r, but one starting at an arbitrary distance from the last
        // grain of its pitch turns the overlap-add into a frequency shifter: comb lines off the pitch (a sine at 440 Hz
        // came out at 448 Hz). So the start moves (at most 10 ms, inside the clamp above) to where the source continues
        // that grain's read in phase; tone lock, whose grains are one period apart, steps by whole source periods.
        const double t0 = (double) now + wait - early; // when the grain's first read would sound
        double read0 = shifted ? (reverse ? start + size : start) : (reverse ? start + dur * r : start);
        Chain* chain = nullptr;
        for (auto& c : chains)
            if (c.live && exactlyEqual(c.st, st) && c.dir == (int) dir && c.shifted == shifted) chain = &c;
        bool updateChain = chain == nullptr;
        if (chain != nullptr)
        {
            const double ref = chain->p0 + dir * r * (t0 - chain->t0), d0 = read0 - ref;
            const double lo = d0 + back - alignHi, hi = d0 + back - alignLo;
            double D = std::numeric_limits<double>::quiet_NaN();
            if (v[Lock] > 1.5f)
            {
                if (tonePeriod > 0)
                {
                    const double k0 = std::floor(d0 / tonePeriod + 0.5);
                    for (double k : { k0, k0 + 1, k0 - 1 })
                        if (std::isnan(D) && k * tonePeriod >= lo && k * tonePeriod <= hi) D = k * tonePeriod;
                }
            }
            else D = match(ref, jmin(0.0, dir * r * dur), jmax(0.0, dir * r * dur), d0, 0.01 * fs, lo, hi);
            if (!std::isnan(D)) start += D - d0, read0 = ref + D, updateChain = true;
            else
            {
                // Keep a live, audible phase chain intact if this grain simply sprayed into silence or a transient;
                // only re-anchor if the chain's own reference has left the buffer or sits in silence.
                const int s = 1 << coarse;
                const bool inBounds = ref >= oldest(coarse) + 0.05 * fs && ref <= newest(coarse) - 0.05 * fs;
                const int64 ra = (int64) std::floor((ref + delay[coarse]) / s) - 32;
                if (!inBounds || monoEnergy(coarse, ra, 32, 2) <= 1e-9) updateChain = true;
            }
        }
        else chain = &chains[(size_t) chainNext], chainNext = (chainNext + 1) % (int) chains.size(), chain->span = 0, chain->spanAt = -1;
        if (updateChain) chain->st = st, chain->p0 = read0, chain->t0 = t0, chain->dir = (int) dir, chain->shifted = shifted, chain->live = true;
        lastStart = start;
        g->wait = wait, g->length = jmax(2, (int) dur), g->left = g->length, g->phase = 0, g->inc = 1.0 / g->left;
        const double s = v[Shape] / 100.0, tilt = v[Tilt] / 100.0;
        const double activeLen = jmax(jmin((double) g->length, 0.004 * fs), std::pow(0.25, s) * g->length);
        const double duty = activeLen / g->length;
        const double minEdge = jlimit(0.001, 0.5, (0.0015 * fs) / activeLen);
        double basePeak = 0.5 * std::pow(minEdge / 0.5, s);
        basePeak = jlimit(minEdge, 1.0 - minEdge, basePeak - 0.3 * macro(Texture) * (1.0 - s));
        const double peak = tilt < 0 ? basePeak + (-tilt) * (minEdge - basePeak)
                                     : basePeak + tilt * ((1.0 - minEdge) - basePeak);
        g->shape = macro(Texture) < .33f ? 0 : macro(Texture) < .66f ? 1 : 2;
        g->invDuty = (float) (1.0 / duty);
        g->peak = (float) jlimit(minEdge, 1.0 - minEdge, peak);
        g->attack = 0.5f / g->peak, g->decay = 0.5f / (1.0f - g->peak);
        if (tilt < 0)
            g->expRise = 0.0f, g->expDecay = (float) jmin(8.0, 6.5 * s + 4.5 * (-tilt));
        else if (tilt > 0)
            g->expDecay = (float) (6.5 * s * (1.0 - tilt)), g->expRise = (float) jmin(8.0, (6.5 * s + 4.5) * tilt);
        else
            g->expRise = 0.0f, g->expDecay = (float) (6.5 * s);
        // Energy-based envelope loudness compensation: matches RMS energy to the unshaped base window (capped at +12 dB),
        // latched per grain so knob movement never clicks or zippers active grains.
        g->shaped = v[Shape] > 0.0f || std::abs(v[Tilt]) > 0.0f;
        if (g->shaped)
        {
            const double meanW2 = duty * ((double) g->peak * lookup65(envEnergy[g->shape], g->expRise)
                                          + (1.0 - (double) g->peak) * lookup65(envEnergy[g->shape], g->expDecay));
            const double meanW1 = duty * ((double) g->peak * lookup65(envMean[g->shape], g->expRise)
                                          + (1.0 - (double) g->peak) * lookup65(envMean[g->shape], g->expDecay));
            const double baseE = (double) envEnergy[g->shape][0], baseM = (double) envMean[g->shape][0];
            g->envGain = (float) jmin(4.0, std::sqrt(baseE / jmax(1.0e-6, meanW2)));
            const double rL1 = jlimit(0.05, 1.0, (double) g->envGain * meanW1 / baseM);
            const double coh = jlimit(0.0, 1.0, 1.0 - (separation() + (pitched() ? 1.0 : 0.0)));
            g->wRef = (float) (baseM * (1.0 + coh * (std::pow(rL1, 0.65) - 1.0)));
        }
        else
            g->envGain = 1.0f, g->wRef = 0.5f;
        g->shifted = shifted && std::abs(r - 1) > 1e-8, g->pitch = (float) st;
        g->step = shifted ? dir : dir * r;
        g->pos = shifted ? (reverse ? start + size : start) : (reverse ? start + dur * r : start);
        g->span = (float) jmax(2.0, 2 * std::round(span / 2)), g->tap = 0, g->tapStep = (float) (1 - r);
        if (g->shifted) // the two taps jump by span/2: whole source periods keep them (and each jump) in phase
        {
            if (chain->spanAt < 0 || now - chain->spanAt >= (int64) (0.05 * fs) || std::abs(chain->span - span) > 0.5 * span)
            {
                const double h = match(read0, jmin(0.0, dir * r * dur), jmax(0.0, dir * r * dur), 0.5 * span, 0.01 * fs, 0.25 * span, 0.5 * span);
                chain->span = std::isnan(h) ? 0.0 : 2 * h;
                chain->spanAt = now;
            }
            if (chain->span > 0 && chain->span >= 0.5 * span && chain->span <= span) g->span = (float) chain->span;
        }
        g->level = mip, g->kernel = kernel;
        if (early > 0) // back-dated: it began `early` samples ago at the same distance behind the input
        {
            g->phase = early * g->inc, g->pos += early * g->step, g->tap = (float) (early * g->tapStep);
            g->tap -= g->span * std::floor(g->tap / g->span);
            g->left = g->length = jmax(1, g->left - (int) early);
        }
        // Pan: the stream's side of the width plus a random spread; equal power, unity in the middle.
        // Single-head tone lock avoids audio-rate L/R alternation (which creates an f0/2 fifth sideband).
        const double lanePan = v[Lock] > 1.5f && heads == 1 ? 0.0 : (side == 0 ? -0.6 : lanes == 2 ? 0.6 : 1.2 * side / (lanes - 1) - 0.6);
        const double pan = jlimit(-1.0, 1.0, lanePan * stereo + (2 * random() - 1) * jmin(1.0, 0.25 + 0.7 * macro(Motion)));
        const double angle = (pan + 1) * pi / 4;
        float amp = (heldNote >= 0 ? velocities[(size_t) heldNote] : velocity) * g->envGain;
        g->wScale = 1.0f;
        if (octaveGrain) { const float shimmer = v[Shimmer] / 100; amp *= shimmer, g->wScale = shimmer; }
        g->gl = (float) (amp * std::cos(angle) * std::sqrt(2.0)), g->gr = (float) (amp * std::sin(angle) * std::sqrt(2.0));
        g->bus = -1, g->binP = 0.0f;
        if (v[Space] > .5f) // binaural: equal power between the two nearest of seven azimuths
        {
            const double azimuth = (pan + 1) * 3;
            g->bus = jmin(5, (int) azimuth), ++spatial;
            g->gl = (float) (amp * std::cos((azimuth - g->bus) * pi / 2)), g->gr = (float) (amp * std::sin((azimuth - g->bus) * pi / 2));
        }
        // Predictive per-grain headroom for shaped makeup gain (envGain > 1): keeps isolated percussive grains
        // (e.g. stutter at shape=90%) from clipping the limiter or boosting sharp source edges into clicks.
        if (g->shaped && g->envGain > 1.0f)
        {
            const double baseNorm = 0.85 / jmax(1.0, overlap);
            const double sc = baseNorm * (double) Decibels::decibelsToGain(v[Output]);
            const double gL = g->bus >= 0 ? jmax(std::abs((double) g->gl), std::abs((double) g->gr)) * sc : std::abs((double) g->gl) * sc;
            const double gR = g->bus >= 0 ? gL : std::abs((double) g->gr) * sc;
            if (jmax(gL, gR) > 1.05)
            {
                const auto m = capture.mask[0];
                const auto& dl = capture.data[0][0], &dr = capture.data[0][1];
                const int64 minIdx = capture.head - (int64) capture.history + 2, maxIdx = capture.head - 1;
                const int actLen = jmin(g->length, jmax(2, (int) std::floor((double) g->length / (double) g->invDuty + 0.5)));
                const int scanEnd = jmin(actLen, jmax((int) std::floor((double) actLen * (double) g->peak + 0.5) + (int) std::floor(0.012 * fs + 0.5), jmin(actLen, 512)));
                const int step = scanEnd > 512 ? scanEnd / 512 : 1;
                const double ks = 1.45 * (fs / 48000.0);
                const double gL2 = gL * gL, gR2 = gR * gR;
                double maxPkSq = 0.0;
                for (int j = 0; j < scanEnd; j += step)
                {
                    const float at = (float) (g->phase + (double) j * g->inc) * g->invDuty;
                    if (at >= 1.0f) break;
                    const bool rising = at < g->peak;
                    const float x = rising ? at * g->attack : 0.5f + (at - g->peak) * g->decay;
                    float ew = lookup(env[g->shape], x);
                    if (rising) { if (g->expRise > 0.0f) ew *= lookup(expTab, g->expRise * (1.0f - 2.0f * x) * 0.125f); }
                    else if (g->expDecay > 0.0f) ew *= lookup(expTab, g->expDecay * (2.0f * x - 1.0f) * 0.125f);
                    if (ew < 0.08f) continue;
                    const int64 idx = (int64) std::floor(g->pos + (double) j * g->step);
                    const int64 idxP = (int64) std::floor(g->pos + (double) (j - 1) * g->step);
                    if (idx < minIdx || idx > maxIdx || idxP < minIdx || idxP > maxIdx) continue;
                    const auto i0 = (size_t) idx & m, ip = (size_t) idxP & m;
                    const double xl = dl[i0], xr = dr[i0], sl = ks * (xl - dl[ip]), sr = ks * (xr - dr[ip]);
                    const double pkSq = (double) ew * (double) ew * jmax(gL2 * (xl * xl + sl * sl), gR2 * (xr * xr + sr * sr));
                    if (pkSq > maxPkSq) maxPkSq = pkSq;
                }
                const double pred = std::sqrt(maxPkSq);
                constexpr double ceil = 0.76;
                if (pred > ceil)
                {
                    const double newEnv = jmax(1.0, (double) g->envGain * (ceil / pred));
                    const double scale = newEnv / (double) g->envGain;
                    g->envGain = (float) newEnv;
                    g->gl = (float) ((double) g->gl * scale), g->gr = (float) ((double) g->gr * scale);
                }
            }
        }
        if (g->bus >= 0)
        {
            const auto& b0 = buses[(size_t) g->bus], &b1 = buses[(size_t) (g->bus + 1)];
            const float l0 = b0.delay <= 0 ? 1.0f : (b0.left ? b0.near : b0.far);
            const float r0 = b0.delay <= 0 ? 1.0f : (b0.left ? b0.far : b0.near);
            const float l1 = b1.delay <= 0 ? 1.0f : (b1.left ? b1.near : b1.far);
            const float r1 = b1.delay <= 0 ? 1.0f : (b1.left ? b1.far : b1.near);
            const float totL = l0 * g->gl + l1 * g->gr, totR = r0 * g->gl + r1 * g->gr;
            g->binP = totL * totL + totR * totR;
        }
        // Colour: a band-pass from wide to one critical band (ERB) at the centre, or spectra's random one (+-4 oct).
        g->k = 0;
        if (v[Band] > 0 || v[Spectra] > 0)
        {
            const double f = jlimit(20.0, 0.45 * fs, v[Centre] * (v[Spectra] > 0 ? std::exp2(v[Spectra] / 100 * (8 * random() - 4)) : 1.0));
            const double q = 0.1 * std::pow(f / (24.7 + 0.108 * f) / 0.1, v[Band] / 100), w = std::tan(pi * f / fs), a1 = 1 / (1 + w * (w + 1 / q));
            g->a1 = (float) a1, g->a2 = (float) (w * a1), g->a3 = (float) (w * w * a1), g->k = (float) ((1 + v[Band] / 100) / q);
            std::fill_n(g->sv, 4, 0.0f);
            // 0.5.2: spectra gives each grain its own band, so its own phase at the played pitch; undo that phase with a
            // read offset (a fraction of the source period) so differently coloured grains still add in phase.
            if (v[Spectra] > 0)
            {
                if (spectraAt < 0 || now - spectraAt >= (int64) (0.10 * fs))
                    spectraAt = now, spectraPeriod = sourcePeriod(read0 + 0.5 * dir * r * dur, spectraPeriod);
                if (const double T = spectraPeriod; T > 0 && r * fs / T < 0.45 * fs)
                {
                    const double W = std::tan(pi * r / T) / w, turn = pi / 2 - std::atan2(W / q, 1 - W * W);
                    const double shift = -dir * turn * T / (2 * pi), slack = (double) capture.head + (frozen ? 0 : wait) - start - (frozen ? 0 : early);
                    if (shift >= slack - alignHi && shift <= slack - alignLo) g->pos += shift;
                }
            }
        }
    }
    // A note-on's grain; onset full back-dates a whole size of the head's grains, so the cloud is there at once.
    // In held mode the burst goes to the note's head (slot), whose grains arrive every `occupied` clock grains.
    void fill(double bpm, bool frozen, int slot)
    {
        const int heads = roundToInt(v[Heads]) + 1, lanes = jmax(2, heads);
        const int occupied = slot < 0 ? 1 : (int) std::count_if(slotNote.begin(), slotNote.begin() + heads, [](int n) { return n >= 0; });
        const double size = v[Lock] > 1.5f ? jmin(grainSize(bpm), 120 * gap) : grainSize(bpm); // as spawn() fits tone
        const int count = v[OnsetMode] > .5f ? jlimit(1, 64, (int) std::ceil(size / (gap * occupied) - 1e-9)) : 1;
        for (int k = 0; k < count; ++k)
        {
            if (slot >= 0) stream = (slot + lanes - 1) % lanes;
            spawn(0, bpm, frozen, k * size / count);
        }
    }
    void midi(const MidiMessage& m, double bpm, bool frozen)
    {
        if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            heldCount = 0, velocity = 1, slotNote.fill(-1);
            if (v[Lock] > 1.5f) gap = toneGap(grainSize(bpm)); // tone lock's period follows the notes from their event on
        }
        else if (m.isNoteOn())
        {
            const auto end = std::remove(held.begin(), held.begin() + heldCount, m.getNoteNumber());
            heldCount = (int) (end - held.begin());
            held[(size_t) heldCount++] = m.getNoteNumber();
            lastNote = m.getNoteNumber();
            velocities[(size_t) m.getNoteNumber()] = velocity = m.getFloatVelocity();
            const int heads = roundToInt(v[Heads]) + 1;
            int slot = -1;
            for (int k = 0; k < heads; ++k) slot = slotNote[(size_t) k] == lastNote ? k : slot; // its own head,
            for (int k = 0; k < heads; ++k) slot = slot < 0 && slotNote[(size_t) k] < 0 ? k : slot; // else a free one,
            if (slot < 0) // else the oldest note's
            {
                slot = 0;
                for (int k = 1; k < heads; ++k) slot = slotOrder[(size_t) k] < slotOrder[(size_t) slot] ? k : slot;
            }
            slotNote[(size_t) slot] = lastNote, slotOrder[(size_t) slot] = ++noteOrder;
            if (v[Lock] > 1.5f) gap = toneGap(grainSize(bpm)); // before the note's own burst
            fill(bpm, frozen, v[Harmony] > 4.5f ? slot : -1);
        }
        else if (m.isNoteOff())
        {
            const auto end = std::remove(held.begin(), held.begin() + heldCount, m.getNoteNumber());
            heldCount = (int) (end - held.begin());
            velocity = heldCount > 0 ? velocities[(size_t) held[(size_t) heldCount - 1]] : 1;
            std::replace(slotNote.begin(), slotNote.end(), m.getNoteNumber(), -1);
            if (v[Lock] > 1.5f) gap = toneGap(grainSize(bpm));
        }
        else if (m.isController())
        {
            // Fixed smoothed macro offsets, never writes automation: CC1/2/3/4 motion/texture/bloom/chaos.
            if (const int k = m.getControllerNumber() - 1; isPositiveAndBelow(k, 4))
                cc[k] = jmax(0.0f, cc[k]), ccTarget[k] = (float) m.getControllerValue() / 127;
            if (m.getControllerNumber() == 121)
                std::fill(std::begin(cc), std::end(cc), -1.0f), std::fill(std::begin(ccTarget), std::end(ccTarget), -1.0f);
        }
    }

    void trace(Grain& g, starling::Feed& feed, int64 frame, int64 head)
    {
        if (g.left == g.length) // its first sample
        {
            feed.fired.fetch_add(1, std::memory_order_relaxed);
            feed.lastFire.store(frame, std::memory_order_relaxed);
            feed.lastPitch.store(g.pitch, std::memory_order_relaxed);
            feed.lastLength.store(g.left, std::memory_order_relaxed);
            // One event per grain at its start: the cloud colours a grain by its age since it began. Grains of silence
            // (no audio flowing in or out) leave no trace, so the cloud only moves with sound.
            if (quietTelemetry)
                return;
            const auto serial = feed.events.load(std::memory_order_relaxed);
            auto& e = feed.history[(size_t) serial % starling::Feed::historySize];
            // A seqlock per slot prevents a GUI frame combining data from two ring generations.
            e.sequence.fetch_add(1, std::memory_order_acq_rel);
            e.grain.store(g.tag, std::memory_order_relaxed);
            e.frame.store(frame, std::memory_order_relaxed);
            e.captureHead.store(head, std::memory_order_relaxed);
            e.back.store((float) ((head - g.pos) / fs), std::memory_order_relaxed);
            e.pitch.store(g.pitch, std::memory_order_relaxed);
            e.size.store((float) (g.length / fs), std::memory_order_relaxed);
            e.sequence.fetch_add(1, std::memory_order_release);
            feed.events.store(serial + 1, std::memory_order_release);
        }
    }
    // No event or voice completion lies inside this span. Read each voice in time order, then accumulate
    // contiguous samples in the original voice order. Reads stay at least `margin` behind the write head.
    // Rows 0-1 are the panned sum, 2-8 the binaural buses (filled while any grain is routed to them).
    void cloud(int length, bool frozen, starling::Feed& feed, float out[9][Capture::batch], float* weights, float* incoh)
    {
        for (int c = 0; c < (spatial > 0 ? 9 : 2); ++c) std::fill_n(out[c], length, 0.0f);
        std::fill_n(weights, length, 0.0f);
        std::fill_n(incoh, length, 0.0f);
        for (int k = 0; k < voiceCount; ++k)
        {
            auto& g = grains[(size_t) k];
            if (g.wait > 0) { g.wait -= length; continue; }
            trace(g, feed, now, capture.head); // a grain can only start at a span's first sample
            double positions[Capture::batch], positions2[Capture::batch];
            alignas(16) float w[Capture::batch], a[Capture::batch], audio[2][Capture::batch], other[2][Capture::batch];
            for (int j = 0; j < length; ++j)
            {
                w[j] = envelope(g);
                positions[j] = g.pos;
                if (g.shifted)
                {
                    const float second = g.tap + 0.5f * g.span >= g.span ? g.tap - 0.5f * g.span : g.tap + 0.5f * g.span;
                    a[j] = lookup(taps, g.tap / g.span);
                    positions[j] -= g.step * g.tap, positions2[j] = g.pos - g.step * second;
                    g.tap += g.tapStep;
                    if (g.tap < 0 || g.tap >= g.span) g.tap -= g.span * std::floor(g.tap / g.span);
                }
                g.phase += g.inc, g.pos += g.step, --g.left;
            }
            capture.readBatch(positions, g.level, g.kernel, audio[0], audio[1], length, frozen, freezeStep);
            if (g.shifted)
            {
                capture.readBatch(positions2, g.level, g.kernel, other[0], other[1], length, frozen, freezeStep);
                for (int c = 0; c < 2; ++c)
                    for (int j = 0; j < length; ++j) audio[c][j] = a[j] * audio[c][j] + (1 - a[j]) * other[c][j];
            }
            if (g.k > 0) // the states stay in registers: the output arrays may alias them
            {
                float s[4] { g.sv[0], g.sv[1], g.sv[2], g.sv[3] };
                for (int j = 0; j < length; ++j) audio[0][j] = g.bandPass(audio[0][j], s[0], s[1]), audio[1][j] = g.bandPass(audio[1][j], s[2], s[3]);
                std::copy_n(s, 4, g.sv);
            }
            if (g.bus >= 0)
                for (int j = 0; j < length; ++j)
                {
                    const float m = w[j] * 0.5f * (audio[0][j] + audio[1][j]);
                    out[2 + g.bus][j] += g.gl * m, out[3 + g.bus][j] += g.gr * m;
                    incoh[j] += g.binP * m * m;
                }
            else
                for (int j = 0; j < length; ++j)
                {
                    const float xl = w[j] * g.gl * audio[0][j], xr = w[j] * g.gr * audio[1][j];
                    out[0][j] += xl, out[1][j] += xr;
                    incoh[j] += xl * xl + xr * xr;
                }
            if (g.shaped)
            {
                const float wr = g.wRef * g.wScale;
                for (int j = 0; j < length; ++j) weights[j] += wr;
            }
            else
                for (int j = 0; j < length; ++j) weights[j] += w[j] * g.wScale;
        }
    }

    void process(StarlingProcessor& p, AudioBuffer<float>& buffer, MidiBuffer& midiBuffer)
    {
        read();
        auto& feed = p.feed;
        const int n = buffer.getNumSamples(), ins = jmin(2, p.getMainBusNumInputChannels()), outs = jmin(2, p.getMainBusNumOutputChannels());
        const auto sc = p.getBusBuffer(buffer, true, 1);
        const int scs = jmin(2, sc.getNumChannels());
        float inputPeak = 0;
        for (int c = 0; c < ins; ++c)
            inputPeak = jmax(inputPeak, buffer.getMagnitude(c, 0, n));
        for (int c = 0; c < scs; ++c)
            inputPeak = jmax(inputPeak, sc.getMagnitude(c, 0, n));
        quietTelemetry = capture.quiet = !(inputPeak > 1.0e-5f) && !(lastOutputPeak > 1.0e-5f);
        // The host's tempo (120 without one) and, while it plays, its position for the synced clock.
        double bpm = 120, ppq = 0;
        bool playing = false;
        if (auto* head = p.getPlayHead())
            if (const auto pos = head->getPosition())
            {
                if (const auto b = pos->getBpm(); b && std::isfinite(*b) && *b > 0) bpm = jlimit(20.0, 999.0, *b);
                if (const auto q = pos->getPpqPosition(); q && std::isfinite(*q) && pos->getIsPlaying()) playing = true, ppq = *q;
            }
        feed.tempo = (float) bpm, tempo = bpm;
        const bool synced = v[SizeSync] < 0.5f && playing && v[Lock] < .5f; // locked clocks run free
        const double quartersPerGrain = 1.0 / jmax(1, roundToInt(v[Density] / 2));
        if (synced)
        {
            const double target = ppq / quartersPerGrain;
            if (!wasPlaying || std::abs(target - phase) > 1e-5) lastTick = std::ceil(target - 1e-9) - 1;
            phase = target;
        }
        else if (wasPlaying) phase -= std::floor(phase);
        wasPlaying = synced;
        const int trigger = roundToInt(v[Trigger]);
        const float threshold = Decibels::decibelsToGain(-50.0f);
        mix.setTargetValue(v[Mix] / 100), gain.setTargetValue(Decibels::decibelsToGain(v[Output]));
        // Similar grains add in amplitude; scattered/pitched grains add mostly in power. Interpolate the overlap
        // law using their source separation, preserving level without analysing or limiting the output.
        const int selectedQuality = roundToInt(v[Oversample]);
        if (quality != selectedQuality)
        {
            previousQuality = jmax(0, quality);
            qualityFade = quality < 0 ? 0 : 128;
            quality = selectedQuality;
            oversamplers[(size_t) quality]->reset();
        }
        // The clock: free reads density; overlap reads it as x1-x16 grains per size (see overlapOf); tone, one grain per period.
        const int lock = roundToInt(v[Lock]);
        const double gSize = grainSize(bpm);
        gap = lock == 0 ? period(bpm) : lock == 1 ? gSize / overlapOf(v[Density]) : toneGap(gSize);
        verb.setTargetValue(v[ReverbOn] > .5f ? v[ReverbAmount] / 100 : 0.0f);
        const double anchor = position(bpm), ride = 0.02 * fs, wrap = starling::maxBackSeconds * fs - 2 * ride;
        const double scanRange = jmax(1.0, starling::maxBackSeconds * fs - (bloom() ? anchor : v[Position] * fs / 1000));
        // The one-knob filter on the cloud (and so its feedback): 0 bypasses; -100 low-passes to 80 Hz, +100 high-passes to 8 kHz.
        const int filterMode = v[Filter] < 0 ? -1 : v[Filter] > 0 ? 1 : 0;
        const float toneTarget = coefficient(filterMode < 0 ? 20000 * std::pow(0.004, -v[Filter] / 100.0) : 20 * std::pow(400.0, v[Filter] / 100.0), fs);
        auto event = midiBuffer.cbegin();
        float cloudFrames[9][Capture::batch] {}, cloudWeights[Capture::batch] {}, cloudIncoh[Capture::batch] {};
        int cloudAt = 0, cloudLength = 0;
        const int64 toneStep = (int64) (0.04 * fs);
        for (int chunk = 0; chunk < n;)
        {
            const int count = jmin(K - (int) (now % K), n - chunk);
            const int64 chunkTime = now;
            float frames[4][K] {}, old[4][K] {}, dryFrames[2][K] {}, sideFrames[K] {}, bloomFrames[K] {};
            for (int i = 0; i < count; ++i)
            {
                const int t = chunk + i;
                bool frozen = holding();
                for (; event != midiBuffer.cend() && (*event).samplePosition <= t; ++event)
                    if ((*event).numBytes <= 3) midi((*event).getMessage(), bpm, frozen); // ignore SysEx without allocating
                for (int k = 0; k < 4; ++k)
                    if (ccTarget[k] >= 0) cc[k] += ccGlide * (ccTarget[k] - cc[k]);
                frozen = holding();
                if (wasFrozen && !frozen && v[OnsetMode] > .5f) fill(bpm, frozen, -1); // onset full: fresh audio at once
                wasFrozen = frozen;
                float x[2], side[2] {}, dry[2];
                for (int c = 0; c < 2; ++c)
                {
                    dry[c] = buffer.getSample(jmin(c, ins - 1), t);
                    x[c] = std::isfinite(dry[c]) ? jlimit(-8.0f, 8.0f, dry[c]) : 0.0f;
                    const float z = scs > 0 ? sc.getSample(jmin(c, scs - 1), t) : 0.0f;
                    side[c] = std::isfinite(z) ? jlimit(-8.0f, 8.0f, z) : 0.0f;
                }
                const bool hitIn = onsets[0].step(jmax(std::abs(x[0]), std::abs(x[1])), threshold, fastRelease, slowAttack, slowRelease, holdoff);
                const bool hitSide = onsets[1].step(jmax(std::abs(side[0]), std::abs(side[1])), threshold, fastRelease, slowAttack, slowRelease, holdoff);
                const float input = 0.5f * (std::abs(x[0]) + std::abs(x[1]));
                inputLevel += (input > inputLevel ? inputAttack : inputRelease) * (input - inputLevel);
                capture.gain = jlimit(0.0f, 1.0f, capture.gain + (frozen ? -freezeStep : freezeStep));
                if (capture.gain > 0) capture.write(x[0] + fbRing[0][now % K], x[1] + fbRing[1][now % K]);
                // The anchor's extra lag per sample: scan 100% (with motion's slow drift) is 0.1.0's; 0% holds a moment,
                // negative runs back through history, over 100% catches up with the input.
                const double rate = 1 - v[Scan] / 100.0 + 0.25 * macro(Motion);
                if (exactlyEqual(v[Scan], 100.0f) && rate < 1e-9) scanned = 0;
                else
                {
                    scanned += rate;
                    if (scanned >= scanRange) scanned -= scanRange; // past the oldest audio: back to position, fresh
                    if (!exactlyEqual(v[Scan], 100.0f)) // live, it rides 20 ms behind the input; frozen, it wraps in the held audio
                        scanned = frozen ? scanned - wrap * std::floor((anchor + scanned - ride) / wrap) : jmax(scanned, ride - anchor);
                }
                if (lock == 2 && (toneAt < 0 || now - toneAt >= toneStep)) // tone lock re-measures every 40 ms
                {
                    toneAt = now;
                    const double probe = (double) capture.head - (anchor + scanned);
                    double T = sourcePeriod(probe, tonePeriod);
                    if (T <= 0 && probe < 0.05 * fs) T = sourcePeriod(newest(0) - 0.04 * fs, tonePeriod); // onset transition before anchor enters audio
                    tonePeriod = T;
                    gap = toneGap(gSize);
                }
                if (trigger == 0)
                {
                    bool tick = false;
                    if (synced)
                    {
                        phase = (ppq + t * bpm / 60 / fs) / quartersPerGrain;
                        const double whole = std::floor(phase + 1e-9);
                        tick = !exactlyEqual(whole, lastTick), lastTick = whole;
                        phase += 1 / gap;
                    }
                    else if ((phase += 1 / gap) >= 1 - 1e-10)
                        tick = true, phase -= std::floor(phase + 1e-10);
                    // Locked clocks start each grain at its exact fractional time (tone stays in tune).
                    if (tick) spawn((int) (random() * (0.4f * macro(Motion) + 0.5f * macro(Chaos)) * gap), bpm, frozen, lock > 0 ? phase * gap : 0.0);
                    if (tick && shimmering() && (++shimmerTick & 1)) // Bloom's shimmer: an octave grain every other tick
                    {
                        octaveGrain = true;
                        spawn((int) (random() * (0.4f * macro(Motion) + 0.5f * macro(Chaos)) * gap), bpm, frozen, lock > 0 ? phase * gap : 0.0);
                        octaveGrain = false;
                    }
                }
                if ((hitIn && trigger == 1) || (hitSide && trigger == 2)) spawn(0, bpm, frozen);
                feedback.setTargetValue(loop());
                width.setTargetValue((0.8f + 0.2f * macro(Bloom)) * (v[Width] / 100)); // width: 100% is 0.1.0's
                float y[2] {}, weight = 0, instIncoh = 0, bus[7] {};
                const bool binaural = spatial > 0;
                if (cloudAt == cloudLength)
                {
                    cloudAt = cloudLength = 0;
                    if (trigger == 0 && stolen == 0) // stolen grains release on this scalar path
                    {
                        // Samples until the next tick; the synced clock's phase is already the next sample's.
                        int span = jmin(n - t, (int) jlimit(1.0, (double) Capture::batch, std::floor((synced ? lastTick + 1 - phase : 1 - (phase - std::floor(phase))) * gap - 1e-6)));
                        if (event != midiBuffer.cend()) span = jmin(span, jmax(1, (*event).samplePosition - t));
                        if (lock == 2) span = jmin(span, (int) jmax((int64) 1, toneAt + toneStep - now)); // tone re-measures
                        for (int k = 0; k < voiceCount; ++k)
                        {
                            const auto& g = grains[(size_t) k];
                            span = jmin(span, g.wait > 0 ? g.wait : g.left - 1);
                        }
                        if (span >= 4) cloudLength = span, cloud(span, frozen, feed, cloudFrames, cloudWeights, cloudIncoh);
                    }
                }
                if (cloudAt < cloudLength)
                {
                    for (int b = 0; binaural && b < 7; ++b) bus[b] = cloudFrames[2 + b][cloudAt];
                    y[0] = cloudFrames[0][cloudAt], y[1] = cloudFrames[1][cloudAt], instIncoh = cloudIncoh[cloudAt], weight = cloudWeights[cloudAt++];
                }
                else
                {
                    for (int k = 0; k < voiceCount; ++k)
                    {
                        auto& g = grains[(size_t) k];
                        if (g.wait > 0) { --g.wait; continue; }
                        trace(g, feed, now, capture.head);
                        const float fade = g.fade > 0 ? (float) g.left / (float) g.fade : 1.0f;
                        const float w = envelope(g) * fade;
                        const float wr = g.shaped ? g.wRef * fade : w;
                        g.phase += g.inc, --g.left;
                        float l, r;
                        if (!g.shifted) capture.read(g.pos, g.level, g.kernel, l, r, capture.head), g.pos += g.step;
                        else
                        {
                            float l2, r2;
                            const float second = g.tap + 0.5f * g.span >= g.span ? g.tap - 0.5f * g.span : g.tap + 0.5f * g.span;
                            const float a = lookup(taps, g.tap / g.span), b = 1 - a;
                            capture.read(g.pos - g.step * g.tap, g.level, g.kernel, l, r, capture.head), capture.read(g.pos - g.step * second, g.level, g.kernel, l2, r2, capture.head);
                            l = a * l + b * l2, r = a * r + b * r2;
                            g.pos += g.step, g.tap += g.tapStep;
                            if (g.tap < 0 || g.tap >= g.span) g.tap -= g.span * std::floor(g.tap / g.span);
                        }
                        if (g.k > 0) l = g.bandPass(l, g.sv[0], g.sv[1]), r = g.bandPass(r, g.sv[2], g.sv[3]);
                        if (g.bus < 0)
                        {
                            const float xl = w * g.gl * l, xr = w * g.gr * r;
                            y[0] += xl, y[1] += xr, instIncoh += xl * xl + xr * xr;
                        }
                        else
                        {
                            const float m = w * 0.5f * (l + r); // binaural grains are mono points
                            bus[g.bus] += g.gl * m, bus[g.bus + 1] += g.gr * m, instIncoh += g.binP * m * m;
                        }
                        weight += wr * g.wScale;
                        if (g.left == 0) stolen -= g.fade > 0 ? 1 : 0, spatial -= g.bus >= 0 ? 1 : 0, g = grains[(size_t) --voiceCount], --k;
                    }
                }
                for (int b = 0; binaural && b < 7; ++b) buses[(size_t) b].step(bus[b], y);
                // Actual window overlap and amplitude-invariant coherence ratio (summed vs per-grain power).
                // Phase-coherent grains sum in amplitude rather than power; tracking the ratio keeps loudness matched without AGC.
                const float instCoh = y[0] * y[0] + y[1] * y[1];
                cohE += overlapRelease * (instCoh - cohE);
                incohE += overlapRelease * (instIncoh - incohE);
                if (cohE < 1e-20f) cohE = 0.0f;
                if (incohE < 1e-20f) incohE = 0.0f;
                overlap += (weight > overlap ? overlapAttack : overlapRelease) * (weight - overlap);
                power.setTargetValue((float) (1 - 0.5 * jlimit(0.0, 1.0, separation() + (pitched() ? 1 : 0))));
                const float exponent = power.getNextValue();
                const float base = jmax(1.0f, weight, (float) overlap);
                const float cohRatio = incohE > 1e-12f ? jlimit(1.0f, base, cohE / incohE) : 1.0f;
                const float denom = exponent >= .999999f ? base
                                  : exponent <= .500001f ? std::sqrt(base * cohRatio)
                                  : jmax(std::pow(base, exponent), std::sqrt(base * cohRatio));
                const float norm = 0.85f / denom;
                const float mid = 0.5f * (y[0] + y[1]) * norm, sd = 0.5f * (y[0] - y[1]) * norm * width.getNextValue();
                y[0] = mid + sd, y[1] = mid - sd;
                if (filterMode != 0 || toneMix > 0) // it fades in and out over 20 ms; bypassed at rest
                {
                    const int mode = toneMix > 0 && toneMode != filterMode ? 0 : filterMode; // a flip fades the old side out first
                    if (mode != 0 && toneMix <= 0) // low-pass starts settled on the signal, high-pass at rest
                        for (int c = 0; c < 2; ++c) toneCoef = toneTarget, tone[c][0].s = tone[c][1].s = mode < 0 ? y[c] : 0.0f;
                    if (mode != 0) toneMode = mode, toneCoef += ccGlide * (toneTarget - toneCoef);
                    toneMix = jlimit(0.0f, 1.0f, toneMix + (mode != 0 ? freezeStep : -freezeStep));
                    for (int c = 0; c < 2; ++c)
                    {
                        const float low = tone[c][0].low(y[c], toneCoef);
                        y[c] += toneMix * ((toneMode < 0 ? tone[c][1].low(low, toneCoef) : y[c] - low - tone[c][1].low(y[c] - low, toneCoef)) - y[c]);
                    }
                }
                const float fbAmount = feedback.getNextValue();
                float f[2];
                for (int c = 0; c < 2; ++c)
                {
                    y[c] -= dc[c].low(y[c], dcCoef);
                    // A fixed 30 Hz - 4 kHz band; bloom raises diffusion and feedback, never the cutoffs.
                    const float low = lows[c].low(y[c], lowpass), high = low - highs[c].low(low, highpass);
                    const float diffused = diffuse(diffuse(high, (size_t) c), (size_t) c + 2);
                    f[c] = high + (0.2f + 0.8f * macro(Bloom)) * (diffused - high);
                }
                level += levelGlide * (fbAmount * 0.5f * (std::abs(f[0]) + std::abs(f[1])) - level);
                const float guard = level > 1e-6f ? jmin(1.0f, jmax(0.5f * inputLevel, 0.01f) / level) : 1.0f;
                frames[0][i] = y[0], frames[1][i] = y[1];
                frames[2][i] = fbAmount * guard * f[0], frames[3][i] = fbAmount * guard * f[1];
                dryFrames[0][i] = dry[0], dryFrames[1][i] = dry[1];
                sideFrames[i] = jmax(std::abs(side[0]), std::abs(side[1]));
                bloomFrames[i] = macro(Bloom);
                ++now;
            }
            // The feedback delay is K samples. Filter that quantum together, before any of it is read back.
            // This keeps the feedback timing and FIR history identical for every host block size.
            const auto filtered = [&](int q, float data[4][K], int length) {
                float* channels[] { data[2], data[3] };
                dsp::AudioBlock<float> samples(channels, 2, (size_t) length);
                auto up = oversamplers[(size_t) q]->processSamplesUp(samples);
                for (size_t c = 0; c < 2; ++c)
                    for (auto* x = up.getChannelPointer(c), *end = x + up.getNumSamples(); x < end; ++x)
                    {
                        // Padé tanh on [-1,1] (below float roundoff), std::tanh beyond. Chosen per sample, never per
                        // chunk: chunks end at host block edges, and every block size must sound bit-identical.
                        const float y = 2 * *x, yy = y * y;
                        *x = std::abs(y) <= 1 ? .5f * y * (945 + yy * (105 + yy)) / (945 + yy * (420 + 15 * yy)) : .5f * std::tanh(y);
                    }
                oversamplers[(size_t) q]->processSamplesDown(samples);
            };
            const int fading = jmin(count, qualityFade);
            if (fading > 0)
            {
                for (int c = 0; c < 4; ++c) std::copy_n(frames[c], fading, old[c]);
                filtered(previousQuality, old, fading);
            }
            filtered(quality, frames, count);
            for (int i = 0; i < count; ++i)
            {
                const int t = chunk + i;
                const float blend = qualityFade > 0 ? 1.0f - (float) qualityFade / 128 : 1;
                float frame[4], y[2], dry[2] { dryFrames[0][i], dryFrames[1][i] };
                for (int c = 2; c < 4; ++c) frame[c] = i < fading ? old[c][i] + blend * (frames[c][i] - old[c][i]) : frames[c][i];
                for (int c = 0; c < 2; ++c)
                {
                    fbRing[c][(chunkTime + i) % K] = frame[c + 2];
                    y[c] = frames[c][i];
                }
                qualityFade = jmax(0, qualityFade - 1);
                // STARLING_REVERB: removable grain-output reverb; keep its frozen parameters inert if removed.
                float rl = y[0], rr = y[1];
                reverb.process(rl, rr, (0.45f + 0.5f * bloomFrames[i]));
                const float vm = verb.getNextValue();
                y[0] += vm * (rl - y[0]), y[1] += vm * (rr - y[1]);
                // Remove subsonic drift left by long, frozen windows and a modulated reverb tail.
                for (int c = 0; c < 2; ++c) y[c] -= outputDc[c].low(y[c], outputDcCoef);
                if (bloom() || lowCutMix > 0) // Bloom: low cut on the wet signal (two 80 Hz poles), faded over 20 ms
                {
                    lowCutMix = jlimit(0.0f, 1.0f, lowCutMix + (bloom() ? freezeStep : -freezeStep));
                    for (int c = 0; c < 2; ++c)
                    {
                        const float h1 = y[c] - lowCut[c][0].low(y[c], lowCutCoef), h2 = h1 - lowCut[c][1].low(h1, lowCutCoef);
                        y[c] += lowCutMix * (h2 - y[c]);
                    }
                    if (lowCutMix <= 0) lowCut[0][0] = lowCut[0][1] = lowCut[1][0] = lowCut[1][1] = {};
                }
                const float m = mix.getNextValue(), out = gain.getNextValue();
                float wet[2] { y[0] * out, y[1] * out };
                {
                    const float s0 = 0.95f * (wet[0] - limPrev[0]), s1 = 0.95f * (wet[1] - limPrev[1]);
                    limPrev[0] = wet[0], limPrev[1] = wet[1];
                    const float pkSq = jmax(wet[0] * wet[0] + s0 * s0, wet[1] * wet[1] + s1 * s1);
                    limEnv *= limRel;
                    if (limEnv < 1e-15f) limEnv = 0.0f;
                    constexpr float limThresh = 0.68f, limHead = 0.20f, limThreshSq = limThresh * limThresh;
                    if (pkSq > limThreshSq && pkSq > limEnv * limEnv)
                        limEnv = std::sqrt(pkSq);
                    if (limEnv > limThresh)
                    {
                        const float target = limThresh + limHead * std::tanh((limEnv - limThresh) / limHead);
                        const float lg = target / limEnv;
                        wet[0] *= lg, wet[1] *= lg;
                    }
                }
                detuneSpread.processSample(wet[0], wet[1], v[DetuneSpread]);
                if (outs == 1) wet[0] = 0.5f * (wet[0] + wet[1]);
                for (int c = 0; c < outs; ++c)
                    buffer.setSample(c, t, exactlyEqual(m, 0.0f) ? dry[c] : exactlyEqual(m, 1.0f) ? wet[c] : dry[c] + m * (wet[c] - dry[c]));
                for (int c = 0; c < 2; ++c) meters[c] = jmax(std::abs(buffer.getSample(jmin(c, outs - 1), t)), meters[c] * meterDecay);
                meters[2] = jmax(sideFrames[i], meters[2] * meterDecay);
            }
            chunk += count;
        }
        lastOutputPeak = 0;
        for (int c = 0; c < outs; ++c)
            lastOutputPeak = jmax(lastOutputPeak, buffer.getMagnitude(c, 0, n));
        publish(feed, bpm);
    }
    float diffuse(float x, size_t k)
    {
        auto& d = diffusion[k];
        const float delayed = d[diffusionAt[k]], w = x + 0.5f * delayed;
        d[diffusionAt[k]] = std::abs(w) < 1e-15f ? 0.0f : w;
        if (++diffusionAt[k] == d.size()) diffusionAt[k] = 0;
        return delayed - 0.5f * w;
    }
    void publish(starling::Feed& feed, double bpm)
    {
        size_t k = 0;
        for (int i = 0; i < voiceCount; ++i)
            if (const auto& g = grains[(size_t) i]; g.left > 0 && g.wait == 0 && k < (size_t) starling::Feed::dots)
            {
                feed.env[k++].store(jmax(0.001f, envelope(g)), std::memory_order_relaxed);
            }
        for (; k < (size_t) starling::Feed::dots; ++k) feed.env[k].store(0, std::memory_order_relaxed);
        for (size_t i = 0; i < 3; ++i) feed.meter[i].store(meters[i], std::memory_order_relaxed);
        if (quietTelemetry) // the cloud's clock and positions hold while no audio flows
            return;
        feed.centre.store((float) ((position(bpm) + scanned) / fs), std::memory_order_relaxed);
        feed.frozen.store(capture.gain <= 0, std::memory_order_relaxed);
        feed.captureHead.store(capture.head, std::memory_order_relaxed);
        feed.time.store(now, std::memory_order_relaxed), feed.sampleRate.store((float) fs, std::memory_order_relaxed);
        feed.note.store(lastNote, std::memory_order_relaxed), feed.held.store(heldCount > 0, std::memory_order_relaxed);
        for (size_t i = 0; i < 3; ++i) feed.meter[i].store(meters[i], std::memory_order_relaxed);
    }
};

StarlingProcessor::StarlingProcessor(File directory)
    : AudioProcessor(BusesProperties().withInput("Input", AudioChannelSet::stereo(), true)
                         .withInput("Sidechain", AudioChannelSet::stereo(), false).withOutput("Output", AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "SILT", layout(*this)), presetDirectory(directory), engine(std::make_unique<Engine>())
{
    for (int i = 0; i < starling::numParams; ++i) engine->raw[(size_t) i] = apvts.getRawParameterValue(ids[i]);
    // A new instance opens as the site opens preset 20 (bloom): the parameters the site's face fixes (free size, reverb off ...)
    // at the face's values. The parameter defaults stay preset 20's own, so a saved session that leaves one out loads as before.
    for (const auto& f : starling::face::fixed)
        if (auto* p = apvts.getParameter(ids[f.id])) p->setValueNotifyingHost(p->convertTo0to1((float) f.v));
}
StarlingProcessor::~StarlingProcessor() = default;
void StarlingProcessor::prepareToPlay(double sr, int)
{
    engine->prepare(sr, feed), resetPending = true;
}
bool StarlingProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const int in = l.getMainInputChannels(), out = l.getMainOutputChannels();
    const int side = l.inputBuses.size() > 1 ? l.inputBuses[1].size() : 0;
    return (in == 1 || in == 2) && (out == 1 || out == 2) && out >= in && side <= 2;
}
void StarlingProcessor::processBlock(AudioBuffer<float>& b, MidiBuffer& m)
{
    ScopedNoDenormals noDenormals;
    if (resetPending.exchange(false)) engine->reset(feed);
    engine->process(*this, b, m);
}

// ================================ State, presets, A/B ================================
void StarlingProcessor::getStateInformation(MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty("stateVersion", stateVersion, nullptr);
    {
        const ScopedLock sl(lock);
        state.setProperty("preset", preset.load(), nullptr);
        if (preset < 0 && userName.isNotEmpty())
            state.setProperty("presetName", userName, nullptr);
        state.setProperty("ab", ab.load(), nullptr);
        for (int k = 0; k < 2; ++k)
            if (!slots[k].empty()) // "preset;v0,..,v37", normalised, 9 significant digits: every float reads back exactly
            {
                std::ostringstream t;
                t.imbue(std::locale::classic()), t.precision(9), t << slotPreset[k] << ';';
                for (const float& v : slots[k])
                    t << v << (&v == &slots[k].back() ? "" : ",");
                state.setProperty(k == 0 ? "slotA" : "slotB", String(t.str()), nullptr);
                state.setProperty(k == 0 ? "slotNameA" : "slotNameB", slotName[k], nullptr);
            }
    }
    if (editorWidth > 0)
        state.setProperty("editorWidth", editorWidth.load(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, dest);
}

void StarlingProcessor::applyParams(const XmlElement& state, bool gestures)
{
    // Migration hook: v1, v2 and future versions load known IDs; missing/nonfinite values use the defaults, so a v1
    // document plays 0.1.0's sound. Add explicit migrations here before bumping stateVersion.
    // 0.6.0: a session saved before voicing existed is Dust, shimmer 0, and anything missing takes 0.5.4's default
    // (preset 4, tide, was the defaults then). An empty document is a new instance: the defaults (bloom).
    const bool legacy = state.getNumChildElements() > 0 && state.getChildByAttribute("id", ids[Voicing]) == nullptr;
    float normalised[starling::numParams];
    for (int i = 0; i < starling::numParams; ++i)
    {
        auto* p = apvts.getParameter(ids[i]);
        const auto* e = state.getChildByAttribute("id", ids[i]);
        const auto v = number(e != nullptr ? e->getStringAttribute("value") : String());
        const float fallback = !legacy ? p->getDefaultValue() : p->convertTo0to1(p->getNormalisableRange().snapToLegalValue(starling::presets[4].v[i]));
        normalised[i] = v ? p->convertTo0to1(p->getNormalisableRange().snapToLegalValue((float) *v)) : fallback;
        if (i == PitchSnap && e == nullptr) // saved before 0.4.2: a pitch between semitones stays free, so it sounds as it did
            normalised[i] = whole(apvts.getParameter(ids[Pitch])->convertFrom0to1(normalised[Pitch])) ? 0.0f : 1.0f;
        if (!gestures) p->setValueNotifyingHost(normalised[i]); // a host restoring state: no gestures
    }
    if (gestures) setAll(normalised); // a user's choice: touch/latch automation records it like a factory preset
}

// Malformed documents leave state untouched. Future versions load known IDs and ignore new ones.
void StarlingProcessor::setStateInformation(const void* data, int size)
{
    const auto tree = getXmlFromBinary(data, size);
    if (tree == nullptr || !tree->hasTagName("SILT"))
        return;
    applyParams(*tree, false);
    const ScopedLock sl(lock);
    for (int k = 0; k < 2; ++k)
    {
        const auto t = StringArray::fromTokens(tree->getStringAttribute(k == 0 ? "slotA" : "slotB"), ";,", "");
        slots[k].clear(), slotName[k] = tree->getStringAttribute(k == 0 ? "slotNameA" : "slotNameB");
        slotPreset[k] = (int) jlimit(-1.0, starling::numPresets - 1.0, number(t[0]).value_or(-1));
        for (int i = 1; i < t.size() && i <= starling::numParams; ++i)
            if (const auto v = number(t[i]); v && *v >= 0 && *v <= 1) slots[k].push_back((float) *v);
        if (slots[k].size() == starling::numParamsV1) // a v1 slot: the 0.2 parameters at their defaults
            for (int i = starling::numParamsV1; i < starling::numParamsV2; ++i) slots[k].push_back(apvts.getParameter(ids[i])->getDefaultValue());
        if (slots[k].size() == starling::numParamsV2) // before 0.4.2: pitch snap as applyParams decides it
            slots[k].push_back(whole(apvts.getParameter(ids[Pitch])->convertFrom0to1(slots[k][Pitch])) ? 0.0f : 1.0f);
        if (slots[k].size() == starling::numParamsV3) // before 0.5.0: backwards off
            slots[k].push_back(apvts.getParameter(ids[Backwards])->getDefaultValue());
        if (slots[k].size() == starling::numParamsV4) // before 0.5.4: detuneSpread 0
            slots[k].push_back(apvts.getParameter(ids[DetuneSpread])->getDefaultValue());
        if (slots[k].size() == starling::numParamsV5) // before 0.6.0: Dust, shimmer 0
            slots[k].push_back(0.0f), slots[k].push_back(0.0f);
        if (slots[k].size() != starling::numParams) slots[k].clear();
    }
    ab = number(tree->getStringAttribute("ab")).value_or(0) > 0.5 ? 1 : 0;
    editorWidth = (int) jlimit(0.0, 4096.0, number(tree->getStringAttribute("editorWidth")).value_or(0));
    preset = (int) jlimit(-1.0, starling::numPresets - 1.0, number(tree->getStringAttribute("preset")).value_or(-1)), userName = tree->getStringAttribute("presetName");
}

// Values in frozen ID order. Preset 20 (bloom) equals the parameter defaults (0.6.0); preset 4 (tide) is 0.5.4's defaults,
// which sessions saved before 0.6.0 fall back to (applyParams).
// All factory voicing is expressed by the parameters; no hidden preset values. 0.1.0's ten keep the 0.2 defaults.
const starling::Preset starling::presets[] {
    {"sub dust", {100,0,90,1,16,140,12,-12,1,0,1,12,1,0,0,25,5,0, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"grit",     {100,3,14,1,42,240,38,0,1,0,0,8,1,0,12,90,5,20, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"glass",    {100,0,85,1,28,700,30,12,0,0,1,28,1,0,5,20,15,0, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"halo",     {100,0,650,1,18,800,55,0,0,0,1,55,1,0,15,10,65,0, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"tide",     {100,0,51.78f,0,24,1200,45,12,0,0,1,30,1,0,0,0,0,0, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"choir",    {100,0,900,1,22,1600,32,0,0,0,1,48,1,0,20,15,45,5, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"tines",    {100,6,35,1,14,450,18,7,1,0,1,22,1,0,5,75,10,0, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"chime",    {100,0,160,1,12,900,25,12,0,0,1,42,1,0,10,45,45,0, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"rain",     {100,0,55,1,48,1800,78,0,1,0,1,32,1,0,35,55,25,35, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"drift",    {100,0,1200,1,15,2200,62,-7,0,0,1,45,1,0,65,20,55,15, 100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    // 0.2's ten: one idea each from the new controls. Output trims level-match them to the ten above (loudness suite).
    // organ: tone lock over a slowly walking anchor; short grains, because overlapped wavetable reads of
    // inharmonic input partly cancel (scan 100% would read time-aligned copies: a plain delay).
    {"swarm",    {100,0,180,1,30,900,50,0,0,0,1,35,1,0,0,0,0,0, 100,0,3,0,0,0,0,0,0,0,0,0,1200,0,1,150,0,0,0,0,0,0,0,0,0}},
    {"organ",    {100,2,6,1,24,300,0,0,0,0,1,30,1,0,0,0,0,0, 10,2,0,0,30,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"cathedral",{100,0,600,1,16,1500,40,12,0,0,1,60,1,0,0,0,0,0, 100,0,2,2,0,0,0,0,0,0,0,20,1200,0,0,100,55,0,0,0,0,0,0,0,0}},
    {"stutter",  {100,0,14.05f,0,16,250,10,0,0,0,1,15,1,0,0,0,0,0, 100,0,0,0,90,0,0,0,0,30,70,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"undertow", {100,0,700,1,12,1500,40,0,0,0,1,40,1,0,0,0,0,0, 50,0,0,0,0,80,100,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"stretch",  {100,0,60,1,13.6f,100,5,0,0,0,1,15,1,0,0,0,0,0, 50,1,0,0,40,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    {"prism",    {100,6,120,1,40,1200,60,0,0,0,1,35,1,0,0,0,0,0, 100,0,0,0,0,0,0,0,0,0,0,85,1200,70,1,100,0,0,0,0,0,0,0,0,0}},
    {"orbit",    {100,-1.5f,400,1,20,1400,45,0,0,0,1,35,1,0,40,0,0,0, 100,0,1,2,0,0,0,0,0,0,0,0,1200,0,1,180,0,0,0,0,0,0,0,0,0}},
    {"snapshot", {100,0,250,1,24,200,15,0,0,0,1,25,1,0,0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,1,1,0,0,0,0,0}},
    {"chorale",  {100,0,300,1,24,600,35,0,0,0,1,45,1,0,0,0,0,0, 100,0,3,5,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,0,0}},
    // 0.6.0: Bloom (voicing 1). Musical ranges: size and position in note values, density as x4..x16 overlap,
    // scatter as smear; output trims match the wet level (mix 100) to the classic ten on the loudness programs.
    {"bloom"            , {50,3.6f,681.93f,0,22,800,45,0,0,0,1,25,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,1,25}},
    {"deep bloom"       , {55,5.5f,2247.33f,0,32.5f,1600,55,0,0,0,1,45,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,20,0,0,0,0,0,0,1,35}},
    {"pre-verb bloom"   , {100,0.5f,681.93f,0,22,800,45,0,0,0,0,25,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,1,0}},
    {"pre-verb octave"  , {100,1.1f,681.93f,0,22,800,45,0,0,0,0,25,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,15,0,0,0,0,0,0,1,60}},
    {"pre-verb drift"   , {100,0.7f,2247.33f,0,32.5f,1600,65,0,0,0,0,25,1,0,20,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,1,0}},
    {"pre-verb reverse" , {100,1.1f,681.93f,0,22,1600,35,0,0,0,0,25,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,1,0,1,20}},
    {"vocal halo"       , {35,4.5f,681.93f,0,22,800,35,0,0,0,1,30,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,1,20}},
    {"whisper octave"   , {30,8.2f,100.12f,0,22,800,30,0,0,0,1,35,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,30,0,0,0,0,0,1,80}},
    {"piano bloom"      , {45,4.5f,100.12f,0,22,0,40,0,0,0,1,35,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,0,0,0,0,0,0,1,15}},
    {"felt cloud"       , {50,4.8f,681.93f,0,32.5f,800,50,0,0,0,1,40,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,0,-35,0,0,0,0,0,1,0}},
    {"slow tide"        , {60,5.5f,4000,0,43,2400,70,0,0,0,1,50,1,0,15,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,25,0,0,0,0,0,0,1,30}},
    {"octave pad"       , {55,5.3f,2247.33f,0,32.5f,1600,45,0,0,0,1,40,1,0,0,0,0,0,100,0,0,0,0,0,0,0,0,0,0,0,1200,0,0,100,30,0,0,0,0,0,0,1,70}},
};

const std::vector<starling::PresetGroup>& starling::presetGroups()
{
    static const std::vector<PresetGroup> groups {
        { "bloom", { 20, 21 } },
        { "pre-verb", { 22, 23, 24, 25 } }, // before a reverb
        { "vocal", { 26, 27 } },
        { "keys", { 28, 29 } },
        { "pads", { 30, 31 } },
        { "classic", { 0, 1, 8, 10, 2, 6, 7, 16, 4, 3, 5, 9, 19, 11, 12, 17, 13, 15, 14, 18 } },
    };
    return groups;
}

void StarlingProcessor::setAll(const float* normalised)
{
    for (int k = 0; k < starling::numParams; ++k)
        if (auto* p = apvts.getParameter(ids[k]); std::abs(p->getValue() - normalised[k]) > 1e-7f)
            p->beginChangeGesture(), p->setValueNotifyingHost(normalised[k]), p->endChangeGesture();
}

void StarlingProcessor::setIdentity(int index, const String& name)
{
    const ScopedLock sl(lock);
    preset = index, userName = name;
}

void StarlingProcessor::setCurrentProgram(int index)
{
    if (!isPositiveAndBelow(index, starling::numPresets))
        return;
    float v[starling::numParams];
    for (int k = 0; k < starling::numParams; ++k)
        v[k] = apvts.getParameter(ids[k])->convertTo0to1(starling::presets[index].v[k]);
    setAll(v), setIdentity(index, {});
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

const String StarlingProcessor::getProgramName(int index) { return isPositiveAndBelow(index, starling::numPresets) ? String::fromUTF8(starling::presets[index].name) : String(); }

File StarlingProcessor::presetFolder() const
{
    if (presetDirectory != File()) return presetDirectory;
   #if JUCE_MAC // where macOS keeps audio plug-in presets
    return File::getSpecialLocation(File::userHomeDirectory).getChildFile("Library/Audio/Presets/daveydidit/silt");
   #else
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("daveydidit/silt/Presets");
   #endif
}

String StarlingProcessor::presetName() const
{
    const ScopedLock sl(lock);
    return preset >= 0 ? String::fromUTF8(starling::presets[preset].name) : userName.isEmpty() ? String("custom") : userName;
}

void StarlingProcessor::stepPreset(int delta)
{
    auto files = presetFolder().findChildFiles(File::findFiles, false, "*.xml");
    files.sort();
    const auto current = presetName();
    const int count = starling::numPresets + files.size();
    int at = preset;
    for (int k = 0; k < files.size() && at < 0; ++k)
        at = files[k].getFileNameWithoutExtension() == current ? starling::numPresets + k : at;
    at = (jmax(0, at) + delta + count) % count; // a custom or random sound steps from the first preset
    if (at < starling::numPresets)
        return setCurrentProgram(at);
    loadUserPreset(files[at - starling::numPresets]);
}

void StarlingProcessor::loadUserPreset(const File& file)
{
    if (const auto xml = parseXML(file); xml != nullptr && xml->hasTagName("SILT"))
        applyParams(*xml, true), setIdentity(-1, file.getFileNameWithoutExtension());
}

File StarlingProcessor::saveUserPreset()
{
    const auto folder = presetFolder();
    folder.createDirectory();
    File file;
    for (int k = 1; k < 1000 && (file == File() || file.exists()); ++k)
        file = folder.getChildFile("user " + String(k).paddedLeft('0', 2) + ".xml");
    auto state = apvts.copyState();
    state.setProperty("stateVersion", stateVersion, nullptr);
    const auto xml = state.createXml();
    if (file.exists() || xml == nullptr || !xml->writeTo(file))
        return {};
    setIdentity(-1, file.getFileNameWithoutExtension());
    return file;
}

void StarlingProcessor::selectAb(int slot, bool copy)
{
    std::vector<float> to;
    int toPreset = 0;
    String toName;
    {
        const ScopedLock sl(lock);
        const int from = ab;
        if (slot == from || !isPositiveAndBelow(slot, 2))
            return;
        const int saveTo = copy ? slot : from;
        slots[saveTo].resize(starling::numParams);
        for (int k = 0; k < starling::numParams; ++k)
            slots[saveTo][(size_t) k] = apvts.getParameter(ids[k])->getValue();
        slotPreset[saveTo] = preset, slotName[saveTo] = userName;
        if (copy) return;
        to = slots[slot], toPreset = slotPreset[slot], toName = slotName[slot], ab = slot;
    }
    if (!to.empty()) // never visited: it starts as a copy of the other slot
        setAll(to.data()), setIdentity(toPreset, toName);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StarlingProcessor(); }

void StarlingProcessor::nudge(int64 seed)
{
    float next[starling::numParams];
    Random random(seed);
    for (int i = 0; i < starling::numParams; ++i)
    {
        auto* param = apvts.getParameter(ids[i]);
        next[i] = param->getValue();
        if (!param->isDiscrete() && i != Mix && i != Output && (i < Motion || i > Chaos))
        {
            const float target = next[i] + .3f * (random.nextFloat() - .5f);
            const float snapped = param->convertTo0to1(param->convertFrom0to1(target));
            if (std::abs(snapped - next[i]) <= .15f) next[i] = snapped;
        }
    }
    if (auto* pitch = apvts.getParameter(ids[Pitch]); apvts.getRawParameterValue("pitchSnap")->load() < .5f)
        next[Pitch] = pitch->convertTo0to1(std::round(pitch->convertFrom0to1(next[Pitch])));
    selectAb(1 - abSlot(), true);
    setAll(next);
    setIdentity(-1, "random");
}

void StarlingProcessor::randomise(int64 seed)
{
    // Store the sound being left in the other slot: A/B is a one-click undo even on the first randomise.
    selectAb(1 - abSlot(), true);
    Random r(seed);
    r.nextInt(); // a small seed's first value is always near zero
    const auto between = [&r](float lo, float hi) { return lo + r.nextFloat() * (hi - lo); };
    const auto put = [this](int i, float x) { auto* q = apvts.getParameter(ids[i]); q->beginChangeGesture(); q->setValueNotifyingHost(q->convertTo0to1(x)); q->endChangeGesture(); };
    const float density = between(8, 40); // grains overlap at least 1.5x: never a gappy, quiet cloud
    put(Size, std::exp(between(std::log(jmax(35.0f, 1500 / density)), std::log(900.0f))));
    put(SizeSync, 1), put(Density, density), put(Position, between(80, 2000)), put(Scatter, between(5, 70));
    const float intervals[] { -12, -7, 0, 0, 0, 7, 12 };
    put(Pitch, intervals[r.nextInt(7)]), put(PitchMode, r.nextInt(2)), put(Freeze, 0), put(Backwards, 0), put(DetuneSpread, 0);
    put(ReverbOn, 1), put(ReverbAmount, between(10, 45));
    // 0.2: the free clock keeps the overlap above; each colour is applied at a moderate depth, often not at all.
    // Scan never falls below 100% (the anchor would leave a fresh capture). No narrow band: one far from the input's
    // partials is near silence, one on them rings; spectra alone only tilts (a wide band).
    const auto maybe = [&](float lo, float hi) { return r.nextBool() ? between(lo, hi) : 0.0f; };
    put(Lock, 0), put(Heads, r.nextInt(4)), put(Harmony, r.nextBool() ? 2.0f : 0.0f), put(Scan, 100 + maybe(0, 50));
    put(Shape, between(0, 50)), put(Tilt, between(-45, 55)), put(Reverse, maybe(10, 60));
    put(Detune, 0), put(Scale, 0), put(Drop, maybe(5, 30)), put(Repeat, maybe(10, 50));
    put(Band, 0), put(Centre, std::exp(between(std::log(400.0f), std::log(2500.0f)))), put(Spectra, maybe(10, 40));
    put(Space, r.nextInt(2)), put(Width, between(60, 140)), put(Feedback, maybe(5, 20)), put(Filter, maybe(-30, 20));
    put(SprayDir, r.nextInt(3));
    setIdentity(-1, "random");
}

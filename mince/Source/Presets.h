// mince's presets, and what a roll of the dice makes: the site's public/dsp/mince-presets.js. A preset is everything: patterns,
// step, swing, mix. The table is written by Tests/tools/presets.mjs. Once the plug-in is out, new ones only ever go at the end of it
// (and of the site's): a host remembers a program by its number. The menu groups them by `group`, wherever they stand.
#pragma once
#include "Engine.h"

namespace mince
{
struct Preset
{
    const char *name, *group;
    int rate, swing, mix;
    std::vector<std::vector<Block>> patterns;
};
// A block: lane, first step (0 to 15), length, then its knobs in order; one left out is the lane's own start.
template <class... V> Block block(int l, int at, int len, V... values)
{
    Block b;
    b.l = static_cast<std::int8_t>(l), b.at = static_cast<std::int8_t>(at), b.len = static_cast<std::int8_t>(len), b.v = startsOf(l);
    std::size_t i = 0;
    ((b.v[i++] = static_cast<std::int8_t>(values)), ...);
    return b;
}
inline const std::vector<Preset>& presets()
{
    static const std::vector<Preset> all {
        { "snare thrower", "throws", 1, 50, 100, {
            { block(Filter, 0, 8, 34, 89, 30), block(Repeat, 6, 2), block(Crush, 4, 1), block(Echo, 4, 1), block(Duck, 8, 4, 1, 75), block(Gate, 8, 2),
              block(Reverse, 10, 2), block(Filter, 12, 4, 89, 40, 40), block(Verb, 12, 2, 75), block(Repeat, 12, 4, 2, 2) },
            { block(Echo, 4, 1, 2, 65), block(Reverse, 6, 2), block(Half, 8, 4), block(Crush, 12, 1, 70), block(Verb, 12, 1, 70), block(Repeat, 14, 2, 4, 0, 7) },
            { block(Stop, 2, 2), block(Echo, 5, 1), block(Repeat, 8, 2), block(Gate, 12, 4), block(Verb, 15, 1, 65) },
        } },
        { "dub chamber", "throws", 1, 50, 100, {
            { block(Echo, 4, 1, 3, 75, 45, 90), block(Filter, 8, 8, 85, 45, 30), block(Verb, 12, 1, 75, 40, 80) },
            { block(Echo, 2, 1, 5, 70, 35), block(Echo, 12, 1, 3, 80, 40, 90), block(Stop, 14, 2) },
        } },
        { "held breath", "throws", 1, 50, 100, {
            { block(Verb, 4, 4, 100, 70, 80), block(Duck, 4, 4, 1, 100, 90), block(Verb, 12, 4, 100, 60, 90), block(Filter, 12, 4, 70, 95, 20, 2) },
            { block(Verb, 8, 8, 100, 80), block(Gate, 8, 8, 2, 1, 50, 30) },
        } },

        { "last beat", "builds", 1, 50, 100, {
            { block(Reverse, 10, 2), block(Repeat, 12, 4, 2, 2) },
            { block(Repeat, 8, 4, 1), block(Filter, 8, 8, 20, 95, 50), block(Repeat, 12, 4, 2, 2, 5) },
        } },
        { "long climb", "builds", 0, 50, 100, {
            { block(Filter, 0, 16, 20, 95, 45), block(Repeat, 0, 16, 0, 2, 12), block(Verb, 12, 4, 40) },
            { block(Repeat, 0, 8, 1), block(Repeat, 8, 4, 2), block(Repeat, 12, 4, 3, 1, 12), block(Filter, 0, 16, 5, 75, 40, 2) },
        } },
        { "trapdoor", "builds", 1, 50, 100, {
            { block(Repeat, 8, 6, 1, 2, 0, 30), block(Filter, 8, 6, 10, 70, 30, 2), block(Stop, 14, 2), block(Verb, 13, 1, 60) },
            { block(Gate, 8, 6, 1, 2), block(Stop, 14, 2, 1) },
        } },

        { "shatter", "stutters", 1, 50, 100, {
            { block(Repeat, 2, 1, 4), block(Repeat, 5, 1), block(Repeat, 8, 3, 4, -2), block(Reverse, 12, 4, 3) },
            { block(Repeat, 3, 1, 4, 0, 12), block(Repeat, 6, 2, 3, 1), block(Repeat, 11, 1, 4, 0, -12), block(Repeat, 13, 3, 3, 1, 7) },
        } },
        { "turnaround", "stutters", 1, 50, 100, {
            { block(Repeat, 3, 1), block(Reverse, 6, 2), block(Repeat, 11, 1, 4), block(Reverse, 14, 2) },
            { block(Reverse, 2, 2), block(Repeat, 7, 1), block(Reverse, 10, 2, 2), block(Repeat, 14, 2) },
        } },
        { "maybe", "stutters", 1, 50, 100, {
            { block(Repeat, 3, 1, 4, 0, 0, 0, 50), block(Repeat, 6, 2, 3, 0, 0, 0, 60), block(Reverse, 10, 2, 0, 0, 0, 0, 50), block(Crush, 8, 1, 70, 6, 30, 50),
              block(Echo, 12, 1, 3, 55, 70, 80, 60), block(Repeat, 14, 2, 3, 1, 0, 0, 75) },
        } },

        { "tape", "tape", 1, 50, 100, {
            { block(Repeat, 6, 2), block(Stop, 12, 4) },
            { block(Stop, 0, 2, 3, 100, 0, 1), block(Half, 8, 4), block(Stop, 14, 2) },
        } },
        { "slow half", "tape", 1, 50, 100, {
            { block(Half, 8, 6, 1), block(Repeat, 14, 2, 3, 1) },
            { block(Half, 0, 16, 1, 1), block(Echo, 12, 1) },
        } },
        { "seasick", "tape", 1, 50, 100, {
            { block(Stop, 0, 4, 3, 40, 0, 2), block(Stop, 4, 4, 3, 55, 0, 2), block(Stop, 8, 4, 3, 40, 0, 2), block(Stop, 12, 4, 3, 70, 0, 2),
              block(Filter, 0, 16, 72, 60, 20), block(Verb, 12, 1, 50) },
        } },

        { "chopper", "gates", 1, 50, 100, {
            { block(Gate, 0, 8, 2), block(Gate, 8, 4), block(Gate, 12, 4, 3, 1), block(Filter, 0, 16, 45, 90, 30) },
            { block(Gate, 2, 2), block(Gate, 6, 2), block(Gate, 10, 6, 1, 2, 40), block(Echo, 15, 1) },
        } },
        { "pump", "gates", 1, 50, 100, {
            { block(Duck, 0, 16, 1, 90, 75), block(Filter, 8, 8, 60, 92, 25), block(Verb, 12, 1, 45) },
            { block(Duck, 0, 12, 1, 90, 75), block(Duck, 12, 4, 2, 100, 80), block(Repeat, 12, 4, 1, 1) },
        } },

        { "landfill", "wrecked", 1, 50, 100, {
            { block(Crush, 0, 4, 45, 6, 40), block(Repeat, 3, 1, 4), block(Crush, 6, 2, 80, 4, 50), block(Half, 8, 3, 3), block(Gate, 8, 4, 4, 0, 60),
              block(Reverse, 11, 1), block(Crush, 12, 4, 85, 4, 80), block(Repeat, 12, 4, 2, 2, -7), block(Filter, 12, 4, 45, 95, 50) },
            { block(Crush, 0, 16, 60, 5, 45), block(Stop, 6, 2), block(Repeat, 10, 2, 4), block(Stop, 14, 2, 2) },
        } },
        { "modem", "wrecked", 1, 50, 100, {
            { block(Crush, 0, 16, 78, 5, 30), block(Repeat, 2, 2, 4, 0, 12), block(Repeat, 7, 1, 4, 0, 5), block(Repeat, 10, 2, 4, 0, -12), block(Repeat, 13, 3, 4, 0, 7),
              block(Filter, 0, 16, 55, 85, 70, 1), block(Gate, 4, 4, 4) },
        } },

        { "empty", "start", 1, 50, 100, {
            { },
        } },
    };
    return all;
}
inline Bank bankOf(const Preset& preset)
{
    Bank bank {};
    for (std::size_t p = 0; p < preset.patterns.size() && p < bank.size(); ++p)
        for (const auto& b : preset.patterns[p]) bank[p].push(b);
    return bank;
}

// A new pattern, by the rules people play by: time bends late in the bar and never on the one, a throw lands on a hit, tone
// and level move on whole beats. Two that bend time never share a step. on: the lanes it may use; rand: 0 to 1.
template <class Rand> Pattern roll(unsigned on, Rand&& rand)
{
    using List = std::initializer_list<int>;
    const auto pick = [&](List a) { return a.begin()[static_cast<std::size_t>(std::floor(rand() * static_cast<double>(a.size())))]; };
    const auto odds = [&](double p) { return rand() < p; };
    int lanesOn = 0;
    for (int l = 0; l < numLanes; ++l) lanesOn += static_cast<int>(on >> l & 1);
    for (int go = 0;; ++go)
    {
        Pattern out;
        const auto add = [&](List a) {
            const int* v = a.begin();
            if ((on >> v[0] & 1) == 0) return;
            auto b = block(v[0], v[1], v[2]);
            for (std::size_t i = 3; i < a.size(); ++i) b.v[i - 3] = static_cast<std::int8_t>(v[i]);
            out.push(b);
        };
        const auto one = [&](std::initializer_list<List> a) { add(a.begin()[static_cast<std::size_t>(std::floor(rand() * static_cast<double>(a.size())))]); };
        {
            const int bend = pick({ 0, 5, 7, 12, -12 }), size = pick({ 3, 4 });
            one({ { Repeat, 12, 4, 2, 2 }, { Repeat, 12, 4, 1, 2 }, { Repeat, 12, 4, 2, 1, bend }, { Repeat, 14, 2, size }, { Repeat, 14, 2, 3, 1 }, { Stop, 12, 4, 3 }, { Stop, 14, 2, 3 }, { Reverse, 14, 2, 0 }, { Reverse, 12, 4, 2 } });
        }
        if (odds(0.75))
        {
            const int bend = pick({ 0, 7, 12 });
            one({ { Repeat, 6, 2, 3 }, { Repeat, 6, 2, 4 }, { Repeat, 7, 1, 4 }, { Reverse, 6, 2, 0 }, { Half, 8, 4, 2 }, { Reverse, 10, 2, 0 }, { Repeat, 10, 2, 3 }, { Repeat, 10, 1, 4, 0, bend }, { Stop, 6, 2, 3 } });
        }
        if (odds(0.35)) one({ { Repeat, 3, 1, 4 }, { Repeat, 2, 1, 3 }, { Reverse, 2, 2, 0 }, { Repeat, 3, 1, 3, 0, 12 } });
        if (odds(0.5)) one({ { Filter, 0, 8, 34, 89 }, { Filter, 0, 16, 25, 92 }, { Filter, 8, 8, 88, 45 }, { Filter, 12, 4, 10, 65, 35, 2 }, { Filter, 4, 4, 55, 75, 60, 1 } });
        if (odds(0.45)) add({ Crush, pick({ 4, 12, 8, 10 }), pick({ 1, 1, 2 }), pick({ 50, 60, 75 }), pick({ 4, 6, 8 }) });
        if (odds(0.6)) add({ Echo, pick({ 4, 7, 11, 12 }), 1, pick({ 2, 3, 3, 4 }), pick({ 45, 55, 70 }) });
        if (odds(0.45)) add({ Verb, pick({ 4, 12, 12 }), pick({ 1, 2 }), pick({ 40, 55, 75 }) });
        if (odds(0.4)) add({ Gate, pick({ 4, 8 }), 4, pick({ 2, 3, 3 }), pick({ 0, 0, 1 }) });
        if (odds(0.3)) add({ Duck, pick({ 0, 8 }), 8, 1, pick({ 70, 90 }) });
        if (out.count >= std::min(4, lanesOn) || go > 40) return out;
    }
}
} // namespace mince
